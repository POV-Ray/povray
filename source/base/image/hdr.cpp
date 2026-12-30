//******************************************************************************
///
/// @file base/image/hdr.cpp
///
/// Implementation of Radiance RGBE High Dynamic Range (HDR) image file
/// handling.
///
/// @author Christopher Cason
/// @author Christoph Lipka
/// @author Based on MegaPOV HDR code written by Mael and Christoph Hormann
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
#include "base/image/hdr.h"

// C++ variants of C standard header files
//  (none at the moment)

// C++ standard header files
#include <algorithm>
#include <memory>
#include <string>

// POV-Ray header files (base module)
#include "base/fileinputoutput.h"
#include "base/safemath.h"
#include "base/types.h"
#include "base/image/colourspace.h"
#include "base/image/dither.h"
#include "base/image/encoding.h"
#include "base/image/image.h"
#include "base/image/metadata.h"

// this must be the last file included
#include "base/povdebug.h"

namespace pov_base
{

namespace HDR
{

/*****************************************************************************
* Local preprocessor defines
******************************************************************************/

#define  MINELEN        8       /* minimum scanline length for encoding */
#define  MAXELEN        0x7fff  /* maximum scanline length for encoding */
#define  MINRUN         4       /* minimum run length */

/*****************************************************************************
* Local typedefs
******************************************************************************/

typedef unsigned char RGBE[4]; // red, green, blue, exponent

/// Order in which the pixels are stored in the file.
struct Orientation
{
    bool byColumns;     ///< Scanlines are columns of the image, not rows.
    bool reverseLines;  ///< First scanline is the bottom row or rightmost column.
    bool reversePixels; ///< Scanlines run from right to left or from bottom to top.
};

void GetRGBE(RGBE rgbe, const Image *image, int col, int row, const GammaCurvePtr& gamma, DitherStrategy& dither);
void SetRGBE(const unsigned char *scanline, Image *image, int line, int length, const GammaCurvePtr& gamma, const Orientation& orientation);
void ReadOldLine(unsigned char *scanline, int width, IStream *file, bool atStart);

/*****************************************************************************
* Code
******************************************************************************/
void GetRGBE(RGBE rgbe, const Image *image, int col, int row, const GammaCurvePtr& gamma, DitherStrategy& dh)
{
    DitherStrategy::ColourOffset linOff, encOff;
    dh.GetOffset(col,row,linOff,encOff);

    RGBColour rgbColour;
    GetEncodedRGBValue(image, col, row, gamma, rgbColour);

    rgbColour += linOff.getRGB();
    RadianceHDRColour rgbeColour(rgbColour,encOff.getRGB());
    for (int i = 0; i < 4; i ++)
        rgbe[i] = (*rgbeColour)[i];

    rgbColour -= RGBColour(rgbeColour);
    linOff.setRGB(rgbColour);
    dh.SetError(col,row,linOff);
}

void SetRGBE(const unsigned char *scanline, Image *image, int line, int length, const GammaCurvePtr& gamma, const Orientation& orientation)
{
    if(orientation.reverseLines)
        line = (orientation.byColumns ? image->GetWidth() : image->GetHeight()) - 1 - line;

    for(int i = 0; i < length; i++)
    {
        int pixel = orientation.reversePixels ? length - 1 - i : i;
        int x = orientation.byColumns ? line : pixel;
        int y = orientation.byColumns ? pixel : line;
        RadianceHDRColour rgbeColour;
        for (int j = 0; j < 4; j ++)
            (*rgbeColour)[j] = scanline[j];
        SetEncodedRGBValue(image, x, y, gamma, RGBColour(rgbeColour));
        scanline += 4;
    }
}

/// Reads a scanline, or the rest of one, that is stored pixel by pixel.
/// @param  atStart     Whether this is a whole scanline, so that there is no pixel in front of the first one.
void ReadOldLine(unsigned char *scanline, int width, IStream *file, bool atStart)
{
    int rshift = 0;
    unsigned char b;

    while(width > 0)
    {
        if(!file->Read_Byte(scanline[0]) || !file->Read_Byte(scanline[1]) || !file->Read_Byte(scanline[2]) || !file->Read_Byte(b))
            throw POV_EXCEPTION(kFileDataErr, "Invalid HDR file (unexpected EOF)");

        scanline[3] = b;

        if((scanline[0] == 1) && (scanline[1] == 1) && (scanline[2] == 1))
        {
            // Several of these in a row form one number, its lowest 8 bits first.
            const POV_ULONG count = static_cast<POV_ULONG>(scanline[3]) << rshift;

            if(count > static_cast<POV_ULONG>(width))
                throw POV_EXCEPTION(kFileDataErr, "Invalid HDR file (run exceeds line width)");
            if(atStart && (count != 0))
                throw POV_EXCEPTION(kFileDataErr, "Invalid HDR file (run without a pixel to repeat)");

            for(POV_ULONG i = count; i > 0; i--)
            {
                memcpy(scanline, scanline - 4, 4);
                scanline += 4;
                width--;
            }
            rshift = std::min(rshift + 8, 32); // no scanline is wide enough for more
        }
        else
        {
            scanline += 4;
            width--;
            rshift = 0;
            atStart = false;
        }
    }
}

/// Reads a line of the header, up to and excluding its end, which is LF or CR or a pair of both.
///
/// The pixels begin right behind the last line, and their first byte can be 10 or 13, just like the second byte of a pair.
/// So a pair counts as the end of this line only if that fits the lines before it.
///
/// @param  ending      How the line before ended (empty for the first line); it is set to the ending of this line.
/// @return             `false` if there is nothing left to read.
static bool ReadHeaderLine(IStream *file, char *line, size_t size, std::string& ending)
{
    size_t length = 0;
    bool any = false;
    unsigned char c, next;

    while((length + 1 < size) && file->Read_Byte(c))
    {
        any = true;
        if((c == '\n') || (c == '\r'))
        {
            const bool pairFits = (c == '\r') ? (ending != "\r") : (ending.empty() || (ending == "\n\r"));
            ending = char(c);
            if(file->Read_Byte(next))
            {
                if(pairFits && (next == ((c == '\r') ? '\n' : '\r')))
                    ending += char(next);
                else
                    file->UnRead_Byte(next);
            }
            break;
        }
        line[length++] = char(c);
    }
    line[length] = '\0';

    return any;
}

Image *Read(IStream *file, const ImageReadOptions& options)
{
    char line[2048];
    std::string lineEnding;
    char *s;
    char s1[3];
    char s2[3];
    unsigned char b;
    unsigned char val;
    float e;
    float exposure = 1.0;
    unsigned int width;     // length of a scanline (the height of the image if stored by columns)
    unsigned int height;    // number of scanlines (the width of the image if stored by columns)
    Orientation orientation;
    std::unique_ptr<Image> image;                       // (freed when the file turns out to be damaged)
    ImageDataType imagetype = options.itype;

    // Radiance HDR files store linear color values by default, so never convert unless the user overrides
    // (e.g. to handle a non-compliant file).
    GammaCurvePtr gamma;
    if (options.gammacorrect)
    {
        if (options.gammaOverride)
            gamma = TranscodingGammaCurve::Get(options.workingGamma, options.defaultGamma);
        else
            gamma = TranscodingGammaCurve::Get(options.workingGamma, NeutralGammaCurve::Get());
    }

    while(*file)
    {
        if((ReadHeaderLine(file, line, sizeof(line), lineEnding) == false) || (line[0] == '-') || (line[0] == '+'))
            break;

        // TODO: what do we do with exposure?
        if(strncmp(line, "EXPOSURE", 8) == 0)
        {
            if ((s = strchr(line, '=')) != nullptr)
            {
                if(sscanf(s + 1, "%f", &e) == 1)
                    exposure *= e;
            }
        }
    }

    if(sscanf(line, "%2[+-XY] %u %2[+-XY] %u\n", s1, &height, s2, &width) != 4)
        throw POV_EXCEPTION(kFileDataErr, "Bad HDR file header");

    // The first axis is that from one scanline to the next, the second is that along a scanline. The usual order, from top
    // to bottom and from left to right, is `-Y height +X width`.
    orientation.byColumns = (s1[1] == 'X');
    if(((s1[0] != '+') && (s1[0] != '-')) || ((s2[0] != '+') && (s2[0] != '-')) ||
       (s1[1] != (orientation.byColumns ? 'X' : 'Y')) || (s2[1] != (orientation.byColumns ? 'Y' : 'X')))
        throw POV_EXCEPTION(kFileDataErr, "Bad HDR file header");
    orientation.reverseLines  = (s1[0] == (orientation.byColumns ? '-' : '+'));
    orientation.reversePixels = (s2[0] == (orientation.byColumns ? '+' : '-'));

    if(imagetype == ImageDataType::Undefined)
        imagetype = ImageDataType::RGBFT_Float; // TODO - A dedicated RGB_Float container would be more space efficient.

    if((width == 0) || (height == 0))
        throw POV_EXCEPTION(kFileDataErr, "Invalid HDR file (image has no pixels)");
    options.CheckSize(width, height);

    if(orientation.byColumns)
        image.reset(Image::Create(height, width, imagetype));
    else
        image.reset(Image::Create(width, height, imagetype));
    // NB: HDR files don't use alpha, so premultiplied vs. non-premultiplied is not an issue

    std::unique_ptr<unsigned char[]> scanline(new unsigned char[SafeUnsignedProduct<size_t>(4u, width)]);
    for(int row = 0; row < height; row++)
    {
        // determine scanline type
        if((width < MINELEN) | (width > MAXELEN))
        {
            ReadOldLine(scanline.get(), width, file, true);
            SetRGBE(scanline.get(), image.get(), row, width, gamma, orientation);
            continue;
        }

        if(file->Read_Byte(b) == false)
            throw POV_EXCEPTION(kFileDataErr, "Incomplete HDR file");

        if(b != 2)
        {
            file->UnRead_Byte(b);

            ReadOldLine(scanline.get(), width, file, true);
            SetRGBE(scanline.get(), image.get(), row, width, gamma, orientation);
            continue;
        }

        scanline[1] = file->Read_Byte();
        scanline[2] = file->Read_Byte();

        if(file->Read_Byte(b) == false)
            throw POV_EXCEPTION(kFileDataErr, "Incomplete or invalid HDR file");

        if((scanline[1] != 2) || ((scanline[2] & 128) != 0))
        {
            scanline[0] = 2;
            scanline[3] = b;

            ReadOldLine(scanline.get() + 4, width - 1, file, false);
            SetRGBE(scanline.get(), image.get(), row, width, gamma, orientation);
            continue;
        }

        if((((int) scanline[2] << 8) | b) != width)
            throw POV_EXCEPTION(kFileDataErr, "Invalid HDR file (length mismatch)");

        for(int i = 0; i < 4; i++)
        {
            for(int j = 0; j < width; )
            {
                if(file->Read_Byte(b) == false)
                    throw POV_EXCEPTION(kFileDataErr, "Invalid HDR file (unexpected EOF)");

                if(b > 128)
                {
                    // run
                    b &= 127;

                    if(file->Read_Byte(val) == false)
                        throw POV_EXCEPTION(kFileDataErr, "Invalid HDR file (unexpected EOF)");

                    if((unsigned int) b > width - j)
                        throw POV_EXCEPTION(kFileDataErr, "Invalid HDR file (run exceeds line width)");

                    while(b--)
                        scanline[j++ * 4 + i] = (unsigned char) val;
                }
                else
                {
                    if((unsigned int) b > width - j)
                        throw POV_EXCEPTION(kFileDataErr, "Invalid HDR file (run exceeds line width)");

                    while(b--)
                    {
                        if(file->Read_Byte(val) == false)
                            throw POV_EXCEPTION(kFileDataErr, "Invalid HDR file (unexpected EOF)");

                        scanline[j++ * 4 + i] = (unsigned char) val;
                    }
                }
            }
        }

        SetRGBE(scanline.get(), image.get(), row, width, gamma, orientation);
    }

    return image.release();
}

void Write(OStream *file, const Image *image, const ImageWriteOptions& options)
{
    int width = image->GetWidth();
    int height = image->GetHeight();
    int cnt = 1;
    int c2;
    RGBE rgbe;

    // Radiance HDR format mandates that colours are encoded linearly.
    GammaCurvePtr gamma = TranscodingGammaCurve::Get(options.workingGamma, NeutralGammaCurve::Get());
    DitherStrategy& dither = *options.ditherStrategy;

    file->printf("#?RADIANCE\n");
    if (options.metadata)
    {
        Metadata meta;
        file->printf("SOFTWARE=%s\n", meta.getSoftware().c_str());
        file->printf("CREATION_TIME=%s\n" ,meta.getDateTime().c_str());
        if (!meta.getComment1().empty())
            file->printf("COMMENT=%s\n", meta.getComment1().c_str());
        if (!meta.getComment2().empty())
            file->printf("COMMENT=%s\n", meta.getComment2().c_str());
        if (!meta.getComment3().empty())
            file->printf("COMMENT=%s\n", meta.getComment3().c_str());
        if (!meta.getComment4().empty())
            file->printf("COMMENT=%s\n", meta.getComment4().c_str());
    }

    file->printf("FORMAT=32-bit_rle_rgbe\n");
    file->printf("\n");
    file->printf("-Y %d +X %d\n", height, width);

    std::unique_ptr<RGBE[]> scanline(new RGBE[width]);

    for(int row = 0; row < height; row++)
    {
        if((width < MINELEN) | (width > MAXELEN))
        {
            for(int col = 0; col < width; col++)
            {
                GetRGBE(rgbe, image, col, row, gamma, dither);

                if(file->write(&rgbe, sizeof(RGBE)) == false)
                    throw POV_EXCEPTION(kFileDataErr, "Failed to write data to HDR file");
            }
        }
        else
        {
            // put magic header
            file->Write_Byte(2);
            file->Write_Byte(2);
            file->Write_Byte(width >> 8);
            file->Write_Byte(width & 255);

            // convert pixels
            for(int col = 0; col < width; col++)
                GetRGBE(scanline[col], image, col, row, gamma, dither);

            // put components seperately
            for(int i = 0; i < 4; i++)
            {
                for(int col = 0; col < width; col += cnt)
                {
                    int beg = 0;

                    // find next run
                    for(beg = col; beg < width; beg += cnt)
                    {
                        cnt = 1;
                        while((cnt < 127) && (beg + cnt < width) && (scanline[beg + cnt][i] == scanline[beg][i]))
                            cnt++;

                        // long enough ?
                        if(cnt >= MINRUN)
                            break;
                    }

                    if(beg - col > 1 && beg - col < MINRUN)
                    {
                        c2 = col + 1;
                        while(scanline[c2++][i] == scanline[col][i])
                        {
                            if(c2 == beg)
                            {
                                // short run
                                file->Write_Byte(128 + beg - col);

                                if(file->Write_Byte(scanline[col][i]) == false)
                                    throw POV_EXCEPTION(kFileDataErr, "Failed to write data to HDR file");

                                col = beg;
                                break;
                            }
                        }
                    }
                    while(col < beg)
                    {
                        // write non-run
                        if((c2 = beg - col) > 128)
                            c2 = 128;

                        file->Write_Byte(c2);

                        while(c2--)
                        {
                            if(file->Write_Byte(scanline[col++][i]) == false)
                                throw POV_EXCEPTION(kFileDataErr, "Failed to write data to HDR file");
                        }
                    }
                    if(cnt >= MINRUN)
                    {
                        // write run
                        file->Write_Byte(128 + cnt);

                        if(file->Write_Byte(scanline[beg][i]) == false)
                            throw POV_EXCEPTION(kFileDataErr, "Failed to write data to HDR file");
                    }
                    else
                        cnt = 0;
                }
            }
        }
    }
}

}
// end of namespace HDR

}
// end of namespace pov_base
