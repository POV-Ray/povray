//******************************************************************************
///
/// @file vfe/unix/unixoptions.cpp
///
/// Processing system for options in povray.conf, command line and environment
/// variables.
///
/// @author Christoph Hormann <chris_hormann@gmx.de>
/// @author Based on v3.6 elements by Nicolas Calimet
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2019 Persistence of Vision Raytracer Pty. Ltd.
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
//*******************************************************************************

#include "unixoptions.h"

// C++ variants of C standard header files
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// C++ standard header files
#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <vector>

// Boost header files
#include <boost/format.hpp>
#include <boost/lexical_cast.hpp>

// Other library header files
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

// POV-Ray header files (base module)
#include "base/version.h"

namespace pov_frontend
{
    extern struct ProcessOptions::INI_Parser_Table RenderOptions_INI_Table[];
}

namespace vfePlatform
{
    using std::cerr;
    using std::endl;
    using std::string;
    using std::list;

    extern bool gShelloutsPermittedFixThis;

#if !defined(__EMSCRIPTEN__) // the web build has a file system of its own for each page, and no beta folder
    // The build files get VERSION_DIR from `version.h` by way of `prebuild.sh`. If this fails, `version.h` has
    // been changed since: run `prebuild.sh` and `configure` again.
    static constexpr bool SameText(const char *a, const char *b)
    {
        return (*a == *b) && ((*a == '\0') || SameText(a + 1, b + 1));
    }
    static_assert(SameText(VERSION_DIR, POV_RAY_GENERATION POV_RAY_BETA_SUFFIX),
                  "The folder name set by configure does not match the version in source/base/version.h.");
#endif

    const UnixOptionsProcessor::Option_Info UnixOptionsProcessor::Standard_Options[] =
    {
        // section name, option name, default, has_param, command line parameter, environment variable name, help text
        UnixOptionsProcessor::Option_Info("general", "help", "off", false, "--help|-help|-h|-?", "", "display usage information"),
        UnixOptionsProcessor::Option_Info("general", "temppath", "", true, "", "POV_TEMP_DIR", "directory for temporary files"),
        UnixOptionsProcessor::Option_Info("general", "version", "off", false, "--version|-version|--V", "", "display program version"),
        UnixOptionsProcessor::Option_Info("general", "generation", "off", false, "--generation", "", "display program generation (short version number)"),
        UnixOptionsProcessor::Option_Info("general", "benchmark", "off", false, "--benchmark|-benchmark", "", "run the standard POV-Ray benchmark"),
        UnixOptionsProcessor::Option_Info("general", "print-effective-config", "off", false, "--print-effective-config", "", "show the settings for this render and where they come from, and do not render"),
        UnixOptionsProcessor::Option_Info("general", "write-includes", "", true, "--write-includes", "", "write the built-in standard include files to a directory (--write-includes=DIR)"),
        UnixOptionsProcessor::Option_Info("", "", "", false, "", "", "") // has to be last
    };

    // based on v3.6 unix_create_globals()
    UnixOptionsProcessor::UnixOptionsProcessor(vfeSession *session) :
        m_Session(session)
    {
        char* value;
        value = std::getenv("HOME");
        m_home = value ? value:"";

        // Default values for I/O restrictions: everything is allowed.
        // Any restrictions must come from system or user configuration.
        m_file_io  = IO_UNSET;
        m_shellout = SHL_UNSET;
        m_settings_access = SET_UNSET;
        m_default_library_path = false;

        // system configuration file
        m_conf    = "";
        m_sysconf = POVCONFDIR "/povray.conf";

        // user configuration file
        if (m_home.length() > 0)
        {
            m_user_dir = m_home + "/." PACKAGE "/" VERSION_DIR;
            m_userconf = m_home + "/." PACKAGE "/" VERSION_DIR "/povray.conf";
        }
        else
        {
            m_user_dir = "";
            m_userconf = "";
        }

        // system ini file
        m_sysini     = POVCONFDIR "/povray.ini";
        m_sysini_old = POVCONFDIR_BACKWARD "/povray.ini";

        // user ini file
        if (m_home.length() > 0)
            m_userini = m_home + "/." PACKAGE "/" VERSION_DIR "/povray.ini";
        else
            m_userini = "";

#ifdef UNIX_DEBUG
        cerr << "PATHS" << endl;
        cerr << "  HOME        = " << m_home << endl;
        cerr << "  SYSCONF     = " << m_sysconf << endl;
        cerr << "  USERCONF    = " << m_userconf << endl;
        cerr << "  SYSINI      = " << m_sysini << endl;
        cerr << "  SYSINI_OLD  = " << m_sysini_old << endl;
        cerr << "  USERINI     = " << m_userini << endl;
#endif
#if 0
        cerr << "--- tests ---" << endl;
        cerr << "## unix_getcwd: " << unix_getcwd() << endl;
        cerr << "## basename(SYSCONF): " << basename(m_sysconf) << endl;
        cerr << "## dirname(SYSCONF): " << dirname(m_sysconf) << endl;
        cerr << "## basename(/test/path/): " << basename("/test/path/") << endl;
        cerr << "## dirname(/test/path/): " << dirname("/test/path/") << endl;
        cerr << "## CanonicalizePath(../test/to/file/): " << CanonicalizePath("../test/to/file/") << endl;
        cerr << "## CanonicalizePath(/another/dir/../file): " << CanonicalizePath("/another/dir/../file") << endl;
        cerr << "------------" << endl;
#endif

        // register all standard options
        for (int i = 0; Standard_Options[i].Section != ""; i++)
        {
            list<Option_Info>::iterator iter = find(m_user_options.begin(), m_user_options.end(), Standard_Options[i]);

            // add this option if not already there
            if (iter == m_user_options.end())
                m_user_options.push_back(Standard_Options[i]);
        }

        // process system and user povray.conf
        process_povray_conf();
    }

    string UnixOptionsProcessor::GetTemporaryPath(void)
    {
        string path = QueryOptionString("general", "temppath");
        if (path.length() == 0)
        {
            struct stat s;
            path = "/tmp/";
            if (stat (path.c_str(), &s) == 0  &&  S_ISDIR (s.st_mode)  &&  (s.st_mode & S_IRWXU) == S_IRWXU)
                return path;
            path = unix_getcwd();
        }
        if (path[path.length()-1] != '/')
            path = path + "/";
        return path;
    }

