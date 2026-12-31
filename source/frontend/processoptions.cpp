//******************************************************************************
///
/// @file frontend/processoptions.cpp
///
/// This module contains the C++ interface for option processing.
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
//******************************************************************************

// Unit header file must be the first file included within POV-Ray *.cpp files (pulls in config)
#include "frontend/processoptions.h"

// C++ variants of C standard header files
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <memory>

// C++ standard header files
//  (none at the moment)

// POV-Ray header files (base module)
#include "base/fileinputoutput.h"
#include "base/platformbase.h"
#include "base/povassert.h"
#include "base/stringutilities.h"
#include "base/textstream.h"

// POV-Ray header files (core module)
//  (none at the moment)

// POV-Ray header files (POVMS module)
#include "povms/povmsid.h"

// POV-Ray header files (frontend module)
//  (none at the moment)

// this must be the last file included
#include "base/povdebug.h"

namespace pov_frontend
{

ProcessOptions::ProcessOptions(INI_Parser_Table *pit, Cmd_Parser_Table *pct)
{
    parse_ini_table = pit;
    parse_cmd_table = pct;
    option_records = nullptr;
    current_file = nullptr;
}

ProcessOptions::~ProcessOptions()
{
}

int ProcessOptions::ParseFile(const char *filespec, POVMSObjectPtr obj)
{
    ITextStream *file = nullptr;
    char *sectionname = nullptr;
    char *filename = nullptr;
    int err = kNoErr;

    // split the INI files specification into filename and optional section name
    err = Parse_INI_Specification(filespec, filename, sectionname);
    if(err == kNoErr)
    {
        file = OpenFileForRead(filename, obj);
        if (file == nullptr)
        {
            // all errors here are non-fatal, the calling code has to decide if an error is fatal
            ParseError("Cannot open INI file '%s'.", filename);
            err= kCannotOpenFileErr;
        }
    }

    if(err == kNoErr)
        err = Parse_INI_File(file, filename, sectionname, obj);

    if (filename != nullptr)
        delete[] filename;

    if (sectionname != nullptr)
        delete[] sectionname;

    if (file != nullptr)
        delete file;

    return err;
}

int ProcessOptions::ParseSettingsFile(const char *filename, POVMSObjectPtr obj)
{
    std::unique_ptr<ITextStream> file(OpenSettingsFile(filename));

    if (file == nullptr)
    {
        ParseError("Cannot open INI file '%s'.", filename);
        return kCannotOpenFileErr;
    }
    return Parse_INI_File(file.get(), filename, nullptr, obj);
}

int ProcessOptions::Parse_INI_File(ITextStream *file, const char *filename, const char *sectionname, POVMSObjectPtr obj)
{
    const char *currentsection = nullptr;
    int err = kNoErr;
    POVMSObjectPtr section = nullptr;
    int currentline = 1;
    ITextStream *includingfile = current_file;

    current_file = file;

    {
        int token = 0;
        bool foundsection = (sectionname == nullptr);

        // skip a UTF-8 signature (byte order mark), which some editors write at the start of the file
        ITextStream::FilePos startpos = file->tellg();
        if((file->getchar() != 0xEF) || (file->getchar() != 0xBB) || (file->getchar() != 0xBF))
            file->seekg(startpos);

        // apply options prior to any named section
        section = obj;

        // read the whole file to the end
        while((file->eof() == false) && (err == kNoErr))
        {
            currentline += Parse_INI_Skip_Space(file, true);

            token = file->getchar();

            // INI file section name
            if(token == '[')
            {
                // free old section name, if any
                if (currentsection != nullptr)
                    delete[] currentsection;

                // read until the section name end marker
                currentsection = Parse_INI_String(file, ']');

                // if the user specified a section name, compare the two and enable reading
                if ((sectionname != nullptr) && (currentsection != nullptr))
                {
                    if(pov_stricmp(currentsection, sectionname) == 0)
                    {
                        section = obj; // named section matches specified section name, apply options
                        foundsection = true;
                    }
                    else
                        section = nullptr; // named section does not match specified section name, ignore options
                }
                // if there was no user specified section name, ignore all named sections
                else
                    section = nullptr; // no section name was specified, ignore options in named section
            }
            // skip lines that do not belong to the desired sections
            else if (section == nullptr)
            {
                currentline += Parse_INI_Skip_Line(file);
            }
            // fully process lines in desired sections
            else
            {
                std::string unknownkey;

                switch(token)
                {
                    // end of file
                    case EOF:
                        break;
                    // quoted string
                    case '\"':
                    case '\'':
                        err = kFalseErr;
                        break;
                    // POV-Ray-style INI file with command-line switch
                    case '+':
                    case '-':
#if (POV_SLASH_IS_SWITCH_CHARACTER)
                    // POV-Ray-style INI file with system specific command-line switch on some systems (e.g. Windos)
                    case '/':
#endif
                        err = Parse_INI_Switch(file, token, section);
                        break;
                    // INI file comment
                    case ';':
                    case '#':
                        currentline += Parse_INI_Skip_Line(file);
                        break;
                    // INI file option
                    default:
                        if(isalnum(token) || (token == '_'))
                        {
                            file->ungetchar(token);
                            ITextStream::FilePos backtrackpos = file->tellg();
                            err = Parse_INI_Option(file, section, unknownkey);
                            // only one option is allowed per line
                            if(err == kNoErr)
                                currentline += Parse_INI_Skip_Line(file);
                            else if(err == kParseErr)
                            {
                                file->seekg(backtrackpos);
                                err = kFalseErr;
                            }
                        }
                        else
                        {
                            // a bare word such as `../scene.pov` is read whole below, so put its first
                            // character back; a comma, `=`, `]` or a control character is still skipped
                            if((token > ' ') && (token != 127) && (token != ',') && (token != '=') && (token != ']'))
                                file->ungetchar(token);
                            err = kFalseErr;
                        }
                        break;
                }

                // if nothing else was appropriate, assume it is some other kind of string requiring special attention
                if(err == kFalseErr)
                {
                    char *plainstring = nullptr;

                    if((token != '\"') && (token != '\''))
                    {
                        // if there were no quotes, just read up to the next space or newline
                        plainstring = Parse_INI_String(file, -2, true);

                        // see if it is probably a standard INI file entry which wasn't recognised
                        if (plainstring != nullptr)
                        {
                            if (strchr(plainstring, '=') != nullptr)
                                err = kParseErr;
                        }
                    }
                    else
                        plainstring = Parse_INI_String(file, token, true);

                    if(err == kFalseErr)
                        err = ProcessUnknownString(plainstring, obj);

                    // (only now, since a line may also be just the name of a file, such as the scene)
                    if((err != kNoErr) && !unknownkey.empty())
                        ParseErrorAt(file, "Unknown key '%s' in INI file.", unknownkey.c_str());

                    if (plainstring != nullptr)
                        delete[] plainstring;
                }
            }
        }

        // all errors here are non-fatal, the calling code has to decide if an error is fatal
        if(err != kNoErr)
        {
            if (currentsection != nullptr)
            {
                ParseErrorAt(file,
                             "Cannot continue to process INI file '%s' due to a parse error in line %d section '%s'.\n"
                             "This is not a valid INI file. Check the file for syntax errors, correct them, and try again!\n"
                             "Valid options in INI files are explained in detail in the reference part of the documentation.",
                             filename, currentline, currentsection);
            }
            else
            {
                ParseErrorAt(file,
                             "Cannot continue to process INI file '%s' due to a parse error in line %d.\n"
                             "This is not a valid INI file. Check the file for syntax errors, correct them, and try again!\n"
                             "Valid options in INI files are explained in detail in the reference part of the documentation.",
                             filename, currentline);
            }
        }
        // the options in front of the sections apply anyway, so this is no error
        else if(!foundsection)
            ParseWarning("There is no section '%s' in INI file '%s'. Only the options before its first section are used.", sectionname, filename);

        if (currentsection != nullptr)
            delete[] currentsection;
    }

    current_file = includingfile;

    return err;
}

int ProcessOptions::ParseString(const char *commandline, POVMSObjectPtr obj, bool singleswitch)
{
    int err = kNoErr;

    // read the whole command-line to the end
    while((*commandline != 0) && (err == kNoErr))
    {
        if(singleswitch == false) // see if quotes had been stripped outside POV-Ray
            Parse_CL_Skip_Space(commandline);

        switch(*commandline)
        {
            // end of command-line
            case 0:
                break;
            // quoted string
            case '\"':
            case '\'':
                err = kFalseErr;
                break;
            // switch
            case '+':
            case '-':
#if (POV_SLASH_IS_SWITCH_CHARACTER)
            // POV-Ray-style INI file with system specific command-line switch on some systems (e.g. Windos)
            case '/':
#endif
                commandline++;
                err = Parse_CL_Switch(commandline, *(commandline - 1), obj, singleswitch);
                break;
            // INI file style option
            default:
                if(isalnum(static_cast<unsigned char>(*commandline)) || (*commandline == '_'))
                {
                    const char *cltemp = commandline;
                    err = Parse_CL_Option(commandline, obj, singleswitch);
                    if(err == kParseErr)
                    {
                        commandline = cltemp;
                        err = kFalseErr;
                    }
                }
                else
                    err = kFalseErr;
                break;
        }

        // if nothing else was appropriate, assume it is some other kind of string requiring special attention
        if(err == kFalseErr)
        {
            int chr = *commandline;
            char *plainstring = nullptr;

            if((chr == '\"') || (chr == '\''))
            {
                commandline++;

                plainstring = Parse_CL_String(commandline, chr);
            }
            // if there were no quotes, just read up to the next space or newline
            else if(singleswitch == false) // see if quotes had been stripped outside POV-Ray
            {
                const char *oldcmdline = commandline;

                plainstring = Parse_CL_String(commandline, -2);

                // check if it is probably a standard INI file entry which wasn't recognised
                if ((plainstring != nullptr) && (strchr(plainstring, '=') != nullptr))
                {
                    err = kParseErr;
                    commandline = oldcmdline; // so it will be printed
                }
            }
            else
                plainstring = Parse_CL_String(commandline, 0);

            if(err == kFalseErr)
                err = ProcessUnknownString(plainstring, obj);

            if (plainstring != nullptr)
                delete[] plainstring;
        }
    }

    // all errors here are non-fatal, the calling code has to decide if an error is fatal
    if(err != kNoErr)
    {
        if(*commandline != 0)
        {
            ParseError("Cannot process command-line at '%s' due to a parse error.\n"
                       "This is not a valid command-line. Check the command-line for syntax errors, correct them, and try again.\n"
                       "Valid command-line switches are explained in detail in the reference part of the documentation.",
                       commandline);
        }
        else
        {
            ParseError("Cannot process command-line due to a parse error.\n"
                       "This is not a valid command-line. Check the command-line for syntax errors, correct them, and try again.\n"
                       "Valid command-line switches are explained in detail in the reference part of the documentation.");
        }
    }

    return err;
}

int ProcessOptions::WriteFile(OTextStream *ini_file, POVMSObjectPtr obj)
{
    struct INI_Parser_Table *table = parse_ini_table;

    // find the keyword
    while (table->keyword != nullptr)
    {
        if((table->flags & kINIOptFlag_SuppressWrite) == 0)
            Output_INI_Option(table, obj, ini_file);
        table++;
    }

    return kNoErr;
}

int ProcessOptions::WriteFile(const char *filename, POVMSObjectPtr obj)
{
    OTextStream *ini_file;
    int err = kNoErr;

    if(!pov_base::PlatformBase::GetInstance().AllowLocalFileAccess (SysToUCS2String(filename), POV_File_Text_INI, true))
        return kCannotOpenFileErr;

    ini_file = OpenFileForWrite(filename, obj);
    if (ini_file == nullptr)
        return kCannotOpenFileErr;
    err = WriteFile (ini_file, obj);
    delete ini_file;

    return err;
}

bool ProcessOptions::IsTrue(const char *value)
{
    return (Matches("on",value)  || Matches("true",value) ||
            Matches("yes",value) || Matches("1",value));
}

bool ProcessOptions::IsFalse(const char *value)
{
    return (Matches("off",value)  || Matches("false",value) ||
            Matches("no",value)   || Matches("0",value));
}

bool ProcessOptions::Matches(const char *v1, const char *v2)
{
   int i = 0;
   int ans = 1;

   while((ans) && (v1[i] != 0) && (v2[i] != 0))
   {
      ans = ans && (int)(v1[i] == tolower(static_cast<unsigned char>(v2[i])));
      i++;
   }

   return (ans != 0);
}

// Whether the bytes are well-formed UTF-8 as a whole (overlong forms, surrogates and values beyond U+10FFFF are not).
static bool IsWellFormedUTF8(const char *s)
{
    const unsigned char *p = reinterpret_cast<const unsigned char *>(s);

    while(*p != 0)
    {
        int more;
        unsigned char lo = 0x80; // bounds of the byte following the lead byte
        unsigned char hi = 0xBF;

        if(*p < 0x80)
            more = 0;
        else if((*p >= 0xC2) && (*p <= 0xDF))
            more = 1;
        else if((*p >= 0xE0) && (*p <= 0xEF))
        {
            more = 2;
            if(*p == 0xE0)
                lo = 0xA0;
            else if(*p == 0xED)
                hi = 0x9F;
        }
        else if((*p >= 0xF0) && (*p <= 0xF4))
        {
            more = 3;
            if(*p == 0xF0)
                lo = 0x90;
            else if(*p == 0xF4)
                hi = 0x8F;
        }
        else
            return false;

        for(p++; more > 0; more--, p++)
        {
            if((*p < lo) || (*p > hi))
                return false;
            lo = 0x80;
            hi = 0xBF;
        }
    }

    return true;
}

UCS2String ProcessOptions::FileNameToUCS2String(const char *s)
{
#if POV_OPTION_FILE_NAMES_UTF8
    if(IsWellFormedUTF8(s))
        return UTF8toUCS2String(UTF8String(s));
#endif
    // One character per byte, which is also how the name is handed to the file system: the bytes arrive unchanged.
    return SysToUCS2String(s);
}

UCS2String ProcessOptions::FileNameToText(const UCS2String& s)
{
#if !POV_OPTION_FILE_NAMES_UTF8
    // A name held one character per byte stands for the characters its bytes encode; take them as UTF-8 if they
    // are well-formed UTF-8 as a whole, as the system's file names usually are, and as one character per byte
    // otherwise. (A name with a character beyond U+00FF did not come from such bytes and is taken as it is.)
    std::string bytes = UCS2toSysString(s);
    if((SysToUCS2String(bytes) == s) && IsWellFormedUTF8(bytes.c_str()))
        return UTF8toUCS2String(UTF8String(bytes));
#endif
    return s;
}

std::string ProcessOptions::FileNameToINIString(const UTF8String& s)
{
#if POV_OPTION_FILE_NAMES_UTF8
    return s;
#else
    return UCS2toSysString(UTF8toUCS2String(s));
#endif
}

static bool IsNameChar(char c, bool first)
{
    return ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z')) || (c == '_') || (!first && (c >= '0') && (c <= '9'));
}

static bool IsSeparator(char c)
{
#ifdef _WIN32
    return (c == '/') || (c == '\\');
#else
    return (c == '/');
#endif
}

size_t ProcessOptions::FindVariable(const std::string& s, size_t pos, std::string& name) const
{
    const bool percent = (s[pos] == '%');
    const bool braces = !percent && (pos + 1 < s.size()) && (s[pos + 1] == '{');
    const size_t start = pos + (braces ? 2 : 1);
    size_t end = start;

    // (Windows has names such as `ProgramFiles(x86)`)
    while ((end < s.size()) && (IsNameChar(s[end], end == start) || (percent && (end > start) && ((s[end] == '(') || (s[end] == ')')))))
        ++end;
    name = s.substr(start, end - start);
    if (name.empty())
        return 0;
    if (!percent && !braces)
        return end - pos;
    if ((end == s.size()) || (s[end] != (percent ? '%' : '}')))
        return 0;
#if !POV_OPTION_PERCENT_VARIABLES
    std::string value;
    if (percent && !GetOwnVariable(name, value))
        return 0;
#endif
    return end + 1 - pos;
}

/// Finds the user's name in `~name/` at the start of a file name.
/// @return         Number of characters up to the separator, or 0 if the name does not start that way.
static size_t FindHomeFolder(const std::string& s, std::string& user)
{
    if (s.empty() || (s[0] != '~'))
        return 0;
    size_t end = 1;
    while ((end < s.size()) && !IsSeparator(s[end]))
        ++end;
    user = s.substr(1, end - 1);
    return (end < s.size()) ? end : 0;
}

/// Brings the value of a variable into the form of the file name that it becomes a part of.
/// The bytes of a value are in the system's own encoding, and have to arrive at the file system as they are.
/// @ref FileNameToUCS2String() sees to that, except where it reads the whole name as UTF-8.
static std::string ValueForFileName(const std::string& value, const char *name)
{
#if POV_OPTION_FILE_NAMES_UTF8
    if (IsWellFormedUTF8(name))
    {
        std::string result;
        for (std::string::const_iterator i = value.begin(); i != value.end(); ++i)
        {
            const unsigned char byte = *i;
            if (byte < 0x80)
                result += *i;
            else
            {
                result += char(0xC0 | (byte >> 6));
                result += char(0x80 | (byte & 0x3F));
            }
        }
        return result;
    }
#endif
    return value;
}

std::string ProcessOptions::EscapeFileName(const std::string& name) const
{
    std::string result, dummy;

    if (FindHomeFolder(name, dummy) > 0)
        result = "./";
    for (size_t i = 0; i < name.size(); ++i)
    {
        const char c = name[i];
        result += c;
        if (((c == '$') || (c == '%')) && (FindVariable(name, i, dummy) > 0))
            result += c;
    }
    return result;
}

bool ProcessOptions::GetHomeFolder(const std::string& user, std::string& folder) const
{
#ifdef _WIN32
    const char *value = std::getenv("USERPROFILE");
#else
    const char *value = std::getenv("HOME");
#endif
    if (!user.empty() || (value == nullptr) || (*value == '\0'))
        return false;
    folder = value;
    return true;
}

bool ProcessOptions::GetOwnVariable(const std::string&, std::string&) const
{
    return false;
}

bool ProcessOptions::GetEnvironmentValue(const std::string& name, std::string& value) const
{
    const char *text = std::getenv(name.c_str());
    if (text == nullptr)
        return false;
    value = text;
    return true;
}

int ProcessOptions::ExpandFileName(const char *param, std::string& result)
{
    const std::string s(param);
    std::string name, value;
    size_t pos = FindHomeFolder(s, name);

    result.clear();
    if (pos > 0)
    {
        if (!GetHomeFolder(name, value))
        {
            ParseError("The home folder in '%s' is not known. If '%s' is the name of a folder, write './' in front of it.",
                       param, s.substr(0, pos).c_str());
            return kParamErr;
        }
        while (!value.empty() && IsSeparator(value[value.size() - 1])) // (it may be `/` itself)
            value.erase(value.size() - 1);
        result = ValueForFileName(value, param);
    }

    while (pos < s.size())
    {
        const char c = s[pos];
        const bool special = (current_file != nullptr) && ((c == '$') || (c == '%'));
        if (special && (s[pos + 1] == c) && (FindVariable(s, pos + 1, name) > 0))
        {
            result += c;
            pos += 2;
            continue;
        }

        const size_t length = special ? FindVariable(s, pos, name) : 0;
        if ((length > 0) && (((c == '%') && GetOwnVariable(name, value)) || GetEnvironmentValue(name, value)))
        {
            result += ValueForFileName(value, param);
            pos += length;
        }
        else if ((length > 0) && (c == '$'))
        {
            ParseError("The variable '%s' in '%s' is not set. If it is part of the name, write '$$' in place of '$'.",
                       s.substr(pos, length).c_str(), param);
            return kParamErr;
        }
        else // (this includes a `%NAME%` that is not set, which the system's own functions leave as it is too)
        {
            result += c;
            ++pos;
        }
    }
    return kNoErr;
}

int ProcessOptions::POVMSAttr_SetFileNameString(POVMSAttributePtr attr, POVMSType type, const char *s)
{
    UCS2String ustr = FileNameToUCS2String(s);
    size_t len = ustr.length();
    return POVMSAttr_Set(attr, type, (void *)ustr.c_str(), (int(len) * 2) + 2);
}

int ProcessOptions::POVMSAttr_GetUTF8String(POVMSAttributePtr attr, POVMSType type, UTF8String& s)
{
    s.clear(); // (the conversion below appends)

    int ulen = 0;
    int err = POVMSAttr_Size(attr, &ulen);
    UCS2 *ustr = new UCS2[ulen / 2];

    if(err == kNoErr)
        err = POVMSAttr_Get(attr, type, (void *)ustr, &ulen);

    if(err == kNoErr)
    {
        POV_FRONTEND_ASSERT(ustr[ulen / 2 - 1] == '\0');
        ConvertUCS2ToUTF8(ustr, s);
    }

    delete[] ustr;

    return err;
}

int ProcessOptions::POVMSUtil_SetFileNameString(POVMSObjectPtr object, POVMSType key, const char *s)
{
    UCS2String ustr = FileNameToUCS2String(s);
    return POVMSUtil_SetUCS2String(object, key, ustr.c_str());
}

size_t ProcessOptions::ConvertUTF16ToUTF8(const UTF16 *char_array, UTF8String& s)
{
    int i, len;
    UCS4 chr;

    for (len = 0, i = 0; char_array[i] != '\0'; ++i)
    {
        chr = char_array[i];
        if ((chr >= 0xD800u) && (chr <= 0xDBFFu) && (char_array[i+1] >= 0xDC00u) && (char_array[i+1] <= 0xDFFFu))
        {
            // surrogate pair
            ++i;
            chr = (((chr & 0x3FF) << 10) | (char_array[i] & 0x3FF)) + 0x10000;
        }
        // no need to map lonely surrogates to 0xFFFD here, as it doesn't change the UTF-8 encoding length.

        if (chr < 0x0080u)
            len += 1;
        else if (chr < 0x0800u)
            len += 2;
        else if (chr < 0x10000u)
            len += 3;
        else
            len += 4;
    }

    s.reserve(len);

    for (i = 0; char_array[i] != 0; ++i)
    {
        chr = char_array[i];
        if ((chr >= 0xD800u) && (chr <= 0xDBFFu) && (char_array[i+1] >= 0xDC00u) && (char_array[i+1] <= 0xDFFFu))
        {
            // surrogate pair
            ++i;
            chr = (((chr & 0x3FF) << 10) | (char_array[i] & 0x3FF)) + 0x10000;
        }
        else if ((chr >= 0xD800u) && (chr <= 0xDFFFu))
            // unmatched surrogate; can't represent in well-formed UTF-8.
            chr = 0xFFFDu;

        if(chr < 0x0080u)
        {
            s.push_back(char(chr));
        }
        else if (chr < 0x0800u)
        {
            s.push_back(char((chr >> 6) | 0xC0));
            s.push_back(char((chr & 0x3F) | 0x80));
        }
        else if (chr < 0x10000u)
        {
            s.push_back(char((chr >> 12) | 0xE0));
            s.push_back(char(((chr >> 6) & 0x3F) | 0x80));
            s.push_back(char((chr & 0x3F) | 0x80));
        }
        else
        {
            s.push_back(char((chr >> 18) | 0xF0));
            s.push_back(char(((chr >> 12) & 0x3F) | 0x80));
            s.push_back(char(((chr >> 6) & 0x3F) | 0x80));
            s.push_back(char((chr & 0x3F) | 0x80));
        }
    }

    return size_t(len);
}

size_t ProcessOptions::ConvertUCS2ToUTF8(const UCS2 *char_array, UTF8String& s)
{
    // UCS2 is effectively a subset of UTF16.
    return ConvertUTF16ToUTF8(reinterpret_cast<const UTF16*>(char_array), s);
}


int ProcessOptions::ReadSpecialOptionHandler(INI_Parser_Table *, char *, POVMSObjectPtr)
{
    // do nothing by default
    return kNoErr;
}

int ProcessOptions::ReadSpecialSwitchHandler(Cmd_Parser_Table *, char *, POVMSObjectPtr, bool)
{
    // do nothing by default
    return kNoErr;
}

int ProcessOptions::WriteSpecialOptionHandler(INI_Parser_Table *, POVMSObjectPtr, OTextStream *)
{
    // do nothing by default
    return kNoErr;
}

bool ProcessOptions::ProcessUnknownSwitch(char *, char *, POVMSObjectPtr)
{
    // accept no unknown switches by default
    return false;
}

int ProcessOptions::ProcessUnknownString(char *, POVMSObjectPtr)
{
    // do nothing by default
    return kNoErr;
}

void ProcessOptions::ParseError(const char *format, ...)
{
    va_list marker;
    char error_buffer[1024];

    va_start(marker, format);
    std::vsnprintf(error_buffer, sizeof(error_buffer), format, marker);
    va_end(marker);

    fprintf(stderr, "%s\n", error_buffer);
}

void ProcessOptions::ParseErrorAt(ITextStream *file, const char *format, ...)
{
    va_list marker;
    char error_buffer[1024];

    va_start(marker, format);
    std::vsnprintf(error_buffer, sizeof(error_buffer), format, marker);
    va_end(marker);

    fprintf(stderr, "%s\nFile '%s' at line '%u'", error_buffer, UCS2toSysString(file->name()).c_str(), (unsigned int) file->line());
}

void ProcessOptions::ParseWarning(const char *format, ...)
{
    va_list marker;
    char message_buffer[1024];

    va_start(marker, format);
    std::vsnprintf(message_buffer, sizeof(message_buffer), format, marker);
    va_end(marker);

    fprintf(stderr, "%s\n", message_buffer);
}

void ProcessOptions::ParseWarningAt(ITextStream *file, const char *format, ...)
{
    va_list marker;
    char message_buffer[1024];

    va_start(marker, format);
    std::vsnprintf(message_buffer, sizeof(message_buffer), format, marker);
    va_end(marker);

    fprintf(stderr, "%s\nFile '%s' at line '%u'\n", message_buffer, UCS2toSysString(file->name()).c_str(), (unsigned int) file->line());
}

void ProcessOptions::WriteError(const char *format, ...)
{
    va_list marker;
    char error_buffer[1024];

    va_start(marker, format);
    std::vsnprintf(error_buffer, sizeof(error_buffer), format, marker);
    va_end(marker);

    fprintf(stderr, "%s\n", error_buffer);
}

std::string ProcessOptions::NumberToINIString(POVMSFloat value)
{
    char buffer[64];

    // Six digits are enough for most numbers that somebody types; nine identify any single-precision number.
    for (int digits = 6; digits <= 9; ++digits)
    {
        std::snprintf(buffer, sizeof(buffer), "%.*g", digits, double(value));
        if (POVMSFloat(std::strtod(buffer, nullptr)) == value)
            break;
    }
    return buffer;
}

int ProcessOptions::Output_INI_Option(INI_Parser_Table *option, POVMSObjectPtr obj, OTextStream *file)
{
    POVMSFloat floatval;
    POVMSBool b;
    POVMSInt intval;
    int err = 0;
    int l;
    POVMSAttribute item;
    char *bufptr;

    switch(option->type)
    {
        case kPOVMSType_Int:
            if(POVMSUtil_GetInt(obj, option->key, &intval) == 0)
                file->printf("%s=%d\n", option->keyword, (int)intval);
            break;
        case kPOVMSType_Float:
            if(POVMSUtil_GetFloat(obj, option->key, &floatval) == 0)
                file->printf("%s=%s\n", option->keyword, NumberToINIString(floatval).c_str());
            break;
        case kPOVMSType_Bool:
            if(POVMSUtil_GetBool(obj, option->key, &b) == 0)
            {
                if(b == true)
                    file->printf("%s=On\n", option->keyword);
                else
                    file->printf("%s=Off\n", option->keyword);
            }
            break;
        case kPOVMSType_CString:
            err = POVMSObject_Get(obj, &item, option->key);
            if(err != 0)
                break;
            // get the file name and path string
            l = 0;
            err = POVMSAttr_Size(&item, &l);
            if(l > 0)
            {
                bufptr = new char[l];
                bufptr[0] = 0;
                if(POVMSAttr_Get(&item, kPOVMSType_CString, bufptr, &l) == 0)
                    file->printf("%s=\"%s\"\n", option->keyword, bufptr);
                delete[] bufptr;
            }
            (void)POVMSAttr_Delete(&item);
            break;
        case kPOVMSType_UCS2String:
            err = POVMSObject_Get(obj, &item, option->key);
            if(err != 0)
                break;
            // get the file name and path string
            l = 0;
            err = POVMSAttr_Size(&item, &l);
            if(l > 0)
            {
                UTF8String buf;
                if (POVMSAttr_GetUTF8String(&item, kPOVMSType_UCS2String, buf) == 0)
                    file->printf("%s=\"%s\"\n", option->keyword, EscapeFileName(FileNameToINIString(buf)).c_str());
            }
            (void)POVMSAttr_Delete(&item);
            break;
        case kPOVMSType_WildCard:
            WriteSpecialOptionHandler(option, obj, file);
            break;
        case 0:
            // deprecated option, skip
            break;
        default:
            WriteError("Ignoring unknown INI option.");
            break;
    }

    return err;
}

int ProcessOptions::Parse_INI_Specification(const char *filespec, char *&filename, char *&sectionname)
{
    const char *sectionpos = strchr(filespec, '[');

    // if there is no section string, this is the whole filename
    if (sectionpos == nullptr)
    {
        filename = new char[strlen(filespec) + 1];
        strcpy(filename, filespec);
    }
    // if there is a section string, the filename ends at the section beginning
    else
    {
        // (the filename may have a `]` of its own)
        const char *sectionend = strchr(sectionpos, ']');

        // if there was no section end, this file specification is invalid
        if (sectionend == nullptr)
        {
            ParseError("Invalid INI file name '%s': a section name must be given as 'file.ini[section]'.", filespec);
            return kParamErr;
        }
        // if there valid section specification, use it
        else
        {
            // section string starts at sectionpos + 1 and has the length sectionend - sectionpos - 1 + terminating zero
            sectionname = new char[sectionend - sectionpos];
            strncpy(sectionname, sectionpos + 1, sectionend - sectionpos - 1);
            sectionname[sectionend - sectionpos - 1] = 0;

            // filename string ends at sectionpos and the the length sectionpos - filespec + terminating zero
            filename = new char[sectionpos - filespec + 1];
            strncpy(filename, filespec, sectionpos - filespec);
            filename[sectionpos - filespec] = 0;
        }
    }

    return kNoErr;
}

int ProcessOptions::Parse_INI_Skip_Space(ITextStream *file, bool countnewlines)
{
    int linecount = 0;

    // read until the end of file or until a non-space is found
    while(file->eof() == false)
    {
        int chr = file->getchar();

        // count newlinegets
        if((chr == 10) && (countnewlines == true))
        {
            int c2 = file->getchar();
            if(c2 != 13)
                file->ungetchar(c2);
            linecount++;
        }
        else if((chr == 13) && (countnewlines == true))
        {
            int c2 = file->getchar();
            if(c2 != 10)
                file->ungetchar(c2);
            linecount++;
        }
        // apart from a newline, spaces and tabs are considered "space"
        else if((chr != ' ') && (chr != '\t'))
        {
            file->ungetchar(chr);
            break;
        }
    }

    return linecount;
}

int ProcessOptions::Parse_INI_Skip_Line(ITextStream *file)
{
    int linecount = 0;

    // read until the end of file or until a newline is found
    while(file->eof() == false)
    {
        int chr = file->getchar();

        // count newlines
        if(chr == 10)
        {
            int c2 = file->getchar();
            if(c2 != 13)
                file->ungetchar(c2);
            linecount++;
            break;
        }
        else if(chr == 13)
        {
            int c2 = file->getchar();
            if(c2 != 10)
                file->ungetchar(c2);
            linecount++;
            break;
        }
    }

    return linecount;
}

/// Reads an option such as `Width=320` from an INI file.
/// @param[out] unknownkey  The word at the beginning, if it is not the name of an option. This is not reported
///                         here, as the line may have another meaning.
int ProcessOptions::Parse_INI_Option(ITextStream *file, POVMSObjectPtr obj, std::string& unknownkey)
{
    struct INI_Parser_Table *table = parse_ini_table;
    char *value = nullptr;
    char *key = nullptr;
    int chr = 0;
    int err = kNoErr;

    // read the key string
    key = Parse_INI_String(file);
    if (key == nullptr)
    {
        ParseErrorAt(file, "Expected key in INI file, no key was found.");
        return kParseErr;
    }

    // find the keyword
    while (table->keyword != nullptr)
    {
        if(pov_stricmp(table->keyword, key) == 0)
            break;
        table++;
    }

    // return if no valid keyword has been found
    if (table->keyword == nullptr)
    {
        unknownkey = key;
        delete[] key;
        return kParseErr;
    }
    else
    {
        delete[] key;
        key = nullptr;
    }

    // skip any spaces
    (void)Parse_INI_Skip_Space(file, false);

    // expect the equal sign
    if(file->getchar() != '=')
        return kParseErr;

    // skip any spaces
    (void)Parse_INI_Skip_Space(file, false);

    // TODO: whether or not to apply special parsing ought to be encoded into the INI_Parser_Table,
    // but for now it's hard-coded here. special raw parsing is applied to INI options that we don't
    // want to do much processing on (such as removing quotes or guessing if they are filenames).
    // currently shellout commands are in that category since they may contain quoted paths or
    // quoted/escaped options. We only apply this special case here, where we know the input data
    // is a file (as it's also possible to specify INI options on the command-line).
    if (toupper(static_cast<unsigned char>(table->keyword[strlen(table->keyword) - 1])) == 'D' && // the command and return keywords have the same kPOVAttrib_ values; we only want the command
        (table->key == kPOVAttrib_PostFrameCommand || table->key == kPOVAttrib_PreFrameCommand ||
         table->key == kPOVAttrib_PostSceneCommand || table->key == kPOVAttrib_PreSceneCommand ||
         table->key == kPOVAttrib_UserAbortCommand || table->key == kPOVAttrib_FatalErrorCommand))
    {
        value = Parse_Raw_INI_String(file);
    }
    else
    {
        // if it looks like a quoted string, attempt to extract and handle that
        chr = file->getchar();
        if((chr == '\"') || (chr == '\''))
            value = Parse_INI_String(file, chr);
        // if there were no quotes, just read up to the next space or newline
        else
        {
            file->ungetchar(chr);
            value = Parse_INI_String(file, -2, true);
        }
    }

    if (value == nullptr)
    {
        ParseErrorAt(file, "Expected value in INI file, no value was found.");
        return kParseErr;
    }

    if(table->key == 0)
        ParseWarningAt(file, "INI option '%s' is no longer used and will result in an error in future versions of POV-Ray.", table->keyword);
    else
        err = Process_INI_Option(table, value, obj);

    delete[] value;
    value = nullptr;

    // skip any spaces
    (void)Parse_INI_Skip_Space(file, false);

    // if there is a comma, parse more values and append them
    chr = file->getchar();
    if(chr == ',')
    {
        // read more value strings
        while((file->eof() == false) && (err == kNoErr))
        {
            // skip any spaces
            (void)Parse_INI_Skip_Space(file, false);

            // if the string is quoted, parse it matching quotes
            chr = file->getchar();
            if((chr == '\"') || (chr == '\''))
                value = Parse_INI_String(file, chr);
            // if there were no quotes, just read up to the next space or newline
            else
            {
                file->ungetchar(chr);
                value = Parse_INI_String(file, -2);
            }

            if (value == nullptr)
            {
                ParseErrorAt(file, "Expected value in INI file, no value was found.");
                return kParseErr;
            }

            err = Process_INI_Option(table, value, obj);
            delete[] value;
            value = nullptr;

            // skip any spaces
            (void)Parse_INI_Skip_Space(file, false);

            // if there is no other comma, stop parsing values
            chr = file->getchar();
            if(chr != ',')
            {
                file->ungetchar(chr);
                break;
            }
        }
    }
    else
        file->ungetchar(chr);

    return err;
}

int ProcessOptions::Parse_INI_Switch(ITextStream *file, int token, POVMSObjectPtr obj)
{
    struct Cmd_Parser_Table *table = parse_cmd_table;
    char *value = nullptr;
    char *key = nullptr;
    int err = kNoErr;
    int chr = 0;

    // read the switch string
    key = Parse_INI_String(file);
    if (key == nullptr)
    {
        ParseErrorAt(file, "Expected command-line switch in INI file, no command-line switch was found.");
        err = kParseErr;
    }
    else
    {
        // if there is a quoted string directly following the switch, parse it, matching quotes
        chr = file->getchar();
        if((chr == '\"') || (chr == '\''))
        {
            value = Parse_INI_String(file, chr);
            if (value == nullptr)
                ParseErrorAt(file, "Expected command-line switch in INI file to be followed by quoted parameter.");
        }
        else
            file->ungetchar(chr);

        // find the command-line switch
        while (table->command != nullptr)
        {
            char *srcptr = key;
            const char *dstptr = table->command;

            // compared ignoring case until the end of either string has been reached
            while((toupper(static_cast<unsigned char>(*srcptr)) == toupper(static_cast<unsigned char>(*dstptr))) && (*srcptr != 0) && (*dstptr != 0))
            {
                srcptr++;
                dstptr++;
            }
            // if the end of the switch string in the table had been reached, see if there are parameters
            // to consider and if there are, expect the source string to be followed by those parameters
            if((*dstptr) == 0)
            {
                // if there was a quoted value string and the switch string is longer, this is an unknown switch
                if ((value != nullptr) && (*srcptr != 0))
                {
                    table = nullptr;
                    break;
                }
                // if there was a quoted value string and the switch matches, use the value string as parameter
                else if ((value != nullptr) && (*srcptr == 0))
                    srcptr = value;

                // only if a parameter is expected allow it, and vice versa; the first character is tested as an
                // unsigned value, so that a name starting with a letter beyond ASCII (a byte above 0x7F) counts
                const unsigned char firstChar = static_cast<unsigned char>(*srcptr);
                if ((table->flags & kCmdOptFlag_Optional) ||
                    ((firstChar >  ' ') && (table->type != kPOVMSType_Null)) ||
                    ((firstChar <= ' ') && (table->type == kPOVMSType_Null)))
                {
                    err = Process_Switch(table, srcptr, obj, (token != '-'));
                    break;
                }
                // a switch that cannot do without its parameter says so rather than being ignored
                else if ((table->flags & kCmdOptFlag_Required) && (firstChar <= ' '))
                {
                    ParseErrorAt(file, "Parameter expected for switch '%s', found none.", table->command);
                    err = kParseErr;
                    break;
                }

                // This entry cannot take what follows its name, so we carry on with the search: an entry with a
                // shorter name further down may be the one that is meant (e.g. `+RFoutput.rad` matches `RFO` first,
                // but is `RF` with a file name, and `+EF0` matches `EF0` first, but is `EF` with a frame number).
                // If none takes it, the switch is reported as unknown below.
            }
            table++;
        }

        // if there was no successful match so far, see if it is a system specific switch
        if ((table == nullptr) || (table->command == nullptr))
        {
            if(ProcessUnknownSwitch(key, value, obj) == false)
            {
                if (value != nullptr)
                    ParseErrorAt(file, "Unknown switch '%s' with value '%s' in INI file.", key, value);
                else
                    ParseErrorAt(file, "Unknown switch '%s' in INI file.", key);
                err = kParseErr;
            }
            else
                err = kNoErr;
        }
    }

    if (key != nullptr)
        delete[] key;
    if (value != nullptr)
        delete[] value;

    return err;
}

char *ProcessOptions::Parse_INI_String(ITextStream *file, int endchr, bool smartmode)
{
    char *str = new char[65536];
    char *pos = str;

    while((pos - str) < 65535)
    {
        int chr = file->getchar();
        // terminate the string if the end of file has been reached
        if(chr == EOF)
            break;
        // parse to the next space or special token
        else if((endchr == -1) || (endchr == -2))
        {
            if((smartmode == true) && ((chr == ' ') || (chr == '\t')))
            {
                // In "smart mode" the function called below tries to detect if the
                // user is trying to use an unquoted path as value of an INI option.
                // The detection logic is detailed in the function below!
                file->ungetchar(chr);
                if(Parse_INI_String_Smartmode(file) == false)
                    break;
                else
                {
                    chr = file->getchar();
                    endchr = -3; // switch to special mode
                }
            }
            else if(isspace(chr) || (chr == ',') || (chr == ';') || (chr == '#') || (chr == '\"') || (chr == '\'') ||
                    ((endchr == -1) && ((chr == '[') || (chr == ']') || (chr == '='))))
            {
                file->ungetchar(chr);
                break;
            }
        }
        // this should only be switched on by "smart mode" and parses to either  the end of the line or the comment string
        else if(endchr == -3)
        {
            if((chr == ';') || (chr == '#') || (chr == 10) || (chr == 13))
            {
                file->ungetchar(chr);
                break;
            }
        }
        // parse to the next character specified by the caller in endchr
        else if(chr == endchr)
            break;

        *pos = chr;
        pos++;
    }

    *pos = 0;

    return str;
}

// special case of parsing an INI string: we don't want to interpret anything other than
// a comment character or end-of-line, as the string itself will be passed on to other
// code that requires it more or less verbatim. an example of this is the shellout commands,
// which may contain a quoted program name (perhaps because it embeds spaces) followed by
// unquoted or quoted parameters.
// NB returned string may have trailing blanks.
char *ProcessOptions::Parse_Raw_INI_String(ITextStream *file)
{
    char *str = new char[65536];
    char *pos = str;
    bool inSQ = false;
    bool inDQ = false;
    bool hadEscape = false;
    const char *msg = "Possible unbalanced quotes detected in INI option being parsed in raw mode";

    str[0] = 0;
    for (int i = 0; i < 65535; i++, *pos = 0) // (the last byte is for the zero at the end)
    {
        int ch = file->getchar();
        if (hadEscape && (ch == '"' || ch == '\'' || ch == '\\'))
        {
            hadEscape = false;
            *pos++ = ch;
            continue;
        }
        hadEscape = false;
        switch (ch)
        {
            case EOF:
                if (inSQ || inDQ)
                    ParseWarningAt(file, "%s", msg);
                return str;

            case '\r':
            case '\n':
                file->ungetchar(ch);
                if (inSQ || inDQ)
                    ParseWarningAt(file, "%s", msg);
                return str;

            case ';':
            case '#':
                if (!inSQ && !inDQ)
                {
                    file->ungetchar(ch);
                    return str;
                }
                break;

            case '\\':
                hadEscape = true;
                break;

            case '"':
                inDQ = !inDQ;
                break;

            case '\'':
                inSQ = !inSQ;
                break ;

            default:
                break;
        }
        *pos++ = ch;
    }

    if (inSQ || inDQ)
        ParseWarningAt(file, "%s", msg);
    return str;
}

bool ProcessOptions::Parse_INI_String_Smartmode(ITextStream *file)
{
    ITextStream::FilePos backtrackpos = file->tellg();
    bool result = false; // false - end string here, true - continue parsing string
    struct INI_Parser_Table *table = parse_ini_table;
    char *key = nullptr;

    (void)Parse_INI_Skip_Space(file, false);

    switch(file->getchar())
    {
        // end of file
        case EOF:
            break; // return false, parsing more of the string simply is not possible
        // end of line
        case '\r':
        case '\n':
            break; // return false, this was just a case of trailing whitespace
        // INI file comment
        case ';':
        case '#':
            break; // return false, this is a comment which terminates the string
        // INI value list separator
        case ',':
            break; // return false, this is a value list of unquoted strings
        // POV-Ray-style INI file with command-line switch
        case '+':
        case '-':
#if (POV_SLASH_IS_SWITCH_CHARACTER)
        // POV-Ray-style INI file with system specific command-line switch on some systems (e.g. Windos)
        case '/':
#endif
            if(isalpha(file->getchar()))
                break; // return false, this is most likely a command-line
            else
                file->seekg(backtrackpos); // most likely an unquoted string, so allow parsing it as a whole
        // INI file option
        default:
            // read the key string
            key = Parse_INI_String(file);
            if (key != nullptr)
            {
                // find the keyword
                while (table->keyword != nullptr)
                {
                    if(pov_stricmp(table->keyword, key) == 0)
                        break;
                    table++;
                }

                // if no valid keyword has been found
                if (table->keyword == nullptr)
                {
                    result = true; // return true, this is most likely an unquoted path
                    ParseWarningAt(file,
                                   "Most likely detected an unquoted string with spaces in INI file. Assuming string ends at the end of the line.\n"
                                   "Make sure all strings with spaces are properly quoted in the INI file.\n"
                                   "Use either \" or \' to quote strings. For details, please check the user manual!");
                }

                delete[] key;
                key = nullptr;
            }
            break; // return false, unless the code above did not find a valid keyword
    }

    file->seekg(backtrackpos);

    return result;
}

void ProcessOptions::Parse_CL_Skip_Space(const char *&commandline)
{
    // read until the end of the string or until a non-space is found
    while(*commandline != 0)
    {
        // spaces and tabs are considered "space"
        if((*commandline != ' ') && (*commandline != '\t'))
            break;
        commandline++;
    }
}

int ProcessOptions::Parse_CL_Switch(const char *&commandline, int token, POVMSObjectPtr obj, bool singleswitch)
{
    struct Cmd_Parser_Table *table = parse_cmd_table;
    char *value = nullptr;
    char *key = nullptr;
    int err = kNoErr;
    int chr = 0;

    // read the switch string
    if(singleswitch == false) // see if quotes had been stripped outside POV-Ray
        key = Parse_CL_String(commandline);
    else
        key = Parse_CL_String(commandline, 0);
    if (key == nullptr)
    {
        ParseError("Expected command-line switch on command-line, no command-line switch was found.");
        err = kParseErr;
    }
    else
    {
        // if there is a quoted string directly following the switch, parse it, matching quotes
        chr = *commandline;
        commandline++;
        if((chr == '\"') || (chr == '\''))
        {
            value = Parse_CL_String(commandline, chr);
            if (value == nullptr)
                ParseError("Expected command-line switch on command-line to be followed by quoted parameter.");
        }
        else
            commandline--;

        // find the command-line switch
        while (table->command != nullptr)
        {
            char *srcptr = key;
            const char *dstptr = table->command;

            // compared ignoring case until the end of either string has been reached
            while((toupper(static_cast<unsigned char>(*srcptr)) == toupper(static_cast<unsigned char>(*dstptr))) && (*srcptr != 0) && (*dstptr != 0))
            {
                srcptr++;
                dstptr++;
            }
            // if the end of the switch string in the table had been reached, see if there are parameters
            // to consider and if there are, expect the source string to be followed by those parameters
            if((*dstptr) == 0)
            {
                // if there was a quoted value string and the switch string is longer, this is an unknown switch
                if ((value != nullptr) && (*srcptr != 0))
                {
                    table = nullptr;
                    break;
                }
                // if there was a quoted value string and the switch matches, use the value string as parameter
                else if ((value != nullptr) && (*srcptr == 0))
                    srcptr = value;

                // only if a parameter is expected allow it, and vice versa; the first character is tested as an
                // unsigned value, so that a name starting with a letter beyond ASCII (a byte above 0x7F) counts
                const unsigned char firstChar = static_cast<unsigned char>(*srcptr);
                if ((table->flags & kCmdOptFlag_Optional) ||
                    ((firstChar >  ' ') && (table->type != kPOVMSType_Null)) ||
                    ((firstChar <= ' ') && (table->type == kPOVMSType_Null)))
                {
                    err = Process_Switch(table, srcptr, obj, (token != '-'));
                    break;
                }
                // a switch that cannot do without its parameter says so rather than being ignored
                else if ((table->flags & kCmdOptFlag_Required) && (firstChar <= ' '))
                {
                    ParseError("Parameter expected for switch '%s', found none.", table->command);
                    err = kParseErr;
                    break;
                }

                // This entry cannot take what follows its name, so we carry on with the search: an entry with a
                // shorter name further down may be the one that is meant (e.g. `+RFoutput.rad` matches `RFO` first,
                // but is `RF` with a file name, and `+EF0` matches `EF0` first, but is `EF` with a frame number).
                // If none takes it, the switch is reported as unknown below.
            }
            table++;
        }

        // if there was no successful match so far, see if it is a system specific switch
        if ((table == nullptr) || (table->command == nullptr))
        {
            if(ProcessUnknownSwitch(key, value, obj) == false)
            {
                if (value != nullptr)
                    ParseError("Unknown switch '%s' with value '%s' on command-line.", key, value);
                else
                    ParseError("Unknown switch '%s' on command-line.", key);
                err = kParseErr;
            }
            else
                err = kNoErr;
        }
    }

    if (key != nullptr)
        delete[] key;
    if (value != nullptr)
        delete[] value;

    return err;
}

int ProcessOptions::Parse_CL_Option(const char *&commandline, POVMSObjectPtr obj, bool singleswitch)
{
    struct INI_Parser_Table *table = parse_ini_table;
    char *value = nullptr;
    char *key = nullptr;
    char chr = 0;
    int err = kNoErr;

    // read the key string
    key = Parse_CL_String(commandline);
    if (key == nullptr)
    {
        ParseError("Expected INI file key on command-line, no key was found.");
        return kParseErr;
    }

    // find the keyword
    while (table->keyword != nullptr)
    {
        if(pov_stricmp(table->keyword, key) == 0)
            break;
        table++;
    }

    // return false if no valid keyword has been found
    if (table->keyword == nullptr)
    {
        delete[] key;
        return kParseErr;
    }
    else
    {
        delete[] key;
        key = nullptr;
    }

    // expect the equal sign
    if(*commandline != '=')
        return kParseErr;
    commandline++;

    // if the string is quoted, parse it matching quotes
    chr = *commandline;
    if((chr == '\"') || (chr == '\''))
    {
        commandline++;

        value = Parse_CL_String(commandline, chr);
    }
    // if there were no quotes, just read up to the next space or newline
    else if(singleswitch == false) // see if quotes had been stripped outside POV-Ray
        value = Parse_CL_String(commandline, -2);
    else
        value = Parse_CL_String(commandline, 0);

    if (value == nullptr)
    {
        ParseError("Expected value on command-line, no value was found.");
        return kParseErr;
    }

    if(table->key == 0)
        ParseWarning("INI option '%s' is no longer used and will result in an error in future versions of POV-Ray.", table->keyword);
    else
        err = Process_INI_Option(table, value, obj);
    delete[] value;
    value = nullptr;

    return err;
}

char *ProcessOptions::Parse_CL_String(const char *&commandline, int endchr)
{
    int maxlen = strlen(commandline) + 1;
    char *str = new char[maxlen];
    char *pos = str;

    while(*commandline != 0)
    {
        // (as an unsigned value, so that a byte above 0x7F is safe to classify and never equals a negative `endchr`)
        int chr = static_cast<unsigned char>(*commandline);

        if(endchr <= -1)
        {
            if(isspace(chr) || (chr == ';') || (chr == '#') || (chr == '\"') || (chr == '\''))
                break;
            else if((endchr == -1) && ((chr == '[') || (chr == ']') || (chr == '=')))
                break;
        }

        commandline++;

        if(chr == endchr)
            break;

        *pos = chr;
        pos++;
    }

    *pos = 0;

    return str;
}

void ProcessOptions::RecordOption(const std::string& keyword, const std::string& value)
{
    if (option_records == nullptr)
        return;

    OptionRecord record;
    record.line = 0;
    if (current_file != nullptr)
    {
        record.file = UCS2toSysString(current_file->name());
        record.line = current_file->line();
    }
    record.keyword = keyword;
    record.value = value;
    option_records->push_back(record);
}

/// Records all settings an object holds, in the form in which they are written to an INI file.
/// Those that this form does not show are recorded by the keyword and value given instead.
void ProcessOptions::RecordSettings(POVMSObjectPtr obj, const std::string& keyword, const std::string& value)
{
    OStringTextStream output;
    (void)WriteFile(&output, obj);
    const std::string& text = output.str();

    if (text.empty())
        RecordOption(keyword, value);
    for (std::string::size_type start = 0; start < text.size(); )
    {
        std::string::size_type end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        std::string line(text, start, end - start);
        if (!line.empty() && (line[line.size() - 1] == '\r')) // (some platforms end their lines with two characters)
            line.erase(line.size() - 1);
        const std::string::size_type sign = line.find('=');
        if (sign != std::string::npos)
            RecordOption(line.substr(0, sign), line.substr(sign + 1));
        start = end + 1;
    }
}

int ProcessOptions::Process_INI_Option(INI_Parser_Table *option, char *param, POVMSObjectPtr obj)
{
    // (all options of the first type are file names)
    std::vector<char> expanded;
    if ((option->type == kPOVMSType_UCS2String) || (option->key == kPOVAttrib_LibraryPath) || (option->key == kPOVAttrib_IncludeIni))
    {
        std::string name;
        const int err = ExpandFileName(param, name);
        if (err != kNoErr)
            return err;
        expanded.assign(name.c_str(), name.c_str() + name.size() + 1);
        param = expanded.data();
    }

    if (option_records == nullptr)
        return Set_INI_Option(option, param, obj);

    const std::string value(param); // (setting the option may change the parameter)

    // the settings in the other file follow this one, and are recorded as they are made
    if (option->key == kPOVAttrib_IncludeIni)
    {
        RecordOption(option->keyword, value);
        return Set_INI_Option(option, param, obj);
    }

    int err = Set_INI_Option(option, param, obj);
    if (err == kNoErr)
    {
        // set it once more, all by itself, to see what it does
        POVMSObject single;
        if (POVMSObject_New(&single, kPOVObjectClass_RenderOptions) == kNoErr)
        {
            std::vector<char> copy(value.c_str(), value.c_str() + value.size() + 1);
            (void)Set_INI_Option(option, copy.data(), &single);
            RecordSettings(&single, option->keyword, value);
            (void)POVMSObject_Delete(&single);
        }
    }
    return err;
}

int ProcessOptions::Process_Switch(Cmd_Parser_Table *option, char *param, POVMSObjectPtr obj, bool is_on)
{
    std::vector<char> expanded;
    if ((option->type == kPOVMSType_UCS2String) || (option->key == kPOVAttrib_LibraryPath))
    {
        std::string name;
        const int err = ExpandFileName(param, name);
        if (err != kNoErr)
            return err;
        expanded.assign(name.c_str(), name.c_str() + name.size() + 1);
        param = expanded.data();
    }

    if (option_records == nullptr)
        return Set_Switch(option, param, obj, is_on);

    const std::string value(param);
    int err = Set_Switch(option, param, obj, is_on);
    if (err == kNoErr)
    {
        POVMSObject single;
        if (POVMSObject_New(&single, kPOVObjectClass_RenderOptions) == kNoErr)
        {
            std::vector<char> copy(value.c_str(), value.c_str() + value.size() + 1);
            (void)Set_Switch(option, copy.data(), &single, is_on);
            RecordSettings(&single, std::string(is_on ? "+" : "-") + option->command, value);
            (void)POVMSObject_Delete(&single);
        }
    }
    return err;
}

int ProcessOptions::Set_INI_Option(INI_Parser_Table *option, char *param, POVMSObjectPtr obj)
{
    double floatval = 0.0;
    int intval = 0;
    int err = kNoErr;

    switch(option->type)
    {
        case kPOVMSType_Int:
            if(sscanf(param, "%d", &intval) == 1)
                err = POVMSUtil_SetInt(obj, option->key, intval);
            else
            {
                ParseError("Integer parameter expected for option '%s', found '%s'.", option->keyword, param);
                err = kParseErr;
            }
            break;
        case kPOVMSType_Float:
            if(sscanf(param, "%lf", &floatval) == 1)
                err = POVMSUtil_SetFloat(obj, option->key, floatval);
            else
            {
                ParseError("Floating-point parameter expected for option '%s', found '%s'.", option->keyword, param);
                err = kParseErr;
            }
            break;
        case kPOVMSType_Bool:
            err = POVMSUtil_SetBool(obj, option->key, IsTrue(param));
            break;
        case kPOVMSType_CString:
            err = POVMSUtil_SetString(obj, option->key, param);
            break;
        case kPOVMSType_UCS2String:
            err = POVMSUtil_SetFileNameString(obj, option->key, param);
            break;
        case kPOVMSType_WildCard:
            err = ReadSpecialOptionHandler(option, param, obj);
            break;
        default:
            err = kParseErr;
            break;
    }

    return err;
}

int ProcessOptions::Set_Switch(Cmd_Parser_Table *option, char *param, POVMSObjectPtr obj, bool is_on)
{
    double floatval = 0.0;
    int intval = 0;
    int err = 0;

    if(option->is_switch != kPOVMSType_Null)
    {
        err = POVMSUtil_SetBool(obj, option->is_switch, is_on);
        if(err != kNoErr)
            return err;
    }

    // If parameter is optional and none is specified by the user, we're done.
    if ((option->flags & kCmdOptFlag_Optional) && (static_cast<unsigned char>(*param) < ' '))
        return err;

    switch(option->type)
    {
        case kPOVMSType_Int:
            if(sscanf(param, "%d", &intval) == 1)
                err = POVMSUtil_SetInt(obj, option->key, intval);
            else
            {
                ParseError("Integer parameter expected for switch '%s', found '%s'.", option->command, param);
                err = kParseErr;
            }
            break;
        case kPOVMSType_Float:
            if(sscanf(param, "%lf", &floatval) == 1)
                err = POVMSUtil_SetFloat(obj, option->key, floatval);
            else
            {
                ParseError("Floating-point parameter expected for switch '%s', found '%s'.", option->command, param);
                err = kParseErr;
            }
            break;
        case kPOVMSType_Bool:
            err = POVMSUtil_SetBool(obj, option->key, IsTrue(param));
            break;
        case kPOVMSType_CString:
            err = POVMSUtil_SetString(obj, option->key, param);
            break;
        case kPOVMSType_UCS2String:
            err = POVMSUtil_SetFileNameString(obj, option->key, param);
            break;
        case kPOVMSType_WildCard:
            err = ReadSpecialSwitchHandler(option, param, obj, is_on);
            break;
        case kPOVMSType_Null:
            break;
        default:
            err = kParseErr;
            break;
    }

    return err;
}

}
// end of namespace pov_frontend
