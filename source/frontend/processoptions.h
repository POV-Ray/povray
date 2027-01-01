//******************************************************************************
///
/// @file frontend/processoptions.h
///
/// This module contains all defines, typedefs, and prototypes for the
/// C++ interface of `processoptions.cpp`.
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

#ifndef POVRAY_FRONTEND_PROCESSOPTIONS_H
#define POVRAY_FRONTEND_PROCESSOPTIONS_H

// Module config header file must be the first file included within POV-Ray unit header files
#include "frontend/configfrontend.h"

// C++ variants of C standard header files
// C++ standard header files
#include <string>
#include <vector>

// POV-Ray header files (base module)
#include "base/stringtypes.h"
#include "base/textstream_fwd.h"

// POV-Ray header files (core module)
//  (none at the moment)

// POV-Ray header files (POVMS module)
#include "povms/povmscpp.h"

// POV-Ray header files (frontend module)
//  (none at the moment)

namespace pov_frontend
{

using namespace pov_base;

enum {
    kINIOptFlag_SuppressWrite   = 0x0001,   ///< Suppress when writing complete list of options
};

enum {
    kCmdOptFlag_Optional        = 0x0001,   ///< Parameter is optional
    kCmdOptFlag_Required        = 0x0002,   ///< Report a missing parameter as an error rather than ignore the switch
};

class ProcessOptions
{
    public:
        struct INI_Parser_Table final
        {
            const char  *keyword;
            POVMSType   key;
            POVMSType   type;
            int         flags;
        };

        struct Cmd_Parser_Table final
        {
            const char  *command;
            POVMSType   key;
            POVMSType   type;
            POVMSType   is_switch;
            int         flags;
        };

        /// One setting and where it was made; see @ref RecordOptions().
        struct OptionRecord
        {
            std::string file;       ///< Name of the INI file; empty for the command line.
            POV_LONG    line;       ///< Line in the file; 0 for the command line.
            std::string keyword;    ///< The setting, by its name in an INI file, also if a switch made it.
            std::string value;      ///< The value, as `Create_Ini` writes it.
        };
        typedef std::vector<OptionRecord> OptionRecords;

        ProcessOptions(INI_Parser_Table *, Cmd_Parser_Table *);
        virtual ~ProcessOptions();

        int ParseFile(const char *, POVMSObjectPtr);
        /// Reads a settings file such as `povray.ini`. As @ref ParseFile(), except that the name is taken as it is: no
        /// extension is added, it is not looked for in the library paths, and it cannot name a section.
        int ParseSettingsFile(const char *, POVMSObjectPtr);
        int ParseString(const char *, POVMSObjectPtr, bool singleswitch = false);

        /// Has every setting made from now on added to a list, in the order in which they are made.
        /// The settings themselves are not affected.
        /// @param  records     The list, which must exist as long as it is in use, or `nullptr` to stop this.
        void RecordOptions(OptionRecords *records) { option_records = records; }

        int WriteFile(const char *, POVMSObjectPtr);
        int WriteFile(OTextStream *, POVMSObjectPtr);

        static bool Matches(const char *, const char *);
        static bool IsTrue(const char *);
        static bool IsFalse(const char *);

        /// Gets a UCS2 attribute as UTF-8, replacing the contents of @p s.
        /// @todo This should be in the POVMS module.
        /// @note The attribute will be encoded as UCS2 with a trailing NUL byte.
        static int POVMSAttr_GetUTF8String(POVMSAttributePtr attr, POVMSType type, UTF8String& s);
        /// Stores a file name given as an option value, converted by @ref FileNameToUCS2String().
        /// @note The attribute will be encoded as UCS2 with a trailing NUL byte.
        static int POVMSAttr_SetFileNameString(POVMSAttributePtr, POVMSType, const char *);
        /// Stores a file name given as an option value, converted by @ref FileNameToUCS2String().
        /// @note The attribute will be encoded as UCS2 with a trailing NUL byte.
        static int POVMSUtil_SetFileNameString(POVMSObjectPtr, POVMSType, const char *);

        /// Converts a file name as given on the command line or in an INI file.
        /// All options stored as UCS2 strings are file names; see @ref POV_OPTION_FILE_NAMES_UTF8 for the rule.
        static UCS2String FileNameToUCS2String(const char *s);
        /// Converts the UTF-8 form of a stored file name into the bytes to write to an INI file,
        /// such that @ref FileNameToUCS2String() gives the stored name again.
        static std::string FileNameToINIString(const UTF8String& s);
        /// Converts a stored file name into the characters it stands for, for use as text, e.g. in the scene.
        /// Where names are held one character per byte (see @ref POV_OPTION_FILE_NAMES_UTF8), bytes that are
        /// well-formed UTF-8 as a whole are decoded as such.
        static UCS2String FileNameToText(const UCS2String& s);

        /// Writes a file name such that reading it from an INI file gives the same name again, whatever it contains.
        /// This is the inverse of @ref ExpandFileName() for a name in which nothing is to be replaced.
        std::string EscapeFileName(const std::string& name) const;

        /// Converts a number into text for an INI file, with as few digits as give the same number when it is read again.
        static std::string NumberToINIString(POVMSFloat value);