    void UnixOptionsProcessor::PrintOptions(void)
    {
        // TODO -- GNU/Linux customs would be to print to stdout (among other differences).

        cerr << endl;
        cerr << "Platform specific command line options:" << endl;

        string section("");
        bool section_new = false;

        for (list<Option_Info>::iterator iter = m_user_options.begin(); iter != m_user_options.end(); iter++)
        {
            if ((*iter).Section != section)
            {
                section = (*iter).Section;
                section_new = true;
            }
            if ((*iter).CmdOption != "")
            {
                if (section_new)
                {
                    cerr << endl;
                    cerr << "  '" << section << "' options:" << endl << endl;
                    section_new = false;
                }
                cerr << "    " << boost::format("%1% %|32t|%2%") % (*iter).CmdOption % (*iter).Comment << endl;
            }
        }
        cerr << endl;
    }

    void UnixOptionsProcessor::Register(const Option_Info options[])
    {
        for (int i = 0; options[i].Section != ""; i++)
        {
            list<Option_Info>::iterator iter = find(m_user_options.begin(), m_user_options.end(), options[i]);

            // add this option if not already there
            if (iter == m_user_options.end())
                m_user_options.push_back(options[i]);
        }
    }

    void UnixOptionsProcessor::QueryOption(Option_Info &option)
    {
        list<Option_Info>::iterator iter = find(m_user_options.begin(), m_user_options.end(), option);

        if (iter != m_user_options.end())
            option.Value = (*iter).Value;
        else
            option.Value = "";
    }

    string UnixOptionsProcessor::QueryOptionString(const string &section, const string &name)
    {
        Option_Info opt(section, name);
        QueryOption(opt);
        return opt.Value;
    }

    int UnixOptionsProcessor::QueryOptionInt(const string &section, const string &name, const int dflt)
    {
        int res;
        try
        {
            res = boost::lexical_cast<int>(QueryOptionString(section, name));
        }
        catch(boost::bad_lexical_cast &)
        {
            res = dflt;
        }
        return res;
    }

    float UnixOptionsProcessor::QueryOptionFloat(const string &section, const string &name, const float dflt)
    {
        float res;
        try
        {
            res = boost::lexical_cast<float>(QueryOptionString(section, name));
        }
        catch(boost::bad_lexical_cast &)
        {
            res = dflt;
        }
        return res;
    }

    bool UnixOptionsProcessor::isOptionSet(const Option_Info &option)
    {
        list<Option_Info>::iterator iter = find(m_user_options.begin(), m_user_options.end(), option);

        if (iter != m_user_options.end())
        {
            if (!(*iter).has_param && ((*iter).Value == ""))
                return true;
            string val = (*iter).Value;
            boost::to_lower(val);
            if (val == "yes" || val == "on" || val == "true" || val == "1")
                return true;
        }

        return false;
    }

    bool UnixOptionsProcessor::isOptionSet(const string &section, const string &name)
    {
        for (list<Option_Info>::iterator iter = m_user_options.begin(); iter != m_user_options.end(); iter++)
        {
            if (((*iter).Section == section) && ((*iter).Name == name))
                return isOptionSet(*iter);
        }
        return false;
    }

    void UnixOptionsProcessor::ProcessOptions(int *argc, char **argv[])
    {
        // add custom configuration options found in povray.conf files
        for (list<Conf_Option>::iterator iter_c = m_custom_conf_options.begin(); iter_c != m_custom_conf_options.end(); iter_c++)
        {
            Option_Info new_opt((*iter_c).Section, (*iter_c).Name, (*iter_c).Value, ((*iter_c).Value != ""), "", "");

            list<Option_Info>::iterator iter = find(m_user_options.begin(), m_user_options.end(), new_opt);
            if (iter == m_user_options.end())
                m_user_options.push_back(new_opt);
            else
            {
                (*iter).Value = (*iter_c).Value;
                (*iter).Source = "povray.conf";
            }
        }

        m_user_options.sort();

#ifdef UNIX_DEBUG
        cerr << "OPTIONS (" << m_user_options.size() << ")" << endl;
#endif

        // check command line options and environment variables of all registered options
        // this overrides povray.conf settings
        for (list<Option_Info>::iterator iter = m_user_options.begin(); iter != m_user_options.end(); iter++)
        {
            // in ascending order of priority:
            // environment variables:
            if ((*iter).EnvVariable != "")
            {
                char *tmp = std::getenv((*iter).EnvVariable.c_str());
                if (tmp) // variable defined?
                {
                    (*iter).Value = tmp;
                    (*iter).Source = "environment variable " + (*iter).EnvVariable;
                }
            }

            // command line options:
            // based on v3.6 XWIN_init_povray()
            if ((*iter).CmdOption != "")
            {
                // The options found are taken out of a copy of the command line, made once and handed back
                // in place of the caller's argv. The copy is owned here and freed by the destructor.
                if (*argv != m_argv_copy)
                {
                    int oargc = *argc;
                    char **oargv = *argv;

                    free_argv_copy();
                    m_argv_copy = (char **)malloc((oargc + 1) * sizeof(char *));
                    for (int i = 0; i < oargc; i++)
                    {
                        m_argv_copy[i] = (char *)malloc(strlen(oargv[i]) + 1);
                        strcpy(m_argv_copy[i], oargv[i]);
                    }
                    m_argv_copy[oargc] = nullptr;
                    *argv = m_argv_copy;
                }

                int nargc = *argc;
                char **nargv = *argv;

                std::vector<string> CmdVariations;
                boost::split(CmdVariations, (*iter).CmdOption, boost::is_any_of("|"));

                for (std::vector<string>::iterator iter_c = CmdVariations.begin(); iter_c != CmdVariations.end(); iter_c++)
                {
                    for (int i = 1; i < nargc;)
                    {
                        // an option taking a parameter may also be given as `--option=parameter`
                        string arg(nargv[i]);
                        if ((*iter).has_param && (arg.size() > iter_c->size()) &&
                            (arg.compare(0, iter_c->size(), *iter_c) == 0) && (arg[iter_c->size()] == '='))
                        {
                            (*iter).Value = arg.substr(iter_c->size() + 1);
                            (*iter).Source = "command line";
                            remove_arg(&nargc, nargv, i);
                        }
                        else if (arg == (*iter_c))
                        {
                            (*iter).Source = "command line";
                            if ((*iter).has_param)
                            {
                                int j = i + 1;
                                if (j < nargc && nargv[j] != nullptr)
                                {
                                    (*iter).Value = nargv[j];
                                    remove_arg(&nargc, nargv, j);
                                }
                            }
                            else
                                (*iter).Value = "on";  // FIXME [nc]
                            remove_arg(&nargc, nargv, i);
                        }
                        else
                            i++;
                        if (nargv[i] == nullptr)
                            break;
                    }
                }

                *argv = nargv;
                *argc = nargc;
            }

#ifdef UNIX_DEBUG
            cerr << "  " << (*iter).Name << " = " << (*iter).Value << "(" << (*iter).CmdOption << ", " << (*iter).EnvVariable << ")" << endl;
#endif
        }
    }

