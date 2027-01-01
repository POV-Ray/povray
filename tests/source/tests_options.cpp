//******************************************************************************
///
/// @file tests/source/tests_options.cpp
///
/// POV-Ray unit tests for the render option parser (@ref frontend/processoptions.h,
/// @ref frontend/processrenderoptions.h): how command-line strings and INI file
/// lines are split into switches, options and bare words.
///
/// The parser is the real @ref pov_frontend::ProcessRenderOptions with its real tables.
/// A small subclass records error messages instead of printing them and serves INI files
/// from memory, so these tests touch no files.
///
/// On Windows, `/` is a switch character as well as `+` and `-` (`POV_SLASH_IS_SWITCH_CHARACTER`);
/// tests whose outcome depends on that show both expectations side by side.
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
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/pov_err.h"
#include "base/stringutilities.h"
#include "base/textstream.h"
#include "frontend/animationprocessing.h"
#include "frontend/processrenderoptions.h"
#include "povms/povmscpp.h"
#include "povms/povmsid.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov_base;
using namespace pov_frontend;

namespace
{

/// The real render option parser, with errors recorded and INI files served from memory.
class RecordingOptions : public ProcessRenderOptions
{
    public:
        /// INI files the parser may open, by the name it asks for, with their content.
        std::map<std::string, std::string> iniFiles;
        /// Every name the parser tried to open as an INI file, in order.
        std::vector<std::string> opened;
        /// Every error or warning message, in order.
        std::vector<std::string> errors;
        /// For each of them the line of the INI file it names, or 0 for none, behind a `W` for a warning and an `E` for an error.
        std::vector<std::string> kinds;

    protected:
        virtual void ParseError(const char *format, ...)
        {
            va_list marker;
            va_start(marker, format);
            Record("E0", format, marker);
            va_end(marker);
        }

        virtual void ParseErrorAt(ITextStream *file, const char *format, ...)
        {
            va_list marker;
            va_start(marker, format);
            Record("E" + std::to_string((long long)file->line()), format, marker);
            va_end(marker);
        }

        virtual void ParseWarning(const char *format, ...)
        {
            va_list marker;
            va_start(marker, format);
            Record("W0", format, marker);
            va_end(marker);
        }

        virtual void ParseWarningAt(ITextStream *file, const char *format, ...)
        {
            va_list marker;
            va_start(marker, format);
            Record("W" + std::to_string((long long)file->line()), format, marker);
            va_end(marker);
        }

        virtual ITextStream *OpenFileForRead(const char *filename, POVMSObjectPtr)
        {
            opened.push_back(filename);
            std::map<std::string, std::string>::const_iterator i = iniFiles.find(filename);
            if (i == iniFiles.end())
                return nullptr;
            ITextStream::FilePos start;
            start.offset = 0;
            start.lineno = 1;
            return new IMemTextStream(ASCIItoUCS2String(filename).c_str(),
                                      reinterpret_cast<const unsigned char *>(i->second.data()), i->second.size(), start);
        }

        virtual ITextStream *OpenSettingsFile(const char *filename) { return OpenFileForRead(filename, nullptr); }

        // Two users besides the one who runs the program, and a few variables.
        virtual bool GetHomeFolder(const std::string& user, std::string& folder) const
        {
            folder = user.empty() ? "/home/me" : (user == "jo") ? "/home/jo/" : "/home/Zo\xEB";
            return user.empty() || (user == "jo") || (user == "zoe");
        }

        virtual bool GetEnvironmentValue(const std::string& name, std::string& value) const
        {
            static const std::map<std::string, std::string> variables = {
                { "TEX", "/tex" }, { "TEX_2", "/tex2" }, { "EMPTY", "" }, { "ODD", "~/$TEX%OWN%" }, { "ProgramFiles(x86)", "C:/P" },
                { "OWN", "/env" }, { "T", "/t" },
                { "UMLAUT", "/J\xFCrgen" } }; // a value is in the system's encoding, here with one byte for each letter
            std::map<std::string, std::string>::const_iterator i = variables.find(name);
            if (i == variables.end())
                return false;
            value = i->second;
            return true;
        }

        virtual bool GetOwnVariable(const std::string& name, std::string& value) const
        {
            value = "/own";
            return (name == "OWN") || (name == "T");
        }

    private:
        void Record(const std::string& kind, const char *format, va_list marker)
        {
            char buffer[1024];
            std::vsnprintf(buffer, sizeof(buffer), format, marker);
            errors.push_back(buffer);
            kinds.push_back(kind);
        }
};

/// The outcome of one parse: the error code, the options set, and what the parser reported.
class Parsed
{
    public:
        /// Parse a command-line string.
        explicit Parsed(const char *commandline, const std::map<std::string, std::string>& iniFiles = std::map<std::string, std::string>())
        {
            Run(commandline, iniFiles, false);
        }

        /// Parse an INI file with the given content, offered to the parser as `test.ini`.
        static Parsed IniFile(const std::string& content, const std::string& spec = "test.ini")
        {
            std::map<std::string, std::string> files;
            files["test.ini"] = content;
            return Parsed(spec.c_str(), files, true);
        }

        /// Read a settings file with the given name and content.
        static Parsed SettingsFile(const std::string& name, const std::string& content)
        {
            Parsed p;
            p.options.iniFiles[name] = content;
            POVMSObject obj;
            BOOST_REQUIRE_EQUAL(POVMSObject_New(&obj, kPOVObjectClass_RenderOptions), kNoErr);
            p.err = p.options.ParseSettingsFile(name.c_str(), &obj);
            p.result = std::make_shared<POVMS_Object>(obj);
            return p;
        }

        int Error() const { return err; }
        bool Ok() const { return err == kNoErr; }
        const std::vector<std::string>& Messages() const { return options.errors; }

        /// Whether each message is an error (`E`) or a warning (`W`), with the line it names, such as `W3 E0`.
        std::string Kinds() const
        {
            std::string all;
            for (const std::string& kind : options.kinds)
                all += (all.empty() ? "" : " ") + kind;
            return all;
        }

        const std::vector<std::string>& Opened() const { return options.opened; }

        POVMS_Object& Result() { return *result; }

        bool Has(POVMSType key) { return result->Exist(key); }
        std::string String(POVMSType key) { return pov_tests::Narrow(result->TryGetUCS2String(key, "")); }
        int Int(POVMSType key) { return result->TryGetInt(key, -1); }
        bool Bool(POVMSType key) { return result->TryGetBool(key, false); }
        double Float(POVMSType key) { return result->TryGetFloat(key, -1.0); }

        /// A list option, such as the library paths, joined with `|`.
        std::string List(POVMSType key)
        {
            std::string joined;
            if (!result->Exist(key))
                return joined;
            POVMS_List list;
            result->Get(key, list);
            for (int i = 1; i <= list.GetListSize(); ++i)
            {
                POVMS_Attribute attr;
                list.GetNth(i, attr);
                if (i > 1)
                    joined += '|';
                joined += pov_tests::Narrow(attr.GetUCS2String());
            }
            return joined;
        }

    private:
        RecordingOptions options;
        std::shared_ptr<POVMS_Object> result;
        int err;

        Parsed() : err(kNoErr) {}

        Parsed(const char *text, const std::map<std::string, std::string>& iniFiles, bool isFile)
        {
            Run(text, iniFiles, isFile);
        }

        void Run(const char *text, const std::map<std::string, std::string>& iniFiles, bool isFile)
        {
            options.iniFiles = iniFiles;
            POVMSObject obj;
            BOOST_REQUIRE_EQUAL(POVMSObject_New(&obj, kPOVObjectClass_RenderOptions), kNoErr);
            if (isFile)
                err = options.ParseFile(text, &obj);
            else
                err = options.ParseString(text, &obj);
            result = std::make_shared<POVMS_Object>(obj); // takes ownership of obj
        }
};

/// What `Create_Ini` writes for the settings of an INI file.
std::string Written(const std::string& content)
{
    RecordingOptions options;
    options.iniFiles["test.ini"] = content;
    POVMSObject obj;
    BOOST_REQUIRE_EQUAL(POVMSObject_New(&obj, kPOVObjectClass_RenderOptions), kNoErr);
    BOOST_CHECK_EQUAL(options.ParseFile("test.ini", &obj), kNoErr);
    OStringTextStream output;
    BOOST_CHECK_EQUAL(options.WriteFile(&output, &obj), kNoErr);
    POVMS_Object result(obj); // takes ownership of obj
    std::string text = output.str();
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end()); // (some platforms end their lines with two characters)
    return text;
}

} // end of anonymous namespace

