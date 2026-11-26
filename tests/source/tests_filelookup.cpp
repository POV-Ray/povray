//******************************************************************************
///
/// @file tests/source/tests_filelookup.cpp
///
/// POV-Ray unit tests for finding files: the front end's search for files a scene reads
/// (@ref pov_frontend::FileMessageHandler) and for INI files named in options
/// (@ref pov_frontend::ProcessRenderOptions).
///
/// The tests build a small directory tree under the system's temporary directory, make
/// one of its directories the current directory while they run, and remove the tree again.
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2021 Persistence of Vision Raytracer Pty. Ltd.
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

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <list>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
    #include <direct.h>
    #include <process.h>
#else
    #include <sys/stat.h>
    #include <sys/types.h>
    #include <unistd.h>
#endif

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/path.h"
#include "base/pov_err.h"
#include "base/stringutilities.h"
#include "frontend/filemessagehandler.h"
#include "frontend/processrenderoptions.h"
#include "frontend/renderfrontend.h"
#include "povms/povmscpp.h"
#include "povms/povmsid.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov_base;
using namespace pov_frontend;

namespace
{

//------------------------------------------------------------------------------
// A scratch directory tree, removed again by the destructor.

#ifdef _WIN32
int MakeDir(const std::string& p)       { return _mkdir(p.c_str()); }
int RemoveDir(const std::string& p)     { return _rmdir(p.c_str()); }
int ChangeDir(const std::string& p)     { return _chdir(p.c_str()); }
std::string CurrentDir()                { char b[4096]; return (_getcwd(b, sizeof(b)) != nullptr) ? b : ""; }
int ProcessId()                         { return _getpid(); }
#else
int MakeDir(const std::string& p)       { return mkdir(p.c_str(), 0700); }
int RemoveDir(const std::string& p)     { return rmdir(p.c_str()); }
int ChangeDir(const std::string& p)     { return chdir(p.c_str()); }
std::string CurrentDir()                { char b[4096]; return (getcwd(b, sizeof(b)) != nullptr) ? b : ""; }
int ProcessId()                         { return int(getpid()); }
#endif

const char kSep = POV_PATH_SEPARATOR;

class ScratchTree
{
    public:
        ScratchTree()
        {
            const char *base = std::getenv("TMPDIR");
            if (base == nullptr || *base == '\0') base = std::getenv("TEMP");
            if (base == nullptr || *base == '\0') base = std::getenv("TMP");
#ifdef _WIN32
            if (base == nullptr || *base == '\0') base = ".";
#else
            if (base == nullptr || *base == '\0') base = "/tmp";
#endif
            static int counter = 0;
            char name[64];
            std::snprintf(name, sizeof(name), "povtests-%d-%d", ProcessId(), ++counter);
            root = base;
            if (!root.empty() && !POV_IS_PATH_SEPARATOR(root[root.size() - 1]))
                root += kSep;
            root += name;
            BOOST_REQUIRE_MESSAGE(MakeDir(root) == 0, "cannot create scratch directory " << root);
            dirs.push_back(root);
        }

        ~ScratchTree()
        {
            for (std::vector<std::string>::reverse_iterator i = files.rbegin(); i != files.rend(); ++i)
                std::remove(i->c_str());
            for (std::vector<std::string>::reverse_iterator i = dirs.rbegin(); i != dirs.rend(); ++i)
                RemoveDir(*i);
        }

        /// Full name of an entry, given relative to the root with `/` separators.
        std::string Full(const std::string& rel) const
        {
            std::string result = root;
            result += kSep;
            for (std::string::const_iterator i = rel.begin(); i != rel.end(); ++i)
                result += (*i == '/') ? kSep : *i;
            return result;
        }

        void Dir(const std::string& rel)
        {
            std::string p = Full(rel);
            BOOST_REQUIRE_MESSAGE(MakeDir(p) == 0, "cannot create directory " << p);
            dirs.push_back(p);
        }

        void File(const std::string& rel, const std::string& content = "")
        {
            std::string p = Full(rel);
            FILE *f = std::fopen(p.c_str(), "wb");
            BOOST_REQUIRE_MESSAGE(f != nullptr, "cannot create file " << p);
            std::fwrite(content.data(), 1, content.size(), f);
            std::fclose(f);
            files.push_back(p);
        }