    UnixOptionsProcessor::~UnixOptionsProcessor()
    {
        free_argv_copy();
    }

    // frees the copy of the command line made by ProcessOptions(), what is left of it
    void UnixOptionsProcessor::free_argv_copy(void)
    {
        if (m_argv_copy == nullptr)
            return;
        for (char **arg = m_argv_copy; *arg != nullptr; arg++)
            free(*arg);
        free(m_argv_copy);
        m_argv_copy = nullptr;
    }

    // based on 3.x RemoveArgs() by Andreas Dilger
    void UnixOptionsProcessor::remove_arg(int *argc, char *argv[], int index)
    {
        if (index >= *argc || index == 0)
            return;

        if (argv[index] != nullptr)
            free(argv[index]);

        for (; index < *argc; index++)
            argv[index] = argv[index + 1];

        (*argc)--;
    }

    // based on v3.6 UNIX_getcwd()
    string UnixOptionsProcessor::unix_getcwd(void)
    {
#ifdef HAVE_GETCWD
        size_t len;

        len = 256;  // default buffer size
        char *tmp = new char[len];

        while (getcwd(tmp, len) == nullptr)
        {
            const int error = errno;
            delete[] tmp;
            if (error != ERANGE)  // not a matter of the buffer: the directory has been deleted, or may not be read
                return "./";
            len *= 2;  // double buffer size and try again
            tmp = new char[len];
        }
#else
        string tmp = std::getenv("PWD");  // must not be `nullptr`; checked by configure
        if(tmp.length() == 0)        // run-time checks are safer anyway
        {
            // TODO: correct error handling
            char *errormsg =
                "Cannot determine the current working directory.\n"
                "Check that the PWD environment variable does exist and is valid.\n";
            if(no_error_call)
            {
                fprintf(stderr, "%s: %s\n", PACKAGE, errormsg);
                std::exit(EXIT_FAILURE);
            }
            else
                Error("%s", errormsg);
        }
#endif

        string s = tmp + string("/");  // add final slash

#ifdef HAVE_GETCWD
        delete[] tmp;
#endif

        return s;
    }

    // based on v3.6 unix_basename()
    string UnixOptionsProcessor::basename(const string &path)
    {
        if(path.length() < 2) // less than two characters
            return path;

        string s = path;
        if (s[s.length()-1] == '/')
            s.erase(s.length()-1);
        string::size_type pos = s.rfind('/');
        if (pos == 0)
            return s;
        s.erase(0, pos+1);
        return s;
    }

    // based on v3.6 unix_dirname()
    string UnixOptionsProcessor::dirname(const string &path)
    {
        if(path.length() < 2)  // less than two characters
            return string("");

        string s = path;
        if (s[s.length()-1] == '/')
            s.erase(s.length()-1);
        string::size_type pos = s.rfind('/');
        if (pos == 0)
            return string("");
        s.erase(pos);
        return s;
    }

    // based on v3.6 unix_readlink()
    string UnixOptionsProcessor::unix_readlink(const string &path)
    {
#ifdef HAVE_READLINK
        char   *tmp;
        size_t  len;
        int     status;

        len = 256;  // default buffer size
        tmp = new char[len];  // init with '\0'

        while(true)
        {
            status = readlink(path.c_str(), tmp, len-1);  // without terminating '\0'
            if(status < 0)  // an error occured, return empty string
            {
                delete[] tmp;
                return string("");
            }
            else if(status == len-1)  // the buffer is probably too small
            {
                delete[] tmp;
                len *= 2;  // double buffer size and try again
                tmp = new char[len];
            }
            else  // all right, let's go further
                break;
        }
        // add C string terminator
        tmp[status] = '\0';

        // do we have an absolute path ?
        if(tmp[0] != '/')  // no; concatenate symlink to the path dirname
        {
            string s = dirname(path) + "/" + tmp;
            delete[] tmp;
            return s;
        }
        else  // yes; just resize buffer
        {
            string s = tmp;
            delete[] tmp;
            return s;
        }
#else
        return string("");
#endif
    }

    const char *UnixOptionsProcessor::GetInstallDir()
    {
        return POVLIBDIR;
    }

    // based on v3.6 UNIX_canonicalize_path()
    string UnixOptionsProcessor::CanonicalizePath(const string &path)
    {
        int   i;
        struct subst final { const char *match, *replace; };
        const subst strings[] = {  // beware: order does matter
            { "%INSTALLDIR%", POVLIBDIR },
            { "%HOME%", m_home.c_str() },
            { "//", "/" },
            { "/./", "/" },
            { nullptr, nullptr }  // sentinel
        };

        // nothing to canonicalize; return an empty string
        if(path.length() == 0)
            return string("");

#ifdef UNIX_DEBUG
        cerr << "  CANONICALIZE '" << path << "'" << endl;
#endif

        string s = path;

        // substitute all occurences of 'match' by 'replace'
        i = 0;
        while(strings[i].match)
        {
            boost::replace_all(s, strings[i].match, strings[i].replace);
            ++i;
#ifdef UNIX_DEBUG
            cerr << "    su: " << s << endl;
#endif
        }

        // substitute the current working dir to the first "./"
        // or add the cwd to the first directory or "../"
        if (boost::starts_with(s, "./"))
        {
            s.erase(0, 2);
            s.insert(0, unix_getcwd());
        }
        else if(s[0] != '/' || boost::starts_with(s, "../"))
        {
            s.insert(0, unix_getcwd());
        }

        // iteratively translate all symlinks in the path (dirname and basename)
#ifdef HAVE_READLINK
        int links = 0;
        i = 0;
        if(s[i] == '/')
            ++i;
        do
        {
            while(i < s.length() && s[i] != '/')
                ++i;
            string tmp1 = s.substr(0, i);
            string tmp2 = s.substr(i, s.length()-i);
            string tmp3 = unix_readlink(tmp1);
            if (tmp3.length() > 0)
            {
                // a link can lead back to itself; the system gives up after about as many, too
                if (++links > 40)
                    return string("");
#ifdef UNIX_DEBUG
                cerr << "    ln: " << tmp1 << " -> " << tmp3 << endl;
                cerr << "  " << tmp3 << tmp2 << endl;
#endif
                s = tmp3 + tmp2;
                i = 0;  // start again from beginning
                if(s[i] == '/')
                    ++i;
            }
            else
            {
#ifdef UNIX_DEBUG
                cerr << "    ln: " << tmp1 << endl;
#endif
                ++i;
            }
        } while(i < s.length());
#endif  // HAVE_READLINK

        // substitute all occurences of "dir/.." by ""
        string tmp = s;
        string::size_type pos = s.find("/..");
        while (pos != string::npos)
        {
            string::size_type pos2 = s.rfind('/', pos-1);
            s.erase(pos2+1, pos-pos2+3);
#ifdef UNIX_DEBUG
            cerr << "    su: " << s << endl;
#endif
            pos = s.find("/..", pos+3);
        }

        // remove the last "/." if any
        if (boost::ends_with(s, "/."))
        {
            s.erase(s.length()-3);
#ifdef UNIX_DEBUG
            cerr << "    su: " << s << endl;
#endif
        }

        return s;
    }

