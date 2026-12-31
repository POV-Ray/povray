//******************************************************************************
///
/// @file tests/source/parsing.cpp
///
/// Parsing of scenes inside a unit test.
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2017 Persistence of Vision Raytracer Pty. Ltd.
///
/// POV-Ray is free software: you can redistribute it and/or modify
/// it under the terms of the GNU Affero General Public License as
/// published by the Free Software Foundation, either version 3 of the
/// License, or (at your option) any later version.
///
/// POV-Ray is distributed in the hope that it will be useful,
/// but WITHOUT ANY WARRANTY; without even the implied warranty of
/// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
/// GNU Affero General Public License for more details.
///
/// You should have received a copy of the GNU Affero General Public License
/// along with this program.  If not, see <http://www.gnu.org/licenses/>.
///
/// ----------------------------------------------------------------------------
///
/// POV-Ray is based on the popular DKB raytracer version 2.12.
/// DKBTrace was originally written by David K. Buck.
/// DKBTrace Ver 2.0-2.12 were written by David K. Buck & Aaron A. Collins.
///
/// @endparblock
///
//******************************************************************************

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"
#include "parsing.h"
#include "povms_hooks.h"

#include "base/path.h"
#include "base/stringutilities.h"
#include "base/timer.h"

#include "core/material/noise.h"
#include "core/material/pattern.h"

#include "backend/control/renderbackend.h"
#include "backend/control/scene.h"

#include "povms/povmscpp.h"
#include "povms/povmsid.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov_base;

namespace pov_tests
{

namespace
{

/// The files of a scene under the system's temporary directory, removed again by the destructor.
class ScratchFiles
{
public:

    explicit ScratchFiles(const Files& files)
    {
        static int counter = 0;
        const char *base = std::getenv("TMPDIR");
        if ((base == nullptr) || (*base == '\0')) base = std::getenv("TEMP");
        if ((base == nullptr) || (*base == '\0')) base = std::getenv("TMP");
#ifdef _WIN32
        if ((base == nullptr) || (*base == '\0')) base = ".";
        const int process = _getpid();
#else
        if ((base == nullptr) || (*base == '\0')) base = "/tmp";
        const int process = int(getpid());
#endif
        ++counter;
        for (const Files::value_type& file : files)
        {
            const std::string path = std::string(base) + POV_PATH_SEPARATOR + "povtests-" + std::to_string(process) + "-" + std::to_string(counter) + "-" + file.first;
            std::FILE *f = std::fopen(path.c_str(), "wb");
            BOOST_REQUIRE_MESSAGE(f != nullptr, "cannot create " << path);
            std::fwrite(file.second.data(), 1, file.second.size(), f);
            std::fclose(f);
            mPaths[file.first] = path;
        }
    }

    ~ScratchFiles()
    {
        for (const Files::value_type& path : mPaths)
            std::remove(path.second.c_str());
    }

    /// Where the file is; empty if there is none of that name. (The parser may also ask for the file by the path it has been given.)
    std::string Path(const std::string& name) const
    {
        for (const Files::value_type& path : mPaths)
            if (path.second == name)
                return name;
        const Files::const_iterator i = mPaths.find(name);
        return (i == mPaths.end()) ? std::string() : i->second;
    }

private:

    Files mPaths;
};

/// Stands in for the front end: finds files for the scene and keeps what it says.
class FrontEnd : public POVMS_MessageReceiver
{
public:

    FrontEnd(POVMSContext context, const ScratchFiles& files) : POVMS_MessageReceiver(context), mContext(context), mFiles(files)
    {
        InstallFront(kPOVMsgClass_FileAccess, kPOVMsgIdent_FindFile, this, &FrontEnd::FindFile);
        InstallFront(kPOVMsgClass_SceneOutput, kPOVMSType_WildCard, this, &FrontEnd::SceneOutput);
    }

    void HandleMessages()
    {
        while (POVMS_ProcessMessages(mContext, false, false) == kFalseErr) {}
    }

    Outcome outcome;

private:

    POVMSContext mContext;
    const ScratchFiles& mFiles;

