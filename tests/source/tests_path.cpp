//******************************************************************************
///
/// @file tests/source/tests_path.cpp
///
/// POV-Ray unit tests for the path class (@ref base/path.h).
///
/// The parser behind @ref pov_base::Path is platform-specific: Windows supplies its own
/// (`platform/windows/syspovpath.cpp`), all other platforms use the default one in
/// `source/base/path.cpp`. Each has its own table of expectations below; the one matching
/// the build is compiled, selected by `POV_USE_DEFAULT_PATH_PARSER` as in the code itself.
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

#include <string>
#include <vector>

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/fileutil.h"
#include "base/path.h"
#include "base/pov_err.h"
#include "base/stringutilities.h"

// this must be the last file included
#include "base/povdebug.h"

using pov_base::Path;
using pov_base::UCS2String;

namespace
{

/// One parsing case: the string given, the components expected, and the string the path renders back to.
/// The folders are written as one string, separated by `|`, to keep the tables readable.
struct PathCase
{
    const char *input;
    const char *volume;
    const char *folders;
    const char *file;
    const char *rendered;
    /// If not null, the product does not follow the rule the row's expectation comes from:
    /// what is wrong, and which rule says otherwise (see KNOWN_DEFECT in tests.h).
    const char *defect;
};

std::string Narrow(const UCS2String& s)
{
    return pov_tests::Narrow(s);
}

std::string JoinFolders(const std::vector<UCS2String>& folders)
{
    std::string result;
    for (std::vector<UCS2String>::const_iterator i = folders.begin(); i != folders.end(); ++i)
    {
        if (i != folders.begin())
            result += '|';
        result += Narrow(*i);
    }
    return result;
}

void CheckParse(const PathCase& c)
{
    BOOST_TEST_CONTEXT("input \"" << c.input << "\"")
    {
        Path p(c.input);
        if (c.defect != nullptr)
        {
            // one check for the whole row, marked as a known defect
            std::string expected = std::string(c.volume) + " ; " + c.folders + " ; " + c.file + " ; " + c.rendered;
            std::string actual = Narrow(p.GetVolume()) + " ; " + JoinFolders(p.GetAllFolders()) + " ; " +
                                 Narrow(p.GetFile()) + " ; " + Narrow(p());
            KNOWN_DEFECT_EQUAL(c.defect, actual, expected);
            return;
        }
        BOOST_CHECK_EQUAL(Narrow(p.GetVolume()), c.volume);
        BOOST_CHECK_EQUAL(JoinFolders(p.GetAllFolders()), c.folders);
        BOOST_CHECK_EQUAL(Narrow(p.GetFile()), c.file);
        BOOST_CHECK_EQUAL(Narrow(p()), c.rendered);
        BOOST_CHECK_EQUAL(p.HasVolume(), c.volume[0] != '\0');
    }
}

std::string Rendered(const Path& p)
{
    return Narrow(p());
}

#if !POV_USE_DEFAULT_PATH_PARSER

//------------------------------------------------------------------------------
// Windows parser (platform/windows/syspovpath.cpp)
//------------------------------------------------------------------------------

// Both separators are accepted; the path is always rendered with backslashes.
// The volume holds the drive with its separator, a single separator for a path that is
// absolute on the current drive, or the UNC server name with two leading separators.
const PathCase kParseCases[] =
{
    // input                        volume          folders             file            rendered
    { "",                           "",             "",                 "",             "" },
    { "x.pov",                      "",             "",                 "x.pov",        "x.pov" },
    { "dir\\x.pov",                 "",             "dir",              "x.pov",        "dir\\x.pov" },
    { "dir/x.pov",                  "",             "dir",              "x.pov",        "dir\\x.pov" },
    { "dir\\",                      "",             "dir",              "",             "dir\\" },
    { "a\\\\b",                     "",             "a",                "b",            "a\\b" },
    { "My Scenes\\a b.pov",         "",             "My Scenes",        "a b.pov",      "My Scenes\\a b.pov" },

    // drive letters
    { "C:\\dir\\x.pov",             "C:\\",         "dir",              "x.pov",        "C:\\dir\\x.pov" },
    { "C:/dir/x.pov",               "C:\\",         "dir",              "x.pov",        "C:\\dir\\x.pov" },
    { "c:\\dir\\x.pov",             "c:\\",         "dir",              "x.pov",        "c:\\dir\\x.pov" },
    { "C:\\",                       "C:\\",         "",                 "",             "C:\\" },
    { "1:\\x",                      "",             "1:",               "x",            "1:\\x" },  // not a drive letter
    { "ab:c",                       "",             "",                 "ab:c",         "ab:c" },   // a colon later on is an ordinary character

    // a single leading separator: absolute on the current drive
    { "\\dir\\x.pov",               "\\",           "dir",              "x.pov",        "\\dir\\x.pov" },
    { "/dir/x.pov",                 "\\",           "dir",              "x.pov",        "\\dir\\x.pov" },
    { "/mnt/k/x.pov",               "\\",           "mnt|k",            "x.pov",        "\\mnt\\k\\x.pov" },

    // UNC. The rule, stated in the parser's own comment (syspovpath.cpp, Path::ParsePathString):
    // "If the path starts with two identical path separator characters, we presume the string to
    // be a UNC path". The code compares the second separator with the canonical backslash instead
    // of with the first, so `//` is missed and `/\` is taken. (Win32 itself takes any two leading
    // separators as UNC, so the rule as stated may want revisiting for the mixed forms.)
    { "\\\\server\\share\\x.pov",   "\\\\server\\", "share",            "x.pov",        "\\\\server\\share\\x.pov" },
    { "\\\\server\\",               "\\\\server\\", "",                 "",             "\\\\server\\" },
    { "//server/share/x.pov",       "\\\\server\\", "share",            "x.pov",        "\\\\server\\share\\x.pov",
      "`//` is not taken as UNC; the parser's comment says two identical leading separators make a UNC path" },
    { "/\\server\\share\\x.pov",    "\\",           "server|share",     "x.pov",        "\\server\\share\\x.pov",
      "`/\\` is taken as UNC; the parser's comment says only two identical leading separators make a UNC path" },
    { "\\/server/share/x.pov",      "\\",           "server|share",     "x.pov",        "\\server\\share\\x.pov" },

    // `.` and `..` are resolved lexically, as far as the folders given allow
    { "a\\.\\b\\x",                 "",             "a|b",              "x",            "a\\b\\x" },
    { ".\\x",                       "",             "",                 "x",            "x" },
    { "a\\..\\x",                   "",             "",                 "x",            "x" },
    { "a\\b\\..\\..\\x",            "",             "",                 "x",            "x" },
    { "..\\x",                      "",             "..",               "x",            "..\\x" },
    { "..\\..\\x",                  "",             "..|..",            "x",            "..\\..\\x" },
    { "a\\..\\..\\x",               "",             "..",               "x",            "..\\x" },
    { "C:\\..\\x",                  "C:\\",         "..",               "x",            "C:\\..\\x" },  // `..` at the root is kept
    { "\\..\\x",                    "\\",           "..",               "x",            "\\..\\x" },
    // a trailing `.` or `..` is taken as the file name and not resolved
    { "a\\.",                       "",             "a",                ".",            "a\\." },
    { "a\\b\\..",                   "",             "a|b",              "..",           "a\\b\\.." },
    { "a\\.\\",                     "",             "a",                "",             "a\\" },
    { "a\\b\\..\\",                 "",             "a",                "",             "a\\" },

    // not special: a tilde is an ordinary character
    { "~\\x.pov",                   "",             "~",                "x.pov",        "~\\x.pov" },
};

// Strings the Windows parser rejects; the constructor throws an exception whose message names
// the path (changes.txt, v3.8.0-beta.3, "Fixed or Mitigated Bugs": a drive-relative path "is not
// supported, and is now reported as such, naming the path", and "Other invalid paths are now
// reported as "Invalid path '<path>'.""; commit b5959ab7).
struct InvalidPathCase
{
    const char *input;
    const char *message;
    const char *defect;     ///< as in PathCase
};

const InvalidPathCase kInvalidPaths[] =
{
    // drive-relative names: a drive letter and colon not followed by a separator
    { "K:x.pov",        "Drive-relative path 'K:x.pov' is not supported; give the full path, such as 'K:/path/to/x.pov'." },
    { "K:",             "Drive-relative path 'K:' is not supported; give the full path, such as 'K:/path/to/'." },
    { "K:dir\\x.pov",   "Drive-relative path 'K:dir\\x.pov' is not supported; give the full path, such as 'K:\\path\\to\\dir\\x.pov'." },
    // a UNC server name without a trailing separator; the parser's comment: "we don't support bare
    // UNC share names without trailing separator character"
    { "\\\\server",     "Invalid path '\\\\server'." },
    { "//server",       "Invalid path '//server'.",
      "`//server` is taken as the file `server` at the root; by the parser's comment it is a UNC server name without a trailing separator, which is not supported" },
};

#else // POV_USE_DEFAULT_PATH_PARSER

//------------------------------------------------------------------------------
// Default parser (source/base/path.cpp), used on Unix
//------------------------------------------------------------------------------

// Only `/` separates; a backslash, a drive letter and a colon are ordinary characters.
// The volume is `/` for an absolute path and empty otherwise. `.` and `..` are kept as they are.
const PathCase kParseCases[] =
{
    // input                        volume  folders             file                    rendered
    { "",                           "",     "",                 "",                     "" },
    { "x.pov",                      "",     "",                 "x.pov",                "x.pov" },
    { "dir/x.pov",                  "",     "dir",              "x.pov",                "dir/x.pov" },
    { "dir/",                       "",     "dir",              "",                     "dir/" },
    { "a//b",                       "",     "a",                "b",                    "a/b" },
    { "My Scenes/a b.pov",          "",     "My Scenes",        "a b.pov",              "My Scenes/a b.pov" },

    { "/home/user/x.pov",           "/",    "home|user",        "x.pov",                "/home/user/x.pov" },
    { "/",                          "/",    "",                 "",                     "/" },
    { "//server/share/x.pov",       "/",    "server|share",     "x.pov",                "/server/share/x.pov" },
    { "/mnt/k/x.pov",               "/",    "mnt|k",            "x.pov",                "/mnt/k/x.pov" },

    // backslashes and drive letters are not special
    { "dir\\x.pov",                 "",     "",                 "dir\\x.pov",           "dir\\x.pov" },
    { "C:\\dir\\x.pov",             "",     "",                 "C:\\dir\\x.pov",       "C:\\dir\\x.pov" },
    { "\\\\server\\share\\x.pov",   "",     "",                 "\\\\server\\share\\x.pov", "\\\\server\\share\\x.pov" },
    { "C:/dir/x.pov",               "",     "C:|dir",           "x.pov",                "C:/dir/x.pov" },
    { "K:x.pov",                    "",     "",                 "K:x.pov",              "K:x.pov" },
    { "K:",                         "",     "",                 "K:",                   "K:" },

    // `.` and `..` are not resolved
    { "./x",                        "",     ".",                "x",                    "./x" },
    { "a/../x",                     "",     "a|..",             "x",                    "a/../x" },
    { "/../x",                      "/",    "..",               "x",                    "/../x" },
    { "a/.",                        "",     "a",                ".",                    "a/." },
    { "a/..",                       "",     "a",                "..",                   "a/.." },

    // not special: a tilde is an ordinary character
    { "~/x.pov",                    "",     "~",                "x.pov",                "~/x.pov" },
};

#endif // POV_USE_DEFAULT_PATH_PARSER

} // end of anonymous namespace