    // based on v3.6 pre_process_conf_line()
    string UnixOptionsProcessor::pre_process_conf_line(const string &input)
    {
        string s = boost::trim_copy(input);

        // find comment mark
        string::size_type pos = s.find(";");
        if (pos != string::npos)
        {
            s.erase(pos);
            boost::trim(s);
        }

        return s;
    }

    // based on v3.6 add_permitted_path()
    void UnixOptionsProcessor::add_permitted_path(list<UnixPath> &paths, const string &input, const string &conf_name, unsigned long line_number)
    {
        char quote = 0;
        bool descend = false;
        bool writable = false;

        // read or read+write entry
        if (boost::starts_with(input, "read"))
        {
            int spos = 4;
            // we have a read+write path
            if (boost::starts_with(input, "read+write"))
            {
                writable = true;
                spos = 10;
            }
            // sub-directory search
            if (input[spos] == '*')
                descend = true;

            string::size_type pos = input.find('=');  // find equal sign
            if (pos != string::npos)  // equal sign found
            {
                int i = 0;
                string s = input.substr(pos+1, input.length()-pos-1);
                boost::trim(s);

                if(s[i] == '"' || s[i] == '\'')
                {
                    quote = s[i];  // store and skip quote
                    ++i;
                }
                int begin = i;
                while(i < s.length())  // find next space caracter or closing quote
                {
                    if(s[i] == quote  ||  (!quote  &&  isspace((int) s[i])))
                        break;
                    ++i;
                }
                if(quote  &&  s[i] != quote)  // no closing quote
                    fprintf(stderr,
                        "%s: %s: %lu: ignored entry: missing closing %c quote\n",
                        PACKAGE, conf_name.c_str(), line_number, quote
                    );
                else if(i-begin)  // store given directory
                {
                    // `~/` and `~name/` stand for a home folder, as in an INI file. There are no other variables
                    // here than the two of CanonicalizePath(): a user could widen the paths by setting one.
                    const std::string::size_type slash = s.find('/', begin);
                    if((s[begin] == '~') && (slash != std::string::npos) && (slash < std::string::size_type(i)))
                    {
                        const std::string user(s, begin + 1, slash - begin - 1);
                        std::string home;
                        if(!m_Session->GetHomeFolder(user, home))
                        {
                            fprintf(stderr,
                                "%s: %s: %lu: ignored entry: no home folder is known for '%s'\n",
                                PACKAGE, conf_name.c_str(), line_number, s.substr(begin, slash - begin).c_str()
                            );
                            return;
                        }
                        s.replace(begin, slash - begin, home);
                        i += int(home.length()) - int(slash - begin);
                    }
                    string directory = s.substr(begin, i-begin) + "/";
                    s = CanonicalizePath(directory);
                    if(s.empty())
                    {
                        fprintf(stderr,
                            "%s: %s: %lu: ignored entry: too many symbolic links in '%s'\n",
                            PACKAGE, conf_name.c_str(), line_number, directory.c_str()
                        );
                        return;
                    }

#ifdef UNIX_DEBUG
                    cerr << "PERMITTED ADD '" << s << "'" << endl;
#endif
                    paths.push_back(UnixPath(s, descend, writable));
                }
                else  // nothing found after the equal sign
                    fprintf(stderr,
                        "%s: %s: %lu: ignored entry: missing directory\n",
                        PACKAGE, conf_name.c_str(), line_number
                    );
            }
            else  // equal sign not found
                fprintf(stderr,
                    "%s: %s: %lu: ignored entry: missing equal sign\n",
                    PACKAGE, conf_name.c_str(), line_number
                );
        }
        // unknown entry
        else if(input.length() > 0)
            fprintf(stderr,
                "%s: %s: %lu: unknown '%s' setting\n",
                PACKAGE, conf_name.c_str(), line_number, input.c_str()
            );
    }

