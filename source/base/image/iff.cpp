//******************************************************************************
///
/// @file base/image/iff.cpp
///
/// Implementation of Electronic Arts Interleaved Bitmap (IFF-ILBM) image file
/// handling.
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
#include "base/image/iff.h"

// C++ variants of C standard header files
#include <cstdint>

// C++ standard header files
#include <memory>
#include <vector>

// POV-Ray header files (base module)
#include "base/fileinputoutput.h"
#include "base/image/colourspace.h"
#include "base/image/encoding.h"
#include "base/image/image.h"

// this must be the last file included
#include "base/povdebug.h"

namespace pov_base
{

namespace Iff
{

/*****************************************************************************
* Local preprocessor defines
******************************************************************************/

#define FORM 0x464f524dL
#define ILBM 0x494c424dL
#define BMHD 0x424d4844L
#define CAMG 0x43414d47L
#define CMAP 0x434d4150L
#define BODY 0x424f4459L
#define CMPNONE 0
#define CMPBYTERUN1 1
#define MSKHASMASK 1

#define EHB 0x80
#define HAM 0x800

/*****************************************************************************
* Type definitions
******************************************************************************/

struct Chunk_Header_Struct final
{
    std::int_fast32_t name;
    std::int_fast32_t size;
};

using CHUNK_HEADER = Chunk_Header_Struct; ///< @deprecated

/*****************************************************************************
* Static functions
******************************************************************************/

static int read_byte(IStream *file)
{
    int c;

    if ((c = file->Read_Byte()) == EOF)
        throw POV_EXCEPTION(kFileDataErr, "Unexpected EOF while reading IFF-ILBM file");
    return (c);
}

static int read_word(IStream *file)
{
    int result = read_byte(file) * 256;
    result += read_byte(file);
    return (result);
}

static std::int_fast32_t read_long(IStream *file)
{
    std::int_fast32_t result = 0;
    for (int i = 0; i < 4; i++)
        result = (result << 8) + read_byte(file);
    return (result);
}

Image *Read (IStream *file, const ImageReadOptions& options)
{
    int                             nPlanes = 0;
    int                             nMaskPlanes = 0;
    int                             hamBits;
    int                             hamValue;
    int                             compression = 0;
    int                             mask;
    int                             byte_index;
    int                             count;
    int                             viewmodes=0;
    int                             Previous_Red=0;
    int                             Previous_Green=0;
    int                             Previous_Blue=0;
    int                             colourmap_size = 0;
    int                             width = -1;
    int                             height = -1;
    std::unique_ptr<Image>          image;                  // (freed when the file turns out to be damaged)
    CHUNK_HEADER                    Chunk_Header;
    unsigned int                    r;
    unsigned int                    g;
    unsigned int                    b;
    std::uint_fast32_t              creg;
    Image::RGBMapEntry              entry;
    std::vector<Image::RGBMapEntry> colormap;

    // IFF files have no clearly defined gamma. As for other 8-bit formats without gamma information, presume sRGB unless
    // the user has chosen another default.
    GammaCurvePtr gamma;
    if (options.gammacorrect)
    {
        if (options.defaultGamma)
            gamma = TranscodingGammaCurve::Get(options.workingGamma, options.defaultGamma);
        else
            gamma = TranscodingGammaCurve::Get(options.workingGamma, SRGBGammaCurve::Get());
    }

    while (true)
    {
        Chunk_Header.name = read_long(file);
        Chunk_Header.size = read_long(file);

        switch (Chunk_Header.name)
        {
            case FORM:
                if (read_long(file) != ILBM)
                    throw POV_EXCEPTION(kFileDataErr, "Expected ILBM while reading IFF-ILBM file");
                break;

            case BMHD:
                width = read_word(file);
                height = read_word(file);
                options.CheckSize(width, height);
                read_word(file); /* x position ignored */
                read_word(file); /* y position ignored */
                nPlanes = read_byte(file);
                nMaskPlanes = (read_byte(file) == MSKHASMASK) ? 1 : 0; /* mask is skipped */
                compression = read_byte(file);
                if ((compression != CMPNONE) && (compression != CMPBYTERUN1))
                    throw POV_EXCEPTION(kFileDataErr, "Unsupported compression in IFF-ILBM file");
                read_byte(file); /* pad */
                read_word(file); /* Transparent colour ignored */
                read_word(file); /* Aspect ratio ignored */
                read_word(file); /* page width ignored */
                read_word(file); /* page height ignored */
                break;

            case CAMG:
                viewmodes = (int)read_long(file);  /* Viewmodes */
                if (viewmodes & HAM)
                    colourmap_size = 16;
                break;

            case CMAP:
                colourmap_size = (int) Chunk_Header.size / 3;
                Previous_Red = read_byte(file);
                Previous_Green = read_byte(file);
                Previous_Blue = read_byte(file);
                entry.red = Previous_Red / 255.0f;
                entry.green = Previous_Green / 255.0f;
                entry.blue = Previous_Blue / 255.0f;
                colormap.push_back (entry);
                for (int i = 1; i < colourmap_size; i++)
                {
                    entry.red = read_byte(file) / 255.0f;
                    entry.green = read_byte(file) / 255.0f;
                    entry.blue = read_byte(file) / 255.0f;
                    colormap.push_back (entry);
                }

                for (std::int_fast32_t i = colourmap_size * 3; i < Chunk_Header.size; i++)
                    read_byte(file);
                if (Chunk_Header.size & 1)
                    read_byte(file); /* chunks are padded to an even length */

                break;

            case BODY:
                if (width > 0 && height > 0)
                {
                    if ((nPlanes < 5) || (nPlanes > 8))
                        viewmodes &= ~HAM; // not possible with this number of planes

                    // "extra half-brite" pictures have 32 more colours, at half the brightness of those in the file
                    if (((viewmodes & (HAM | EHB)) == EHB) && (nPlanes == 6) && (colormap.size() == 32))
                    {
                        for (int i = 0; i < 32; i++)
                        {
                            entry.red = colormap[i].red / 2.0f;
                            entry.green = colormap[i].green / 2.0f;
                            entry.blue = colormap[i].blue / 2.0f;
                            colormap.push_back (entry);
                        }
                    }

                    ImageDataType imagetype = options.itype;
                    if (imagetype == ImageDataType::Undefined)
                        imagetype = ((viewmodes & HAM) != 0 || nPlanes == 24) ? Image::GetImageDataType(8, 3, false, gamma) : ImageDataType::Colour_Map;
                    if ((viewmodes & HAM) != 0 || nPlanes == 24)
                    {
                        image.reset(Image::Create (width, height, imagetype));
                        image->TryDeferDecoding(gamma, 255); // try to have gamma adjustment being deferred until image evaluation.
                    }
                    else
                    {
                        for (size_t i = 0; i < colormap.size(); i++)
                        {
                            colormap[i].red = GammaCurve::Decode(gamma, colormap[i].red);
                            colormap[i].green = GammaCurve::Decode(gamma, colormap[i].green);
                            colormap[i].blue = GammaCurve::Decode(gamma, colormap[i].blue);
                        }
                        image.reset(Image::Create (width, height, imagetype, colormap));
                    }
                    // NB: IFF-ILBM files don't use alpha, so premultiplied vs. non-premultiplied is not an issue

                    int rowlen = ((width + 15) / 16) * 2 ;
                    std::unique_ptr<unsigned char[]> row_bytes (new unsigned char [(nPlanes + nMaskPlanes) * rowlen]);

                    for (int row = 0; row < height; row++)
                    {
                        for (int plane = 0; plane < nPlanes + nMaskPlanes; plane++)
                        {
                            if (compression != CMPNONE)
                            {
                                int nBytes = 0;

                                while (nBytes != ((width + 15) / 16) * 2)
                                {
                                    unsigned char c = read_byte(file);

                                    if ((c >= 0) && (c <= 127))
                                    {
                                        if (c + 1 > rowlen - nBytes)
                                            throw POV_EXCEPTION(kFileDataErr, "Invalid data in IFF-ILBM file (run exceeds line width)");
                                        for (int k = 0; k <= c; k++)
                                            row_bytes[plane * rowlen + nBytes++] = (unsigned char)read_byte(file);
                                    }
                                    else
                                    {
                                        if ((c >= 129) && (c <= 255))
                                        {
                                            count = 257 - c;
                                            if (count > rowlen - nBytes)
                                                throw POV_EXCEPTION(kFileDataErr, "Invalid data in IFF-ILBM file (run exceeds line width)");
                                            c = read_byte(file);
                                            for (int k = 0; k < count; k++)
                                                row_bytes[plane * rowlen + nBytes++] = (unsigned char)c;
                                        }
                                    }
                                }
                            }
                            else
                                for (int k = 0; k < (((width + 15) / 16) * 2); k++)
                                    row_bytes[plane * rowlen + k] = (unsigned char)read_byte(file);
                        }

                        mask = 0x80;
                        byte_index = 0;

                        if ((viewmodes & HAM) && !colormap.empty())
                        {
                            // each row starts from the background colour
                            Previous_Red = (int)(colormap[0].red * 255.0 + 0.5);
                            Previous_Green = (int)(colormap[0].green * 255.0 + 0.5);
                            Previous_Blue = (int)(colormap[0].blue * 255.0 + 0.5);
                        }

                        for (int col = 0; col < width; col++)
                        {
                            creg = 0;

                            for (int plane = nPlanes - 1; plane >= 0; plane--)
                            {
                                creg *= 2;
                                if (row_bytes[plane * rowlen + byte_index] & mask)
                                    creg++;
                            }

                            if (viewmodes & HAM)
                            {
                                // 4 bits of colour value with 5 or 6 planes, 6 bits with 7 or 8 planes
                                hamBits = (nPlanes > 6) ? 6 : 4;
                                hamValue = creg & ((1 << hamBits) - 1);
                                hamValue = (hamValue << (8 - hamBits)) | (hamValue >> (2 * hamBits - 8));

                                switch ((int)(creg >> hamBits))
                                {
                                    case 0:
                                        if (creg >= colormap.size())
                                            throw POV_EXCEPTION(kFileDataErr, "IFF-ILBM color out of range in image");
                                        Previous_Red = r = (unsigned char)(colormap[creg].red * 255.0 + 0.5);
                                        Previous_Green = g = (unsigned char)(colormap[creg].green * 255.0 + 0.5);
                                        Previous_Blue = b = (unsigned char)(colormap[creg].blue * 255.0 + 0.5);
                                        break;

                                    case 1:
                                        r = (unsigned char)Previous_Red;
                                        g = (unsigned char)Previous_Green;
                                        Previous_Blue = b = (unsigned char)hamValue;
                                        break;

                                    case 2:
                                        Previous_Red = r = (unsigned char)hamValue;
                                        g = (unsigned char)Previous_Green;
                                        b = (unsigned char)Previous_Blue;
                                        break;

                                    case 3:
                                        r = (unsigned char)Previous_Red;
                                        Previous_Green = g = (unsigned char)hamValue;
                                        b = (unsigned char)Previous_Blue;
                                        break;

                                    default:
                                        throw POV_EXCEPTION(kFileDataErr, "Invalid data in IFF-ILBM file");
                                }
                                SetEncodedRGBValue (image.get(), col, row, gamma, 255, r, g, b);
                            }
                            else
                            {
                                if (nPlanes == 24)
                                {
                                    // the planes for red come first, those for blue last
                                    r = (unsigned char)(creg & 0xFF);
                                    g = (unsigned char)((creg >> 8) & 0xFF);
                                    b = (unsigned char)((creg >> 16) & 0xFF);
                                    SetEncodedRGBValue (image.get(), col, row, gamma, 255, r, g, b);
                                }
                                else
                                {
                                    if (creg >= colormap.size())
                                        throw POV_EXCEPTION(kFileDataErr, "IFF-ILBM color out of range in image");
                                    image->SetIndexedValue (col, row, creg);
                                }
                            }

                            mask >>= 1;

                            if (mask == 0)
                            {
                                mask = 0x80;
                                byte_index++;
                            }
                        }
                    }
                }
                else
                    throw POV_EXCEPTION(kFileDataErr, "Invalid IFF-ILBM file");
                return (image.release());

            default:
                for (std::int_fast32_t i = 0; i < Chunk_Header.size; i++)
                    if (file->Read_Byte() == EOF)
                        throw POV_EXCEPTION(kFileDataErr, "Unexpected EOF while reading IFF-ILBM file");
                if (Chunk_Header.size & 1)
                    read_byte(file); /* chunks are padded to an even length */
                break;
        }
    }
}

}
// end of namespace Iff

}
// end of namespace pov_base
