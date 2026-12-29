//******************************************************************************
///
/// @file base/fileutil.cpp
///
/// Implementations related to file handling.
///
/// @todo   Describe more precisely.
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
#include "base/fileutil.h"

// C++ variants of C standard header files
#include <cctype>

// C++ standard header files
#include <string>

// POV-Ray header files (base module)
#include "base/builtinfiles.h"
#include "base/fileinputoutput.h"
#include "base/path.h"
#include "base/pov_err.h"
#include "base/stringutilities.h"

// this must be the last file included
#include "base/povdebug.h"

namespace pov_base
{

/*
// not used right now
struct POV_File_Restrictions final
{
    bool read_local;
    bool read_global;
    bool write_local;
    bool write_global;
};

POV_File_Restrictions gPOV_File_Restrictions[POV_File_Count] =
{
    { false, false, false, false }, // POV_File_Unknown
    { true,  true,  false, false }, // POV_File_Image_Targa
    { true,  true,  false, false }, // POV_File_Image_PNG
    { true,  true,  false, false }, // POV_File_Image_PPM
    { true,  true,  false, false }, // POV_File_Image_PGM
    { true,  true,  false, false }, // POV_File_Image_GIF
    { true,  true,  false, false }, // POV_File_Image_IFF
    { true,  true,  false, false }, // POV_File_Image_JPEG
    { true,  true,  false, false }, // POV_File_Image_TIFF
    { true,  true,  false, false }, // POV_File_Image_System
    { true,  false, false, false }, // POV_File_Text_POV
    { true,  false, false, false }, // POV_File_Text_INC
    { true,  false, false, false }, // POV_File_Text_INI
    { true,  true,  false, false }, // POV_File_Text_CSV
    { true,  true,  false, false }, // POV_File_Text_OBJ
    { true,  false, false, false }, // POV_File_Text_Stream
    { true,  true,  false, false }, // POV_File_Text_User
    { true,  true,  true,  false }, // POV_File_Data_DF3
    { true,  true,  true,  true  }, // POV_File_Data_RCA
    { true,  true,  true,  true  }, // POV_File_Data_LOG
    { true,  false, true,  false }  // POV_File_Font_TTF
};
*/

#ifndef POV_IS1
    #define POV_IS1 ""
#endif

#ifndef POV_IS2
    #define POV_IS2 ""
#endif

#ifndef POV_IS3
    #define POV_IS3 ""
#endif

#ifndef POV_IS4
    #define POV_IS4 ""
#endif

/// @todo   merge with @ref gFile_Type_To_Mask
POV_File_Extensions gPOV_File_Extensions[POV_File_Count] =
{
    {{ "",      "",      "",      ""      }}, // POV_File_Unknown
    {{ ".tga",  ".TGA",  "",      ""      }}, // POV_File_Image_Targa
    {{ ".png",  ".PNG",  "",      ""      }}, // POV_File_Image_PNG
    {{ ".ppm",  ".PPM",  "",      ""      }}, // POV_File_Image_PPM
    {{ ".pgm",  ".PGM",  "",      ""      }}, // POV_File_Image_PGM
    {{ ".gif",  ".GIF",  "",      ""      }}, // POV_File_Image_GIF
    {{ ".iff",  ".IFF",  ".lbm",  ".LBM"  }}, // POV_File_Image_IFF
    {{ ".jpg",  ".JPG",  ".jpeg", ".JPEG" }}, // POV_File_Image_JPEG
    {{ ".tif",  ".TIF",  ".tiff", ".TIFF" }}, // POV_File_Image_TIFF
    {{ ".bmp",  ".BMP",  "",      ""      }}, // POV_File_Image_BMP
    {{ ".exr",  ".EXR",  "",      ""      }}, // POV_File_Image_EXR
    {{ ".hdr",  ".HDR",  "",      ""      }}, // POV_File_Image_HDR
    {{ POV_IS1, POV_IS2, POV_IS3, POV_IS4 }}, // POV_File_Image_System
    {{ ".pov",  ".POV",  "",      ""      }}, // POV_File_Text_POV
    {{ ".inc",  ".INC",  "",      ""      }}, // POV_File_Text_INC
    {{ ".ini",  ".INI",  "",      ""      }}, // POV_File_Text_INI
    {{ ".csv",  ".CSV",  "",      ""      }}, // POV_File_Text_CSV
    {{ ".obj",  ".OBJ",  "",      ""      }}, // POV_File_Text_OBJ
    {{ ".txt",  ".TXT",  "",      ""      }}, // POV_File_Text_Stream
    {{ "",      "",      "",      ""      }}, // POV_File_Text_User
    {{ ".df3",  ".DF3",  "",      ""      }}, // POV_File_Data_DF3
    {{ ".rca",  ".RCA",  "",      ""      }}, // POV_File_Data_RCA
    {{ ".log",  ".LOG",  "",      ""      }}, // POV_File_Data_LOG
    {{ ".bak",  ".BAK",  "",      ""      }}, // POV_File_Data_Backup
    {{ ".ttf",  ".TTF",  "",      ""      }}, // POV_File_Font_TTF
    {{ "",      "",      "",      ""      }}  // POV_File_Data_Photons (no customary extension; never searched for)
};

/// @todo   merge with @ref gPOV_File_Extensions
const int gFile_Type_To_Mask [POV_File_Count] =
{
    NO_FILE,   // POV_File_Unknown
    TGA_FILE,  // POV_File_Image_Targa
    PNG_FILE,  // POV_File_Image_PNG
    PPM_FILE,  // POV_File_Image_PPM
    PGM_FILE,  // POV_File_Image_PGM
    GIF_FILE,  // POV_File_Image_GIF
    IFF_FILE,  // POV_File_Image_IFF
    JPEG_FILE, // POV_File_Image_JPEG
    TIFF_FILE, // POV_File_Image_TIFF
    BMP_FILE,  // POV_File_Image_BMP
    EXR_FILE,  // POV_File_Image_EXR
    HDR_FILE,  // POV_File_Image_HDR
    SYS_FILE,  // POV_File_Image_System
    NO_FILE,   // POV_File_Text_POV
    NO_FILE,   // POV_File_Text_INC
    NO_FILE,   // POV_File_Text_INI
    NO_FILE,   // POV_File_Text_CSV
    NO_FILE,   // POV_File_Text_OBJ
    NO_FILE,   // POV_File_Text_Stream
    NO_FILE,   // POV_File_Text_User
    NO_FILE,   // POV_File_Data_DF3
    NO_FILE,   // POV_File_Data_RCA
    NO_FILE,   // POV_File_Data_LOG
    NO_FILE,   // POV_File_Data_Backup
    NO_FILE,   // POV_File_Font_TTF
    NO_FILE    // POV_File_Data_Photons
};

int InferFileTypeFromExt(const UCS2String& ext)
{
    // TODO FIXME - better compare in the string domain

    std::string str = UCS2toSysString(ext);

    for (int i = 0; i < POV_File_Count; i++)
    {
        // TODO - checking whether extension matches is required at other places, too
        for (int j = 0; j < POV_FILE_EXTENSIONS_PER_TYPE; j ++)
        {
            if ( (strlen(gPOV_File_Extensions[i].ext[j]) > 0) &&
                 (pov_stricmp (gPOV_File_Extensions[i].ext[j], str.c_str()) == 0) )
            {
                return (i);
            }
        }
    }
    return NO_FILE;
}

SettingsFileNameClass ClassifySettingsFileName(const std::string& name)
{
#ifdef _WIN32
    const char* separators = "/\\:";
#else
    const char* separators = "/";
#endif
    std::string::size_type pos = name.find_last_of(separators);
    std::string file = (pos == std::string::npos) ? name : name.substr(pos + 1);

    // not tolower(), which follows the locale: in a Turkish one, `I` and `i` are not a pair
    for (std::string::iterator i = file.begin(); i != file.end(); ++i)
        if ((*i >= 'A') && (*i <= 'Z'))
            *i += 'a' - 'A';

    pos = file.rfind('.');
    const std::string extension = (pos == std::string::npos) ? std::string() : file.substr(pos);

    if ((extension == ".conf") || (file == "povray.ini"))
        return kSettingsFileName_Reserved;
    if (extension == ".ini")
        return kSettingsFileName_Ini;
    return kSettingsFileName_None;
}

/*****************************************************************************
*
* FUNCTION
*
*   Internal_Font_File
*
* INPUT
*   The numeric identifier of a built-in file
*
* OUTPUT
*
* RETURNS
*   An IStream for usage by the TTF analyser
*
* AUTHOR
*
*   POV-Ray Team
*
* DESCRIPTION
*
*   Provide a compiled font as a Stream for reading
*
* CHANGES
*
*   Creation. Oct 2012 [JG]
*
******************************************************************************/

/*
 * Default to povlogo.ttf (0)
 * 1 : TimeRoman (timrom.ttf), Serif
 * 2 : Cyrvetita (cyrvetic.ttf), Sans-Serif
 * 3 : Crystal (crystal.ttf), monospace sans serif
 *
 * To add a font, check first its license
 */
IStream *Internal_Font_File(int font_id)
{
    const char *name;

    switch(font_id)
    {
        case 1:     name = "timrom.ttf";    break;
        case 2:     name = "cyrvetic.ttf";  break;
        case 3:     name = "crystal.ttf";   break;
        default:    name = "povlogo.ttf";   break;
    }

    // the fonts are among the built-in standard include files (see base/builtinfiles.h),
    // whatever the render's use of those for files named in the scene
    const BuiltinFileEntry *entry = FindBuiltinFile(ASCIItoUCS2String(name));
    if (entry == nullptr)
        throw POV_EXCEPTION(kCannotOpenFileErr, std::string("Internal font '") + name + "' is not built into this program.");

    return OpenBuiltinFile(*entry);
}

//******************************************************************************

}
// end of namespace pov_base