    // based on v3.6 unix_parse_conf_file()
    void UnixOptionsProcessor::parse_conf_file(std::istream &Stream, const string &conf_name, bool user_mode)
    {
        list<UnixPath> paths;
        string line;
        string Custom_Section;
        unsigned long   line_number;
        bool            user_file_io_rejected;
        FileIO          file_io;
        bool            file_io_is_set;
        ShellOut        shellout;
        bool            shellout_is_set;
        short           i;

        typedef enum { NONE, FILE_IO, SHELLOUT, PERMITTED_PATHS, SETTINGS_FILES, UNKNOWN } SectionVal;
        SectionVal section;
        struct Section final { const char *label; const SectionVal value; };
        const Section sections[] =
        {
            { ""                   , NONE            },  // init
            { "[File I/O Security]", FILE_IO         },
            { "[Shellout Security]", SHELLOUT        },
            { "[Permitted Paths]"  , PERMITTED_PATHS },
            { "[Settings Files]"   , SETTINGS_FILES  },
            { nullptr              , UNKNOWN         }   // sentinel
        };

        struct IOSettings final { const char *label; const FileIO value; };
        const IOSettings io_settings[] =
        {
            { ""          , IO_UNSET      },
            { "none"      , IO_NONE       },
            { "read-only" , IO_READONLY   },
            { "restricted", IO_RESTRICTED },
            { nullptr     , IO_UNKNOWN    }
        };

        struct SHLSettings final { const char *label; const ShellOut value; };
        const SHLSettings shl_settings[] =
        {
            { ""         , SHL_UNSET     },
            { "allowed"  , SHL_ALLOWED   },
            { "forbidden", SHL_FORBIDDEN },
            { nullptr    , SHL_UNKNOWN   }
        };

        // inits
        line_number = 0;
        user_file_io_rejected = false;
        file_io_is_set = shellout_is_set = false;
        section = NONE;
        file_io = IO_UNSET;
        shellout = SHL_UNSET;
        const bool system_protects_settings = user_mode && (m_settings_access == SET_PROTECTED);

#ifdef UNIX_DEBUG
        cerr << "PARSE CONF '" << conf_name << "'" << endl;
#endif

        // Since the file format allows to read permitted paths before
        // setting [File I/O Security], the paths must be stored in a local
        // list which will be used only when the user setting for file I/O
        // is accepted.
        if(!user_mode)
            paths = m_permitted_paths;

        // (this includes a last line that ends with the file, after which the stream is no longer "good")
        while(std::getline(Stream, line))
        {
            // preprocess line
            line = pre_process_conf_line(line);
            ++line_number;

            // skip empty line
            if(line.length() == 0)
                continue;

            // check section
            if(line[0] == '[')  // new section
            {
                Custom_Section = "";
                // search section
                for(i = 1; sections[i].label; ++i)
                    if(boost::starts_with(line, sections[i].label))
                        break;

                section = sections[i].value;

                // unknown section
                if(section == UNKNOWN)
                {
                    Custom_Section = boost::to_lower_copy(line);
                    Custom_Section.erase(0,1);
                    string::size_type end = Custom_Section.find(']');
                    if(end != string::npos)
                        Custom_Section.erase(end);
                    else
                        fprintf(stderr,
                            "%s: %s: %lu: section header '%s' lacks the closing ']'\n",
                            PACKAGE, conf_name.c_str(), line_number, line.c_str()
                        );
                }
            }  // check section

            // process custom sections
            else if (Custom_Section.length() != 0)
            {
                // split at '='
                string::size_type pos = line.find('=');
                string option_name;
                string option_val;
                if (pos == string::npos)
                {
                    option_name = boost::to_lower_copy(line);
                    option_val = "";
                }
                else
                {
                    option_name = boost::to_lower_copy(line.substr(0, pos));
                    option_val = line.substr(pos+1, line.length()-pos-1);
                    boost::trim(option_name);
                    boost::trim(option_val);
                }
#ifdef UNIX_DEBUG
                cerr << "CUSTOM OPTION:" << endl;
                cerr << " Section: " << Custom_Section << endl;
                cerr << " Name: " << option_name << endl;
                cerr << " Value: " << option_val << endl;
#endif
                m_custom_conf_options.push_back(Conf_Option(Custom_Section, option_name, option_val));
                note_conf_setting(conf_name, "[" + Custom_Section + "] " + line);
            }

            // file I/O security
            else if(section == FILE_IO)
            {
                // search setting
                for(i = 0; io_settings[i].label; ++i)
                    if(line != string(io_settings[i].label))
                        break;
                file_io = io_settings[i].value;
                note_conf_setting(conf_name, "File I/O Security = " + line, "not enforced in this version");

                // multiple settings were found
                if(file_io_is_set)
                    fprintf(stderr,
                        "%s: %s: %lu: multiple settings for %s\n",
                        PACKAGE, conf_name.c_str(), line_number, sections[section].label
                    );
                if(file_io != IO_UNSET)
                    file_io_is_set = true;

                // unknown setting
                if(file_io == IO_UNKNOWN)
                {
                    fprintf(stderr,
                        "%s: %s: %lu: unknown '%s' setting for %s: ",
                        PACKAGE, conf_name.c_str(), line_number, line.c_str(), sections[section].label
                    );
                    if(user_mode)
                    {
                        fprintf(stderr,
                            "using system setting '%s'\n",
                            io_settings[m_file_io].label
                        );
                        file_io = m_file_io;
                        user_file_io_rejected = true;  // won't account for the user paths
                    }
                    else
                    {
                        fprintf(stderr, "I/O restrictions are disabled\n");
                        file_io = IO_NONE;
                    }
                }

                // user setting not allowed
                if(user_mode  &&  file_io < m_file_io)
                {
                    fprintf(stderr,
                        "%s: %s: %lu: "
                        "the user setting '%s' for %s is less restrictive than "
                        "the system setting '%s' in '%s': using system setting\n",
                        PACKAGE, conf_name.c_str(), line_number,
                        io_settings[  file_io].label, sections[section].label,
                        io_settings[m_file_io].label, m_conf.c_str()
                    );
                    file_io = m_file_io;
                    user_file_io_rejected = true;  // won't account for the user paths
                }

                m_file_io = file_io;
            }  // file I/O security

            // shellout security
            else if(section == SHELLOUT)
            {
                // search setting
                for(i = 0; shl_settings[i].label; ++i)
                    if(line == string(shl_settings[i].label))
                        break;
                shellout = shl_settings[i].value;
                note_conf_setting(conf_name, "Shellout Security = " + line,
                                  (shellout == SHL_UNKNOWN) ? "not a known setting" :
                                  (user_mode && (m_shellout == SHL_FORBIDDEN) && (shellout != SHL_FORBIDDEN)) ? "refused: the file above forbids it" : "");

                // multiple settings were found
                if(shellout_is_set)
                    fprintf(stderr,
                        "%s: %s: %lu: multiple settings for %s\n",
                        PACKAGE, conf_name.c_str(), line_number, sections[section].label
                    );
                if(shellout != SHL_UNSET)
                    shellout_is_set = true;

                // unknown setting
                if(shellout == SHL_UNKNOWN)
                {
                    fprintf(stderr,
                        "%s: %s: %lu: unknown '%s' setting for %s: ",
                        PACKAGE, conf_name.c_str(), line_number, line.c_str(), sections[section].label
                    );
                    if(user_mode)
                    {
                        fprintf(stderr,
                            "using system setting '%s'\n",
                            shl_settings[m_shellout].label
                        );
                        shellout = m_shellout;
                    }
                    else
                    {
                        fprintf(stderr, "shellout security is disabled\n");
                        shellout = SHL_ALLOWED;
                    }
                }

                // user setting not allowed
                if(user_mode
                     && m_shellout == SHL_FORBIDDEN
                     && m_shellout != shellout)
                {
                    fprintf(stderr,
                        "%s: %s: %lu: "
                        "the user setting '%s' for %s is less restrictive than "
                        "the system '%s' setting in '%s': using system setting\n",
                        PACKAGE, conf_name.c_str(), line_number,
                        shl_settings[  shellout].label, sections[section].label,
                        shl_settings[m_shellout].label, m_conf.c_str()
                    );
                    shellout = m_shellout;
                }

                m_shellout = shellout;
                gShelloutsPermittedFixThis = shellout == SHL_ALLOWED;
            }  // shellout security

            // whether POV-Ray may write to settings files
            else if(section == SETTINGS_FILES)
            {
                note_conf_setting(conf_name, "Settings Files = " + line,
                                  ((line != "protected") && (line != "writable")) ? "not a known setting" :
                                  ((line == "writable") && system_protects_settings) ? "refused: the file above protects them" : "");

                if(line == "protected")
                    m_settings_access = SET_PROTECTED;
                else if(line == "writable")
                {
                    if(system_protects_settings)
                        fprintf(stderr,
                            "%s: %s: %lu: "
                            "the user setting '%s' for %s is less restrictive than "
                            "the system setting in '%s': using system setting\n",
                            PACKAGE, conf_name.c_str(), line_number,
                            line.c_str(), sections[section].label, m_conf.c_str()
                        );
                    else
                        m_settings_access = SET_WRITABLE;
                }
                else
                    fprintf(stderr,
                        "%s: %s: %lu: unknown '%s' setting for %s: ignored\n",
                        PACKAGE, conf_name.c_str(), line_number, line.c_str(), sections[section].label
                    );
            }

            // permitted paths
            else if(section == PERMITTED_PATHS)
            {
                note_conf_setting(conf_name, "Permitted Paths: " + line, "not enforced in this version");
                add_permitted_path(paths, line, conf_name, line_number);
            }

        }  // Read file loop end

        // Only in case of the badbit we can assume that some lower
        // level system API function has set errno. Then, perror() can be
        // used safely.
        if(Stream.bad())
        {
            fprintf(stderr, "%s: error while reading/opening config file ", PACKAGE);
            perror(conf_name.c_str());
        }

#ifdef UNIX_DEBUG
        fprintf(stderr,
            "I/O RESTRICTIONS\n"
            "  file_io  = %d\tconfig->file_io  = %d\n"
            "  shellout = %d\tconfig->shellout = %d\n",
            file_io, m_file_io,
            shellout, m_shellout
        );
#endif

        // assign user settings and paths
        if(user_mode)
        {
            if(user_file_io_rejected)
            {
                fprintf(stderr,
                    "%s: %s: user permitted paths are ignored: using system paths\n",
                    PACKAGE, conf_name.c_str()
                );
            }
            else
            {
                m_permitted_paths = paths;  // assign new paths
            }
        }
    }