        std::string root;

    private:
        std::vector<std::string> dirs;
        std::vector<std::string> files;
};

/// Makes a directory the current one for its lifetime.
class CurrentDirectory
{
    public:
        explicit CurrentDirectory(const std::string& dir) : previous(CurrentDir())
        {
            BOOST_REQUIRE_MESSAGE(ChangeDir(dir) == 0, "cannot change to directory " << dir);
        }
        ~CurrentDirectory() { ChangeDir(previous); }
    private:
        std::string previous;
};

//------------------------------------------------------------------------------
// The fixture: a tree with a current directory, two library directories and a scene directory.
//
//      cwd/     here.inc  both.inc  subdir/
//      lib1/    first.inc  both.inc  twice.inc  sub/nested.inc  img.png
//      lib2/    second.inc  twice.inc  img.jpg
//      scene/   sceneonly.inc  both.inc  twice.inc
//
// The current directory also holds `img.jpg`, for the candidate-order test.

struct LookupFixture
{
    LookupFixture()
    {
        tree.Dir("cwd");
        tree.Dir("cwd/subdir");
        tree.Dir("lib1");
        tree.Dir("lib1/sub");
        tree.Dir("lib2");
        tree.Dir("scene");
        tree.File("cwd/here.inc");
        tree.File("cwd/both.inc");
        tree.File("cwd/img.jpg");
        tree.File("lib1/first.inc");
        tree.File("lib1/both.inc");
        tree.File("lib1/twice.inc");
        tree.File("lib1/sub/nested.inc");
        tree.File("lib1/img.png");
        tree.File("lib2/second.inc");
        tree.File("lib2/twice.inc");
        tree.File("lib2/img.jpg");
        tree.File("scene/sceneonly.inc");
        tree.File("scene/both.inc");
        tree.File("scene/twice.inc");
        tree.File("cwd/local.ini", "Width=111\n");
        tree.File("lib2/libonly.ini", "Width=222\n");

        // library paths as the front end builds them: with a trailing separator
        libraryPaths.push_back(Path(tree.Full("lib1") + kSep));
        libraryPaths.push_back(Path(tree.Full("lib2") + kSep));

        cwd.reset(new CurrentDirectory(tree.Full("cwd")));
    }

    ~LookupFixture()
    {
        cwd.reset(); // leave the tree before removing it
    }

    ScratchTree tree;
    std::list<Path> libraryPaths;
    std::unique_ptr<CurrentDirectory> cwd;
};

/// Exposes the protected search functions of the file message handler.
class LookupHandler : public FileMessageHandler
{
    public:
        /// Search for one name; `scenedir` is the scene file's directory as given (empty for none).
        std::string FindPath(const std::list<Path>& lps, const std::string& name, const std::string& scenedir = "")
        {
            return pov_tests::Narrow(FindFilePath(lps, Path(scenedir), Path(name))());
        }

        /// Search for the first of several candidate names, as for a file the scene reads
        /// whose extension is not given. The scene data carries only the library paths, the
        /// scene file's name and its directory; with no built-in include job, the built-in
        /// copies of the standard include files are never offered.
        std::string FindFirst(const std::list<Path>& lps, const std::vector<std::string>& candidates,
                              const std::string& scenedir = "", const std::string& scenefile = "")
        {
            SceneData sd;
            sd.searchpaths = lps;
            sd.scenepath = Path(scenedir);
            sd.inputfile = ASCIItoUCS2String(scenefile.c_str());
            POVMS_Object msg(kPOVObjectClass_FileData);
            POVMS_List files;
            for (std::vector<std::string>::const_iterator i = candidates.begin(); i != candidates.end(); ++i)
            {
                POVMS_Attribute attr(ASCIItoUCS2String(i->c_str()).c_str());
                files.Append(attr);
            }
            msg.Set(kPOVAttrib_ReadFile, files);
            POVMS_Object result(kPOVObjectClass_FileData);
            (void)FindFile(sd, msg, result);
            return pov_tests::Narrow(result.GetUCS2String(kPOVAttrib_ReadFile));
        }
};

/// The render option parser with its real INI file search; errors are recorded.
class IniOptions : public ProcessRenderOptions
{
    public:
        std::vector<std::string> errors;
    protected:
        virtual void ParseError(const char *format, ...)
        {
            char buffer[1024];
            va_list marker;
            va_start(marker, format);
            std::vsnprintf(buffer, sizeof(buffer), format, marker);
            va_end(marker);
            errors.push_back(buffer);
        }
        virtual void ParseErrorAt(ITextStream *, const char *format, ...)
        {
            char buffer[1024];
            va_list marker;
            va_start(marker, format);
            std::vsnprintf(buffer, sizeof(buffer), format, marker);
            va_end(marker);
            errors.push_back(buffer);
        }
};

/// Parse a command line with the real INI file search and return the width it sets, or -1.
int WidthFromCommandLine(const std::string& commandline, int *err = nullptr)
{
    IniOptions options;
    POVMSObject obj;
    BOOST_REQUIRE_EQUAL(POVMSObject_New(&obj, kPOVObjectClass_RenderOptions), kNoErr);
    int e = options.ParseString(commandline.c_str(), &obj);
    if (err != nullptr)
        *err = e;
    POVMS_Object result(obj); // takes ownership of obj
    return result.TryGetInt(kPOVAttrib_Width, -1);
}

} // end of anonymous namespace