        static size_t ConvertUTF16ToUTF8(const UTF16 *source, UTF8String& dest);
        static size_t ConvertUCS2ToUTF8(const UCS2 *source, UTF8String& dest);
    protected:
        virtual int ReadSpecialOptionHandler(INI_Parser_Table *, char *, POVMSObjectPtr);
        virtual int ReadSpecialSwitchHandler(Cmd_Parser_Table *, char *, POVMSObjectPtr, bool);
        virtual int WriteSpecialOptionHandler(INI_Parser_Table *, POVMSObjectPtr, OTextStream *);
        virtual bool ProcessUnknownSwitch(char *, char *, POVMSObjectPtr);
        virtual int ProcessUnknownString(char *, POVMSObjectPtr);

        virtual ITextStream *OpenFileForRead(const char *, POVMSObjectPtr) = 0;
        virtual ITextStream *OpenSettingsFile(const char *) = 0;
        virtual OTextStream *OpenFileForWrite(const char *, POVMSObjectPtr) = 0;

        virtual void ParseError(const char *, ...);
        virtual void ParseErrorAt(ITextStream *, const char *, ...);
        virtual void WriteError(const char *, ...);

        /// Called for something that is probably a mistake but does not keep the settings from being used,
        /// so that a render goes on. (What ends the processing is reported by the functions above.)
        virtual void ParseWarning(const char *, ...);
        virtual void ParseWarningAt(ITextStream *, const char *, ...);

        /// The home folder of a user, without a separator at its end.
        /// @param  user    The name of the account, or empty for the user who runs the program.
        /// @return         `false` if there is no such account, or if it cannot be found out.
        virtual bool GetHomeFolder(const std::string& user, std::string& folder) const;

        /// The value of an environment variable.
        virtual bool GetEnvironmentValue(const std::string& name, std::string& value) const;

        /// The value of a variable that POV-Ray supplies itself, such as the folder it is installed in. By default there
        /// is none.
        virtual bool GetOwnVariable(const std::string& name, std::string& value) const;

        /// Replaces what stands for something else in a file name given as an option.
        ///
        /// These are `~/` and `~name/` at the start of the name, and, in an INI file only, variables anywhere in it. `$NAME`
        /// and `${NAME}` stand for an environment variable, `%NAME%` for one that POV-Ray supplies itself, or for either
        /// where @ref POV_OPTION_PERCENT_VARIABLES is set. On the command line, variables are the shell's job.
        ///
        /// A `$` or `%` that is part of the name although a variable would start there is written twice. Everywhere else it
        /// is an ordinary character.
        ///
        /// @return     `kNoErr`, or an error if something is not known, which has then been reported.
        int ExpandFileName(const char *param, std::string& result);

        /// Adds a setting to the list given to @ref RecordOptions(), if any.
        void RecordOption(const std::string& keyword, const std::string& value);
    private:
        /// Finds a variable in a file name in an INI file.
        /// @param  pos     Position of a `$` or `%`.
        /// @param  name    Is set to the name.
        /// @return         Number of characters that the variable takes up, or 0 if there is none here.
        size_t FindVariable(const std::string& s, size_t pos, std::string& name) const;

        INI_Parser_Table *parse_ini_table;
        Cmd_Parser_Table *parse_cmd_table;
        OptionRecords *option_records;
        ITextStream *current_file;

        int Output_INI_Option(INI_Parser_Table *, POVMSObjectPtr, OTextStream *);

        int Parse_INI_File(ITextStream *, const char *filename, const char *sectionname, POVMSObjectPtr);
        int Parse_INI_Specification(const char *, char *&, char *&);
        int Parse_INI_Skip_Space(ITextStream *, bool);
        int Parse_INI_Skip_Line(ITextStream *);
        int Parse_INI_Option(ITextStream *, POVMSObjectPtr, std::string& unknownkey);
        int Parse_INI_Switch(ITextStream *, int, POVMSObjectPtr);
        char *Parse_INI_String(ITextStream *, int endchr = -1, bool smartmode = false);
        bool Parse_INI_String_Smartmode(ITextStream *);
        char *Parse_Raw_INI_String(ITextStream *file);

        int Parse_CL(char *, POVMSObjectPtr, bool);
        void Parse_CL_Skip_Space(const char *&);
        int Parse_CL_Switch(const char *&, int , POVMSObjectPtr, bool);
        int Parse_CL_Option(const char *&, POVMSObjectPtr, bool);
        char *Parse_CL_String(const char *&, int endchr = -1);

        int Process_INI_Option(INI_Parser_Table *, char *, POVMSObjectPtr);
        int Process_Switch(Cmd_Parser_Table *, char *, POVMSObjectPtr, bool);
        int Set_INI_Option(INI_Parser_Table *, char *, POVMSObjectPtr);
        int Set_Switch(Cmd_Parser_Table *, char *, POVMSObjectPtr, bool);
        void RecordSettings(POVMSObjectPtr, const std::string& keyword, const std::string& value);
};

}
// end of namespace pov_frontend

#endif // POVRAY_FRONTEND_PROCESSOPTIONS_H