    // based on v3.6 unix_process_povray_conf()
    void UnixOptionsProcessor::process_povray_conf(void)
    {
        m_Session->ClearPaths();
        m_Session->AddExcludedPath(string(POVCONFDIR));
        if (m_user_dir.length() != 0)
            m_Session->AddExcludedPath(m_user_dir);

        // read system configuration file
        std::string reason;
        if(m_sysconf.length() != 0)
        {
            const SettingsFileState state = settings_file_state(m_sysconf, reason);
            if (state == SETFILE_USABLE)
            {
                std::ifstream stream ( m_sysconf.c_str() );
                parse_conf_file(stream, m_sysconf, false);
                m_conf = m_sysconf;
                m_Session->AddSettingsFile(m_sysconf, true);
            }
            else if (state == SETFILE_MISSING)
                fprintf(stderr, "%s: cannot open the system configuration file %s: %s\n", PACKAGE, m_sysconf.c_str(), reason.c_str());
            else
                m_conf_error = "cannot read the system configuration file " + m_sysconf + ": " + reason;
        }

        // read user configuration file
        if(m_userconf.length() != 0)
        {
            const SettingsFileState state = settings_file_state(m_userconf, reason);
            if (state == SETFILE_USABLE)
            {
                std::ifstream stream ( m_userconf.c_str() );
                parse_conf_file(stream, m_userconf, true);
                m_conf = m_userconf;
                m_Session->AddSettingsFile(m_userconf, true);
            }
            else if (state == SETFILE_UNUSABLE)
            {
                if (m_conf_error.empty())
                    m_conf_error = "cannot read the user configuration file " + m_userconf + ": " + reason;
            }
            else if (only_old_user_settings())
                fprintf(stderr, "%s: there are no settings in %s; this beta version does not use those in %s/." PACKAGE "/" VERSION_BASE "\n",
                        PACKAGE, m_user_dir.c_str(), m_home.c_str());
            else
                fprintf(stderr, "%s: cannot open the user configuration file %s: %s\n", PACKAGE, m_userconf.c_str(), reason.c_str());
        }

        m_Session->ProtectSettingsFiles(m_settings_access != SET_WRITABLE);

        // no file was read, disable I/O restrictions
        if(m_conf.length() == 0)
        {
            if (m_conf_error.empty())
                fprintf(stderr, "%s: I/O restrictions are disabled\n", PACKAGE);
        }

        // if no paths specified, at least include POVLIBDIR and POVCONFDIR
        else if(m_permitted_paths.empty())
        {
            m_permitted_paths.push_back(UnixPath(string(POVLIBDIR "/"), true, false));   // read*
            m_permitted_paths.push_back(UnixPath(string(POVCONFDIR "/"), false, false)); // read
        }

#ifdef UNIX_DEBUG
        cerr << "PERMITTED PATHS" << endl;
#endif

        for(list<UnixPath>::iterator iter = m_permitted_paths.begin(); iter != m_permitted_paths.end(); iter++)
        {
            m_Session->AddReadPath(iter->str, iter->descend);
#ifdef UNIX_DEBUG
            fprintf(stderr,
                "  %s%s = \"%s\"\n",
                iter->writable ? "WRITE" : "READ", iter->descend ? "*" : "", iter->str.c_str()
            );
#endif
        }
    }

    // Whether the user has settings in the folder of the final release, but none in the one a beta uses.
    bool UnixOptionsProcessor::only_old_user_settings(void)
    {
        const string old_dir = m_home + "/." PACKAGE "/" VERSION_BASE;

        if ((m_home.length() == 0) || (old_dir == m_user_dir))
            return false;
        if (file_exist(m_userconf) || file_exist(m_userini))
            return false;
        return file_exist(old_dir + "/povray.conf") || file_exist(old_dir + "/povray.ini");
    }

    bool UnixOptionsProcessor::file_exist(const string &name)
    {
        FILE *file = fopen(name.c_str(), "r");

        if (file != nullptr)
            fclose(file);
        else
            return false;

        return true;
    }

    UnixOptionsProcessor::SettingsFileState UnixOptionsProcessor::settings_file_state(const std::string &name, std::string &reason, bool ini)
    {
        struct stat info;

        reason.clear();
        if (stat(name.c_str(), &info) != 0)
        {
            const int error = errno;
            reason = std::strerror(error);
            if ((error == ENOENT) || (error == ENOTDIR))
            {
                // a link that leads nowhere is there, and whoever made it expects the settings to be used
                if (lstat(name.c_str(), &info) != 0)
                    return SETFILE_MISSING;
                reason = "it is a link to a file that does not exist";
                return SETFILE_UNUSABLE;
            }
            return (error == EACCES) ? SETFILE_HIDDEN : SETFILE_UNUSABLE;
        }
        if (S_ISDIR(info.st_mode))
        {
            reason = std::strerror(EISDIR);
            return SETFILE_UNUSABLE;
        }
        // (the code that reads INI files has to know their length, and would take this for an empty one)
        if (ini && (S_ISFIFO(info.st_mode) || S_ISSOCK(info.st_mode)))
        {
            reason = "it is a pipe, not a file";
            return SETFILE_UNUSABLE;
        }
        // (opening a pipe only to close it again would disturb it)
        if (S_ISREG(info.st_mode))
        {
            const int file = open(name.c_str(), O_RDONLY);
            if (file < 0)
            {
                reason = std::strerror(errno);
                return SETFILE_UNUSABLE;
            }
            close(file);
        }
        return SETFILE_USABLE;
    }