BOOST_AUTO_TEST_SUITE( FileLookup )

    //--------------------------------------------------------------------------
    // FileMessageHandler::FindFilePath: the name as given, then (for a relative name) the scene
    // file's directory, then each library path in order.

    BOOST_FIXTURE_TEST_SUITE( FindFilePath, LookupFixture )

        BOOST_AUTO_TEST_CASE( FoundInCurrentDirectory )
        {
            LookupHandler h;
            // returned as given, without the directory
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "here.inc"), "here.inc");
        }

        BOOST_AUTO_TEST_CASE( FoundInLibraryPaths )
        {
            LookupHandler h;
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "first.inc"), tree.Full("lib1/first.inc"));
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "second.inc"), tree.Full("lib2/second.inc"));
            // a relative name with folders is looked up below each library path too
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "sub/nested.inc"), tree.Full("lib1/sub/nested.inc"));
        }

        BOOST_AUTO_TEST_CASE( SearchOrder )
        {
            LookupHandler h;
            // the current directory comes before the library paths
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "both.inc"), "both.inc");
            // and the library paths are tried in the order given
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "twice.inc"), tree.Full("lib1/twice.inc"));
            std::list<Path> reversed(libraryPaths.rbegin(), libraryPaths.rend());
            BOOST_CHECK_EQUAL(h.FindPath(reversed, "twice.inc"), tree.Full("lib2/twice.inc"));
        }

        BOOST_AUTO_TEST_CASE( NotFound )
        {
            LookupHandler h;
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "nowhere.inc"), "");
            BOOST_CHECK_EQUAL(h.FindPath(std::list<Path>(), "first.inc"), "");
        }

        BOOST_AUTO_TEST_CASE( AbsoluteNames )
        {
            LookupHandler h;
            // an absolute name is used as given
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, tree.Full("lib2/second.inc")), tree.Full("lib2/second.inc"));
            // and if it does not exist, the library paths are not searched for its file name
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, tree.Full("scene/first.inc")), "");
        }

        BOOST_AUTO_TEST_CASE( SceneDirectory )
        {
            // changes.txt, v3.8.0-beta.3, "Changed Behaviour": a relative name is also looked for
            // in the directory of the scene file, after the current directory and before the
            // library paths (commit bca4589a)
            LookupHandler h;
            const std::string sceneAbs = tree.Full("scene") + kSep;
            const std::string sceneRel = std::string("..") + kSep + "scene" + kSep;
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "sceneonly.inc", sceneAbs), tree.Full("scene/sceneonly.inc"));
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "sceneonly.inc", sceneRel), sceneRel + "sceneonly.inc");
            // without a scene directory it is not found
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "sceneonly.inc"), "");
            // "The current directory is still searched first."
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "both.inc", sceneAbs), "both.inc");
            // "a file present both in the scene's directory and on a library path is now taken
            // from the scene's directory"
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "twice.inc", sceneAbs), tree.Full("scene/twice.inc"));
            // a library path is still searched after it
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "second.inc", sceneAbs), tree.Full("lib2/second.inc"));

            // "The search for the scene file itself is unchanged.": a request for the scene
            // file's own name does not look in the scene's directory
            std::vector<std::string> candidates;
            candidates.push_back("sceneonly.inc");
            BOOST_CHECK_EQUAL(h.FindFirst(libraryPaths, candidates, sceneRel), sceneRel + "sceneonly.inc");
            BOOST_CHECK_EQUAL(h.FindFirst(libraryPaths, candidates, sceneRel, "sceneonly.inc"), "");
        }

        BOOST_AUTO_TEST_CASE( DirectoryNamedAsFile )
        {
            // changes.txt, v3.8.0-beta.3, "Fixed or Mitigated Bugs": "Directories are now skipped
            // when looking for files." (commit bca4589a; on Windows opening a directory fails anyway)
            LookupHandler h;
            BOOST_CHECK_EQUAL(h.FindPath(libraryPaths, "subdir"), "");
        }

        BOOST_AUTO_TEST_CASE( CandidateOrder )
        {
            // FindFile tries each candidate in full before the next: a candidate found in a
            // library path wins over a later candidate in the current directory
            LookupHandler h;
            std::vector<std::string> candidates;
            candidates.push_back("img.png");
            candidates.push_back("img.jpg");
            BOOST_CHECK_EQUAL(h.FindFirst(libraryPaths, candidates), tree.Full("lib1/img.png"));
            candidates.clear();
            candidates.push_back("img.gif");
            candidates.push_back("img.jpg");
            BOOST_CHECK_EQUAL(h.FindFirst(libraryPaths, candidates), "img.jpg");
            candidates.clear();
            candidates.push_back("none.gif");
            BOOST_CHECK_EQUAL(h.FindFirst(libraryPaths, candidates), "");
        }

    BOOST_AUTO_TEST_SUITE_END()

    //--------------------------------------------------------------------------
    // ProcessRenderOptions: INI files named on the command line or in other INI files.

    BOOST_FIXTURE_TEST_SUITE( IniFiles, LookupFixture )

        BOOST_AUTO_TEST_CASE( CurrentDirectory )
        {
            BOOST_CHECK_EQUAL(WidthFromCommandLine("local.ini"), 111);
            // `.ini` is added to a name without an extension
            BOOST_CHECK_EQUAL(WidthFromCommandLine("local"), 111);
        }

        BOOST_AUTO_TEST_CASE( LibraryPaths )
        {
            // only library paths given before the INI file's name are searched
            std::string lib = std::string("+L\"") + tree.Full("lib2") + kSep + "\"";
            BOOST_CHECK_EQUAL(WidthFromCommandLine(lib + " libonly.ini"), 222);
            BOOST_CHECK_EQUAL(WidthFromCommandLine(lib + " libonly"), 222);
            // changes.txt, v3.8.0-beta.3, "Fixed or Mitigated Bugs": an INI file "is now looked for
            // in each library path", not only the first (commit 1f10115d)
            std::string lib1 = std::string("+L\"") + tree.Full("lib1") + kSep + "\"";
            BOOST_CHECK_EQUAL(WidthFromCommandLine(lib1 + " " + lib + " libonly.ini"), 222);
            BOOST_CHECK_EQUAL(WidthFromCommandLine(lib1 + " " + lib + " libonly"), 222);
            // pins current behaviour, no documented rule: only library paths given before the
            // INI file's name are searched
            int err = kNoErr;
            BOOST_CHECK_EQUAL(WidthFromCommandLine("libonly.ini " + lib, &err), -1);
            BOOST_CHECK_EQUAL(err, kCannotOpenFileErr);
            // a library path without a trailing separator works here, as the name is joined as a string
            std::string libNoSep = std::string("+L\"") + tree.Full("lib2") + "\"";
            BOOST_CHECK_EQUAL(WidthFromCommandLine(libNoSep + " libonly.ini"), 222);
        }

        BOOST_AUTO_TEST_CASE( AbsoluteName )
        {
            BOOST_CHECK_EQUAL(WidthFromCommandLine("\"" + tree.Full("lib2/libonly.ini") + "\""), 222);
        }

    BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