    void FindFile(POVMS_Message& message, POVMS_Message& result, int)
    {
        POVMS_List names;
        std::string path;
        message.Get(kPOVAttrib_ReadFile, names);
        for (int i = 1; (i <= names.GetListSize()) && path.empty(); ++i)
        {
            POVMS_Attribute name;
            names.GetNth(i, name);
            path = mFiles.Path(UCS2toASCIIString(name.GetUCS2String()));
        }
        result.SetUCS2String(kPOVAttrib_ReadFile, ASCIItoUCS2String(path.c_str()).c_str());
    }

    void SceneOutput(POVMS_Message& message, POVMS_Message&, int)
    {
        const std::string text = message.TryGetString(kPOVAttrib_EnglishText, "");
        switch (message.GetIdentifier())
        {
            case kPOVMsgIdent_Debug:        outcome.debug += text + "\n"; break;
            case kPOVMsgIdent_Warning:      outcome.warnings += text + "\n"; break;
            case kPOVMsgIdent_FatalError:   if (outcome.error.empty()) outcome.error = text; break;
            case kPOVMsgIdent_Done:         outcome.ended = true; break;
            case kPOVMsgIdent_Failed:       outcome.ended = true; if (outcome.error.empty()) outcome.error = "failed"; break;
            default:                        break;
        }
    }
};

}

Outcome Parse(const std::string& scene, Files files, const std::function<void(pov::Scene&, void *)>& then, const std::function<void(POVMS_Object&)>& more,
              const std::string& name)
{
    static const bool ready = (pov::Initialize_Noise(), pov::InitializePatternGenerators(), true);
    (void)ready;

    files["scene.pov"] = scene;
    const ScratchFiles scratch(files);
    POVMSContext context = nullptr;
    POVMSAddress address = POVMSInvalidAddress;
    BOOST_REQUIRE_EQUAL(POVMS_OpenContext(&context), kNoErr);
    BOOST_REQUIRE_EQUAL(POVMS_GetContextAddress(context, &address), kNoErr);
    Outcome outcome;
    {
        // the back end sends the news that a scene has failed from the context of this object
        pov::RenderBackend backEnd(context, [](POVMSAddress) { return true; });
        FrontEnd frontEnd(context, scratch);
        // The parser waits for an answer only when it looks for a file. Its own thread then gives the answer, so that no two threads use
        // the queues at the same time. What is left there is read when the parser's threads have ended.
        pov_tests::gPovmsMeanwhile = [&] { frontEnd.HandleMessages(); };
        {
            POVMS_Object options;
            options.SetUCS2String(kPOVAttrib_InputFile, ASCIItoUCS2String(name.c_str()).c_str());
            if (more)
                more(options);
            pov::Scene parsing(address, address, 1);
            parsing.StartParser(options);
            while (parsing.IsParsing() && !parsing.Failed())
                Delay(1);
            if (then && !parsing.Failed())
                then(parsing, context);
        }
        frontEnd.HandleMessages();
        pov_tests::gPovmsMeanwhile = nullptr;
        outcome = frontEnd.outcome;
    }
    POVMS_CloseContext(context);
    return outcome;
}

extern const std::string kVersion = "#version 3.8;\n";
extern const std::string kObject = "\n#debug \"\\n\" sphere { 0, 1 }\n"; // (the text of `#debug` is sent line by line)

std::string Debug(const std::string& statements, const Files& files, const std::string& version)
{
    const Outcome outcome = Parse(version + statements + kObject, files);
    std::string result = outcome.error.empty() ? outcome.debug : "error: " + outcome.error;
    while (!result.empty() && ((result.back() == '\n') || (result.back() == ' ')))
        result.pop_back();
    for (char& c : result)
        if (c == '\n')
            c = ' ';
    return result;
}

void CheckError(const std::string& statements, const std::string& text, const Files& files)
{
    const Outcome outcome = Parse(kVersion + statements + kObject, files);
    BOOST_CHECK_MESSAGE(!outcome.error.empty() && (outcome.error.find(text) != std::string::npos),
                        "expected an error with \"" << text << "\", got " << (outcome.error.empty() ? "none" : "\"" + outcome.error + "\"")
                        << " for " << statements);
}

}