    // Whether to read a povray.ini file. If it is there but cannot be used, says so and sets `error`.
    bool UnixOptionsProcessor::settings_file_wanted(const std::string &name, bool system_wide, bool &error)
    {
        std::string reason;

        switch (settings_file_state(name, reason, true))
        {
            case SETFILE_USABLE:
                return true;

            case SETFILE_MISSING:
                return false;

            case SETFILE_HIDDEN:
                if (!system_wide)
                {
                    // such as when a service is started with the home folder of another user
                    fprintf(stderr, "%s: going on without %s, which may or may not exist: %s\n", PACKAGE, name.c_str(), reason.c_str());
                    return false;
                }
                break;

            case SETFILE_UNUSABLE:
                break;
        }

        fprintf(stderr, "%s: cannot read the settings file %s: %s\n", PACKAGE, name.c_str(), reason.c_str());
        error = true;
        return false;
    }

    std::string UnixOptionsProcessor::settings_file_identity(const std::string &name)
    {
        struct stat info;

        if (stat(name.c_str(), &info) != 0)
            return name;
        return std::to_string((unsigned long long)(info.st_dev)) + ":" + std::to_string((unsigned long long)(info.st_ino));
    }

    // based on v3.6 unix_process_povray_ini()
    bool UnixOptionsProcessor::Process_povray_ini(vfeRenderOptions &opts)
    {
        m_Session->ListSettingsFiles(true);

        // a povray.conf that cannot be read may hold restrictions
        if (!m_conf_error.empty())
        {
            fprintf(stderr, "%s: %s\n", PACKAGE, m_conf_error.c_str());
            return false;
        }

        // the file named by POVINI is used alone; set to nothing, it counts as not set
        const char *povini = std::getenv("POVINI");
        if ((povini != nullptr) && (*povini != '\0'))
        {
            std::string reason;
            if (settings_file_state(povini, reason, true) != SETFILE_USABLE)
            {
                fprintf(stderr, "%s: cannot read the file named by the environment variable POVINI, %s: %s\n", PACKAGE, povini, reason.c_str());
                return false;
            }
            opts.AddSettingsINI(povini);
            return true;
        }

        // every file found is read, so that a later one need only have the settings that differ
        std::vector<std::string> files;
        bool error = false;

        if (settings_file_wanted(m_sysini, true, error))
            files.push_back(m_sysini);
        if (!error && !m_userini.empty() && settings_file_wanted(m_userini, false, error))
            files.push_back(m_userini);
        if (!error && settings_file_wanted("./povray.ini", false, error))
            files.push_back("./povray.ini");

        // the system file of old versions, as a last resort
        if (!error && files.empty() && settings_file_wanted(m_sysini_old, true, error))
            files.push_back(m_sysini_old);

        if (error)
            return false;

        for (std::vector<std::string>::size_type i = 0; i < files.size(); i++)
        {
            // one file by two names, such as in the current directory and the personal one, is read once, the last time
            bool again = false;
            for (std::vector<std::string>::size_type j = i + 1; j < files.size(); j++)
                again = again || (settings_file_identity(files[i]) == settings_file_identity(files[j]));
            if (!again)
                opts.AddSettingsINI(files[i]);
        }

        if (files.empty())
        {
            // the personal file of version 3.5 and earlier
            if (!m_userini.empty() && file_exist(m_home + "/.povrayrc"))
                fprintf(stderr, "%s: %s/.povrayrc is no longer read; the file for your settings is %s\n", PACKAGE, m_home.c_str(), m_userini.c_str());

            // warn that no INI file was found and add minimal library_path setting
            fprintf(stderr, "%s: cannot open an INI file, adding default library path\n", PACKAGE);
            opts.AddLibraryPath(std::string(POVLIBDIR "/include"));
            m_default_library_path = true;
        }
        return true;
    }

    void UnixOptionsProcessor::note_conf_setting(const std::string &conf_name, const std::string &setting, const std::string &remark)
    {
        ConfNote note;
        note.file = conf_name;
        note.setting = setting;
        note.remark = remark;
        m_conf_notes.push_back(note);
    }

    // prints one line, with the remark, if any, in a column of its own
    static void print_setting(POV_LONG line, const std::string &setting, const std::string &remark)
    {
        char number[32] = "";
        if (line > 0)
            snprintf(number, sizeof(number), "%5lld", (long long)line);
        if (remark.empty())
            printf("%5s  %s\n", number, setting.c_str());
        else
            printf("%5s  %-40s  (%s)\n", number, setting.c_str(), remark.c_str());
    }

    // what a setting replaces: the one of the same name, but a library path adds to the others
    static std::string setting_key(const ProcessOptions::OptionRecord &record, size_t index)
    {
        if ((record.keyword == "Library_Path") || (record.keyword == "Include_Ini"))
            return record.keyword + " " + std::to_string(index);
        if (record.keyword == "Declare")
            return record.keyword + " " + record.value.substr(0, record.value.find('='));
        return record.keyword;
    }