BOOST_AUTO_TEST_SUITE( Options )

    //--------------------------------------------------------------------------
    // Home folders and variables in the file names of options.
    BOOST_AUTO_TEST_CASE( FileNames )
    {
        struct { const char *given, *inFile, *onCommandLine; } names[] = { // (null: refused)
            { "plain.pov",              "plain.pov",            "plain.pov" },
            { "~/a.pov",                "/home/me/a.pov",       "/home/me/a.pov" },
            { "~jo/a.pov",              "/home/jo/a.pov",       "/home/jo/a.pov" },
            { "~al/a.pov",              nullptr,                nullptr },
            { "./~al/a.pov",            "./~al/a.pov",          "./~al/a.pov" },
            { "~a.pov",                 "~a.pov",               "~a.pov" },
            { "x/~/a.pov",              "x/~/a.pov",            "x/~/a.pov" },
            { "$TEX/a.pov",             "/tex/a.pov",           "$TEX/a.pov" },
            { "$TEX_2/a.pov",           "/tex2/a.pov",          "$TEX_2/a.pov" },
            { "${TEX}_2/a.pov",         "/tex_2/a.pov",         "${TEX}_2/a.pov" },
            { "x$TEX${TEX}",            "x/tex/tex",            "x$TEX${TEX}" },
            { "x$EMPTY/a.pov",          "x/a.pov",              "x$EMPTY/a.pov" },
            { "x$ODD",                  "x~/$TEX%OWN%",         "x$ODD" },
            { "$NONE/a.pov",            nullptr,                "$NONE/a.pov" },
            { "${NONE}/a.pov",          nullptr,                "${NONE}/a.pov" },
            { "$$TEX/a.pov",            "$TEX/a.pov",           "$$TEX/a.pov" },
            { "$${TEX}/a.pov",          "${TEX}/a.pov",         "$${TEX}/a.pov" },
            { "$$$TEX/a.pov",           "$$TEX/a.pov",          "$$$TEX/a.pov" },
            { "5$.pov",                 "5$.pov",               "5$.pov" },
            { "5$$.pov",                "5$$.pov",              "5$$.pov" },
            { "$5.pov",                 "$5.pov",               "$5.pov" },
            { "${TEX.pov",              "${TEX.pov",            "${TEX.pov" },
            { "end$",                   "end$",                 "end$" },
            // `%NAME%` is a variable of POV-Ray's own
            { "%OWN%/a.pov",            "/own/a.pov",           "%OWN%/a.pov" },
            { "$OWN/a.pov",             "/env/a.pov",           "$OWN/a.pov" },
            { "x$TEX%OWN%${TEX}",       "x/tex/own/tex",        "x$TEX%OWN%${TEX}" },
            { "%%OWN%/a.pov",           "%OWN%/a.pov",          "%%OWN%/a.pov" },
            // where there is none, a percent sign stands for itself, as in a name that was saved from the web
            { "%C3%A9t%C3%A9.png",      "%C3%A9t%C3%A9.png",    "%C3%A9t%C3%A9.png" },
            { "My%20first%20scene.pov", "My%20first%20scene.pov", "My%20first%20scene.pov" },
            { "%NONE%/a.pov",           "%NONE%/a.pov",         "%NONE%/a.pov" },
            { "50%.pov",                "50%.pov",              "50%.pov" },
            { "50% x 20%.pov",          "50% x 20%.pov",        "50% x 20%.pov" },
            { "100%%.pov",              "100%%.pov",            "100%%.pov" },
            { "end%",                   "end%",                 "end%" },
#if POV_OPTION_PERCENT_VARIABLES // where it is an environment variable too
            { "%TEX%_2/a.pov",          "/tex_2/a.pov",         "%TEX%_2/a.pov" },
            { "%ProgramFiles(x86)%/a",  "C:/P/a",               "%ProgramFiles(x86)%/a" },
            { "%NONE%TEX%/a.pov",       "%NONE/tex/a.pov",      "%NONE%TEX%/a.pov" },
            { "%%TEX%/a.pov",           "%TEX%/a.pov",          "%%TEX%/a.pov" },
#else
            { "%TEX%_2/a.pov",          "%TEX%_2/a.pov",        "%TEX%_2/a.pov" },
            { "%ProgramFiles(x86)%/a",  "%ProgramFiles(x86)%/a", "%ProgramFiles(x86)%/a" },
            { "%%TEX%/a.pov",           "%%TEX%/a.pov",         "%%TEX%/a.pov" },
#endif
            { "\\\\host\\c$\\a.pov",       "\\\\host\\c$\\a.pov",     "\\\\host\\c$\\a.pov" },
#ifdef _WIN32 // where a backslash separates folders too
            { "~\\a.pov",               "/home/me\\a.pov",      "/home/me\\a.pov" },
            { "~jo\\a.pov",             "/home/jo\\a.pov",      "/home/jo\\a.pov" },
            { "~al\\a.pov",             nullptr,                nullptr },
#else
            { "~\\a.pov",               "~\\a.pov",             "~\\a.pov" },
            { "~al\\a.pov",             "~al\\a.pov",           "~al\\a.pov" },
#endif
        };

        for (const auto& name : names)
        {
            BOOST_TEST_CONTEXT( "name: " << name.given )
            {
                for (const char *option : { "Output_File_Name", "Input_File_Name", "All_File" })
                {
                    const POVMSType key = (option[0] == 'O') ? kPOVAttrib_OutputFile : (option[0] == 'I') ? kPOVAttrib_InputFile : kPOVAttrib_AllFile;
                    const std::string text = std::string(option) + "=\"" + name.given + "\"";
                    Parsed file = Parsed::IniFile(text + "\n");
                    BOOST_CHECK_EQUAL(file.Ok(), name.inFile != nullptr);
                    if (name.inFile != nullptr)
                        BOOST_CHECK_EQUAL(file.String(key), name.inFile);
                    else
                        BOOST_CHECK(!file.Messages().empty());
                    Parsed line(text.c_str());
                    BOOST_CHECK_EQUAL(line.Ok(), name.onCommandLine != nullptr);
                    if (name.onCommandLine != nullptr)
                        BOOST_CHECK_EQUAL(line.String(key), name.onCommandLine);
                }
                if (name.inFile != nullptr)
                    BOOST_CHECK_EQUAL(Parsed::IniFile(std::string("Library_Path=\"") + name.given + "\"\n").List(kPOVAttrib_LibraryPath), name.inFile);
            }
        }

        // switches, and names without an option
        BOOST_CHECK_EQUAL(Parsed::IniFile("+O$TEX/x.png\n").String(kPOVAttrib_OutputFile), "/tex/x.png");
        BOOST_CHECK_EQUAL(Parsed::IniFile("+L~jo/inc\n").List(kPOVAttrib_LibraryPath), "/home/jo/inc");
        BOOST_CHECK_EQUAL(Parsed("+O~/x.png +L~jo/inc +L$TEX").List(kPOVAttrib_LibraryPath), "/home/jo/inc|$TEX");
        BOOST_CHECK_EQUAL(Parsed("~/x.pov").String(kPOVAttrib_InputFile), "/home/me/x.pov");
        BOOST_CHECK_EQUAL(Parsed::IniFile("\"$TEX/x.pov\"\n").String(kPOVAttrib_InputFile), "/tex/x.pov");

        // what is not a file name stays as it is
        BOOST_CHECK(Parsed::IniFile("Post_Frame_Command=echo $NONE %s %NONE%\n").Ok());
        BOOST_CHECK(Parsed::IniFile("Declare='S=\"~/$NONE\"'\n").Ok());
    }

    // Letters beyond ASCII in a value arrive as the bytes they were, also where the name is given in UTF-8 and read so.
    BOOST_AUTO_TEST_CASE( FileNamesBeyondAscii )
    {
        struct { const char *given, *decoded, *bytes; } names[] = {
            { "$UMLAUT/x.png",              "/J<FC>rgen/x.png",         "/J<FC>rgen/x.png" },
            { "$UMLAUT/\xC3\x96.png",       "/J<FC>rgen/<D6>.png",      "/J<FC>rgen/<C3><96>.png" }, // UTF-8
            { "$UMLAUT/\xD6.png",           "/J<FC>rgen/<D6>.png",      "/J<FC>rgen/<D6>.png" },     // one byte
            { "~zoe/${UMLAUT}\xC3\x96",     "/home/Zo<EB>//J<FC>rgen<D6>", "/home/Zo<EB>//J<FC>rgen<C3><96>" },
            { "~zoe/\xD6",                  "/home/Zo<EB>/<D6>",        "/home/Zo<EB>/<D6>" },
        };
        for (const auto& name : names)
        {
            RecordingOptions options;
            options.iniFiles["a.ini"] = std::string("Output_File_Name=\"") + name.given + "\"\n";
            POVMSObject obj;
            BOOST_REQUIRE_EQUAL(POVMSObject_New(&obj, kPOVObjectClass_RenderOptions), kNoErr);
            BOOST_CHECK_EQUAL(options.ParseFile("a.ini", &obj), kNoErr);
            POVMS_Object result(obj);
            std::string shown;
            for (unsigned int c : result.TryGetUCS2String(kPOVAttrib_OutputFile, ""))
            {
                char code[16];
                std::snprintf(code, sizeof(code), (c < 0x80) ? "%c" : "<%02X>", c);
                shown += code;
            }
#if POV_OPTION_FILE_NAMES_UTF8
            BOOST_CHECK_EQUAL(shown, name.decoded);
#else
            BOOST_CHECK_EQUAL(shown, name.bytes);
#endif
        }
    }

    BOOST_AUTO_TEST_CASE( FileNamesAsText )
    {
        // changes.txt: "`input_file_name` ... now holds the name's characters as given; on Unix a name whose bytes are valid UTF-8 is read as UTF-8."
        const auto bytes = [](const char *name) { return ASCIItoUCS2String(name); }; // one character for each
        const UCS2String accent = { 'x', 0xE9, '.', 'p', 'o', 'v' }, euro = { 'x', 0x20AC, '.', 'p', 'o', 'v' };
        struct { UCS2String name, text; } names[] = {
            { bytes("a \\b.pov"),               bytes("a \\b.pov") },
            { accent,                           accent },               // no UTF-8
            { bytes("\xC3\xA9\xE9.pov"),        bytes("\xC3\xA9\xE9.pov") }, // nor is this as a whole
            { euro,                             euro },
#if POV_OPTION_FILE_NAMES_UTF8
            { bytes("x\xC3\xA9.pov"),           bytes("x\xC3\xA9.pov") }, // the characters are known already
#else
            { bytes("x\xC3\xA9.pov"),           accent },
            { bytes("x\xE2\x82\xAC.pov"),       euro },
#endif
        };
        for (const auto& name : names)
            BOOST_TEST_CONTEXT("name " << (&name - names))
                BOOST_CHECK(RecordingOptions::FileNameToText(name.name) == name.text);
    }

    // A name written to an INI file is read again as the same name.
    BOOST_AUTO_TEST_CASE( FileNamesWritten )
    {
        RecordingOptions writer;
        BOOST_CHECK_EQUAL(writer.EscapeFileName("a 50% $5 b%%.pov"), "a 50% $5 b%%.pov"); // nothing to do, so older versions can read it
        BOOST_CHECK_EQUAL(writer.EscapeFileName("$TEX/%OWN%"), "$$TEX/%%OWN%");
#if POV_OPTION_PERCENT_VARIABLES
        BOOST_CHECK_EQUAL(writer.EscapeFileName("%C3%A9.png"), "%%C3%A9.png"); // there might be a variable `C3`
#else
        BOOST_CHECK_EQUAL(writer.EscapeFileName("%C3%A9.png"), "%C3%A9.png");
#endif

        // all names of up to six of these characters
        const std::string letters("~/$%{}T");
        for (int length = 1; length <= 6; ++length)
        {
            std::vector<size_t> digits(length, 0);
            for (;;)
            {
                std::string name, read;
                for (size_t digit : digits)
                    name += letters[digit];
                RecordingOptions options;
                options.iniFiles["a.ini"] = "Output_File_Name='" + writer.EscapeFileName(name) + "'\n";
                POVMSObject obj;
                BOOST_REQUIRE_EQUAL(POVMSObject_New(&obj, kPOVObjectClass_RenderOptions), kNoErr);
                const int err = options.ParseFile("a.ini", &obj);
                POVMS_Object result(obj);
                read = pov_tests::Narrow(result.TryGetUCS2String(kPOVAttrib_OutputFile, ""));
                if ((err != kNoErr) || ((read != name) && (read != "./" + name)))
                    BOOST_FAIL("'" << name << "' written as '" << writer.EscapeFileName(name) << "' is read as '" << read << "'");
                int i = 0;
                while ((i < length) && (++digits[i] == letters.size()))
                    digits[i++] = 0;
                if (i == length)
                    break;
            }
        }
    }

    //--------------------------------------------------------------------------
    // The settings that `Create_Ini` writes are read again as the same settings.
    BOOST_AUTO_TEST_SUITE( SettingsWritten )

        BOOST_AUTO_TEST_CASE( ReturnActions )
        {
            for (const std::string event : { "Pre_Scene", "Pre_Frame", "Post_Scene", "Post_Frame", "User_Abort", "Fatal_Error" })
            {
                BOOST_TEST_CONTEXT( event )
                {
                    const std::string command = event + "_Command=prog \"a b\" %s\n";
                    for (const std::string action : { "i", "s", "a", "q", "u", "f" })
                    {
                        const std::string plain = command + event + "_Return=" + action + "\n", negated = command + event + "_Return=-" + action + "\n";
                        BOOST_CHECK_EQUAL(Written(plain), plain);
                        BOOST_CHECK_EQUAL(Written(negated), negated);
                        BOOST_CHECK_EQUAL(Written(command + event + "_Return=!" + action + "\n"), negated);
                    }
                    // an empty setting leaves nothing behind that could spoil the next line
                    BOOST_CHECK_EQUAL(Written(command + event + "_Return=\nWidth=80\n"), command + "Width=80\n");
                    BOOST_CHECK_EQUAL(Written(command), command);
                }
            }
        }

        BOOST_AUTO_TEST_CASE( GammaAndDither )
        {
            for (const std::string setting : { "Display_Gamma", "File_Gamma" })
                for (const std::string value : { "1", "1.8", "2.2", "0.4545", "SRGB", "BT709", "BT2020" })
                    BOOST_CHECK_EQUAL(Written(setting + "=" + value + "\n"), setting + "=" + value + "\n");
            BOOST_CHECK_EQUAL(Written("File_Gamma=1.0\nDisplay_Gamma=sRGB\n"), "Display_Gamma=SRGB\nFile_Gamma=1\n");
            for (const std::string method : { "AT", "B2", "B3", "B4", "BK", "BNX", "BN", "D1", "D2", "FS", "JN", "S2", "S3", "ST" })
                BOOST_CHECK_EQUAL(Written("Dither=On\nDither_Method=" + method + "\n"), "Dither=On\nDither_Method=" + method + "\n");
            BOOST_CHECK_EQUAL(Written("+THFS\n"), "Dither=On\nDither_Method=FS\n");
        }

        BOOST_AUTO_TEST_CASE( Declarations )
        {
            for (const std::string setting : { "Declare=Number=0.1", "Declare=Pi=3.14159265358979", "Declare='Name=\"text\"'", "Declare='Name=\" two  words; 50% #1, C:\\\\dir \"'", "Declare='Empty=\"\"'" })
                BOOST_CHECK_EQUAL(Written(setting + "\n"), setting + "\n");
            // only what is between the quotes counts, and a missing one at the end is forgiven
            BOOST_CHECK_EQUAL(Written("Declare='A= \"a\" b'\n"), "Declare='A=\"a\"'\n");
            BOOST_CHECK_EQUAL(Written("Declare='A=\"a'\n"), "Declare='A=\"a\"'\n");
            BOOST_CHECK_EQUAL(Written("Declare='A=\"'\n"), "Declare='A=\"\"'\n");
            BOOST_CHECK_EQUAL(Written("Declare='A=\"a\"'\nDeclare=B=2\nDeclare='C=\"c\"'\n"), "Declare='A=\"a\"'\nDeclare=B=2\nDeclare='C=\"c\"'\n");
            // what is left of `Declare='NAME="text"'` when a shell has taken the outer quotes away; the message says what to write there
            Parsed stripped("Declare=NAME=\"text\"");
            BOOST_CHECK(!stripped.Ok());
            BOOST_REQUIRE(!stripped.Messages().empty());
            BOOST_CHECK(stripped.Messages()[0].find("\"Declare='NAME=\\\"text\\\"'\"") != std::string::npos);
            BOOST_CHECK(Parsed("Declare='NAME=\"text\"'").Ok()); // (which a shell passes on in this form)
            for (size_t length : { 499, 500, 501, 1000, 5000 })
            {
                const std::string line = "Declare='Long=\"" + std::string(length, 'x') + "\"'\n";
                BOOST_CHECK(Written(line) == line);
            }
        }

        // Of a number with other text behind it, which draws a warning, no more than 64 characters are kept.
        // The number is always whole, and never alone.
        BOOST_AUTO_TEST_CASE( LongNumbers )
        {
            const std::string zeros(63, '0'), text(100, 'x');
            const std::vector<std::pair<std::string, std::string>> cases = {
                { "25cm", "25cm" }, { zeros + "25cm", "25 cm" }, { zeros + "25  cm", "25 cm" }, { zeros + "25", "25" }, { zeros + "1e5e6", "100000 e6" },
                { zeros + "7cm", "7 cm" }, { "-0.5" + zeros + "cm", "-0.5 cm" }, { zeros + "25" + text, "25 " + text.substr(0, 61) },
                { "25" + text, "25" + text.substr(0, 62) }, { text, text.substr(0, 64) } };
            for (const auto& c : cases)
                BOOST_CHECK_EQUAL(Written("Declare=Count=" + c.first + "\n"), "Declare=Count=" + c.second + "\n");
        }

        // A number has as many digits as it takes to read the same one again, and no more.
        BOOST_AUTO_TEST_CASE( Numbers )
        {
            for (const std::string number : { "0", "0.1", "-0.3", "100", "2.54", "1e-05", "123456", "0.333333" })
                BOOST_CHECK_EQUAL(Written("Clock=" + number + "\n"), "Clock=" + number + "\n");
            BOOST_CHECK_EQUAL(Written("Final_Clock=6.2831853\n"), "Final_Clock=6.2831855\n"); // (settings are held in single precision)
            for (const std::string number : { "6.2831853", "0.3333333333", "16777215", "3.14159265", "1234567", "0.0001234567", "1.00000012", "-987654.3" })
            {
                const std::string line = Written("Final_Clock=" + number + "\n");
                Parsed first = Parsed::IniFile("Final_Clock=" + number + "\n"), second = Parsed::IniFile(line);
                BOOST_CHECK_MESSAGE(first.Float(kPOVAttrib_FinalClock) == second.Float(kPOVAttrib_FinalClock), number << " is written as " << line);
            }
        }

    BOOST_AUTO_TEST_SUITE_END()

    //--------------------------------------------------------------------------
    // The list of settings and of where they were made.
    BOOST_AUTO_TEST_CASE( Records )
    {
        RecordingOptions options;
        options.iniFiles["a.ini"] = "Width=100\n\n+H50 ; a comment\nInclude_Ini=b.ini\nQuality=5\n[no]\nWidth=7\n";
        options.iniFiles["b.ini"] = "Antialias=on\nLibrary_Path=dir1, \"dir 2\"\n";
        ProcessOptions::OptionRecords records;

        POVMSObject obj, plain;
        BOOST_REQUIRE_EQUAL(POVMSObject_New(&obj, kPOVObjectClass_RenderOptions), kNoErr);
        BOOST_REQUIRE_EQUAL(POVMSObject_New(&plain, kPOVObjectClass_RenderOptions), kNoErr);
        BOOST_CHECK_EQUAL(options.ParseFile("a.ini", &plain), kNoErr);
        BOOST_CHECK_EQUAL(options.ParseString("+W200 -D scene.pov", &plain), kNoErr);
        options.RecordOptions(&records);
        BOOST_CHECK_EQUAL(options.ParseFile("a.ini", &obj), kNoErr);
        BOOST_CHECK_EQUAL(options.ParseString("+W200 -D scene.pov", &obj), kNoErr);

        std::string text;
        for (const ProcessOptions::OptionRecord& record : records)
            text += record.file + ":" + std::to_string((long long)record.line) + " " + record.keyword + "=" + record.value + "\n";
        BOOST_CHECK_EQUAL(text,
            "a.ini:1 Width=100\n"
            "a.ini:3 Height=50\n"
            "a.ini:4 Include_Ini=b.ini\n"
            "b.ini:1 Antialias=On\n"
            "b.ini:2 Library_Path=\"dir1\"\n"
            "b.ini:2 Library_Path=\"dir 2\"\n"
            "a.ini:5 Quality=5\n"
            ":0 Width=200\n"
            ":0 Display=Off\n"
            ":0 Input_File_Name=\"scene.pov\"\n");

        // a switch that makes two settings
        records.clear();
        BOOST_CHECK_EQUAL(options.ParseString("+THFS", &obj), kNoErr);
        BOOST_REQUIRE_EQUAL(records.size(), 2u);
        BOOST_CHECK_EQUAL(records[0].keyword + "=" + records[0].value, "Dither=On");
        BOOST_CHECK_EQUAL(records[1].keyword + "=" + records[1].value, "Dither_Method=FS");

        // the settings themselves are the same with and without the list
        POVMS_Object a(obj), b(plain);
        for (POVMSType key : { kPOVAttrib_Width, kPOVAttrib_Height, kPOVAttrib_Quality })
            BOOST_CHECK_EQUAL(a.TryGetInt(key, -1), b.TryGetInt(key, -2));
        POVMS_List paths;
        a.Get(kPOVAttrib_LibraryPath, paths);
        BOOST_CHECK_EQUAL(paths.GetListSize(), 2);
    }

    BOOST_AUTO_TEST_CASE( CharactersBeyondFFFF )
    {
        // File names are kept in 16-bit units, in which characters from U+10000 on take two. For `Create_Ini`, the names of streams and the library
        // paths they are converted to UTF-8.
        typedef pov_base::UCS2String::value_type Unit;
        const Unit high = 0xD83D, low = 0xDE00;
        struct { const char *name; std::vector<Unit> given; std::string expected; } table[] = {
            { "ASCII",                          { 'a', 'b' }, "ab" },
            { "accents and other scripts",      { 'a', 0xE9, 0x20AC, 0xFFFD }, "a\xC3\xA9\xE2\x82\xAC\xEF\xBF\xBD" },
            { "half a pair, then a letter",     { high, 'a' }, "\xEF\xBF\xBD" "a" },
            { "half a pair at the end",         { 'a', high }, "a\xEF\xBF\xBD" },
            // these came out as other characters, or as bytes that are not UTF-8
            { "an emoji, U+1F600",              { 'a', high, low, 'b' }, "a\xF0\x9F\x98\x80" "b" },
            { "the first pair, U+10000",        { 0xD800, 0xDC00 }, "\xF0\x90\x80\x80" },
            { "the last pair, U+10FFFF",        { 0xDBFF, 0xDFFF }, "\xF4\x8F\xBF\xBF" },
            { "the last first half, alone",     { 0xDBFF, 'a' }, "\xEF\xBF\xBD" "a" },
            { "a second half alone",            { low, 'a' }, "\xEF\xBF\xBD" "a" },
        };
        for (auto& row : table)
            BOOST_TEST_CONTEXT(row.name)
            {
                row.given.push_back(0);
                std::string result;
                ProcessOptions::ConvertUCS2ToUTF8(row.given.data(), result);
                BOOST_CHECK_EQUAL(result, row.expected);
            }
    }

    //--------------------------------------------------------------------------
    BOOST_AUTO_TEST_SUITE( CommandLine )

        BOOST_AUTO_TEST_CASE( Switches )
        {
            Parsed p("+W800 -H600 +Iscene.pov");
            BOOST_CHECK(p.Ok());
            BOOST_CHECK_EQUAL(p.Int(kPOVAttrib_Width), 800);
            BOOST_CHECK_EQUAL(p.Int(kPOVAttrib_Height), 600);
            BOOST_CHECK_EQUAL(p.String(kPOVAttrib_InputFile), "scene.pov");

            // `-` sets a parameter just as `+` does; it only turns switches off
            BOOST_CHECK_EQUAL(Parsed("-Iscene.pov").String(kPOVAttrib_InputFile), "scene.pov");
            BOOST_CHECK(Parsed("+V").Bool(kPOVAttrib_Verbose));
            BOOST_CHECK(Parsed("-V").Has(kPOVAttrib_Verbose));
            BOOST_CHECK(!Parsed("-V").Bool(kPOVAttrib_Verbose));

            // switch names are not case-sensitive
            BOOST_CHECK_EQUAL(Parsed("+w800").Int(kPOVAttrib_Width), 800);
            BOOST_CHECK_EQUAL(Parsed("+iscene.pov").String(kPOVAttrib_InputFile), "scene.pov");
        }

        BOOST_AUTO_TEST_CASE( OptionAssignments )
        {
            Parsed p("Input_File_Name=scene.pov Width=640");
            BOOST_CHECK(p.Ok());
            BOOST_CHECK_EQUAL(p.String(kPOVAttrib_InputFile), "scene.pov");
            BOOST_CHECK_EQUAL(p.Int(kPOVAttrib_Width), 640);

            // option names are not case-sensitive
            BOOST_CHECK_EQUAL(Parsed("input_file_name=scene.pov").String(kPOVAttrib_InputFile), "scene.pov");

            // an unknown name is not an option; the word, containing `=`, is a parse error
            Parsed q("No_Such_Option=1");
            BOOST_CHECK_EQUAL(q.Error(), kParseErr);
            BOOST_CHECK(!q.Messages().empty());
        }

        // Options of old versions that do nothing any more draw a message, here as in an INI file, and are no error.
        BOOST_AUTO_TEST_CASE( ObsoleteOptions )
        {
            for (const std::string option : { "Buffer_Size=128", "Buffer_Output=on", "Create_Histogram=off" })
            {
                BOOST_TEST_CONTEXT( option )
                {
                    Parsed line((option + " +W320").c_str()), file = Parsed::IniFile(option + "\nWidth=320\n");
                    BOOST_CHECK(line.Ok());
                    BOOST_CHECK_EQUAL(line.Int(kPOVAttrib_Width), 320);
                    BOOST_REQUIRE_EQUAL(line.Messages().size(), 1u);
                    BOOST_CHECK(line.Messages()[0].find("is no longer used") != std::string::npos);
                    BOOST_CHECK(file.Ok());
                    BOOST_CHECK(file.Messages() == line.Messages());
                    BOOST_CHECK_EQUAL(line.Kinds(), "W0");
                    BOOST_CHECK_EQUAL(file.Kinds(), "W1");
                }
            }
        }

        BOOST_AUTO_TEST_CASE( QuotedValues )
        {
            BOOST_CHECK_EQUAL(Parsed("+I\"My Scenes/a b.pov\"").String(kPOVAttrib_InputFile), "My Scenes/a b.pov");
            BOOST_CHECK_EQUAL(Parsed("+I'My Scenes/a b.pov'").String(kPOVAttrib_InputFile), "My Scenes/a b.pov");
            BOOST_CHECK_EQUAL(Parsed("Input_File_Name=\"a b.pov\"").String(kPOVAttrib_InputFile), "a b.pov");
            BOOST_CHECK_EQUAL(Parsed("Input_File_Name='a b.pov'").String(kPOVAttrib_InputFile), "a b.pov");
            // a quoted bare word is never a switch
            BOOST_CHECK_EQUAL(Parsed("\"a b.pov\"").String(kPOVAttrib_InputFile), "a b.pov");
            BOOST_CHECK_EQUAL(Parsed("\"+W800.pov\"").String(kPOVAttrib_InputFile), "+W800.pov");
            BOOST_CHECK(!Parsed("\"+W800.pov\"").Has(kPOVAttrib_Width));
        }

        BOOST_AUTO_TEST_CASE( BareWords )
        {
            // a word ending in `.pov` (any case) is the scene file
            BOOST_CHECK_EQUAL(Parsed("scene.pov").String(kPOVAttrib_InputFile), "scene.pov");
            BOOST_CHECK_EQUAL(Parsed("SCENE.POV").String(kPOVAttrib_InputFile), "SCENE.POV");
            BOOST_CHECK_EQUAL(Parsed("dir/scene.pov").String(kPOVAttrib_InputFile), "dir/scene.pov");

            // a word ending in a separator is a library path
            Parsed lib("dir/ other/");
            BOOST_CHECK(lib.Ok());
            BOOST_CHECK_EQUAL(lib.List(kPOVAttrib_LibraryPath), "dir/|other/");
            BOOST_CHECK(!lib.Has(kPOVAttrib_InputFile));

            // anything else is the name of an INI file, which is parsed at once and recorded
            std::map<std::string, std::string> files;
            files["settings"] = "Width=320\n";
            files["more.ini"] = "Height=200\n";
            Parsed ini("settings more.ini", files);
            BOOST_CHECK(ini.Ok());
            BOOST_CHECK_EQUAL(ini.Int(kPOVAttrib_Width), 320);
            BOOST_CHECK_EQUAL(ini.Int(kPOVAttrib_Height), 200);
            BOOST_CHECK_EQUAL(ini.List(kPOVAttrib_IncludeIni), "settings|more.ini");
            // only the last extension counts
            Parsed bak("x.pov.bak", files);
            BOOST_CHECK(!bak.Has(kPOVAttrib_InputFile));
            BOOST_REQUIRE_EQUAL(bak.Opened().size(), 1u);
            BOOST_CHECK_EQUAL(bak.Opened()[0], "x.pov.bak");

            // an INI file that cannot be opened stops the parse
            Parsed missing("missing.ini");
            BOOST_CHECK_EQUAL(missing.Error(), kCannotOpenFileErr);

#if POV_IS_PATH_SEPARATOR('\\')
            // a trailing backslash also makes a library path
            BOOST_CHECK_EQUAL(Parsed("dir\\").List(kPOVAttrib_LibraryPath), "dir\\");
#else
            // a trailing backslash is an ordinary character: an INI file name
            Parsed bs("dir\\");
            BOOST_CHECK(!bs.Has(kPOVAttrib_LibraryPath));
            BOOST_REQUIRE_EQUAL(bs.Opened().size(), 1u);
            BOOST_CHECK_EQUAL(bs.Opened()[0], "dir\\");
#endif
        }

        BOOST_AUTO_TEST_CASE( WhereUnquotedValuesEnd )
        {
            // pins current behaviour, no documented rule (this whole case): a switch's parameter
            // ends at a blank, `;`, `#`, a quote, `[`, `]` or `=`
            Parsed blank("+Ia.pov +W10");
            BOOST_CHECK_EQUAL(blank.String(kPOVAttrib_InputFile), "a.pov");
            BOOST_CHECK_EQUAL(blank.Int(kPOVAttrib_Width), 10);

            // the rest of the word is then read as a bare word: here a second scene name, which wins
            Parsed bracket("+Ia[b].pov");
            BOOST_CHECK(bracket.Ok());
            BOOST_CHECK_EQUAL(bracket.String(kPOVAttrib_InputFile), "[b].pov");

            // ... or a word containing `=`, which is a parse error
            Parsed equals("+Ia=b.pov");
            BOOST_CHECK_EQUAL(equals.Error(), kParseErr);
            BOOST_CHECK_EQUAL(equals.String(kPOVAttrib_InputFile), "a");

            // `;` and `#` do not start a comment on the command line; what follows is read as an empty INI file name
            Parsed semicolon("+Ia.pov;comment");
            BOOST_CHECK_EQUAL(semicolon.String(kPOVAttrib_InputFile), "a.pov");
            BOOST_CHECK_EQUAL(semicolon.Error(), kCannotOpenFileErr);
            BOOST_REQUIRE_EQUAL(semicolon.Opened().size(), 1u);
            BOOST_CHECK_EQUAL(semicolon.Opened()[0], "");

            // an option's value ends only at a blank, `;`, `#` or a quote
            BOOST_CHECK_EQUAL(Parsed("Input_File_Name=a=b.pov").String(kPOVAttrib_InputFile), "a=b.pov");
            BOOST_CHECK_EQUAL(Parsed("Input_File_Name=a[b].pov").String(kPOVAttrib_InputFile), "a[b].pov");
            BOOST_CHECK_EQUAL(Parsed("Input_File_Name=a.pov;x").String(kPOVAttrib_InputFile), "a.pov");
        }

        BOOST_AUTO_TEST_CASE( FirstMatchingPrefixWins )
        {
            // the switch table is searched in order and the first entry that is a prefix of the word is taken
            BOOST_CHECK_EQUAL(Parsed("+WT4").Int(kPOVAttrib_MaxRenderThreads), 4);
            BOOST_CHECK(!Parsed("+WT4").Has(kPOVAttrib_Width));
            BOOST_CHECK_EQUAL(Parsed("+HIx.inc").String(kPOVAttrib_IncludeHeader), "x.inc");
            BOOST_CHECK_EQUAL(Parsed("+H480").Int(kPOVAttrib_Height), 480);
            // pins current behaviour, no documented rule: so a parameter that begins with the
            // letters of a longer switch goes to that switch
            Parsed hi("+Hi480");
            BOOST_CHECK(!hi.Has(kPOVAttrib_Height));
            BOOST_CHECK_EQUAL(hi.String(kPOVAttrib_IncludeHeader), "480");
        }

        // changes.txt, "The new option `+RTRF<n>`": the limit on the frame rate of a real-time render,
        // and `-RTRA`. Both begin with the letters of `+RTR`, and neither may be taken for it.
        BOOST_AUTO_TEST_CASE( RealTimeSwitches )
        {
            Parsed rtr("+RTR");
            BOOST_CHECK(rtr.Ok());
            BOOST_CHECK(rtr.Bool(kPOVAttrib_RealTimeRaytracing));
            BOOST_CHECK(!rtr.Has(kPOVAttrib_RealTimeFrameRate));
            BOOST_CHECK(!rtr.Has(kPOVAttrib_RealTimeRenderAhead));

            Parsed rate("+RTRF30");
            BOOST_CHECK(rate.Ok());
            BOOST_CHECK_CLOSE(rate.Float(kPOVAttrib_RealTimeFrameRate), 30.0, 1e-4);
            BOOST_CHECK(!rate.Has(kPOVAttrib_RealTimeRaytracing));
            BOOST_CHECK_CLOSE(Parsed("+RTRF12.5").Float(kPOVAttrib_RealTimeFrameRate), 12.5, 1e-4);
            // "0 means no limit": the zero is passed on as given
            BOOST_CHECK(Parsed("+RTRF0").Has(kPOVAttrib_RealTimeFrameRate));
            BOOST_CHECK_EQUAL(Parsed("+RTRF0").Float(kPOVAttrib_RealTimeFrameRate), 0.0);
            // the rate cannot be left out, and must be a number
            BOOST_CHECK_EQUAL(Parsed("+RTRF").Error(), kParseErr);
            BOOST_CHECK_EQUAL(Parsed("+RTRFx").Error(), kParseErr);

            Parsed ahead("+RTRA");
            BOOST_CHECK(ahead.Ok());
            BOOST_CHECK(ahead.Bool(kPOVAttrib_RealTimeRenderAhead));
            BOOST_CHECK(!ahead.Has(kPOVAttrib_RealTimeRaytracing));
            Parsed late("-RTRA");
            BOOST_CHECK(late.Ok());
            BOOST_CHECK(late.Has(kPOVAttrib_RealTimeRenderAhead));
            BOOST_CHECK(!late.Bool(kPOVAttrib_RealTimeRenderAhead));
            BOOST_CHECK(!late.Has(kPOVAttrib_RealTimeRaytracing));

            // all three together, in an order that puts the shortest last
            Parsed all("+RTRF24 -RTRA +RTR");
            BOOST_CHECK(all.Ok());
            BOOST_CHECK(all.Bool(kPOVAttrib_RealTimeRaytracing));
            BOOST_CHECK_CLOSE(all.Float(kPOVAttrib_RealTimeFrameRate), 24.0, 1e-4);
            BOOST_CHECK(all.Has(kPOVAttrib_RealTimeRenderAhead));
            BOOST_CHECK(!all.Bool(kPOVAttrib_RealTimeRenderAhead));

            // the INI names, of which the first is the beginning of the other two
            Parsed ini("Real_Time_Raytracing_Frame_Rate=50 Real_Time_Raytracing_Render_Ahead=off Real_Time_Raytracing=on");
            BOOST_CHECK(ini.Ok());
            BOOST_CHECK(ini.Bool(kPOVAttrib_RealTimeRaytracing));
            BOOST_CHECK_CLOSE(ini.Float(kPOVAttrib_RealTimeFrameRate), 50.0, 1e-4);
            BOOST_CHECK(ini.Has(kPOVAttrib_RealTimeRenderAhead));
            BOOST_CHECK(!ini.Bool(kPOVAttrib_RealTimeRenderAhead));
        }

        BOOST_AUTO_TEST_CASE( SwitchesAndParameters )
        {
            // a switch that takes no parameter and is given one is refused as unknown, as in v3.7
            // (the v3.8 betas dropped it without a message)
            Parsed v("+Vx");
            BOOST_CHECK_EQUAL(v.Error(), kParseErr);
            BOOST_CHECK(!v.Has(kPOVAttrib_Verbose));
            BOOST_CHECK(!v.Messages().empty());

            // a switch whose parameter is optional takes one or none
            BOOST_CHECK(Parsed("+A").Bool(kPOVAttrib_Antialias));
            BOOST_CHECK_CLOSE(Parsed("+A0.3").Float(kPOVAttrib_AntialiasThreshold), 0.3, 1e-4); // stored as single precision

            // a switch that needs its parameter and has none is refused as unknown as well, as in v3.7 ...
            Parsed w("+W");
            BOOST_CHECK_EQUAL(w.Error(), kParseErr);
            BOOST_CHECK(!w.Has(kPOVAttrib_Width));
            BOOST_CHECK(!w.Messages().empty());
            // ... and one that is marked as required says that its parameter is missing
            BOOST_CHECK_EQUAL(Parsed("+SM").Error(), kParseErr);

            // a parameter of the wrong type is an error
            BOOST_CHECK_EQUAL(Parsed("+Wx").Error(), kParseErr);

            // an unknown switch is an error
            Parsed unknown("+ZZ");
            BOOST_CHECK_EQUAL(unknown.Error(), kParseErr);
            BOOST_CHECK(!unknown.Messages().empty());
        }

        // Switch names that begin like another's: the first table entry of that name which can take what
        // follows is used, and a switch that none can take is unknown. (The v3.8 betas stopped at the first
        // entry of that name and dropped the switch without a message when it did not fit.)
        BOOST_AUTO_TEST_CASE( SwitchNamesThatBeginAlike )
        {
            // `EF0` and `SF0` take a fraction of the animation, `EF` and `SF` a frame number: 0 is a frame number
            Parsed ef0("+EF0");
            BOOST_CHECK(ef0.Ok());
            BOOST_CHECK_EQUAL(ef0.Int(kPOVAttrib_SubsetEndFrame), 0);
            Parsed sf0("+SF0");
            BOOST_CHECK(sf0.Ok());
            BOOST_CHECK_EQUAL(sf0.Int(kPOVAttrib_SubsetStartFrame), 0);
            BOOST_CHECK_CLOSE(Parsed("+EF0.5").Float(kPOVAttrib_SubsetEndFrame), 0.5, 1e-4);
            BOOST_CHECK_EQUAL(Parsed("+EF7").Int(kPOVAttrib_SubsetEndFrame), 7);

            // `RFI` and `RFO` take no parameter, `RF` a file name, which may begin with `i` or `o`
            Parsed rfo("+RFoutput.rad");
            BOOST_CHECK(rfo.Ok());
            BOOST_CHECK_EQUAL(rfo.String(kPOVAttrib_RadiosityFileName), "output.rad");
            BOOST_CHECK(!rfo.Has(kPOVAttrib_RadiosityToFile));
            BOOST_CHECK_EQUAL(Parsed("+RFinput.rad").String(kPOVAttrib_RadiosityFileName), "input.rad");
            BOOST_CHECK(Parsed("+RFO").Bool(kPOVAttrib_RadiosityToFile));
            BOOST_CHECK(Parsed("+RFI").Bool(kPOVAttrib_RadiosityFromFile));

            // a switch that no entry can take is unknown
            Parsed b5("+B5");
            BOOST_CHECK_EQUAL(b5.Error(), kParseErr);
            BOOST_CHECK(!b5.Has(kPOVAttrib_Bounding));
            BOOST_CHECK(!b5.Messages().empty());
        }

        // A parameter that starts with a letter beyond ASCII, such as the e acute of a French file name: its
        // first byte is above 0x7F, which is a negative value as a plain `char` with most compilers. It is a
        // parameter like any other. (The v3.8 betas took such a byte for "no parameter here": a switch that
        // needs a parameter was not taken, one whose parameter is optional lost it, and one that takes none
        // was accepted with the letter after it.)
        BOOST_AUTO_TEST_CASE( SwitchParametersBeyondAscii )
        {
            // the name in UTF-8, and with the letter as the single byte of Windows-1252
            Parsed utf8("+O\xC3\xA9" "cran.png");
            BOOST_CHECK(utf8.Ok());
            BOOST_CHECK(utf8.Has(kPOVAttrib_OutputFile));
            BOOST_CHECK(utf8.Messages().empty());
            Parsed oneByte("+O\xE9" "cran.png");
            BOOST_CHECK(oneByte.Ok());
            BOOST_CHECK(oneByte.Has(kPOVAttrib_OutputFile));

            // the switch gives the name that the option gives, which never had the fault
            BOOST_CHECK_EQUAL(utf8.String(kPOVAttrib_OutputFile),
                              Parsed("Output_File_Name=\xC3\xA9" "cran.png").String(kPOVAttrib_OutputFile));
            BOOST_CHECK_EQUAL(Parsed("+I\xC3\xA9" "tude.pov").String(kPOVAttrib_InputFile),
                              Parsed("Input_File_Name=\xC3\xA9" "tude.pov").String(kPOVAttrib_InputFile));

            // a switch whose parameter is optional keeps such a name: `+GD` with the name of the debug file
            Parsed gd("+GD\xC3\xA9" "tude.txt");
            BOOST_CHECK(gd.Ok());
            BOOST_CHECK(gd.Has(kPOVAttrib_DebugFile));

            // a switch that takes no parameter is refused with such a letter after it, as with any other
            Parsed ua("+UA\xC3\xA9");
            BOOST_CHECK(!ua.Ok());
            BOOST_CHECK(!ua.Has(kPOVAttrib_OutputAlpha));
            BOOST_CHECK(!ua.Messages().empty());
            // and so is a file type with such a letter as its modifier
            Parsed fn("+FN\xC3\xA9");
            BOOST_CHECK(!fn.Ok());
            BOOST_CHECK(!fn.Messages().empty());
        }

        // The `/` cases: a switch on Windows, a bare word elsewhere.
        BOOST_AUTO_TEST_CASE( SlashWords )
        {
            std::map<std::string, std::string> files;
            files["/W800"] = "";
            files["/d/x"] = "";

            Parsed w("/W800", files);
            Parsed ifile("/Ifile.pov");
            Parsed idir("/i/dir/x.pov");
            Parsed d("/d/x", files);
            Parsed mnt("/mnt/k/x.pov");
            Parsed b("/b/dir/x.pov");
            Parsed lib("/dir/");
            Parsed quoted("\"/k/x.pov\"");
            Parsed option("Input_File_Name=/k/x.pov");

            // quoted, or as an option's value, a word starting with `/` is a path everywhere
            BOOST_CHECK_EQUAL(quoted.String(kPOVAttrib_InputFile), "/k/x.pov");
            BOOST_CHECK_EQUAL(option.String(kPOVAttrib_InputFile), "/k/x.pov");

#if POV_SLASH_IS_SWITCH_CHARACTER
            BOOST_CHECK_EQUAL(w.Int(kPOVAttrib_Width), 800);
            BOOST_CHECK_EQUAL(ifile.String(kPOVAttrib_InputFile), "file.pov");
            // pins current behaviour, no documented rule: the following are read as switches with a
            // parameter (the manual describes switches as starting with `+` or `-` only)
            BOOST_CHECK_EQUAL(idir.String(kPOVAttrib_InputFile), "/dir/x.pov");                 // I with "/dir/x.pov"
            BOOST_CHECK(d.Ok());
            BOOST_CHECK(d.Bool(kPOVAttrib_Display));                                            // D with "/x"
            BOOST_CHECK_EQUAL(d.Int(kPOVAttrib_VideoMode), '/');
            BOOST_CHECK_EQUAL(d.Int(kPOVAttrib_Palette), 'X');
            BOOST_CHECK(lib.Bool(kPOVAttrib_Display));                                          // D with "ir/"
            BOOST_CHECK(!lib.Has(kPOVAttrib_LibraryPath));
            BOOST_CHECK_EQUAL(b.Error(), kParseErr);                                            // B takes no parameter:
            BOOST_CHECK(!b.Has(kPOVAttrib_InputFile));                                          // the word is refused
            BOOST_CHECK(!b.Has(kPOVAttrib_Bounding));
            BOOST_CHECK_EQUAL(mnt.Error(), kParseErr);                                          // no switch starts "MN"
            BOOST_CHECK(!mnt.Has(kPOVAttrib_InputFile));
            BOOST_CHECK_EQUAL(Parsed("/k/x.pov").Error(), kParseErr);                           // K wants a number
#else
            BOOST_CHECK(!w.Has(kPOVAttrib_Width));                                              // an INI file name
            BOOST_CHECK_EQUAL(w.List(kPOVAttrib_IncludeIni), "/W800");
            BOOST_CHECK_EQUAL(ifile.String(kPOVAttrib_InputFile), "/Ifile.pov");
            BOOST_CHECK_EQUAL(idir.String(kPOVAttrib_InputFile), "/i/dir/x.pov");
            BOOST_CHECK(!d.Has(kPOVAttrib_Display));
            BOOST_CHECK_EQUAL(d.List(kPOVAttrib_IncludeIni), "/d/x");
            BOOST_CHECK_EQUAL(lib.List(kPOVAttrib_LibraryPath), "/dir/");
            BOOST_CHECK_EQUAL(b.String(kPOVAttrib_InputFile), "/b/dir/x.pov");
            BOOST_CHECK_EQUAL(mnt.String(kPOVAttrib_InputFile), "/mnt/k/x.pov");
            BOOST_CHECK_EQUAL(Parsed("/k/x.pov").String(kPOVAttrib_InputFile), "/k/x.pov");
#endif
        }

    BOOST_AUTO_TEST_SUITE_END()

    //--------------------------------------------------------------------------
    BOOST_AUTO_TEST_SUITE( IniFile )

        BOOST_AUTO_TEST_CASE( OptionsSwitchesAndComments )
        {
            Parsed p = Parsed::IniFile(
                "; a comment\n"
                "# another comment\n"
                "Input_File_Name=scene.pov\n"
                "Width=320 ; trailing comment\n"
                "+H240\n"
                "-V\n");
            BOOST_CHECK(p.Ok());
            BOOST_CHECK_EQUAL(p.String(kPOVAttrib_InputFile), "scene.pov");
            BOOST_CHECK_EQUAL(p.Int(kPOVAttrib_Width), 320);
            BOOST_CHECK_EQUAL(p.Int(kPOVAttrib_Height), 240);
            BOOST_CHECK(p.Has(kPOVAttrib_Verbose));
            BOOST_CHECK(!p.Bool(kPOVAttrib_Verbose));
        }

        BOOST_AUTO_TEST_CASE( LineEndings )
        {
            Parsed crlf = Parsed::IniFile("Width=320\r\nHeight=240\r\n");
            BOOST_CHECK(crlf.Ok());
            BOOST_CHECK_EQUAL(crlf.Int(kPOVAttrib_Width), 320);
            BOOST_CHECK_EQUAL(crlf.Int(kPOVAttrib_Height), 240);
            Parsed noFinalNewline = Parsed::IniFile("Width=320");
            BOOST_CHECK_EQUAL(noFinalNewline.Int(kPOVAttrib_Width), 320);
        }

        BOOST_AUTO_TEST_CASE( Utf8Signature )
        {
            // changes.txt: "An INI file saved as UTF-8 with a signature (byte order mark), as many Windows editors write it, could not be read: its first
            // line failed. The signature is now skipped."
            const std::string signature = "\xEF\xBB\xBF";
            for (const char *content : { "Width=320\nHeight=240\n", "; a comment\nWidth=320\nHeight=240\n", "+W320 +H240\n", "\r\nWidth=320\r\nHeight=240\r\n" })
                BOOST_TEST_CONTEXT(content)
                {
                    Parsed p = Parsed::IniFile(signature + content);
                    BOOST_CHECK(p.Ok());
                    BOOST_CHECK_EQUAL(p.Int(kPOVAttrib_Width), 320);
                    BOOST_CHECK_EQUAL(p.Int(kPOVAttrib_Height), 240);
                }
            BOOST_CHECK_EQUAL(Parsed::IniFile(signature + "[small]\nWidth=160\n[large]\nWidth=320\n", "test.ini[small]").Int(kPOVAttrib_Width), 160);
            BOOST_CHECK(Parsed::IniFile(signature).Ok());

            // it is one only at the start, and only if it is whole; and a file name may begin with the same byte
            BOOST_CHECK(!Parsed::IniFile("Width=320\n" + signature + "Height=240\n").Ok());
            BOOST_CHECK(!Parsed::IniFile("\xEF\xBBWidth=320\n").Ok());
            BOOST_CHECK(Parsed::IniFile("\xEFx.pov\n").Has(kPOVAttrib_InputFile));
        }

        BOOST_AUTO_TEST_CASE( Values )
        {
            BOOST_CHECK_EQUAL(Parsed::IniFile("Input_File_Name=\"a b.pov\"\n").String(kPOVAttrib_InputFile), "a b.pov");
            BOOST_CHECK_EQUAL(Parsed::IniFile("Input_File_Name = 'a b.pov'\n").String(kPOVAttrib_InputFile), "a b.pov");

            // an unquoted value with a blank: taken to the end of the line, with a warning
            Parsed spaced = Parsed::IniFile("Input_File_Name=My Scenes/a b.pov\n");
            BOOST_CHECK(spaced.Ok());
            BOOST_CHECK_EQUAL(spaced.String(kPOVAttrib_InputFile), "My Scenes/a b.pov");
            BOOST_CHECK_EQUAL(spaced.Messages().size(), 1u);

            // The value ends at the blank when the next word is an option name: the comments of
            // ProcessOptions::Parse_INI_String_Smartmode say it reads that word and, if it is a
            // known option name, ends the string there; only an unknown word makes the value an
            // unquoted string with spaces, with the warning. The check drops the word's first
            // character before looking the name up, so it never matches.
            Parsed two = Parsed::IniFile("Input_File_Name=a.pov Width=320\n");
            BOOST_CHECK(two.Ok());
            KNOWN_DEFECT_EQUAL("the value runs on into the next option name: Parse_INI_String_Smartmode drops the "
                               "word's first character before the lookup, against its stated intent",
                               two.String(kPOVAttrib_InputFile), "a.pov");
            KNOWN_DEFECT_EQUAL("a warning about an unquoted string with spaces is given for a value followed by an "
                               "option name, against Parse_INI_String_Smartmode's stated intent",
                               two.Messages().size(), 0u);
            // the manual: "Only one INI option is permitted per line of text"
            BOOST_CHECK(!two.Has(kPOVAttrib_Width));

            // A switch after the blank does end the value; the rest of the line is then skipped
            // (one option per line), so the switch has no effect.
            Parsed sw = Parsed::IniFile("Input_File_Name=a.pov +W320\n");
            BOOST_CHECK(sw.Ok());
            BOOST_CHECK_EQUAL(sw.String(kPOVAttrib_InputFile), "a.pov");
            BOOST_CHECK(!sw.Has(kPOVAttrib_Width));
            BOOST_CHECK(sw.Messages().empty());

            // a comma separates the values of a list option
            Parsed list = Parsed::IniFile("Library_Path=dir1, \"dir 2\"\n");
            BOOST_CHECK(list.Ok());
            BOOST_CHECK_EQUAL(list.List(kPOVAttrib_LibraryPath), "dir1|dir 2");
            // and each Library_Path line adds an entry
            Parsed lines = Parsed::IniFile("Library_Path=dir1\nLibrary_Path=dir2/\n");
            BOOST_CHECK_EQUAL(lines.List(kPOVAttrib_LibraryPath), "dir1|dir2/");
        }

        // A switch in an INI file takes a parameter that starts with a letter beyond ASCII as it does on the
        // command line (see the case of the same name there); the INI reader has its own copy of that test.
        BOOST_AUTO_TEST_CASE( SwitchParametersBeyondAscii )
        {
            Parsed utf8 = Parsed::IniFile("+O\xC3\xA9" "cran.png\n");
            BOOST_CHECK(utf8.Ok());
            BOOST_CHECK(utf8.Has(kPOVAttrib_OutputFile));
            BOOST_CHECK(utf8.Messages().empty());
            Parsed oneByte = Parsed::IniFile("+O\xE9" "cran.png\n");
            BOOST_CHECK(oneByte.Ok());
            BOOST_CHECK(oneByte.Has(kPOVAttrib_OutputFile));

            Parsed ua = Parsed::IniFile("+UA\xC3\xA9\n");
            BOOST_CHECK(!ua.Ok());
            BOOST_CHECK(!ua.Has(kPOVAttrib_OutputAlpha));
        }

        BOOST_AUTO_TEST_CASE( BareWords )
        {
            Parsed p = Parsed::IniFile("scene.pov\nlib/\n\"a b.pov\"\n");
            BOOST_CHECK(p.Ok());
            BOOST_CHECK_EQUAL(p.String(kPOVAttrib_InputFile), "a b.pov");
            BOOST_CHECK_EQUAL(p.List(kPOVAttrib_LibraryPath), "lib/");

            // An unquoted bare word is read whole, whatever its first character, as on the command
            // line (changes.txt, v3.8.0-beta.3, "Fixed or Mitigated Bugs"; commit 2f4786ad: such a
            // word used to lose a first character such as `.`, `~` or `\`).
            BOOST_CHECK_EQUAL(Parsed::IniFile("../x.pov\n").String(kPOVAttrib_InputFile), "../x.pov");
            BOOST_CHECK_EQUAL(Parsed::IniFile("./x.pov\n").String(kPOVAttrib_InputFile), "./x.pov");
            BOOST_CHECK_EQUAL(Parsed::IniFile("../lib/\n").List(kPOVAttrib_LibraryPath), "../lib/");
            BOOST_CHECK_EQUAL(Parsed::IniFile("~/x.pov\n").String(kPOVAttrib_InputFile), "/home/me/x.pov");
            BOOST_CHECK_EQUAL(Parsed::IniFile("\"./x.pov\"\n").String(kPOVAttrib_InputFile), "./x.pov");

            // such a word is no unknown option, unless nothing else can be made of it
            const struct { const char *line; const char *kinds; const char *scene; } cases[] = {
                { "scene.pov", "", "scene.pov" }, { "scene.pov +W99", "", "scene.pov" }, { "lib/", "", "" }, { "my scene.pov", "W3", "my scene.pov" },
                { "Nonsense=5", "E3 E3", "" }, { "Nonsense = 5", "W3 E3 E3", "" }, { "scene=1.pov", "E3 E3", "" }, { "Nonsense", "E0 E3 E3", "" } };
            for (const auto& c : cases)
            {
                BOOST_TEST_CONTEXT( c.line )
                {
                    Parsed file = Parsed::IniFile(std::string("Width=160\n\n") + c.line + "\nHeight=120\n");
                    BOOST_CHECK_EQUAL(file.Kinds(), c.kinds);
                    BOOST_CHECK_EQUAL(file.String(kPOVAttrib_InputFile), c.scene);
                    BOOST_CHECK_EQUAL(file.Ok(), std::string(c.kinds).find('E') == std::string::npos);
                    if (!file.Ok())
                        BOOST_CHECK(file.Messages()[file.Messages().size() - 2].find("Unknown key '") == 0);
                }
            }
        }

        BOOST_AUTO_TEST_CASE( OutputMetadata )
        {
            // no switch does the same
            Parsed off = Parsed::IniFile("Output_Metadata=off\n");
            BOOST_CHECK(off.Ok());
            BOOST_CHECK(off.Has(kPOVAttrib_OutputMetadata));
            BOOST_CHECK(!off.Bool(kPOVAttrib_OutputMetadata));
            BOOST_CHECK(Parsed::IniFile("Output_Metadata=on\n").Bool(kPOVAttrib_OutputMetadata));
            BOOST_CHECK(!Parsed::IniFile("Width=320\n").Has(kPOVAttrib_OutputMetadata));

            Parsed commandline("+Itest.pov Output_Metadata=off");
            BOOST_CHECK(commandline.Ok());
            BOOST_CHECK(commandline.Has(kPOVAttrib_OutputMetadata));
            BOOST_CHECK(!commandline.Bool(kPOVAttrib_OutputMetadata));
        }

        BOOST_AUTO_TEST_CASE( Sections )
        {
            // the section name ends at the first `]` after the `[`; the file name may have one of its own
            Parsed bracket("x]y.ini[small]");
            BOOST_REQUIRE_EQUAL(bracket.Opened().size(), 1u);
            BOOST_CHECK_EQUAL(bracket.Opened()[0], "x]y.ini");
            for (const char *spec : { "test.ini]small[", "test.ini][", "][", "test.ini[small", "[" })
            {
                BOOST_TEST_CONTEXT( "name: " << spec )
                {
                    Parsed bad = Parsed::IniFile("Width=100\n", spec);
                    BOOST_CHECK(!bad.Ok());
                    BOOST_CHECK(bad.Opened().empty());
                    BOOST_REQUIRE(!bad.Messages().empty());
                    BOOST_CHECK(bad.Messages()[0].find(spec) != std::string::npos);
                }
            }

            const char *content =
                "Width=100\n"
                "[small]\n"
                "Width=200\n"
                "[large]\n"
                "Width=300\n";
            // without a section name only the lines before the first section apply
            BOOST_CHECK_EQUAL(Parsed::IniFile(content).Int(kPOVAttrib_Width), 100);
            // with one, those lines and the named section apply
            BOOST_CHECK_EQUAL(Parsed::IniFile(content, "test.ini[small]").Int(kPOVAttrib_Width), 200);
            BOOST_CHECK_EQUAL(Parsed::IniFile(content, "test.ini[LARGE]").Int(kPOVAttrib_Width), 300);
            for (const char *spec : { "test.ini", "test.ini[small]", "test.ini[LARGE]" })
                BOOST_CHECK(Parsed::IniFile(content, spec).Messages().empty());

            // a name that no section has: only the lines before the first section apply, and a message says so
            for (const char *spec : { "test.ini[smal]", "test.ini[]", "test.ini[small ]" })
            {
                BOOST_TEST_CONTEXT( "name: " << spec )
                {
                    Parsed missing = Parsed::IniFile(content, spec);
                    BOOST_CHECK(missing.Ok());
                    BOOST_CHECK_EQUAL(missing.Int(kPOVAttrib_Width), 100);
                    BOOST_REQUIRE_EQUAL(missing.Messages().size(), 1u);
                    BOOST_CHECK(missing.Messages()[0].find("There is no section '") == 0);
                    BOOST_CHECK_EQUAL(missing.Kinds(), "W0");
                }
            }
            BOOST_CHECK_EQUAL(Parsed::IniFile("Width=100\n", "test.ini[x]").Messages().size(), 1u);
        }

        // What the settings are used in spite of is a warning, all else is an error. Both name the line they are about.
        BOOST_AUTO_TEST_CASE( WarningsAndErrors )
        {
            const struct { const char *line; const char *kinds; int width; } cases[] = {
                { "Input_File_Name=my scene.pov", "W3", 320 },
                { "Input_File_Name=my scene.pov  ; a comment", "W3", 320 },
                { "Input_File_Name=my very long scene.pov", "W3", 320 },
                { "Buffer_Size=128", "W3", 320 },
                { "Buffer_Size=a b", "W3 W3", 320 },
                { "Pre_Scene_Command=say \"it", "W3", 320 },
                { "Pre_Scene_Return=x", "W0", 320 },
                { "Input_File_Name=\"my scene.pov\"", "", 320 },
                { "Quality=high", "E0 E3", 160 },
                { "+ZZ5", "E3 E3", 160 } };
            for (const auto& c : cases)
                for (const std::string end : { "\n", "\r\n" })
                {
                    BOOST_TEST_CONTEXT( c.line << (end.size() > 1 ? " (CR LF)" : "") )
                    {
                        Parsed file = Parsed::IniFile("Width=160" + end + end + c.line + end + "Width=320" + end);
                        BOOST_CHECK_EQUAL(file.Kinds(), c.kinds);
                        BOOST_CHECK_EQUAL(file.Int(kPOVAttrib_Width), c.width);
                        BOOST_CHECK_EQUAL(file.Ok(), c.width == 320);
                    }
                }
        }

        // The name of a settings file is taken as it is, and names no section.
        BOOST_AUTO_TEST_CASE( SettingsFiles )
        {
            const std::string content("Width=100\n[small]\nWidth=200\n");
            for (const char *name : { "povray.ini", "/home/me/my settings", "a[small]", "/dev/null", "x.y.long" })
            {
                BOOST_TEST_CONTEXT( "name: " << name )
                {
                    Parsed p = Parsed::SettingsFile(name, content);
                    BOOST_CHECK(p.Ok());
                    BOOST_REQUIRE_EQUAL(p.Opened().size(), 1u);
                    BOOST_CHECK_EQUAL(p.Opened()[0], name);
                    BOOST_CHECK_EQUAL(p.Int(kPOVAttrib_Width), 100);
                }
            }
            BOOST_CHECK(Parsed::SettingsFile("povray.ini", "").Ok());
            BOOST_CHECK(!Parsed::SettingsFile("povray.ini", "NoSuchOption=1\n").Ok());
        }

        BOOST_AUTO_TEST_CASE( SlashLines )
        {
            std::map<std::string, std::string> files;
            Parsed p = Parsed::IniFile("/W800\n");
#if POV_SLASH_IS_SWITCH_CHARACTER
            BOOST_CHECK(p.Ok());
            BOOST_CHECK_EQUAL(p.Int(kPOVAttrib_Width), 800);
#else
            // a bare word, the name of another INI file, read whole (see BareWords; changes.txt,
            // v3.8.0-beta.3: "`/` on Unix ... Such a word is now read whole"; commit 2f4786ad)
            BOOST_CHECK(!p.Has(kPOVAttrib_Width));
            BOOST_REQUIRE_EQUAL(p.Opened().size(), 2u);
            BOOST_CHECK_EQUAL(p.Opened()[1], "/W800");
#endif
            // a path value starting with `/` is a path everywhere
            BOOST_CHECK_EQUAL(Parsed::IniFile("Input_File_Name=/k/x.pov\n").String(kPOVAttrib_InputFile), "/k/x.pov");
            BOOST_CHECK_EQUAL(Parsed::IniFile("Input_File_Name=/k/My Scenes/x.pov\n").String(kPOVAttrib_InputFile), "/k/My Scenes/x.pov");
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Animations )

        BOOST_AUTO_TEST_CASE( SubsetsOfFrames )
        {
            // The manual, 3.2.1.3: a value from 0.0 to 1.0 "is interpreted as a fraction of the whole animation. For example,
            // Subset_Start_Frame=0.333 and Subset_End_Frame=0.667 would render the middle 1/3rd of a sequence".
            const struct { const char *options; int first, last; double clock; } rows[] = {
                // the numbers that v3.6 works out
                { "+KFI100 +KFF199 +SF0.5 +EF0.55",     150, 154, 50 / 99.0 },
                { "+KFI100 +KFF199 +SF0.5",             150, 199, 50 / 99.0 },
                { "+KFI100 +KFF199 +EF0.5",             100, 150, 0.0 },
                { "+KFI1 +KFF100 +SF0.333 +EF0.667",    34,  67,  33 / 99.0 },
                { "+KFI1 +KFF100 +SF0.5 +EF0.5",        51,  51,  50 / 99.0 },
                { "+KFI0 +KFF99 +SF0.5 +EF0.75",        50,  74,  50 / 99.0 },
                { "+KFI1 +KFF10 +SF0.01 +EF0.99",       1,   10,  0.0 },
                { "+KFI7 +KFF7 +SF0.5 +EF0.6",          7,   7,   0.0 },
                // a cyclic animation has as many frames, but its clock ends one later
                { "+KFI1 +KFF100 +KC +SF0.5",           51,  100, 0.5 },
                { "+KFI1 +KFF100 +KC +SF0.999 +EF0.999", 100, 100, 0.99 },
                { "+KFI101 +KFF200 +KC +EF0.999",       101, 200, 0.0 },
                // frame numbers
                { "+KFI1 +KFF100 +SF30 +EF40",          30,  40,  29 / 99.0 },
                { "+KFI100 +KFF199 +SF150 +EF154",      150, 154, 50 / 99.0 },
                { "+KFI1 +KFF100 +EF300",               1,   100, 0.0 },
                { "+KFI1 +KFF100 +KC +EF300",           1,   100, 0.0 },
                { "+KFI0 +KFF9 +SF0 +EF0",              0,   0,   0.0 },
                { "+KFI5 +KFF9 +SF0 +EF1",              5,   5,   0.0 },
                // the whole of it
                { "+KFI100 +KFF199",                    100, 199, 0.0 },
                { "+KFI1 +KFF100 +KC",                  1,   100, 0.0 },
            };
            for (const auto& row : rows)
                BOOST_TEST_CONTEXT(row.options)
                {
                    Parsed options(row.options);
                    BOOST_REQUIRE(options.Ok());
                    AnimationProcessing animation(options.Result());
                    BOOST_CHECK_EQUAL(animation.GetSubsetStartFrame(), row.first);
                    BOOST_CHECK_EQUAL(animation.GetSubsetEndFrame(), row.last);
                    BOOST_CHECK_EQUAL(animation.GetNominalFrameNumber(), row.first);
                    BOOST_CHECK_SMALL(animation.GetClockValue() - row.clock, 1e-6);
                    int frames = 1;
                    for (; animation.MoreFrames() && (frames < 1000); frames++)
                        animation.ComputeNextFrame();
                    BOOST_CHECK_EQUAL(animation.GetNominalFrameNumber(), row.last);
                    BOOST_CHECK_EQUAL(frames, row.last - row.first + 1);
                    BOOST_CHECK_EQUAL(animation.GetTotalFramesToRender(), frames);
                }
        }

    BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