BOOST_AUTO_TEST_SUITE( PathClass )

    BOOST_AUTO_TEST_CASE( Parse )
    {
        for (size_t i = 0; i < sizeof(kParseCases) / sizeof(kParseCases[0]); ++i)
            CheckParse(kParseCases[i]);
    }

#if !POV_USE_DEFAULT_PATH_PARSER
    BOOST_AUTO_TEST_CASE( InvalidPathsThrow )
    {
        for (size_t i = 0; i < sizeof(kInvalidPaths) / sizeof(kInvalidPaths[0]); ++i)
        {
            BOOST_TEST_CONTEXT("input \"" << kInvalidPaths[i].input << "\"")
            {
                std::string message;
                try
                {
                    Path p(kInvalidPaths[i].input);
                }
                catch (pov_base::Exception& e)
                {
                    message = e.what();
                }
                if (kInvalidPaths[i].defect != nullptr)
                    KNOWN_DEFECT_EQUAL(kInvalidPaths[i].defect, message, kInvalidPaths[i].message);
                else
                    BOOST_CHECK_EQUAL(message, kInvalidPaths[i].message);
            }
        }
    }
#endif

    BOOST_AUTO_TEST_CASE( EmptyPath )
    {
        Path p;
        BOOST_CHECK(p.Empty());
        BOOST_CHECK(Path("").Empty());
        BOOST_CHECK(!p.HasVolume());
        BOOST_CHECK_EQUAL(Rendered(p), "");
        BOOST_CHECK(!Path("x").Empty());
    }

    BOOST_AUTO_TEST_CASE( JoinDirectoryAndFile )
    {
#if !POV_USE_DEFAULT_PATH_PARSER
        // the volume comes from the first path, the folders from both, the file from the second
        BOOST_CHECK_EQUAL(Rendered(Path(Path("C:\\lib\\"), Path("x.inc"))),          "C:\\lib\\x.inc");
        BOOST_CHECK_EQUAL(Rendered(Path(Path("C:\\lib\\"), Path("sub/x.inc"))),      "C:\\lib\\sub\\x.inc");
        BOOST_CHECK_EQUAL(Rendered(Path(Path("lib\\"), Path("x.inc"))),              "lib\\x.inc");
        // the first path's file part is dropped ("Filename information in the base path is allowed
        // but ignored", path.h), so a directory must end in a separator; the front end appends one
        // to every library path for this reason
        BOOST_CHECK_EQUAL(Rendered(Path(Path("C:\\lib"), Path("x.inc"))),            "C:\\x.inc");
        // pins current behaviour, no documented rule: the second path's volume is dropped (path.h
        // says only that absolute path information in the file name "may cause unexpected results";
        // a TODO in the code)
        BOOST_CHECK_EQUAL(Rendered(Path(Path("C:\\lib\\"), Path("D:\\x\\y.inc"))),   "C:\\lib\\x\\y.inc");
        BOOST_CHECK_EQUAL(Rendered(Path(Path("C:\\lib\\"), Path("\\x\\y.inc"))),     "C:\\lib\\x\\y.inc");
#else
        BOOST_CHECK_EQUAL(Rendered(Path(Path("/usr/lib/"), Path("x.inc"))),          "/usr/lib/x.inc");
        BOOST_CHECK_EQUAL(Rendered(Path(Path("/usr/lib/"), Path("sub/x.inc"))),      "/usr/lib/sub/x.inc");
        BOOST_CHECK_EQUAL(Rendered(Path(Path("lib/"), Path("x.inc"))),               "lib/x.inc");
        // the first path's file part is dropped ("Filename information in the base path is allowed
        // but ignored", path.h), so a directory must end in a separator; the front end appends one
        // to every library path for this reason
        BOOST_CHECK_EQUAL(Rendered(Path(Path("/usr/lib"), Path("x.inc"))),           "/usr/x.inc");
        // pins current behaviour, no documented rule: the second path's volume is dropped (path.h
        // says only that absolute path information in the file name "may cause unexpected results";
        // a TODO in the code)
        BOOST_CHECK_EQUAL(Rendered(Path(Path("/usr/lib/"), Path("/x/y.inc"))),       "/usr/lib/x/y.inc");
#endif
    }

    BOOST_AUTO_TEST_CASE( Equality )
    {
#if !POV_USE_DEFAULT_PATH_PARSER
        // the two separators give equal paths
        BOOST_CHECK(Path("C:/dir/x.pov") == Path("C:\\dir\\x.pov"));
        BOOST_CHECK(Path("dir\\\\x.pov") == Path("dir\\x.pov"));
        BOOST_CHECK(Path("a\\..\\x.pov") == Path("x.pov"));
        // pins current behaviour, no documented rule: comparison is case-sensitive, although Windows
        // file names are not
        BOOST_CHECK(Path("C:\\dir\\x.pov") != Path("c:\\dir\\x.pov"));
        BOOST_CHECK(Path("C:\\dir\\x.pov") != Path("C:\\DIR\\x.pov"));
        BOOST_CHECK(Path("C:\\dir\\x.pov") != Path("C:\\dir\\X.POV"));
        // absolute and relative differ
        BOOST_CHECK(Path("\\dir\\x.pov") != Path("dir\\x.pov"));
        BOOST_CHECK(Path("C:\\dir\\x.pov") != Path("\\dir\\x.pov"));
#else
        BOOST_CHECK(Path("/dir//x.pov") == Path("/dir/x.pov"));
        BOOST_CHECK(Path("a/../x.pov") != Path("x.pov"));
        BOOST_CHECK(Path("/dir/x.pov") != Path("/dir/X.pov"));
        BOOST_CHECK(Path("/dir/x.pov") != Path("dir/x.pov"));
#endif
        BOOST_CHECK(!(Path("a") != Path("a")));
        BOOST_CHECK(!(Path("a") == Path("b")));
    }

    BOOST_AUTO_TEST_CASE( Modifiers )
    {
#if !POV_USE_DEFAULT_PATH_PARSER
        Path p("C:\\dir\\x.pov");
        p.SetFile("");
        BOOST_CHECK_EQUAL(Rendered(p), "C:\\dir\\");
        BOOST_CHECK(!p.Empty());
        p.SetFile("y.inc");
        BOOST_CHECK_EQUAL(Rendered(p), "C:\\dir\\y.inc");
        p.AppendFolder("sub");
        BOOST_CHECK_EQUAL(Rendered(p), "C:\\dir\\sub\\y.inc");
        BOOST_CHECK_EQUAL(Narrow(p.GetFolder()), "sub");
        p.RemoveFolder();
        BOOST_CHECK_EQUAL(Rendered(p), "C:\\dir\\y.inc");
        p.RemoveAllFolders();
        BOOST_CHECK_EQUAL(Rendered(p), "C:\\y.inc");
        p.SetVolume("");
        BOOST_CHECK(!p.HasVolume());
        BOOST_CHECK_EQUAL(Rendered(p), "y.inc");
#else
        Path p("/dir/x.pov");
        p.SetFile("");
        BOOST_CHECK_EQUAL(Rendered(p), "/dir/");
        BOOST_CHECK(!p.Empty());
        p.SetFile("y.inc");
        BOOST_CHECK_EQUAL(Rendered(p), "/dir/y.inc");
        p.AppendFolder("sub");
        BOOST_CHECK_EQUAL(Rendered(p), "/dir/sub/y.inc");
        BOOST_CHECK_EQUAL(Narrow(p.GetFolder()), "sub");
        p.RemoveFolder();
        BOOST_CHECK_EQUAL(Rendered(p), "/dir/y.inc");
        p.RemoveAllFolders();
        BOOST_CHECK_EQUAL(Rendered(p), "/y.inc");
        p.SetVolume("");
        BOOST_CHECK(!p.HasVolume());
        BOOST_CHECK_EQUAL(Rendered(p), "y.inc");
#endif
        p.Clear();
        BOOST_CHECK(p.Empty());
        BOOST_CHECK_EQUAL(Narrow(p.GetFolder()), "");
    }

    // The names that count as settings files, which POV-Ray does not write to. The case of the letters makes no
    // difference on any system.
    BOOST_AUTO_TEST_CASE( SettingsFileNames )
    {
        const struct { const char *name; pov_base::SettingsFileNameClass expected; } cases[] =
        {
            { "povray.ini",             pov_base::kSettingsFileName_Reserved },
            { "POVRAY.INI",             pov_base::kSettingsFileName_Reserved },
            { "Povray.Ini",             pov_base::kSettingsFileName_Reserved },
            { "/dir/povray.ini",        pov_base::kSettingsFileName_Reserved },
            { "./povray.conf",          pov_base::kSettingsFileName_Reserved },
            { "test.Conf",              pov_base::kSettingsFileName_Reserved },
            { ".conf",                  pov_base::kSettingsFileName_Reserved },
            { "Test.INI",               pov_base::kSettingsFileName_Ini },
            { "Render.ini",             pov_base::kSettingsFileName_Ini },
            { "/dir/mypovray.ini",      pov_base::kSettingsFileName_Ini },
            { "/povray.ini/scene.ini",  pov_base::kSettingsFileName_Ini },
            { "a.b.ini",                pov_base::kSettingsFileName_Ini },
            { "",                       pov_base::kSettingsFileName_None },
            { "ini",                    pov_base::kSettingsFileName_None },
            { "scene.inc",              pov_base::kSettingsFileName_None },
            { "povray.ini.txt",         pov_base::kSettingsFileName_None },
            { "povray.init",            pov_base::kSettingsFileName_None },
            { "x.config",               pov_base::kSettingsFileName_None },
            { "/dir.ini/scene.txt",     pov_base::kSettingsFileName_None },
            { "/dir.ini/scene",         pov_base::kSettingsFileName_None },
            { "x.\xC4\xB0ni",         pov_base::kSettingsFileName_None },    // a Turkish capital I with a dot
#ifdef _WIN32
            { "C:\\dir\\POVRAY.INI",    pov_base::kSettingsFileName_Reserved },
            { "C:povray.ini",           pov_base::kSettingsFileName_Reserved },
#endif
        };
        for (const auto& c : cases)
        {
            BOOST_TEST_CONTEXT( "name: " << c.name )
            BOOST_CHECK_EQUAL(int(pov_base::ClassifySettingsFileName(c.name)), int(c.expected));
        }
    }

BOOST_AUTO_TEST_SUITE_END()