    void UnixOptionsProcessor::PrintEffectiveConfig(vfeRenderOptions &opts, bool complete)
    {
        const ProcessOptions::OptionRecords &records = m_Session->GetOptionRecords();
        const std::vector<std::string> *listed = m_Session->GetListedSettingsFiles();
        std::map<std::string, size_t> last;
        std::set<std::string> keywords;
        std::vector<std::string> files; // the INI files in the order in which they were read; the empty name is the command line

        for (size_t i = 0; i < records.size(); i++)
        {
            last[setting_key(records[i], i)] = i;
            keywords.insert(records[i].keyword);
        }

        // the files that hold the restrictions
        const std::string conf_files[] = { m_sysconf, m_userconf };
        for (const std::string &conf : conf_files)
        {
            if ((listed == nullptr) || (std::find(listed->begin(), listed->end(), conf) == listed->end()))
                continue;
            printf("%s\n", conf.c_str());
            bool any = false;
            for (const ConfNote &note : m_conf_notes)
            {
                if (note.file != conf)
                    continue;
                print_setting(0, note.setting, note.remark);
                any = true;
            }
            if (!any)
                printf("       (no settings)\n");
        }
        printf("In force\n");
        print_setting(0, std::string("Shell-out commands are ") + ((m_shellout == SHL_ALLOWED) ? "allowed" : "forbidden"), "");
        print_setting(0, std::string("Settings files are ") + ((m_settings_access == SET_WRITABLE) ? "writable" : "protected"), "");

        if (listed != nullptr)
        {
            for (const std::string &file : *listed)
                if ((file != m_sysconf) && (file != m_userconf) && (std::find(files.begin(), files.end(), file) == files.end()))
                    files.push_back(file);
        }
        files.push_back("");

        for (const std::string &file : files)
        {
            if (file.empty())
            {
                // library paths that come neither from a file nor from an option; see also main()
                const UCS2StringVector paths = opts.GetLibraryPaths();
                for (size_t i = 0; i < paths.size(); i++)
                {
                    printf("%s\n", (m_default_library_path && (i == 0)) ? "Built in, as there is no povray.ini" : "Environment variable POVINC");
                    print_setting(0, "Library_Path = \"" + UCS2toSysString(paths[i]) + "\"", "");
                }
            }

            printf("%s\n", file.empty() ? "Command line" : file.c_str());
            bool any = false;
            for (size_t i = 0; i < records.size(); i++)
            {
                if (records[i].file != file)
                    continue;
                any = true;

                std::string remark;
                const ProcessOptions::OptionRecord &winner = records[last[setting_key(records[i], i)]];
                if (&winner != &records[i])
                {
                    if (winner.file.empty())
                        remark = file.empty() ? "replaced by a later option" : "replaced by the command line";
                    else if (winner.file == file)
                        remark = "replaced in line " + std::to_string((long long)winner.line);
                    else
                        remark = "replaced by " + winner.file + ", line " + std::to_string((long long)winner.line);
                }
                print_setting(records[i].line, records[i].keyword + " = " + records[i].value, remark);
            }
            if (!any)
                printf("       (no settings)\n");
        }

        // options that only this platform has; those from povray.conf are shown above
        bool heading = false;
        for (const Option_Info &option : m_user_options)
        {
            if (option.Source.empty() || (option.Source == "povray.conf") || (option.Name == "print-effective-config"))
                continue;
            if (!heading)
                printf("Options of the Unix version\n");
            heading = true;
            print_setting(0, "[" + option.Section + "] " + option.Name + " = " + option.Value, option.Source);
        }

        if (complete)
        {
            printf("Library paths, in the order in which they are searched\n");
            bool any = false;
            POVMS_Object &options = opts.GetOptions();
            if (options.Exist(kPOVAttrib_LibraryPath))
            {
                POVMS_List paths;
                options.Get(kPOVAttrib_LibraryPath, paths);
                for (int i = 1; i <= paths.GetListSize(); i++)
                {
                    POVMS_Attribute path;
                    paths.GetNth(i, path);
                    printf("       %s\n", UCS2toSysString(path.GetUCS2String()).c_str());
                    any = true;
                }
            }
            if (!any)
                printf("       (none)\n");
        }

        printf("Not set, so built in\n");
        std::string text;
        for (const ProcessOptions::INI_Parser_Table *option = pov_frontend::RenderOptions_INI_Table; option->keyword != nullptr; option++)
        {
            // (no longer used, or a second spelling)
            if ((option->key == 0) || ((option->flags & kINIOptFlag_SuppressWrite) != 0) || (keywords.count(option->keyword) != 0))
                continue;
            if (text.size() + std::strlen(option->keyword) + 2 > 80)
            {
                printf("       %s\n", text.c_str());
                text.clear();
            }
            text += (text.empty() ? "" : " ") + std::string(option->keyword);
        }
        if (!text.empty())
            printf("       %s\n", text.c_str());
    }

#if 0
    // based on v3.6 unix_subdir()
    static bool UnixOptionsProcessor::file_in_permitted_paths (const string &Filename, bool write)
    {
        // NOTE: Filename must be already canonicalized

        // no filename nor paths
        if(Filename.length() == 0  ||  m_permitted_paths.empty())
            return false;

        // scan the list of paths
        for (list<UnixPath>::iterator iter = m_permitted_paths.begin(); iter != m_permitted_paths.end(); iter++)
        {
            if ((*iter).descend)  // allows sub-directories
            {
                if (!write || (*iter).writable)
                {
#ifdef UNIX_DEBUG
                    fprintf(stderr,
                        "  FILE '%s' <-> %s* '%s'\n",
                        Filename.c_str(), path->writable ? "WRITE" : "READ", (*iter).str.c_str()
                    );
#endif
                    if (boost::starts_with(Filename, (*iter).str))  // match found
                    {
#ifdef UNIX_DEBUG
                        fprintf(stderr, "  OK\n");
#endif
                        return true;
                    }
                }
            }
            else  // check for exact match with path->str (without last slash)
            {
                string dirname = dirname(Filename);
                string pathname = (*iter).str;
                pathname.erase(pathname.length()-1);
                if (!write || (*iter).writable)
                {
#ifdef UNIX_DEBUG
                    fprintf(stderr,
                        "  DIRNAME '%s' <-> %s '%s'\n",
                        dirname.c_str(), path->writable ? "WRITE" : "READ", pathname.c_str()
                    );
#endif
                    if(dirname == pathname)
                    {
#ifdef UNIX_DEBUG
                        fprintf(stderr, "  OK\n");
#endif
                        return true;
                    }
                }
            }
        }

#ifdef UNIX_DEBUG
        fprintf(stderr, "  BAD\n");
#endif

        return false;
    }
#endif

    bool UnixOptionsProcessor::isIORestrictionsEnabled(bool write)
    {
        if (IO_RESTRICTIONS_DISABLED)
            return false;
        if (!write &&  m_file_io < IO_RESTRICTED)
            return false;
        if(m_file_io < IO_READONLY)
            return false;
        return true;
    }

    void UnixOptionsProcessor::IORestrictionsError(const string &fnm, bool write, bool is_user_setting)
    {
        if (is_user_setting)
        {
            if (write)
                fprintf(stderr, "%s: writing to '%s' is not permitted; check the configuration in '%s'\n", PACKAGE, fnm.c_str(), m_conf.c_str());
            else
                fprintf(stderr, "%s: reading from '%s' is not permitted; check the configuration in '%s'\n", PACKAGE, fnm.c_str(), m_conf.c_str());
        }
        else
        {
            fprintf(stderr, "%s: writing to '%s' is not permitted\n", PACKAGE, fnm.c_str());
        }

    }

}
// end of namespace vfePlatform
