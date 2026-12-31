//******************************************************************************
///
/// @file tests/source/tests_images.cpp
///
/// Tests for the readers of picture files.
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

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/fileinputoutput.h"
#include "base/stringutilities.h"
#include "base/image/colourspace.h"
#include "base/image/image.h"

#include "core/support/imageutil.h"

// this must be the last file included
#include "base/povdebug.h"

using pov_base::Image;
typedef pov_base::ImageReadOptions ReadOptions;
typedef pov_base::ImageWriteOptions WriteOptions;
using pov_base::ImageDataType;

namespace
{

//******************************************************************************
// Making files
//
// All files are made here, byte by byte, from the description of their format, and not with
// POV-Ray's own writers.
//******************************************************************************

typedef std::string Bytes;

/// Bytes given as hexadecimal digits; spaces are ignored.
Bytes Hex(const std::string& digits)
{
    Bytes result;
    int high = -1;
    for (char c : digits)
    {
        if (c == ' ')
            continue;
        int digit = (c <= '9') ? c - '0' : (c | 0x20) - 'a' + 10;
        if (high < 0)
            high = digit;
        else
        {
            result += char(high * 16 + digit);
            high = -1;
        }
    }
    return result;
}

Bytes Byte(unsigned v) { return Bytes(1, char(v & 0xFF)); }
Bytes Le16(unsigned v) { return Byte(v) + Byte(v >> 8); }
Bytes Le32(unsigned v) { return Le16(v & 0xFFFF) + Le16(v >> 16); }
Bytes Be16(unsigned v) { return Byte(v >> 8) + Byte(v); }
Bytes Be32(unsigned v) { return Be16(v >> 16) + Be16(v & 0xFFFF); }

/// Numbers of colours in a palette, row by row from the top; one character per pixel, `0` to `9`, then `a` and up.
typedef std::vector<std::string> Indices;

unsigned Index(char c) { return (c <= '9') ? c - '0' : c - 'a' + 10; }

/// Packs one row of indices, first pixel in the highest bits, and pads it to a multiple of `align` bytes.
Bytes PackRow(const std::string& row, unsigned bits, unsigned align)
{
    Bytes result;
    unsigned byte = 0, filled = 0;
    for (char c : row)
    {
        byte = (byte << bits) | Index(c);
        filled += bits;
        if (filled == 8)
        {
            result += Byte(byte);
            byte = filled = 0;
        }
    }
    if (filled > 0)
        result += Byte(byte << (8 - filled));
    while (result.size() % align != 0)
        result += Byte(0);
    return result;
}

Bytes PackRows(const Indices& rows, unsigned bits, unsigned align, bool bottomUp = false)
{
    Bytes result;
    for (size_t i = 0; i < rows.size(); ++i)
        result += PackRow(rows[bottomUp ? rows.size() - 1 - i : i], bits, align);
    return result;
}

//******************************************************************************
// Reading them
//******************************************************************************

/// Reads a picture and describes it as text: its size, then its rows from the top, separated by ` / `, with each pixel
/// as `rrggbb`, or as `rrggbb:aa` if it is not opaque. If the reader refuses the file, the text is `error`, and
/// `message` tells why.
std::string Read(Image::ImageFileType type, const Bytes& file, std::string *message = nullptr, const ReadOptions& options = ReadOptions())
{
    // An own block of exactly this size, so that a memory checker notices any access past the end of the file.
    std::unique_ptr<unsigned char[]> data(new unsigned char[file.size()]);
    std::copy(file.begin(), file.end(), data.get());
    pov_base::IMemStream stream(data.get(), file.size(), "test");
    std::unique_ptr<Image> image;

    try
    {
        image.reset(Image::Read(type, &stream, options));
    }
    catch (const pov_base::Exception& e)
    {
        if (message != nullptr)
            *message = e.what();
        return "error";
    }
    if (image == nullptr)
        return "error"; // a TIFF file that the TIFF library cannot open; the caller reports it

    std::string result = std::to_string(image->GetWidth()) + "x" + std::to_string(image->GetHeight()) + ":";
    for (unsigned y = 0; y < image->GetHeight(); ++y)
    {
        if (y > 0)
            result += " /";
        for (unsigned x = 0; x < image->GetWidth(); ++x)
        {
            float r, g, b, a;
            char text[32];
            image->GetRGBAValue(x, y, r, g, b, a);
            std::snprintf(text, sizeof(text), " %02lx%02lx%02lx", std::lround(r * 255), std::lround(g * 255), std::lround(b * 255));
            result += text;
            if (a != 1.0f)
            {
                std::snprintf(text, sizeof(text), ":%02lx", std::lround(a * 255));
                result += text;
            }
        }
    }
    return result;
}

/// Reads two files directly one after the other, and gives the second picture. If the reader does not set one of its
/// variables, that is likely to have its value from the first file still.
std::unique_ptr<Image> ReadAfter(Image::ImageFileType type, const Bytes& before, const Bytes& file)
{
    pov_base::IMemStream stream1(reinterpret_cast<const unsigned char*>(before.data()), before.size(), "test");
    pov_base::IMemStream stream2(reinterpret_cast<const unsigned char*>(file.data()), file.size(), "test");
    std::unique_ptr<Image> image1(Image::Read(type, &stream1));
    return std::unique_ptr<Image>(Image::Read(type, &stream2));
}

/// The text @ref Read gives for a picture with a palette (colours as `rrggbb`, separated by spaces).
std::string Expected(const Indices& rows, const std::string& palette)
{
    std::string result = std::to_string(rows[0].size()) + "x" + std::to_string(rows.size()) + ":";
    for (size_t y = 0; y < rows.size(); ++y)
    {
        if (y > 0)
            result += " /";
        for (char c : rows[y])
            result += " " + palette.substr(Index(c) * 7, 6);
    }
    return result;
}

/// Reads a file cut short at every length. As long as something is missing that the picture needs, the reader must
/// refuse the file; a cut behind that point must not change the picture.
void CheckCutShort(Image::ImageFileType type, const Bytes& file, size_t needed)
{
    const std::string whole = Read(type, file);
    BOOST_REQUIRE_NE(whole, "error");
    for (size_t length = 0; length < file.size(); ++length)
        BOOST_TEST_CONTEXT("cut after " << length << " of " << file.size() << " bytes")
            BOOST_CHECK_EQUAL(Read(type, file.substr(0, length)), (length < needed) ? "error" : whole);
}

struct Case
{
    std::string name;
    Bytes file;
    std::string expected;
};

void CheckAll(Image::ImageFileType type, const std::vector<Case>& cases)
{
    for (const Case& c : cases)
        BOOST_TEST_CONTEXT(c.name)
            BOOST_CHECK_EQUAL(Read(type, c.file), c.expected);
}

//******************************************************************************
// IFF
//******************************************************************************

/// Electronic Arts' "EA IFF 85" and its supplement "ILBM".
namespace IffFile
{

const unsigned EHB = 0x80;
const unsigned HAM = 0x800;

Bytes Chunk(const char *name, const Bytes& data)
{
    return name + Be32(unsigned(data.size())) + data + ((data.size() % 2 != 0) ? Byte(0) : Bytes());
}

Bytes Form(const Bytes& chunks)
{
    return "FORM" + Be32(unsigned(4 + chunks.size())) + "ILBM" + chunks;
}

Bytes Header(unsigned width, unsigned height, unsigned planes, unsigned masking = 0, unsigned compression = 0)
{
    return Chunk("BMHD", Be16(width) + Be16(height) + Be16(0) + Be16(0) + Byte(planes) + Byte(masking) + Byte(compression) +
                         Byte(0) + Be16(0) + Byte(10) + Byte(11) + Be16(320) + Be16(200));
}

Bytes Palette(const std::string& colours) { return Chunk("CMAP", Hex(colours)); }

/// The planes of all rows. Pixels are numbers here, as they can have up to 24 bits.
Bytes Planes(const std::vector<std::vector<unsigned>>& rows, unsigned planes, bool packed = false, bool withMask = false)
{
    Bytes result;
    for (const std::vector<unsigned>& row : rows)
    {
        for (unsigned plane = 0; plane < planes + (withMask ? 1 : 0); ++plane)
        {
            Bytes line((row.size() + 15) / 16 * 2, char(0));
            for (size_t x = 0; x < row.size(); ++x)
                if ((plane == planes) || ((row[x] >> plane) & 1))
                    line[x / 8] = char(line[x / 8] | (0x80 >> (x % 8)));
            if (!packed)
                result += line;
            else if (line.find_first_not_of(line[0]) == Bytes::npos)
                result += Byte(unsigned(257 - line.size())) + line[0]; // a run of equal bytes
            else
                result += Byte(unsigned(line.size() - 1)) + line;      // bytes as they are
        }
    }
    return result;
}

std::vector<std::vector<unsigned>> Numbers(const Indices& rows)
{
    std::vector<std::vector<unsigned>> result;
    for (const std::string& row : rows)
    {
        result.emplace_back();
        for (char c : row)
            result.back().push_back(Index(c));
    }
    return result;
}

}

//******************************************************************************
// TIFF
//******************************************************************************

/// TIFF revision 6.0.
class TiffFile
{
public:

    enum Type { kShort = 3, kLong = 4 };

    explicit TiffFile(bool bigEndian = false) : mBigEndian(bigEndian) {}

    TiffFile& Tag(unsigned tag, Type type, const std::vector<unsigned>& values)
    {
        mTags.push_back(Entry{ tag, type, values });
        return *this;
    }

    /// The file, with the given strips behind everything else. Tags have to be added in ascending order; those for the
    /// strips are added here, and `rowsPerStrip` is left out if it is zero.
    Bytes Make(const std::vector<Bytes>& strips, unsigned rowsPerStrip)
    {
        std::vector<Entry> tags(mTags);
        std::vector<unsigned> offsets(strips.size(), 0), sizes;
        for (const Bytes& strip : strips)
            sizes.push_back(unsigned(strip.size()));
        Insert(tags, Entry{ 273, kLong, offsets });
        if (rowsPerStrip != 0)
            Insert(tags, Entry{ 278, kLong, { rowsPerStrip } });
        Insert(tags, Entry{ 279, kLong, sizes });

        unsigned extra = unsigned(8 + 2 + 12 * tags.size() + 4);
        unsigned position = extra;
        for (const Entry& e : tags)
            if (Size(e) > 4)
                position += Size(e);
        for (Entry& e : tags)
        {
            if (e.tag != 273)
                continue;
            for (size_t i = 0; i < strips.size(); ++i)
            {
                e.values[i] = position;
                position += sizes[i];
            }
        }

        Bytes result = (mBigEndian ? "MM" : "II") + Short(42) + Long(8) + Short(unsigned(tags.size()));
        Bytes data;
        for (const Entry& e : tags)
        {
            Bytes values;
            for (unsigned v : e.values)
                values += (e.type == kShort) ? Short(v) : Long(v);
            result += Short(e.tag) + Short(e.type) + Long(unsigned(e.values.size()));
            if (values.size() > 4)
            {
                result += Long(unsigned(extra + data.size()));
                data += values;
            }
            else
            {
                values.resize(4, char(0));
                result += values;
            }
        }
        result += Long(0) + data;
        for (const Bytes& strip : strips)
            result += strip;
        return result;
    }

private:

    struct Entry
    {
        unsigned tag;
        Type type;
        std::vector<unsigned> values;
    };

    bool mBigEndian;
    std::vector<Entry> mTags;

    Bytes Short(unsigned v) const { return mBigEndian ? Be16(v) : Le16(v); }
    Bytes Long(unsigned v) const { return mBigEndian ? Be32(v) : Le32(v); }

    static unsigned Size(const Entry& e) { return unsigned(e.values.size() * (e.type == kShort ? 2 : 4)); }

    static void Insert(std::vector<Entry>& tags, const Entry& e)
    {
        std::vector<Entry>::iterator i = tags.begin();
        while ((i != tags.end()) && (i->tag < e.tag))
            ++i;
        tags.insert(i, e);
    }
};

/// A picture with a palette. Colours not given are magenta, so that a wrong index shows.
TiffFile PaletteTiff(const Indices& rows, unsigned bits, const std::string& palette, bool bigEndian = false, unsigned orientation = 0, unsigned compression = 1)
{
    std::vector<unsigned> map(3u << bits, 0xFFFF);
    for (unsigned i = 0; i < (1u << bits); ++i)
    {
        Bytes colour = (i * 7 < palette.size()) ? Hex(palette.substr(i * 7, 6)) : Hex("ff00ff");
        for (unsigned c = 0; c < 3; ++c)
            map[(c << bits) + i] = (unsigned char)(colour[c]) * 257u;
    }
    TiffFile file(bigEndian);
    file.Tag(256, TiffFile::kShort, { unsigned(rows[0].size()) }).Tag(257, TiffFile::kShort, { unsigned(rows.size()) })
        .Tag(258, TiffFile::kShort, { bits }).Tag(259, TiffFile::kShort, { compression }).Tag(262, TiffFile::kShort, { 3 });
    if (orientation != 0)
        file.Tag(274, TiffFile::kShort, { orientation });
    file.Tag(277, TiffFile::kShort, { 1 }).Tag(320, TiffFile::kShort, map);
    return file;
}

/// A picture without a palette.
TiffFile PlainTiff(unsigned width, unsigned height, unsigned photometric, const std::vector<unsigned>& bits)
{
    TiffFile file;
    file.Tag(256, TiffFile::kShort, { width }).Tag(257, TiffFile::kShort, { height }).Tag(258, TiffFile::kShort, bits)
        .Tag(259, TiffFile::kShort, { 1 }).Tag(262, TiffFile::kShort, { photometric })
        .Tag(277, TiffFile::kShort, { unsigned(bits.size()) });
    return file;
}

//******************************************************************************
// BMP
//******************************************************************************

/// Microsoft's description of BITMAPFILEHEADER and BITMAPINFOHEADER. The palette is given as `rrggbb`, separated by
/// spaces; `coloursUsed` is the number in the header, where 0 stands for all that the depth allows.
Bytes BmpFile(int width, int height, unsigned bits, const std::string& palette, const Bytes& pixels,
              unsigned compression = 0, unsigned headerSize = 40, unsigned coloursUsed = 0)
{
    Bytes map;
    for (size_t i = 0; i < palette.size(); i += 7)
        map += Hex(palette.substr(i + 4, 2) + palette.substr(i + 2, 2) + palette.substr(i, 2) + "00");
    Bytes header = Le32(headerSize) + Le32(unsigned(width)) + Le32(unsigned(height)) + Le16(1) + Le16(bits) + Le32(compression) +
                   Le32(unsigned(pixels.size())) + Le32(2835) + Le32(2835) + Le32(coloursUsed) + Le32(0);
    header.resize(headerSize, char(0));
    unsigned start = unsigned(14 + header.size() + map.size());
    return "BM" + Le32(unsigned(start + pixels.size())) + Le32(0) + Le32(start) + header + map + pixels;
}

//******************************************************************************
// Radiance HDR
//******************************************************************************

/// A picture whose pixels are the given grey values, scanline by scanline in the order of the file, not packed. (Not 1: a
/// pixel of 1, 1, 1 stands for a repetition.)
Bytes HdrFile(const std::string& sizeLine, const std::vector<unsigned>& values, const std::string& lineEnd = "\n")
{
    Bytes result = "#?RADIANCE" + lineEnd + "FORMAT=32-bit_rle_rgbe" + lineEnd + lineEnd + sizeLine + lineEnd;
    for (unsigned v : values)
        result += Byte(v) + Byte(v) + Byte(v) + Byte(128 + 8); // v * 2^(136-128) / 256
    return result;
}

/// Like @ref Read, but with the pixels as whole grey values, which a Radiance picture can have.
std::string ReadHdr(const Bytes& file)
{
    std::unique_ptr<unsigned char[]> data(new unsigned char[file.size()]);
    std::copy(file.begin(), file.end(), data.get());
    pov_base::IMemStream stream(data.get(), file.size(), "test");
    std::unique_ptr<Image> image;

    try
    {
        image.reset(Image::Read(Image::HDR, &stream));
    }
    catch (const pov_base::Exception&)
    {
        return "error";
    }

    std::string result = std::to_string(image->GetWidth()) + "x" + std::to_string(image->GetHeight()) + ":";
    for (unsigned y = 0; y < image->GetHeight(); ++y)
    {
        if (y > 0)
            result += " /";
        for (unsigned x = 0; x < image->GetWidth(); ++x)
        {
            float r, g, b;
            image->GetRGBValue(x, y, r, g, b);
            result += " " + std::to_string(int(std::floor(g)));
        }
    }
    return result;
}

//******************************************************************************
// Targa
//******************************************************************************

/// Truevision's "TGA File Format Specification", version 2.0. `attributeBits` is the number of alpha bits per pixel that
/// the file declares; the palette, if any, is given ready-made.
Bytes TargaFile(unsigned type, unsigned width, unsigned height, unsigned bits, unsigned attributeBits, const Bytes& pixels,
                bool topDown = true, unsigned paletteLength = 0, unsigned paletteBits = 0, const Bytes& palette = Bytes())
{
    return Byte(0) + Byte(paletteLength > 0 ? 1 : 0) + Byte(type) + Le16(0) + Le16(paletteLength) + Byte(paletteBits) +
           Le16(0) + Le16(0) + Le16(width) + Le16(height) + Byte(bits) + Byte(attributeBits | (topDown ? 0x20 : 0)) +
           palette + pixels;
}

//******************************************************************************
// GIF
//******************************************************************************

/// CompuServe's "Graphics Interchange Format", versions 87a and 89a. The size of the palette is a power of two. The
/// pixels are not really compressed: there is a clear code before each of them.
Bytes GifFile(const Indices& rows, const std::string& palette, bool sorted, const Bytes& extension = Bytes(), bool gif89 = true)
{
    unsigned colours = unsigned((palette.size() + 1) / 7);
    unsigned bits = 1;
    while ((1u << bits) < colours)
        ++bits;
    const unsigned codeSize = std::max(bits, 2u);

    Bytes codes;
    unsigned buffer = 0, filled = 0;
    auto put = [&](unsigned code)
    {
        buffer |= code << filled;
        for (filled += codeSize + 1; filled >= 8; filled -= 8, buffer >>= 8)
            codes += Byte(buffer);
    };
    for (const std::string& row : rows)
        for (char c : row)
        {
            put(1u << codeSize);
            put(Index(c));
        }
    put((1u << codeSize) + 1);
    if (filled > 0)
        codes += Byte(buffer);

    Bytes result = (gif89 ? "GIF89a" : "GIF87a") + Le16(unsigned(rows[0].size())) + Le16(unsigned(rows.size())) +
                   Byte(0x80 | ((bits - 1) << 4) | (sorted ? 0x08 : 0) | (bits - 1)) + Byte(0) + Byte(0) + Hex(palette) +
                   extension + "," + Le16(0) + Le16(0) + Le16(unsigned(rows[0].size())) + Le16(unsigned(rows.size())) + Byte(0) +
                   Byte(codeSize);
    for (size_t i = 0; i < codes.size(); i += 255)
    {
        Bytes block = codes.substr(i, 255);
        result += Byte(unsigned(block.size())) + block;
    }
    return result + Byte(0) + ";";
}

/// `count` different colours.
std::string ManyColours(unsigned count)
{
    std::string result;
    for (unsigned i = 0; i < count; ++i)
    {
        char text[16];
        std::snprintf(text, sizeof(text), "%s%02x%02x%02x", (i > 0) ? " " : "", i, 255 - i, (i * 7) & 0xFF);
        result += text;
    }
    return result;
}

/// A file to write to, which is removed again when it is closed.
class TemporaryFile final : public pov_base::OStream
{
public:

    TemporaryFile() : OStream(pov_base::ASCIItoUCS2String("stdout")) // (a name that opens no file)
    {
#ifdef _WIN32
        char *name = _tempnam(nullptr, "povtests");
        f = (name != nullptr) ? std::fopen(name, "w+bD") : nullptr;
        std::free(name);
#else
        f = std::tmpfile();
#endif
        fail = (f == nullptr);
    }

    Bytes Content()
    {
        Bytes result;
        BOOST_REQUIRE(f != nullptr);
        std::rewind(f);
        for (int c = std::fgetc(f); c != EOF; c = std::fgetc(f))
            result += char(c);
        return result;
    }
};

//******************************************************************************
// PNG
//******************************************************************************

/// The W3C's "Portable Network Graphics (PNG) Specification", and RFC 1950 and 1951 for the packed data in it.
namespace PngFile
{

enum ColourType { kGrey = 0, kColour = 2, kPalette = 3, kGreyAlpha = 4, kColourAlpha = 6 };

unsigned Crc(const Bytes& data)
{
    unsigned crc = 0xFFFFFFFFu;
    for (char c : data)
    {
        crc ^= (unsigned char)(c);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320u : 0u);
    }
    return crc ^ 0xFFFFFFFFu;
}

Bytes Chunk(const std::string& name, const Bytes& data)
{
    return Be32(unsigned(data.size())) + name + data + Be32(Crc(name + data));
}

/// Data in the form of zlib, but not really compressed.
Bytes Zlib(const Bytes& data)
{
    Bytes result = Hex("7801");
    size_t position = 0;
    do
    {
        const unsigned size = unsigned(std::min(data.size() - position, size_t(65535)));
        result += Byte((position + size == data.size()) ? 1 : 0) + Le16(size) + Le16(~size & 0xFFFF) + data.substr(position, size);
        position += size;
    }
    while (position < data.size());

    unsigned a = 1, b = 0;
    for (char c : data)
    {
        a = (a + (unsigned char)(c)) % 65521;
        b = (b + a) % 65521;
    }
    return result + Be32((b << 16) | a);
}

/// 1 + 258 * `runs` zeros in the form of zlib, really compressed: a zero, and then again and again the 258 bytes behind it.
Bytes ZlibZeros(unsigned runs)
{
    Bytes result = Hex("7801");
    unsigned byte = 0, filled = 0;
    auto put = [&](const char *bits)
    {
        for (; *bits != '\0'; ++bits)
        {
            byte |= unsigned(*bits - '0') << filled;
            if (++filled == 8)
            {
                result += Byte(byte);
                byte = filled = 0;
            }
        }
    };
    put("110");             // the last block, with the codes that need no table in the file
    put("00110000");        // the byte 0
    for (unsigned i = 0; i < runs; ++i)
        put("1100010100000"); // 258 bytes, from 1 byte before
    put("0000000");         // the end
    if (filled > 0)
        result += Byte(byte);
    return result + Be32((((1 + 258 * runs) % 65521) << 16) | 1);
}

/// A file with the given chunks between its header and its pixels. The rows come without the byte for the filter.
Bytes File(unsigned width, unsigned height, unsigned depth, ColourType type, const std::vector<Bytes>& rows, const Bytes& chunks = Bytes())
{
    Bytes pixels;
    for (const Bytes& row : rows)
        pixels += Byte(0) + row;
    return Hex("89504e470d0a1a0a") +
           Chunk("IHDR", Be32(width) + Be32(height) + Byte(depth) + Byte(type) + Byte(0) + Byte(0) + Byte(0)) + chunks +
           Chunk("IDAT", Zlib(pixels)) + Chunk("IEND", Bytes());
}

}

//******************************************************************************
// OpenEXR
//******************************************************************************

#ifndef OPENEXR_MISSING

/// The OpenEXR project's "OpenEXR File Layout", without compression.
class ExrFile
{
public:

    /// @param rows     The picture; its colours are `rrggbb`, where each part is 00, 80 or ff.
    ExrFile(const Indices& rows, const std::string& palette) :
        mRows(rows), mPalette(palette), mLeft(0), mTop(0), mTileWidth(0), mTileHeight(0), mBlockLength(0), mHasBlockLength(false),
        mWidth(unsigned(rows[0].size())), mHeight(unsigned(rows.size()))
    {}

    /// Where the picture's upper left corner is; it need not be 0, 0.
    ExrFile& At(int left, int top) { mLeft = left; mTop = top; return *this; }
    /// Stores the picture in tiles instead of scanlines.
    ExrFile& Tiles(unsigned width, unsigned height) { mTileWidth = width; mTileHeight = height; return *this; }
    /// Makes the first block claim another length than it has.
    ExrFile& FirstBlockLength(int length) { mBlockLength = length; mHasBlockLength = true; return *this; }
    /// Makes the header claim another size than the picture has.
    ExrFile& ClaimSize(unsigned width, unsigned height) { mWidth = width; mHeight = height; return *this; }
    /// Adds an attribute behind all others.
    ExrFile& Add(const Bytes& attribute) { mMore += attribute; return *this; }

    static Bytes Attribute(const std::string& name, const std::string& type, const Bytes& data)
    {
        return name + Byte(0) + type + Byte(0) + Le32(unsigned(data.size())) + data;
    }

    static Bytes Box(int left, int top, int right, int bottom)
    {
        return Le32(unsigned(left)) + Le32(unsigned(top)) + Le32(unsigned(right)) + Le32(unsigned(bottom));
    }

    /// A list of channels, each named by one character, with 16-bit (type 1) or 32-bit values (type 2).
    static Bytes Channels(const std::string& names, unsigned type = 1)
    {
        Bytes result;
        for (char c : names)
            result += Bytes(1, c) + Byte(0) + Channel(type);
        return result + Byte(0);
    }
    static Bytes Channel(unsigned type) { return Le32(type) + Le32(0) + Le32(1) + Le32(1); }

    Bytes Make() const
    {
        const Bytes start = Hex("762f3101") + Le32(2 | ((mTileWidth > 0) ? 0x200 : 0)) + Attributes() + Byte(0);
        const std::vector<Bytes> blocks = Blocks();
        return start + Table(blocks, start.size() + 8 * blocks.size()) + Join(blocks);
    }

    /// A file with two images, of which POV-Ray reads the first one.
    static Bytes TwoImages(const ExrFile& first, const ExrFile& second)
    {
        const Bytes start = Hex("762f3101") + Le32(2 | 0x1000) + first.PartAttributes("first") + Byte(0) +
                            second.PartAttributes("second") + Byte(0) + Byte(0);
        std::vector<Bytes> blocks1 = first.Blocks(), blocks2 = second.Blocks();
        for (Bytes& block : blocks1)
            block = Le32(0) + block;
        for (Bytes& block : blocks2)
            block = Le32(1) + block;
        const size_t position = start.size() + 8 * (blocks1.size() + blocks2.size());
        const Bytes body1 = Join(blocks1);
        return start + Table(blocks1, position) + Table(blocks2, position + body1.size()) + body1 + Join(blocks2);
    }

private:

    Indices mRows;
    std::string mPalette;
    int mLeft, mTop;
    unsigned mTileWidth, mTileHeight;
    int mBlockLength;
    bool mHasBlockLength;
    unsigned mWidth, mHeight;
    Bytes mMore;

    Bytes Attributes() const
    {
        Bytes result = Attribute("channels", "chlist", Channels("BGR")) +
                       Attribute("compression", "compression", Byte(0)) +
                       Attribute("dataWindow", "box2i", Box(mLeft, mTop, mLeft + int(mWidth) - 1, mTop + int(mHeight) - 1)) +
                       Attribute("displayWindow", "box2i", Box(0, 0, 9, 9)) +
                       Attribute("lineOrder", "lineOrder", Byte(0)) +
                       Attribute("pixelAspectRatio", "float", Hex("0000803f")) +
                       Attribute("screenWindowCenter", "v2f", Hex("00000000 00000000")) +
                       Attribute("screenWindowWidth", "float", Hex("0000803f"));
        if (mTileWidth > 0)
            result += Attribute("tiles", "tiledesc", Le32(mTileWidth) + Le32(mTileHeight) + Byte(0));
        return result + mMore;
    }

    /// The attributes of one image in a file with several of them, which are not in tiles.
    Bytes PartAttributes(const std::string& name) const
    {
        return Attributes() + Attribute("name", "string", name) + Attribute("type", "string", "scanlineimage") +
               Attribute("chunkCount", "int", Le32(mHeight));
    }

    std::vector<Bytes> Blocks() const
    {
        const unsigned width = unsigned(mRows[0].size()), height = unsigned(mRows.size());
        std::vector<Bytes> blocks;
        if (mTileWidth == 0)
        {
            for (unsigned y = 0; y < height; ++y)
            {
                const Bytes pixels = Halves(mRows[y]);
                blocks.push_back(Le32(unsigned(mTop + int(y))) + Length(pixels, blocks.empty()) + pixels);
            }
            return blocks;
        }
        for (unsigned y = 0; y < height; y += mTileHeight)
            for (unsigned x = 0; x < width; x += mTileWidth)
            {
                Bytes pixels;
                for (unsigned row = y; row < std::min(height, y + mTileHeight); ++row)
                    pixels += Halves(mRows[row].substr(x, mTileWidth));
                blocks.push_back(Le32(x / mTileWidth) + Le32(y / mTileHeight) + Le32(0) + Le32(0) + Length(pixels, blocks.empty()) + pixels);
            }
        return blocks;
    }

    /// Where in the file each block is, if the first one is at `position`.
    static Bytes Table(const std::vector<Bytes>& blocks, size_t position)
    {
        Bytes result;
        for (const Bytes& block : blocks)
        {
            result += Le32(unsigned(position)) + Le32(0);
            position += block.size();
        }
        return result;
    }

    static Bytes Join(const std::vector<Bytes>& blocks)
    {
        Bytes result;
        for (const Bytes& block : blocks)
            result += block;
        return result;
    }

    Bytes Length(const Bytes& pixels, bool first) const
    {
        return Le32((first && mHasBlockLength) ? unsigned(mBlockLength) : unsigned(pixels.size()));
    }

    /// The pixels of one row, first all their blue parts, then green, then red.
    Bytes Halves(const std::string& row) const
    {
        Bytes result;
        for (int part = 2; part >= 0; --part)
            for (char c : row)
            {
                const std::string value = mPalette.substr(Index(c) * 7 + part * 2, 2);
                result += Le16((value == "ff") ? 0x3C00 : (value == "80") ? 0x3800 : 0);
            }
        return result;
    }
};

#endif // OPENEXR_MISSING

const std::string kFour = "000000 ff0000 00ff00 ffffff";    ///< a palette of four colours

}

BOOST_AUTO_TEST_SUITE( ImageFiles )

    // Expected values are those of the formats' own descriptions, which are named above. Where changes.txt describes the
    // behaviour as well, the test says so.

    BOOST_AUTO_TEST_CASE( SizeLimit )
    {
        // A program can limit the number of pixels (`maxPixels` in the options for reading, see there). A picture of just as many is read.
        const Indices rows = { "0123", "3210" };
        struct Picture { std::string name; Image::ImageFileType type; Bytes file; unsigned pixels; };
        std::vector<Picture> pictures = {
            { "IFF",        Image::IFF, IffFile::Form(IffFile::Header(4, 2, 2) + IffFile::Palette(kFour) +
                                                      IffFile::Chunk("BODY", IffFile::Planes(IffFile::Numbers(rows), 2))), 8 },
            { "BMP",        Image::BMP, BmpFile(4, 2, 4, kFour, PackRows(rows, 4, 4, true), 0, 40, 4), 8 },
            { "BMP without palette", Image::BMP, BmpFile(2, 1, 24, "", Hex("0000ff 302010 0000")), 2 },
            { "Radiance HDR", Image::HDR, HdrFile("-Y 2 +X 3", { 21, 22, 23, 24, 25, 26 }), 6 },
            { "Targa",      Image::TGA, TargaFile(2, 2, 1, 24, 0, Hex("0000ff 302010")), 2 },
            { "GIF",        Image::GIF, GifFile(rows, kFour, false), 8 },
            { "PGM",        Image::PGM, "P5\n4 2\n255\n" + Hex("00102030 40506070"), 8 },
            { "PPM",        Image::PPM, "P6\n2 1\n255\n" + Hex("ff0000 102030"), 2 },
        };
#ifndef LIBTIFF_MISSING
        pictures.push_back({ "TIFF", Image::TIFF, PaletteTiff(rows, 4, kFour).Make({ PackRows(rows, 4, 1) }, 2), 8 });
        pictures.push_back({ "TIFF without palette", Image::TIFF, PlainTiff(2, 1, 2, { 8, 8, 8 }).Make({ Hex("ff0000 102030") }, 1), 2 });
#endif
#ifndef LIBJPEG_MISSING
        // one block of 8 by 8 pixels, all of the same grey
        pictures.push_back({ "JPEG", Image::JPEG, Hex("ffd8 ffdb0043 00") + Bytes(64, char(1)) + Hex("ffc0000b 08 0008 0008 01 011100") +
                                                  Hex("ffc40014 00 01") + Bytes(15, char(0)) + Hex("00 ffc40014 10 01") + Bytes(15, char(0)) +
                                                  Hex("00 ffda0008 01 0100 003f00 3f ffd9"), 64 });
#endif
#ifndef LIBPNG_MISSING
        pictures.push_back({ "PNG", Image::PNG, PngFile::File(2, 1, 8, PngFile::kColour, { Hex("ff0000 102030") }), 2 });
        pictures.push_back({ "PNG with a palette", Image::PNG, PngFile::File(4, 2, 2, PngFile::kPalette, { PackRow("0123", 2, 1), PackRow("3210", 2, 1) },
                                                                             PngFile::Chunk("PLTE", Hex(kFour))), 8 });
        pictures.push_back({ "PNG in grey", Image::PNG, PngFile::File(4, 1, 8, PngFile::kGrey, { Hex("0055aaff") }), 4 });
#endif
#ifndef OPENEXR_MISSING
        pictures.push_back({ "OpenEXR", Image::EXR, ExrFile(rows, kFour).Make(), 8 });
#endif

        for (const Picture& p : pictures)
            BOOST_TEST_CONTEXT(p.name)
            {
                const std::string whole = Read(p.type, p.file);
                BOOST_CHECK_NE(whole, "error");
                ReadOptions options;
                BOOST_CHECK_EQUAL(options.maxPixels, 0u);
                options.maxPixels = p.pixels;
                BOOST_CHECK_EQUAL(Read(p.type, p.file, nullptr, options), whole);
                for (unsigned less : { p.pixels - 1, 1u })
                {
                    std::string message;
                    options.maxPixels = less;
                    BOOST_CHECK_EQUAL(Read(p.type, p.file, &message, options), "error");
                    BOOST_CHECK_NE(message.find("too large"), std::string::npos);
                }
            }
    }

    BOOST_AUTO_TEST_CASE( InterpolatedIndex )
    {
        // changes.txt: "A `material_map` with `interpolate 3` or `4` no longer shows specks of the material before the right one"
        // Where all pixels around a point have the same number in the palette, interpolation gives that number.
        std::vector<Image::RGBMapEntry> palette;
        for (unsigned i = 0; i < 256; ++i)
            palette.push_back(Image::RGBMapEntry(i / 255.0f, 0.0f, 0.0f));
        for (int type : { pov::NO_INTERPOLATION, pov::BILINEAR, pov::BICUBIC, pov::NORMALIZED_DIST })
            for (unsigned number : { 0u, 1u, 5u, 77u, 255u })
                BOOST_TEST_CONTEXT("interpolate " << type << ", index " << number)
                {
                    pov::ImageData map;
                    map.data = Image::Create(8, 8, ImageDataType::Colour_Map, palette);
                    map.iwidth = map.iheight = 8;
                    map.width = map.height = 8.0f;
                    map.Interpolation_Type = type;
                    for (unsigned y = 0; y < 8; ++y)
                        for (unsigned x = 0; x < 8; ++x)
                            map.data->SetIndexedValue(x, y, (unsigned char)(number));
                    unsigned wrong = 0;
                    for (int y = 0; y < 97; ++y)
                        for (int x = 0; x < 97; ++x)
                        {
                            pov::RGBFTColour colour;
                            int index = -2;
                            pov::image_colour_at(&map, 2.0 + x * (4.0 / 97.0), 2.0 + y * (4.0 / 97.0), colour, &index);
                            wrong += (index != int(number));
                        }
                    BOOST_CHECK_EQUAL(wrong, 0u);
                }
    }

    /// The colour of a picture of 4 by 4 pixels in the middle, as an `image_map` shows it: "red green blue filter transmit", in thousandths.
    /// The picture has the colour (0.8, 0.4, 0.2) everywhere. `premultiplied` is what the reader says about the data; `alpha` < 0: none.
    std::string ColourInImageMap(ImageDataType type, float alpha, bool premultiplied, float filterAll, float transmitAll, bool before38, int interpolation)
    {
        pov::ImageData map;
        map.data = Image::Create(4, 4, type);
        map.data->SetPremultiplied(premultiplied);
        const float f = (premultiplied && (alpha >= 0.0f)) ? alpha : 1.0f;
        for (unsigned y = 0; y < 4; ++y)
            for (unsigned x = 0; x < 4; ++x)
            {
                if (alpha >= 0.0f)
                    map.data->SetRGBAValue(x, y, 0.8f * f, 0.4f * f, 0.2f * f, alpha);
                else
                    map.data->SetRGBValue(x, y, 0.8f, 0.4f, 0.2f);
            }
        map.iwidth = map.iheight = 4;
        map.width = map.height = 4.0f;
        map.Interpolation_Type = interpolation;
        map.AllFilter = filterAll;
        map.AllTransmit = transmitAll;
        map.AllTransmitLegacyMode = before38;
        pov::RGBFTColour colour;
        int index;
        pov::image_colour_at(&map, 2.25, 1.75, colour, &index, false);
        std::string result;
        for (double value : { colour.red(), colour.green(), colour.blue(), colour.filter(), colour.transm() })
            result += (result.empty() ? "" : " ") + std::to_string(std::lround(value * 1000.0));
        return result;
    }

    BOOST_AUTO_TEST_CASE( TransparentAsAWhole )
    {
        // "You can give the entire image a `filter` or `transmit` value using `filter all` or `transmit all`", says the documentation. If the
        // picture has an alpha channel, its opacity is multiplied by that of the scene since version 3.8. The colour stays as it is.
        for (int interpolation : { pov::NO_INTERPOLATION, pov::BILINEAR, pov::BICUBIC, pov::NORMALIZED_DIST })
            BOOST_TEST_CONTEXT("interpolate " << interpolation)
            {
                for (bool premultiplied : { false, true })
                    for (ImageDataType type : { ImageDataType::RGB_Int8, ImageDataType::RGB_Int16 })
                    {
                        BOOST_CHECK_EQUAL(ColourInImageMap(type, -1.0f, premultiplied, 0.0f,  0.0f, false, interpolation), "800 400 200 0 0");
                        BOOST_CHECK_EQUAL(ColourInImageMap(type, -1.0f, premultiplied, 0.0f,  0.5f, false, interpolation), "800 400 200 0 500");
                        BOOST_CHECK_EQUAL(ColourInImageMap(type, -1.0f, premultiplied, 0.75f, 0.0f, false, interpolation), "800 400 200 750 0");
                        BOOST_CHECK_EQUAL(ColourInImageMap(type, -1.0f, premultiplied, 0.25f, 0.5f, false, interpolation), "800 400 200 250 500");
                    }
                for (bool premultiplied : { false, true })
                {
                    BOOST_CHECK_EQUAL(ColourInImageMap(ImageDataType::RGBA_Int16, 1.0f, premultiplied, 0.25f, 0.5f, false, interpolation), "800 400 200 250 500");
                    BOOST_CHECK_EQUAL(ColourInImageMap(ImageDataType::RGBA_Int16, 0.6f, premultiplied, 0.0f,  0.0f, false, interpolation), "800 400 200 0 400");
                    BOOST_CHECK_EQUAL(ColourInImageMap(ImageDataType::RGBA_Int16, 0.6f, premultiplied, 0.25f, 0.5f, false, interpolation), "800 400 200 150 700");
                }
            }
    }

    BOOST_AUTO_TEST_CASE( TransparentAsAWholeBefore38 )
    {
        // In scenes for older versions the transparency of the scene is added to that of the picture. The colour stays as it is there, too, also
        // if the data has been multiplied by the alpha, as in TIFF and OpenEXR files.
        for (int interpolation : { pov::NO_INTERPOLATION, pov::BILINEAR, pov::BICUBIC, pov::NORMALIZED_DIST })
            for (bool premultiplied : { false, true })
                BOOST_TEST_CONTEXT("interpolate " << interpolation << (premultiplied ? ", premultiplied" : ""))
                {
                    BOOST_CHECK_EQUAL(ColourInImageMap(ImageDataType::RGB_Int8,   -1.0f, premultiplied, 0.0f,  0.5f, true, interpolation), "800 400 200 0 500");
                    BOOST_CHECK_EQUAL(ColourInImageMap(ImageDataType::RGB_Int8,   -1.0f, premultiplied, 0.75f, 0.0f, true, interpolation), "800 400 200 750 0");
                    BOOST_CHECK_EQUAL(ColourInImageMap(ImageDataType::RGBA_Int16,  1.0f, premultiplied, 0.25f, 0.5f, true, interpolation), "800 400 200 250 500");
                    BOOST_CHECK_EQUAL(ColourInImageMap(ImageDataType::RGBA_Int16,  0.6f, premultiplied, 0.75f, 0.0f, true, interpolation), "800 400 200 750 400");
                    BOOST_CHECK_EQUAL(ColourInImageMap(ImageDataType::RGBA_Int16,  0.6f, premultiplied, 0.25f, 0.5f, true, interpolation), "800 400 200 250 900");
                }
    }

    BOOST_AUTO_TEST_CASE( NearestColour )
    {
        // A colour that is written to a picture with a palette becomes the colour of the palette that comes nearest.
        const struct { float r, g, b; unsigned nearest; } table[] = {
            { 0.0f, 0.0f, 0.0f, 0 }, { 1.0f, 0.0f, 0.0f, 1 }, { 0.0f, 1.0f, 0.0f, 2 }, { 0.0f, 0.0f, 1.0f, 3 }, { 1.0f, 1.0f, 1.0f, 4 },
            { 0.1f, 0.1f, 0.0f, 0 }, { 0.9f, 0.1f, 0.1f, 1 }, { 0.1f, 0.8f, 0.2f, 2 }, { 0.1f, 0.1f, 0.9f, 3 }, { 0.9f, 1.0f, 0.9f, 4 },
        };
        const float palette[5][3] = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 1, 1, 1 } };
        std::vector<Image::RGBMapEntry> plain;
        std::vector<Image::RGBAMapEntry> withAlpha;
        std::vector<Image::RGBFTMapEntry> withTransmit;
        for (const auto& c : palette)
        {
            plain.push_back(Image::RGBMapEntry(c[0], c[1], c[2]));
            withAlpha.push_back(Image::RGBAMapEntry(c[0], c[1], c[2], 1.0f));
            withTransmit.push_back(Image::RGBFTMapEntry(c[0], c[1], c[2], 0.0f, 0.0f));
        }
        std::unique_ptr<Image> images[] = {
            std::unique_ptr<Image>(Image::Create(1, 1, ImageDataType::Colour_Map, plain)),
            std::unique_ptr<Image>(Image::Create(1, 1, ImageDataType::Colour_Map, withAlpha)),
            std::unique_ptr<Image>(Image::Create(1, 1, ImageDataType::Colour_Map, withTransmit)),
        };
        for (const auto& row : table)
            for (const auto& image : images)
                BOOST_TEST_CONTEXT(row.r << " " << row.g << " " << row.b << ", palette " << (&image - images))
                {
                    image->SetRGBValue(0, 0, row.r, row.g, row.b);
                    BOOST_CHECK_EQUAL(unsigned(image->GetIndexedValue(0, 0)), row.nearest);
                }

        // the alpha counts as well
        withAlpha.push_back(Image::RGBAMapEntry(1.0f, 0.0f, 0.0f, 0.0f));
        std::unique_ptr<Image> image(Image::Create(1, 1, ImageDataType::Colour_Map, withAlpha));
        image->SetRGBAValue(0, 0, 1.0f, 0.0f, 0.0f, 0.1f);
        BOOST_CHECK_EQUAL(unsigned(image->GetIndexedValue(0, 0)), 5u);
        image->SetRGBAValue(0, 0, 1.0f, 0.0f, 0.0f, 0.9f);
        BOOST_CHECK_EQUAL(unsigned(image->GetIndexedValue(0, 0)), 1u);
    }

    BOOST_AUTO_TEST_SUITE( Iff )

        using namespace IffFile;

        BOOST_AUTO_TEST_CASE( Palette )
        {
            // changes.txt: "IFF (ILBM) pictures can be read again"
            const Indices rows = { "0123", "3210", "1122" };
            const Bytes start = Header(4, 3, 2) + IffFile::Palette(kFour);
            const Bytes startPacked = Header(4, 3, 2, 0, 1) + IffFile::Palette(kFour);
            const std::string expected = Expected(rows, kFour);

            CheckAll(Image::IFF, {
                { "not packed",         Form(start + Chunk("BODY", Planes(Numbers(rows), 2))), expected },
                { "packed",             Form(startPacked + Chunk("BODY", Planes(Numbers(rows), 2, true))), expected },
                { "one plane",          Form(Header(4, 1, 1) + IffFile::Palette("102030 405060") + Chunk("BODY", Planes(Numbers({ "0110" }), 1))),
                                        "4x1: 102030 405060 405060 102030" },
                { "a part of odd length that POV-Ray does not know",
                                        Form(Header(4, 3, 2) + Chunk("ANNO", "odd") + IffFile::Palette(kFour) + Chunk("BODY", Planes(Numbers(rows), 2))), expected },
                { "a part of even length that POV-Ray does not know",
                                        Form(Header(4, 3, 2) + Chunk("ANNO", "even") + IffFile::Palette(kFour) + Chunk("BODY", Planes(Numbers(rows), 2))), expected },
                { "a palette of odd length",
                                        Form(Header(3, 1, 2) + IffFile::Palette("000000 ff0000 00ff00") + Chunk("BODY", Planes(Numbers({ "210" }), 2))),
                                        "3x1: 00ff00 ff0000 000000" },
                { "something behind the picture",
                                        Form(start + Chunk("BODY", Planes(Numbers(rows), 2)) + Chunk("ANNO", "more")), expected },
            });
        }

        BOOST_AUTO_TEST_CASE( RowsAreWords )
        {
            // each plane of a row fills whole 16-bit words
            for (unsigned width : { 1u, 7u, 8u, 9u, 15u, 16u, 17u, 31u, 32u, 33u })
            {
                Indices rows(2);
                for (unsigned x = 0; x < width; ++x)
                {
                    rows[0] += char('0' + x % 4);
                    rows[1] += char('3' - x % 3);
                }
                for (bool packed : { false, true })
                    BOOST_TEST_CONTEXT("width " << width << (packed ? ", packed" : ""))
                        BOOST_CHECK_EQUAL(Read(Image::IFF, Form(Header(width, 2, 2, 0, packed ? 1 : 0) + IffFile::Palette(kFour) +
                                                                Chunk("BODY", Planes(Numbers(rows), 2, packed)))),
                                          Expected(rows, kFour));
            }
        }

        BOOST_AUTO_TEST_CASE( Masks )
        {
            // masking 1: there is a mask, stored as one more plane; 2: one colour is transparent, no further plane
            const Indices rows = { "0123", "3210" };
            for (bool packed : { false, true })
                for (unsigned masking : { 0u, 1u, 2u, 3u })
                    BOOST_TEST_CONTEXT("masking " << masking << (packed ? ", packed" : ""))
                        BOOST_CHECK_EQUAL(Read(Image::IFF, Form(Header(4, 2, 2, masking, packed ? 1 : 0) + IffFile::Palette(kFour) +
                                                                Chunk("BODY", Planes(Numbers(rows), 2, packed, masking == 1)))),
                                          Expected(rows, kFour));
        }

        BOOST_AUTO_TEST_CASE( TrueColour )
        {
            // 24 planes: those for red come first, those for blue last
            const std::vector<std::vector<unsigned>> rows = { { 0x0000FF, 0x00FF00, 0xFF0000 }, { 0x030201, 0x804020, 0xFFFFFF } };
            for (bool packed : { false, true })
                BOOST_CHECK_EQUAL(Read(Image::IFF, Form(Header(3, 2, 24, 0, packed ? 1 : 0) + Chunk("BODY", Planes(rows, 24, packed)))),
                                  "3x2: ff0000 00ff00 0000ff / 010203 204080 ffffff");
        }

        BOOST_AUTO_TEST_CASE( HoldAndModify )
        {
            // changes.txt: "HAM pictures with 7 or 8 planes and 'extra half-brite' pictures are now supported as well"
            // The two highest bits say what the others are: 0 a colour from the palette, 1 the new blue, 2 the new red, 3 the
            // new green, each with the other two parts of the pixel to the left. A row starts from colour 0.
            const std::string colours = "102030 405060";
            CheckAll(Image::IFF, {
                { "6 planes", Form(Header(5, 2, 6) + Chunk("CAMG", Be32(HAM)) + IffFile::Palette(colours) +
                                   Chunk("BODY", Planes({ { 0x1F, 0x2F, 0x3F, 0x01, 0x18 }, { 0x20, 0x00, 0x01, 0x34, 0x15 } }, 6))),
                              "5x2: 1020ff ff20ff ffffff 405060 405088 / 002030 102030 405060 404460 404455" },
                { "8 planes", Form(Header(5, 2, 8) + Chunk("CAMG", Be32(HAM)) + IffFile::Palette(colours) +
                                   Chunk("BODY", Planes({ { 0x7F, 0xBF, 0xFF, 0x01, 0x60 }, { 0x80, 0x00, 0x01, 0xD0, 0x55 } }, 8))),
                              "5x2: 1020ff ff20ff ffffff 405060 405082 / 002030 102030 405060 404160 404155" },
                { "5 planes: only colour and blue", Form(Header(3, 1, 5) + Chunk("CAMG", Be32(HAM)) + IffFile::Palette(colours) +
                                                         Chunk("BODY", Planes({ { 0x01, 0x1F, 0x00 } }, 5))),
                              "3x1: 405060 4050ff 102030" },
                { "the palette before the view mode", Form(Header(2, 1, 6) + IffFile::Palette(colours) + Chunk("CAMG", Be32(HAM)) +
                                                           Chunk("BODY", Planes({ { 0x2F, 0x01 } }, 6))),
                              "2x1: ff2030 405060" },
                { "not possible with 4 planes, so colours from the palette",
                                   Form(Header(2, 1, 4) + Chunk("CAMG", Be32(HAM)) + IffFile::Palette(colours) + Chunk("BODY", Planes({ { 1, 0 } }, 4))),
                              "2x1: 405060 102030" },
                { "a colour that the palette does not have", Form(Header(1, 1, 6) + Chunk("CAMG", Be32(HAM)) + IffFile::Palette(colours) +
                                                                  Chunk("BODY", Planes({ { 0x02 } }, 6))), "error" },
                { "no palette", Form(Header(1, 1, 6) + Chunk("CAMG", Be32(HAM)) + Chunk("BODY", Planes({ { 0x00 } }, 6))), "error" },
            });
        }

        BOOST_AUTO_TEST_CASE( HalfBrite )
        {
            // 6 planes and 32 colours: the other 32 are the same at half their brightness
            std::string colours;
            for (unsigned i = 0; i < 32; ++i)
                colours += (i == 1) ? " 804020" : (i == 31) ? " fefefe" : " 000000";
            const std::string whole = colours + " 112233";
            const Bytes body = Chunk("BODY", Planes({ { 1, 33, 31, 63 } }, 6));
            BOOST_CHECK_EQUAL(Read(Image::IFF, Form(Header(4, 1, 6) + Chunk("CAMG", Be32(EHB)) + IffFile::Palette(colours) + body)),
                              "4x1: 804020 402010 fefefe 7f7f7f");
            // with all 64 colours in the file there is nothing to be added
            std::string all;
            for (unsigned i = 0; i < 64; ++i)
                all += (i == 1) ? " 804020" : (i == 33) ? " 112233" : (i == 63) ? " 445566" : " 000000";
            BOOST_CHECK_EQUAL(Read(Image::IFF, Form(Header(4, 1, 6) + Chunk("CAMG", Be32(EHB)) + IffFile::Palette(all) + body)),
                              "4x1: 804020 112233 000000 445566");
        }

        BOOST_AUTO_TEST_CASE( PackedRuns )
        {
            // The ByteRun1 packing: n = 0 to 127, n + 1 bytes follow as they are; n = 129 to 255, the next byte is repeated 257 - n
            // times; 128, nothing. A run never goes on into the next row or plane.
            struct { const char *name; const char *body; bool good; } table[] = {
                { "bytes as they are",                  "01 f0 0f", true },
                { "the same in two parts",              "00 f0 00 0f", true },
                { "a run and a single byte",            "ff f0", false },       // both bytes f0: a picture, but another one
                { "nothing in between",                 "80 00 f0 80 80 00 0f", true },
                { "one byte too many as they are",      "02 f0 0f ff", false },
                { "as many as possible as they are",    "7f f0 0f", false },
                { "one byte too many in a run",         "fe f0", false },
                { "as many as possible in a run",       "81 f0", false },
                { "too many after a good beginning",    "00 f0 01 0f ff", false },
                { "a run that is too long after one",   "00 f0 ff 0f", false },
            };
            const std::string good = "16x1:" + std::string(" ff0000 ff0000 ff0000 ff0000 000000 000000 000000 000000")
                                             + " 000000 000000 000000 000000 ff0000 ff0000 ff0000 ff0000";
            for (const auto& row : table)
                BOOST_TEST_CONTEXT(row.name)
                {
                    const std::string read = Read(Image::IFF, Form(Header(16, 1, 1, 0, 1) + IffFile::Palette("000000 ff0000") + Chunk("BODY", Hex(row.body))));
                    if (row.good)
                        BOOST_CHECK_EQUAL(read, good);
                    else if (std::string(row.body) != "ff f0")
                        BOOST_CHECK_EQUAL(read, "error");
                    else
                        BOOST_CHECK_EQUAL(read, "16x1: ff0000 ff0000 ff0000 ff0000 000000 000000 000000 000000"
                                                " ff0000 ff0000 ff0000 ff0000 000000 000000 000000 000000");
                }
        }

        BOOST_AUTO_TEST_CASE( Refused )
        {
            const Bytes body = Chunk("BODY", Planes(Numbers({ "0123" }), 2));
            CheckAll(Image::IFF, {
                { "a way of packing that does not exist", Form(Header(4, 1, 2, 0, 2) + IffFile::Palette(kFour) + body), "error" },
                { "a colour that the palette does not have", Form(Header(4, 1, 2) + IffFile::Palette("000000 ff0000 00ff00") + body), "error" },
                { "no palette", Form(Header(4, 1, 2) + body), "error" },
                { "no header", Form(IffFile::Palette(kFour) + body), "error" },
                { "no picture", Form(Header(4, 1, 2) + IffFile::Palette(kFour)), "error" },
                { "another kind of IFF file", "FORM" + Be32(12) + "8SVX" + Chunk("VHDR", ""), "error" },
                { "no width", Form(Header(0, 1, 2) + IffFile::Palette(kFour) + body), "error" },
            });
        }

        BOOST_AUTO_TEST_CASE( CutShort )
        {
            const Indices rows = { "0123", "3210" };
            for (bool packed : { false, true })
            {
                const Bytes file = Form(Header(4, 2, 2, 1, packed ? 1 : 0) + Chunk("ANNO", "odd") + IffFile::Palette(kFour) +
                                        Chunk("BODY", Planes(Numbers(rows), 2, packed, true)));
                CheckCutShort(Image::IFF, file, file.size());
            }
            const Bytes ham = Form(Header(2, 2, 6) + Chunk("CAMG", Be32(HAM)) + IffFile::Palette("102030") + Chunk("BODY", Planes({ { 0x1F, 0x2F }, { 0x3F, 0 } }, 6)));
            CheckCutShort(Image::IFF, ham, ham.size());
        }

    BOOST_AUTO_TEST_SUITE_END()

#ifndef LIBTIFF_MISSING

    BOOST_AUTO_TEST_SUITE( Tiff )

        BOOST_AUTO_TEST_CASE( Palette )
        {
            // changes.txt: "TIFF pictures with a palette of 1, 2 or 4 bits per pixel are now read correctly"
            struct { unsigned bits; Indices rows; std::string palette; } table[] = {
                { 1, { "0110100101", "1001011010" }, "102030 a0b0c0" },
                { 2, { "0123012", "3210321", "1111222" }, kFour },
                { 4, { "0123a", "fedcb", "05050" }, "000000 111111 222222 333333 444444 555555 666666 777777 "
                                                    "888888 999999 aaaaaa bb0000 00cc00 0000dd eeee00 ff00ff" },
                { 8, { "0123", "3210", "1122" }, kFour },   // worked before
            };
            for (const auto& row : table)
                for (bool bigEndian : { false, true })
                    BOOST_TEST_CONTEXT(row.bits << " bits" << (bigEndian ? ", big-endian" : ""))
                    {
                        TiffFile file = PaletteTiff(row.rows, row.bits, row.palette, bigEndian);
                        BOOST_CHECK_EQUAL(Read(Image::TIFF, file.Make({ PackRows(row.rows, row.bits, 1) }, unsigned(row.rows.size()))),
                                          Expected(row.rows, row.palette));
                        // the same with one strip per row
                        std::vector<Bytes> strips;
                        for (const std::string& r : row.rows)
                            strips.push_back(PackRow(r, row.bits, 1));
                        BOOST_CHECK_EQUAL(Read(Image::TIFF, file.Make(strips, 1)), Expected(row.rows, row.palette));
                    }
        }

        BOOST_AUTO_TEST_CASE( Orientation )
        {
            // changes.txt: "TIFF pictures with a palette now follow the orientation given in the file"
            // 1: from the top left, 2: top right, 3: bottom right, 4: bottom left. (With 5 to 8, rows and columns would have to change places.)
            const Indices stored = { "01230", "11223", "33210" };
            const Indices expected[] = { { "01230", "11223", "33210" }, { "03210", "32211", "01233" }, { "01233", "32211", "03210" }, { "33210", "11223", "01230" } };
            for (unsigned bits : { 2u, 4u, 8u })
                for (unsigned orientation = 0; orientation <= 4; ++orientation)
                    BOOST_TEST_CONTEXT(bits << " bits, orientation " << orientation)
                        BOOST_CHECK_EQUAL(Read(Image::TIFF, PaletteTiff(stored, bits, kFour, false, orientation).Make({ PackRow(stored[0], bits, 1) + PackRow(stored[1], bits, 1), PackRow(stored[2], bits, 1) }, 2)),
                                          Expected(expected[orientation == 0 ? 0 : orientation - 1], kFour));
        }

        BOOST_AUTO_TEST_CASE( PaletteIndices )
        {
            // `use_index`, `material_map` and settings for single colours need the numbers, not only the colours.
            const Indices rows = { "0123012301", "3210321032", "1111000022" };
            for (unsigned bits : { 1u, 2u, 4u, 8u })
                BOOST_TEST_CONTEXT(bits << " bits")
                {
                    Indices kept = rows;
                    for (std::string& row : kept)
                        for (char& c : row)
                            c = char('0' + Index(c) % (1u << bits));
                    const Bytes file = PaletteTiff(kept, bits, kFour).Make({ PackRow(kept[0], bits, 1) + PackRow(kept[1], bits, 1), PackRow(kept[2], bits, 1) }, 2);
                    std::unique_ptr<unsigned char[]> data(new unsigned char[file.size()]);
                    std::copy(file.begin(), file.end(), data.get());
                    pov_base::IMemStream stream(data.get(), file.size(), "test");
                    std::unique_ptr<Image> image(Image::Read(Image::TIFF, &stream));
                    BOOST_REQUIRE(image != nullptr);
                    BOOST_REQUIRE(image->IsIndexed());
                    for (unsigned y = 0; y < 3; ++y)
                        for (unsigned x = 0; x < 10; ++x)
                            BOOST_CHECK_EQUAL(unsigned(image->GetIndexedValue(x, y)), Index(kept[y][x]));
                }
        }

        BOOST_AUTO_TEST_CASE( PaletteWithTransparency )
        {
            // `transmit N` and `transmit all` in a scene set the transparency of colours of the palette, and leave the colours as they are.
            const Indices rows = { "0123", "3210" };
            for (unsigned bits : { 2u, 4u, 8u })
                BOOST_TEST_CONTEXT(bits << " bits")
                {
                    const Bytes file = PaletteTiff(rows, bits, kFour).Make({ PackRows(rows, bits, 1) }, 2);
                    std::unique_ptr<unsigned char[]> data(new unsigned char[file.size()]);
                    std::copy(file.begin(), file.end(), data.get());
                    pov_base::IMemStream stream(data.get(), file.size(), "test");
                    std::unique_ptr<Image> image(Image::Read(Image::TIFF, &stream));
                    BOOST_REQUIRE(image != nullptr);
                    pov::RGBFTColour before[4], after;
                    for (unsigned x = 0; x < 4; ++x)
                        image->GetRGBFTValue(x, 0, before[x], false);
                    std::vector<Image::RGBFTMapEntry> palette; // as the parser does it
                    image->GetColourMap(palette);
                    image->SetColourMap(palette);
                    for (unsigned i = 0; i < 4; ++i)
                    {
                        float r, g, b, f, t;
                        image->GetRGBFTIndexedValue((unsigned char)(i), r, g, b, f, t);
                        image->SetRGBFTIndexedValue((unsigned char)(i), r, g, b, f, i * 0.25f);
                    }
                    for (unsigned x = 0; x < 4; ++x)
                    {
                        image->GetRGBFTValue(x, 0, after, false);
                        BOOST_CHECK_CLOSE(after.red()   + 1.0, before[x].red()   + 1.0, 0.001);
                        BOOST_CHECK_CLOSE(after.green() + 1.0, before[x].green() + 1.0, 0.001);
                        BOOST_CHECK_CLOSE(after.blue()  + 1.0, before[x].blue()  + 1.0, 0.001);
                        BOOST_CHECK_CLOSE(double(after.transm()) + 1.0, x * 0.25 + 1.0, 0.001);
                    }
                }
        }

        BOOST_AUTO_TEST_CASE( OneStrip )
        {
            // changes.txt: "Compressed TIFF pictures with a palette that do not say how many rows are in a strip, because there
            // is only one, are now read correctly." TIFF 6.0 has 2^32-1 for RowsPerStrip if it is not given.
            const Indices rows = { "0123", "3210", "1122" };
            for (unsigned bits : { 2u, 4u, 8u })
            {
                std::vector<Bytes> strips;
                Bytes packed; // PackBits: a count, less 1, and that many bytes
                for (const std::string& row : rows)
                {
                    strips.push_back(PackRow(row, bits, 1));
                    packed += Byte(unsigned(strips.back().size()) - 1) + strips.back();
                }
                const Bytes rowByRow = PaletteTiff(rows, bits, kFour).Make(strips, 1);
                for (unsigned given : { 0u, 3u, 100u, 0xFFFFFFFFu }) // (0: not given)
                    BOOST_TEST_CONTEXT(bits << " bits, rows per strip: " << given)
                    {
                        std::unique_ptr<Image> image = ReadAfter(Image::TIFF, rowByRow, PaletteTiff(rows, bits, kFour, false, 0, 32773).Make({ packed }, given));
                        BOOST_REQUIRE(image != nullptr);
                        BOOST_REQUIRE(image->IsIndexed());
                        for (unsigned y = 0; y < 3; ++y)
                            for (unsigned x = 0; x < 4; ++x)
                                BOOST_CHECK_EQUAL(unsigned(image->GetIndexedValue(x, y)), Index(rows[y][x]));
                    }
            }
        }

        BOOST_AUTO_TEST_CASE( CutOff )
        {
            // The part of the picture that is there is shown, with a warning.
            const Indices rows = { "0123", "3210", "1122" };
            const Bytes file = PaletteTiff(rows, 8, kFour).Make({ PackRow(rows[0], 8, 1), PackRow(rows[1], 8, 1), PackRow(rows[2], 8, 1) }, 1);
            const std::string whole = Expected(rows, kFour);
            ReadOptions options;
            BOOST_CHECK_EQUAL(Read(Image::TIFF, file, nullptr, options), whole);
            BOOST_CHECK_EQUAL(options.warnings.size(), 0u);
            const size_t twoRows = whole.rfind(" /");
            BOOST_CHECK_EQUAL(Read(Image::TIFF, file.substr(0, file.size() - 2), nullptr, options).substr(0, twoRows), whole.substr(0, twoRows));
            BOOST_CHECK_EQUAL(options.warnings.size(), 1u);
        }

        BOOST_AUTO_TEST_CASE( EveryWidth )
        {
            for (unsigned bits : { 1u, 2u, 4u, 8u })
                for (unsigned width = 1; width <= 17; ++width)
                {
                    Indices rows(2);
                    for (unsigned x = 0; x < width; ++x)
                    {
                        rows[0] += char('0' + (x % 3) % (1u << bits));
                        rows[1] += char('0' + (x % 4) % (1u << bits));
                    }
                    BOOST_TEST_CONTEXT(bits << " bits, width " << width)
                        BOOST_CHECK_EQUAL(Read(Image::TIFF, PaletteTiff(rows, bits, kFour).Make({ PackRows(rows, bits, 1) }, 2)), Expected(rows, kFour));
                }
        }

        BOOST_AUTO_TEST_CASE( WithoutPalette )
        {
            // these worked before
            CheckAll(Image::TIFF, {
                { "RGB",                PlainTiff(2, 2, 2, { 8, 8, 8 }).Make({ Hex("ff0000 00ff00 0000ff 102030") }, 2),
                                        "2x2: ff0000 00ff00 / 0000ff 102030" },
                { "RGB, 16 bits",       PlainTiff(2, 1, 2, { 16, 16, 16 }).Make({ Hex("ffff 0000 0000  0000 8080 ffff") }, 1),
                                        "2x1: ff0000 0080ff" },
                { "grey",               PlainTiff(3, 1, 1, { 8 }).Make({ Hex("00 80 ff") }, 1), "3x1: 000000 808080 ffffff" },
                { "grey, 4 bits",       PlainTiff(3, 1, 1, { 4 }).Make({ Hex("0 8 f 0") }, 1), "3x1: 000000 888888 ffffff" },
                { "grey, 16 bits",      PlainTiff(2, 1, 1, { 16 }).Make({ Hex("ffff 0000") }, 1), "2x1: ffffff 000000" },
                { "black and white, black is 0", PlainTiff(9, 1, 1, { 1 }).Make({ Hex("a5 80") }, 1),
                                        "9x1: ffffff 000000 ffffff 000000 000000 ffffff 000000 ffffff ffffff" },
                { "black and white, white is 0", PlainTiff(4, 1, 0, { 1 }).Make({ Hex("a0") }, 1), "4x1: 000000 ffffff 000000 ffffff" },
            });
        }

        BOOST_AUTO_TEST_CASE( KindNotGiven )
        {
            // The format wants every file to have PhotometricInterpretation, but the TIFF library also reads those without it.
            // (Only one sample per pixel here: with three, it depends on the version of the library whether that is RGB.)
            const Bytes palette = PaletteTiff({ "0123" }, 8, kFour).Make({ PackRow("0123", 8, 1) }, 1);
            TiffFile file;
            file.Tag(256, TiffFile::kShort, { 3 }).Tag(257, TiffFile::kShort, { 1 }).Tag(258, TiffFile::kShort, { 8 })
                .Tag(259, TiffFile::kShort, { 1 }).Tag(277, TiffFile::kShort, { 1 });
            const Bytes grey = file.Make({ Hex("00 80 ff") }, 1);
            BOOST_CHECK_EQUAL(Read(Image::TIFF, grey), "3x1: 000000 808080 ffffff");

            std::unique_ptr<Image> image = ReadAfter(Image::TIFF, palette, grey);
            BOOST_REQUIRE(image != nullptr);
            BOOST_REQUIRE(!image->IsIndexed());
            float r, g, b, a;
            image->GetRGBAValue(0, 0, r, g, b, a);
            BOOST_CHECK_EQUAL(r, 0.0f);
            image->GetRGBAValue(2, 0, r, g, b, a);
            BOOST_CHECK_EQUAL(r, 1.0f);
        }

        BOOST_AUTO_TEST_CASE( Deflate )
        {
            // changes.txt: "TIFF pictures with Deflate (ZIP) compression can now be read on Windows, too."
            const Indices rows = { "0123", "3210", "1122" };
            for (unsigned compression : { 8u, 32946u }) // (the second is the older number for the same)
                BOOST_TEST_CONTEXT("compression " << compression)
                {
                    BOOST_CHECK_EQUAL(Read(Image::TIFF, PaletteTiff(rows, 8, kFour, false, 0, compression).Make({ PngFile::Zlib(PackRows(rows, 8, 1)) }, 3)), Expected(rows, kFour));
                    TiffFile rgb;
                    rgb.Tag(256, TiffFile::kShort, { 2 }).Tag(257, TiffFile::kShort, { 1 }).Tag(258, TiffFile::kShort, { 8, 8, 8 })
                       .Tag(259, TiffFile::kShort, { compression }).Tag(262, TiffFile::kShort, { 2 }).Tag(277, TiffFile::kShort, { 3 });
                    BOOST_CHECK_EQUAL(Read(Image::TIFF, rgb.Make({ PngFile::Zlib(Hex("ff0000 00ff00")) }, 1)), "2x1: ff0000 00ff00");
                }
        }

        BOOST_AUTO_TEST_CASE( UnknownCompression )
        {
            // changes.txt: "TIFF pictures with a palette in a compression that cannot be read now give an error instead of a
            // picture in one colour."
            const Indices rows = { "0123", "3210" };
            for (unsigned bits : { 2u, 4u, 8u })
                BOOST_TEST_CONTEXT(bits << " bits")
                    BOOST_CHECK_EQUAL(Read(Image::TIFF, PaletteTiff(rows, bits, kFour, false, 0, 65000).Make({ PackRows(rows, bits, 1) }, 2)), "error");
            TiffFile rgb;
            rgb.Tag(256, TiffFile::kShort, { 2 }).Tag(257, TiffFile::kShort, { 1 }).Tag(258, TiffFile::kShort, { 8, 8, 8 })
               .Tag(259, TiffFile::kShort, { 65000 }).Tag(262, TiffFile::kShort, { 2 }).Tag(277, TiffFile::kShort, { 3 });
            BOOST_CHECK_EQUAL(Read(Image::TIFF, rgb.Make({ Hex("ff0000 00ff00") }, 1)), "error");
        }

        BOOST_AUTO_TEST_CASE( BitsNotGiven )
        {
            // TIFF 6.0: BitsPerSample is 1 if it is not given
            TiffFile file;
            file.Tag(256, TiffFile::kShort, { 4 }).Tag(257, TiffFile::kShort, { 1 }).Tag(259, TiffFile::kShort, { 1 }).Tag(262, TiffFile::kShort, { 1 });
            BOOST_CHECK_EQUAL(Read(Image::TIFF, file.Make({ Hex("50") }, 1)), "4x1: 000000 ffffff 000000 ffffff");
        }

        BOOST_AUTO_TEST_CASE( NotConvertible )
        {
            // changes.txt: "A kind of TIFF file that cannot be read, such as 32-bit floating point, now gives an error instead of
            // a garbled picture."
            std::string message;
            BOOST_CHECK_EQUAL(Read(Image::TIFF, PlainTiff(2, 1, 1, { 32 }).Tag(339, TiffFile::kShort, { 3 }).Make({ Hex("0000803f 00000000") }, 1), &message), "error");
            BOOST_CHECK_MESSAGE(message.find("Unsupported kind of TIFF file") != std::string::npos, message);
            BOOST_CHECK_EQUAL(Read(Image::TIFF, PlainTiff(2, 1, 2, { 32, 32, 32 }).Tag(339, TiffFile::kShort, { 3, 3, 3 }).Make({ Bytes(24, char(0)) }, 1)), "error");
            // a palette of 65536 colours is something the TIFF library does not convert either
            BOOST_CHECK_EQUAL(Read(Image::TIFF, PaletteTiff({ "01" }, 16, kFour).Make({ Hex("0000 0100") }, 1)), "error");
            BOOST_CHECK_EQUAL(Read(Image::TIFF, "not a TIFF file"), "error");
        }

        BOOST_AUTO_TEST_CASE( CutShort )
        {
            // The TIFF library gives what it can of a damaged file, so a cut need not be an error; but if there is a picture, it has the right
            // size, and what is in the file is right.
            const Indices rows = { "0123", "3210", "1122" };
            for (unsigned bits : { 2u, 4u, 8u })
            {
                const Bytes file = PaletteTiff(rows, bits, kFour).Make({ PackRow(rows[0], bits, 1), PackRow(rows[1], bits, 1), PackRow(rows[2], bits, 1) }, 1);
                const std::string whole = Read(Image::TIFF, file);
                BOOST_REQUIRE_EQUAL(whole, Expected(rows, kFour));
                for (size_t length = 0; length < file.size(); ++length)
                {
                    const std::string read = Read(Image::TIFF, file.substr(0, length));
                    BOOST_TEST_CONTEXT(bits << " bits, cut after " << length << " of " << file.size() << " bytes")
                        BOOST_CHECK_MESSAGE((read == "error") || (read.compare(0, 4, "4x3:") == 0), read);
                }
            }
        }

    BOOST_AUTO_TEST_SUITE_END()

#endif // LIBTIFF_MISSING

    BOOST_AUTO_TEST_SUITE( Bmp )

        BOOST_AUTO_TEST_CASE( StartOfThePixels )
        {
            // changes.txt: "BMP pictures with something between their headers and their pixels, or with a shorter palette than
            // their depth allows, are now read correctly."
            // The header of the file tells where the pixels begin.
            auto withStart = [](Bytes file, unsigned start) { return file.replace(10, 4, Le32(start)); };
            auto withGap = [&](Bytes file, unsigned position, const Bytes& gap) { return withStart(file.insert(position, gap), position + unsigned(gap.size())); };
            const Indices rows = { "012", "321", "303" };
            const Bytes rgb = BmpFile(2, 1, 24, "", Hex("0000ff 00ff00 0000"));
            const Bytes palette = BmpFile(3, 3, 8, kFour, PackRows(rows, 8, 4, true), 0, 40, 4);
            const Bytes packed = BmpFile(3, 1, 8, kFour, Hex("0302 0001"), 1, 40, 4);
            const Bytes alpha = BmpFile(2, 1, 32, "", Hex("0000ffff 00ff0080"));
            CheckAll(Image::BMP, {
                { "24 bits, a gap",             withGap(rgb, 54, Hex("ff000000")), "2x1: ff0000 00ff00" },
                { "24 bits, a long gap",        withGap(rgb, 54, Bytes(1000, char(0x55))), "2x1: ff0000 00ff00" },
                { "32 bits, a gap",             withGap(alpha, 54, Hex("ff000000")), "2x1: ff0000 00ff00:80" },
                { "palette, a gap",             withGap(palette, 54 + 16, Hex("0102")), Expected(rows, kFour) },
                { "palette, packed, a gap",     withGap(packed, 54 + 16, Hex("0102")), Expected({ "222" }, kFour) },
                { "a palette of 4 colours that is said to have 256", BmpFile(3, 3, 8, kFour, PackRows(rows, 8, 4, true)), Expected(rows, kFour) },
                // These worked before. A start that can't be right doesn't matter.
                { "no gap",                     rgb, "2x1: ff0000 00ff00" },
                { "start of 0",                 withStart(rgb, 0), "2x1: ff0000 00ff00" },
                { "start inside the header",    withStart(rgb, 53), "2x1: ff0000 00ff00" },
                { "start at the palette",       withStart(palette, 54), Expected(rows, kFour) },
                { "start within the palette",   withStart(palette, 54 + 8), Expected(rows, kFour) },
                { "palette, start of 0",        withStart(palette, 0), Expected(rows, kFour) },
                { "start too late for all pixels", withStart(rgb, 55), "2x1: ff0000 00ff00" },
                { "start behind the end",       withStart(rgb, 4000000000u), "2x1: ff0000 00ff00" },
            });
        }

        BOOST_AUTO_TEST_CASE( RowOrder )
        {
            // changes.txt: "BMP pictures stored from top to bottom can now be read"
            // A positive height means that the bottom row comes first, a negative one that the top row does.
            struct { unsigned bits; Indices rows; std::string palette; } table[] = {
                { 1, { "010", "110", "001" }, "102030 a0b0c0" },
                { 4, { "012", "321", "303" }, kFour },
                { 8, { "012", "321", "303" }, kFour },
            };
            for (const auto& row : table)
                for (unsigned headerSize : { 40u, 108u, 124u })
                    BOOST_TEST_CONTEXT(row.bits << " bits, header of " << headerSize << " bytes")
                    {
                        const unsigned colours = unsigned((row.palette.size() + 1) / 7);
                        BOOST_CHECK_EQUAL(Read(Image::BMP, BmpFile(3, 3, row.bits, row.palette, PackRows(row.rows, row.bits, 4, true), 0, headerSize, colours)),
                                          Expected(row.rows, row.palette));
                        BOOST_CHECK_EQUAL(Read(Image::BMP, BmpFile(3, -3, row.bits, row.palette, PackRows(row.rows, row.bits, 4), 0, headerSize, colours)),
                                          Expected(row.rows, row.palette));
                    }

            const Bytes top = Hex("0000ff 00ff00 0000"), bottom = Hex("ff0000 302010 0000");                  // blue comes first
            const Bytes top32 = Hex("0000ffff 00ff0080"), bottom32 = Hex("ff0000ff 30201000");
            CheckAll(Image::BMP, {
                { "24 bits",                    BmpFile(2, 2, 24, "", bottom + top), "2x2: ff0000 00ff00 / 0000ff 102030" },
                { "24 bits, from the top",      BmpFile(2, -2, 24, "", top + bottom), "2x2: ff0000 00ff00 / 0000ff 102030" },
                { "32 bits",                    BmpFile(2, 2, 32, "", bottom32 + top32), "2x2: ff0000 00ff00:80 / 0000ff 102030:00" },
                { "32 bits, from the top",      BmpFile(2, -2, 32, "", top32 + bottom32), "2x2: ff0000 00ff00:80 / 0000ff 102030:00" },
                { "one row",                    BmpFile(1, 1, 24, "", Hex("0000ff 00")), "1x1: ff0000" },
                { "one row, from the top",      BmpFile(1, -1, 24, "", Hex("0000ff 00")), "1x1: ff0000" },
            });
        }

        BOOST_AUTO_TEST_CASE( FourthByte )
        {
            // changes.txt: "BMP pictures with 32 bits per pixel that leave the fourth byte of every pixel at zero are now opaque."
            // The format does not say what this byte is for. Many programs leave it at zero, others keep alpha there.
            const Bytes none = Hex("0000ff00 00ff0000 ff000000 30201000");
            const Bytes some = Hex("0000ff00 00ff0080 ff0000ff 30201000");
            const std::string opaque = "2x2: 0000ff 102030 / ff0000 00ff00";
            CheckAll(Image::BMP, {
                { "all zero",                   BmpFile(2, 2, 32, "", none), opaque },
                { "all zero, from the top",     BmpFile(2, -2, 32, "", none), "2x2: ff0000 00ff00 / 0000ff 102030" },
                { "some set",                   BmpFile(2, 2, 32, "", some), "2x2: 0000ff 102030:00 / ff0000:00 00ff00:80" },
                { "all set",                    BmpFile(2, 2, 32, "", Hex("0000ffff 00ff00ff ff0000ff 302010ff")), opaque },
                { "only the first pixel set",   BmpFile(2, 2, 32, "", Hex("0000ff01 00ff0000 ff000000 30201000")), "2x2: 0000ff:00 102030:00 / ff0000:01 00ff00:00" },
                { "only the last pixel set",    BmpFile(2, 2, 32, "", Hex("0000ff00 00ff0000 ff000000 30201001")), "2x2: 0000ff:00 102030:01 / ff0000:00 00ff00:00" },
            });
        }

        BOOST_AUTO_TEST_CASE( EveryWidth )
        {
            // a row fills whole 32-bit words
            for (unsigned bits : { 1u, 4u, 8u })
                for (unsigned width = 1; width <= 33; ++width)
                {
                    Indices rows(2);
                    for (unsigned x = 0; x < width; ++x)
                    {
                        rows[0] += char('0' + (x % 3) % (1u << bits));
                        rows[1] += char('0' + (x % 4) % (1u << bits));
                    }
                    BOOST_TEST_CONTEXT(bits << " bits, width " << width)
                    {
                        const std::string palette = (bits == 1) ? kFour.substr(0, 13) : kFour;
                        const unsigned colours = (bits == 1) ? 2 : 4;
                        BOOST_CHECK_EQUAL(Read(Image::BMP, BmpFile(width, 2, bits, palette, PackRows(rows, bits, 4, true), 0, 40, colours)), Expected(rows, palette));
                        BOOST_CHECK_EQUAL(Read(Image::BMP, BmpFile(width, -2, bits, palette, PackRows(rows, bits, 4), 0, 40, colours)), Expected(rows, palette));
                    }
                }
        }

        BOOST_AUTO_TEST_CASE( TwoColours )
        {
            // changes.txt: "those with 1 bit per pixel no longer come out in one flat colour"
            // Each bit is the number of a colour in the palette, whatever these two are.
            const Indices rows = { "01011010", "11110000" };
            for (const char *palette : { "000000 ffffff", "ffffff 000000", "ff0000 0000ff", "808080 818181", "000000 010101" })
                for (unsigned coloursUsed : { 0u, 2u })
                    BOOST_TEST_CONTEXT(palette << ", number of colours given as " << coloursUsed)
                        BOOST_CHECK_EQUAL(Read(Image::BMP, BmpFile(8, 2, 1, palette, PackRows(rows, 1, 4, true), 0, 40, coloursUsed)), Expected(rows, palette));

            // the old header of OS/2 has 16-bit sizes, and three bytes per colour
            const Bytes pixels = PackRows(rows, 1, 4, true);
            BOOST_CHECK_EQUAL(Read(Image::BMP, "BM" + Le32(0) + Le32(0) + Le32(32) + Le32(12) + Le16(8) + Le16(2) + Le16(1) + Le16(1) + Hex("ffffff 0000ff") + pixels),
                              Expected(rows, "ffffff ff0000"));
        }

        BOOST_AUTO_TEST_CASE( SenselessHeaderSize )
        {
            // There is no such header, so it doesn't matter whether the file is refused; a checker for undefined behaviour has to be content.
            const Indices rows = { "012", "321" };
            for (unsigned size : { 0x80000000u, 0x80000027u, 0x80000028u, 0x80000029u, 0xFFFFFFFFu })
                BOOST_TEST_CONTEXT("header of " << size << " bytes")
                {
                    Bytes file = BmpFile(3, 2, 8, kFour, PackRows(rows, 8, 4, true), 0, 40, 4);
                    file.replace(14, 4, Le32(size));
                    const std::string read = Read(Image::BMP, file);
                    BOOST_CHECK((read == "error") || (read == Expected(rows, kFour)));
                }
        }

        BOOST_AUTO_TEST_CASE( Packed )
        {
            // Packed pictures worked before. They always start with the bottom row; "from top to bottom" is not allowed for them.
            const Bytes packed8 = Hex("03 01  01 02  00 00  00 03 00 01 02 00  01 03  00 01");
            const Bytes packed4 = Hex("03 11  01 20  00 00  00 04 01 23  00 01");
            CheckAll(Image::BMP, {
                { "8 bits",                 BmpFile(4, 2, 8, kFour, packed8, 1, 40, 4), Expected({ "0123", "1112" }, kFour) },
                { "4 bits",                 BmpFile(4, 2, 4, kFour, packed4, 2, 40, 4), Expected({ "0123", "1112" }, kFour) },
                { "8 bits, from the top",   BmpFile(4, -2, 8, kFour, packed8, 1, 40, 4), "error" },
                { "4 bits, from the top",   BmpFile(4, -2, 4, kFour, packed4, 2, 40, 4), "error" },
            });
        }

        BOOST_AUTO_TEST_CASE( CutShort )
        {
            struct { unsigned bits; Indices rows; std::string palette; } table[] = {
                { 1, { "010", "110" }, "102030 a0b0c0" },
                { 4, { "012", "321" }, kFour },
                { 8, { "012", "321" }, kFour },
            };
            for (const auto& row : table)
                for (int height : { 2, -2 })
                {
                    const unsigned colours = unsigned((row.palette.size() + 1) / 7);
                    const Bytes file = BmpFile(3, height, row.bits, row.palette, PackRows(row.rows, row.bits, 4, height > 0), 0, 40, colours);
                    BOOST_TEST_CONTEXT(row.bits << " bits, height " << height)
                        CheckCutShort(Image::BMP, file, file.size());
                }
            for (int height : { 2, -2 })
            {
                const Bytes rgb = BmpFile(4, height, 24, "", Hex("0000ff 00ff00 ff0000 302010  302010 ff0000 00ff00 0000ff"));
                CheckCutShort(Image::BMP, rgb, rgb.size());
                const Bytes rgba = BmpFile(1, height, 32, "", Hex("0000ff80 00ff0080"));
                CheckCutShort(Image::BMP, rgba, rgba.size());
            }
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Hdr )

        BOOST_AUTO_TEST_CASE( Orientation )
        {
            // changes.txt: "Radiance HDR pictures now follow the orientation given in the file."
            // Radiance's "File Formats": the first axis is the one from scanline to scanline. X grows to the right and Y upwards.
            const std::string expected = "3x2: 21 22 23 / 24 25 26";
            struct { const char *size; std::vector<unsigned> values; } table[] = {
                { "-Y 2 +X 3", { 21, 22, 23, 24, 25, 26 } },  // the usual one, which worked before
                { "-Y 2 -X 3", { 23, 22, 21, 26, 25, 24 } },
                { "+Y 2 +X 3", { 24, 25, 26, 21, 22, 23 } },
                { "+Y 2 -X 3", { 26, 25, 24, 23, 22, 21 } },
                { "+X 3 -Y 2", { 21, 24, 22, 25, 23, 26 } },
                { "+X 3 +Y 2", { 24, 21, 25, 22, 26, 23 } },
                { "-X 3 -Y 2", { 23, 26, 22, 25, 21, 24 } },
                { "-X 3 +Y 2", { 26, 23, 25, 22, 24, 21 } },
            };
            for (const auto& row : table)
                BOOST_TEST_CONTEXT(row.size)
                {
                    BOOST_CHECK_EQUAL(ReadHdr(HdrFile(row.size, row.values)), expected);
                    BOOST_CHECK_EQUAL(ReadHdr(HdrFile(row.size, row.values, "\r\n")), expected);
                }
        }

        BOOST_AUTO_TEST_CASE( Packed )
        {
            // scanlines of 8 pixels and more can be packed, each part of the colour by itself: 128 + n, then a value for n pixels, or n and n values
            const Bytes head = "#?RADIANCE\n# a remark\nEXPOSURE=1.0\nFORMAT=32-bit_rle_rgbe\n\n";
            const Bytes line1 = Hex("02 02 00 08") + Hex("84 01 84 02") + Hex("84 01 84 02") + Hex("84 01 84 02") + Hex("88 88");
            const Bytes line2 = Hex("02 02 00 08") + Hex("08 01 02 03 04 05 06 07 08") + Hex("08 01 02 03 04 05 06 07 08") + Hex("08 01 02 03 04 05 06 07 08") + Hex("88 88");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 2 +X 8\n" + line1 + line2), "8x2: 1 1 1 1 2 2 2 2 / 1 2 3 4 5 6 7 8");
            BOOST_CHECK_EQUAL(ReadHdr(head + "+Y 2 +X 8\n" + line1 + line2), "8x2: 1 2 3 4 5 6 7 8 / 1 1 1 1 2 2 2 2");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 2 -X 8\n" + line1 + line2), "8x2: 2 2 2 2 1 1 1 1 / 8 7 6 5 4 3 2 1");
            BOOST_CHECK_EQUAL(ReadHdr(head + "+X 2 -Y 8\n" + line1 + line2), "2x8: 1 1 / 1 2 / 1 3 / 1 4 / 2 5 / 2 6 / 2 7 / 2 8");

            // the older way: a pixel of 1, 1, 1, n repeats the one before it n times
            const Bytes old = Hex("05050588 01010102 06060688");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 4\n" + old), "4x1: 5 5 5 6");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 -X 4\n" + old), "4x1: 6 5 5 5");
            BOOST_CHECK_EQUAL(ReadHdr(head + "+X 1 +Y 4\n" + old), "1x4: 6 / 5 / 5 / 5");
        }

        BOOST_AUTO_TEST_CASE( NothingToRepeat )
        {
            // the older way of packing: 1, 1, 1, n repeats the pixel before it n times, so there must be one in the same scanline
            const Bytes head = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n";
            const std::string p = "05050588", q = "06060688";
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 4\n" + Hex("01010103" + p)), "error");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 4\n" + Hex("01010104")), "error");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 4\n" + Hex("01010100 01010103" + p)), "error");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 2 +X 4\n" + Hex(p + "01010103" + "01010104")), "error");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 8\n" + Hex("01010107" + p)), "error");

            // these worked before
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 2 +X 4\n" + Hex(p + "01010103" + q + "01010103")), "4x2: 5 5 5 5 / 6 6 6 6");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 4\n" + Hex("01010100" + p + "01010103")), "4x1: 5 5 5 5");     // repeats it not at all
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 8\n" + Hex("02050588 01010107")), "8x1: 5 5 5 5 5 5 5 5");      // begins like the newer way
        }

        BOOST_AUTO_TEST_CASE( RepeatMarksInARow )
        {
            // several of these marks in a row form one number, its lowest 8 bits first; no scanline is wide enough for the fourth mark or a later one
            const Bytes head = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n";
            const std::string p = "05050588", q = "06060688", zero = "01010100";
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 4\n" + Hex(p + zero + zero + zero + "01010180" + q + q + q)), "error");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 4\n" + Hex(p + zero + zero + zero + "01010101" + q + q + q)), "error");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 4\n" + Hex(p + zero + zero + zero + zero + "01010103")), "error");
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 4\n" + Hex(p + zero + zero + zero + zero + zero + "01010103")), "error");

            // these worked before
            std::string wide = "261x1:";
            for (int x = 0; x < 261; ++x)
                wide += " 5";
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 261\n" + Hex(p + "01010104" + "01010101")), wide);              // 4 + 256 times
            BOOST_CHECK_EQUAL(ReadHdr(head + "-Y 1 +X 4\n" + Hex(p + zero + zero + zero + zero + zero + q + q + q)), "4x1: 5 6 6 6");
        }

        BOOST_AUTO_TEST_CASE( FirstByte )
        {
            // the pixels start right behind the line with the size, whatever their first byte is
            // changes.txt: "Radiance HDR pictures whose pixels begin with a byte of 13 can now be read." The same for other ways to end a line.
            struct { const char *name; const char *lineEnd; } table[] = { { "LF", "\n" }, { "CR LF", "\r\n" }, { "CR", "\r" }, { "LF CR", "\n\r" } };
            for (const auto& row : table)
                for (unsigned v : { 10u, 12u, 13u, 32u, 43u, 45u })
                    BOOST_TEST_CONTEXT("lines that end with " << row.name << ", a first byte of " << v)
                        BOOST_CHECK_EQUAL(ReadHdr(HdrFile("-Y 1 +X 2", { v, 21 }, row.lineEnd)), "2x1: " + std::to_string(v) + " 21");
        }

        BOOST_AUTO_TEST_CASE( Refused )
        {
            const std::vector<unsigned> values(36, 11);
            for (const char *size : { "-Y 2 -Y 3", "-Y 2 +Y 3", "+X 2 -X 3", "-X 2 +X 3", "-Y 2", "-Y 0 +X 3", "-Y 2 +X 0", "+X 0 -Y 2", "- 2 + 3", "-Y two +X 3",
                                      "XY 2 +X 3", "-Y 2 XX 3", "-- 2 +X 3" })
                BOOST_TEST_CONTEXT(size)
                    BOOST_CHECK_EQUAL(ReadHdr(HdrFile(size, values)), "error");
        }

        BOOST_AUTO_TEST_CASE( CutShort )
        {
            for (const char *size : { "-Y 2 +X 3", "+X 3 +Y 2" })
            {
                const Bytes file = HdrFile(size, { 21, 22, 23, 24, 25, 26 });
                const std::string whole = ReadHdr(file);
                BOOST_REQUIRE_NE(whole, "error");
                for (size_t length = 0; length < file.size(); ++length)
                    BOOST_TEST_CONTEXT(size << ", cut after " << length << " of " << file.size() << " bytes")
                        BOOST_CHECK_EQUAL(ReadHdr(file.substr(0, length)), "error");
            }
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Netpbm )

        const std::string kColours = "2x2: ff0000 00ff00 / 0000ff 102030";
        const std::string kGreys = "3x1: 000000 808080 ffffff";

        BOOST_AUTO_TEST_CASE( KindsOfFiles )
        {
            // these worked before
            CheckAll(Image::PPM, {
                { "P3",                 "P3\n2 2\n255\n255 0 0  0 255 0\n0 0 255  16 32 48\n", kColours },
                { "P3, with a comment", "P3\n# two rows\n2 2\n255\n255 0 0  0 255 0\n0 0 255  16 32 48\n", kColours },
                { "P6",                 "P6\n2 2\n255\n" + Hex("ff0000 00ff00 0000ff 102030"), kColours },
                { "P6, 16 bits",        "P6\n2 2\n65535\n" + Hex("ffff00000000 0000ffff0000 00000000ffff 101020203030"), kColours },
            });
            CheckAll(Image::PGM, {
                { "P2",                 "P2\n3 1\n255\n0 128 255\n", kGreys },
                { "P5",                 "P5\n3 1\n255\n" + Hex("00 80 ff"), kGreys },
                { "P5, 16 bits",        "P5\n3 1\n65535\n" + Hex("0000 8080 ffff"), kGreys },
            });
        }

        BOOST_AUTO_TEST_CASE( SeveralPictures )
        {
            // The header ends with one white space, or with the two of a Windows line end. A first pixel of 10 looks like the second one.
            const Bytes next = "P5\n1 1\n255\n" + Byte(0x55);
            CheckAll(Image::PPM, {
                { "CR, first pixel is 10, another picture follows",    "P5\n2 1\n255\r" + Hex("0a 40") + next, "2x1: 0a0a0a 404040" },
                { "the same with 16 bits",                             "P5\n1 1\n65535\r" + Hex("0a0a") + next, "1x1: 0a0a0a" },
                { "the same in colour",                                "P6\n1 1\n255\r" + Hex("0a 40 80") + "P6\n1 1\n255\n" + Hex("010203"), "1x1: 0a4080" },
                // these worked before
                { "CR, first pixel is 10",                             "P5\n2 1\n255\r" + Hex("0a 40"), "2x1: 0a0a0a 404040" },
                { "CR, another first pixel, another picture follows",  "P5\n2 1\n255\r" + Hex("20 40") + next, "2x1: 202020 404040" },
                { "CR LF",                                             "P5\r\n2 1\r\n255\r\n" + Hex("20 40"), "2x1: 202020 404040" },
                { "CR LF, another picture follows",                    "P5\r\n2 1\r\n255\r\n" + Hex("20 40") + next, "2x1: 202020 404040" },
                { "CR LF, first pixel is 10",                          "P5\r\n2 1\r\n255\r\n" + Hex("0a 40"), "2x1: 0a0a0a 404040" },
            });
        }

        BOOST_AUTO_TEST_CASE( CutShort )
        {
            const Bytes files[] = {
                "P6\n2 2\n255\n" + Hex("ff0000 00ff00 0000ff 102030"),
                "P6\n2 1\n65535\n" + Hex("ffff00000000 0000ffff0000"),
                "P5\n3 1\n255\n" + Hex("00 80 ff"),
                "P5\n3 1\n65535\n" + Hex("0000 8080 ffff"),
                "P3\n2 1\n255\n255 0 0  0 255 7",
                "P2\n3 2\n255\n0 128 255\n255 128 7",
            };
            for (const Bytes& file : files)
                BOOST_TEST_CONTEXT(file.substr(0, 2) << ", " << file.size() << " bytes")
                    CheckCutShort(Image::PPM, file, file.size());
            BOOST_CHECK_EQUAL(Read(Image::PPM, "P2\n3 1\n255\n0 128 x\n"), "error");
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Targa )

        BOOST_AUTO_TEST_CASE( Alpha32 )
        {
            // changes.txt: "Targa pictures with 16 or 32 bits per pixel that declare no alpha bits and leave the spare bits at zero are now opaque."
            // The commit adds: a picture that declares none but has some is used as before.
            const Bytes none = Hex("0000ff00 00ff0000 ff000000 30201000");
            const Bytes some = Hex("0000ff00 00ff0080 ff0000ff 30201000");
            const std::string opaque = "2x2: ff0000 00ff00 / 0000ff 102030";
            const std::string partly = "2x2: ff0000:00 00ff00:80 / 0000ff 102030:00";
            CheckAll(Image::TGA, {
                { "none declared, all zero",    TargaFile(2, 2, 2, 32, 0, none), opaque },
                { "none declared, some set",    TargaFile(2, 2, 2, 32, 0, some), partly },
                { "8 declared, all zero",       TargaFile(2, 2, 2, 32, 8, none), "2x2: ff0000:00 00ff00:00 / 0000ff:00 102030:00" },
                { "8 declared, some set",       TargaFile(2, 2, 2, 32, 8, some), partly },
                { "none declared, all set",     TargaFile(2, 2, 2, 32, 0, Hex("0000ffff 00ff00ff ff0000ff 302010ff")), opaque },
                { "none declared, all zero, from the bottom", TargaFile(2, 2, 2, 32, 0, none, false), "2x2: 0000ff 102030 / ff0000 00ff00" },
                { "none declared, some set, from the bottom", TargaFile(2, 2, 2, 32, 0, some, false), "2x2: 0000ff 102030:00 / ff0000:00 00ff00:80" },
                { "only the last pixel set",    TargaFile(2, 2, 2, 32, 0, Hex("0000ff00 00ff0000 ff000000 30201001")),
                                                "2x2: ff0000:00 00ff00:00 / 0000ff:00 102030:01" },
            });
        }

        BOOST_AUTO_TEST_CASE( Alpha16 )
        {
            // five bits per colour, and one that is spare: red 7C00, green 03E0, blue 001F
            const Bytes none = Hex("007c e003 1f00 0000");
            const Bytes some = Hex("007c e083 1f00 0080");
            CheckAll(Image::TGA, {
                { "none declared, all zero",    TargaFile(2, 2, 2, 16, 0, none), "2x2: f80000 00f800 / 0000f8 000000" },
                { "none declared, some set",    TargaFile(2, 2, 2, 16, 0, some), "2x2: f80000:00 00f800 / 0000f8:00 000000" },
                { "1 declared, all zero",       TargaFile(2, 2, 2, 16, 1, none), "2x2: f80000:00 00f800:00 / 0000f8:00 000000:00" },
                { "1 declared, some set",       TargaFile(2, 2, 2, 16, 1, some), "2x2: f80000:00 00f800 / 0000f8:00 000000" },
                { "15 bits have none",          TargaFile(2, 2, 2, 15, 0, some), "2x2: f80000 00f800 / 0000f8 000000" },
            });
        }

        BOOST_AUTO_TEST_CASE( GreyWithAlpha )
        {
            // changes.txt: "Greyscale Targa pictures with 16 bits per pixel are now read as 8 bits of grey and 8 of alpha"
            CheckAll(Image::TGA, {
                { "8 declared",                 TargaFile(3, 3, 1, 16, 8, Hex("8040 ff00 00ff")), "3x1: 808080:40 ffffff:00 000000" },
                { "8 declared, packed",         TargaFile(11, 3, 1, 16, 8, Hex("81 8040  00 00ff")), "3x1: 808080:40 808080:40 000000" },
                { "none declared, some set",    TargaFile(3, 2, 1, 16, 0, Hex("8040 ff00")), "2x1: 808080:40 ffffff:00" },
                { "none declared, all zero",    TargaFile(3, 2, 1, 16, 0, Hex("8000 ff00")), "2x1: 808080 ffffff" },
                { "8 bits",                     TargaFile(3, 2, 1, 8, 0, Hex("80 ff")), "2x1: 808080 ffffff" },          // worked before
                { "8 bits, packed",             TargaFile(11, 2, 1, 8, 0, Hex("81 80")), "2x1: 808080 808080" },         // worked before
            });
        }

        BOOST_AUTO_TEST_CASE( Packed )
        {
            // 128 + n: the next pixel n + 1 times; n: n + 1 pixels follow
            CheckAll(Image::TGA, {
                { "none declared, all zero",    TargaFile(10, 3, 2, 32, 0, Hex("82 0000ff00  02 00ff0000 ff000000 30201000")), "3x2: ff0000 ff0000 ff0000 / 00ff00 0000ff 102030" },
                { "none declared, one run set", TargaFile(10, 3, 2, 32, 0, Hex("82 0000ff40  02 00ff0000 ff000000 30201000")),
                                                "3x2: ff0000:40 ff0000:40 ff0000:40 / 00ff00:00 0000ff:00 102030:00" },
                { "none declared, one pixel set", TargaFile(10, 3, 2, 32, 0, Hex("82 0000ff00  02 00ff0000 ff000040 30201000")),
                                                "3x2: ff0000:00 ff0000:00 ff0000:00 / 00ff00:00 0000ff:40 102030:00" },
                { "none declared, all zero, from the bottom", TargaFile(10, 3, 2, 32, 0, Hex("82 0000ff00  02 00ff0000 ff000000 30201000"), false),
                                                "3x2: 00ff00 0000ff 102030 / ff0000 ff0000 ff0000" },
                { "pixels that go on in the next row", TargaFile(10, 3, 2, 32, 0, Hex("05 0000ff00 0000ff00 0000ff00 00ff0000 ff000000 30201000")),
                                                "3x2: ff0000 ff0000 ff0000 / 00ff00 0000ff 102030" },
                { "8 declared",                 TargaFile(10, 3, 1, 32, 8, Hex("81 0000ff00  00 00ff00ff")), "3x1: ff0000:00 ff0000:00 00ff00" },
                { "24 bits",                    TargaFile(10, 3, 1, 24, 0, Hex("81 0000ff  00 00ff00")), "3x1: ff0000 ff0000 00ff00" },
            });
        }

        BOOST_AUTO_TEST_CASE( RunsOverRows )
        {
            // changes.txt: "Compressed Targa pictures whose runs go on in the next row are now read correctly."
            // (Version 2.0 of the format says that a run should not do that, but files made before may have such runs.)
            const Bytes palette = Hex("000000 0000ff 00ff00");
            CheckAll(Image::TGA, {
                { "24 bits",                    TargaFile(10, 3, 2, 24, 0, Hex("84 0000ff  00 00ff00")), "3x2: ff0000 ff0000 ff0000 / ff0000 ff0000 00ff00" },
                { "24 bits, from the bottom",   TargaFile(10, 3, 2, 24, 0, Hex("84 0000ff  00 00ff00"), false), "3x2: ff0000 ff0000 00ff00 / ff0000 ff0000 ff0000" },
                { "32 bits, none declared",     TargaFile(10, 2, 2, 32, 0, Hex("82 0000ff00  00 00ff0000")), "2x2: ff0000 ff0000 / ff0000 00ff00" },
                { "three rows",                 TargaFile(10, 1, 3, 24, 0, Hex("82 0000ff")), "1x3: ff0000 / ff0000 / ff0000" },
                { "palette",                    TargaFile(9, 3, 2, 8, 0, Hex("84 01  00 02"), true, 3, 24, palette), "3x2: ff0000 ff0000 ff0000 / ff0000 ff0000 00ff00" },
                { "a run that is longer than the picture", TargaFile(10, 2, 1, 24, 0, Hex("ff 0000ff")), "2x1: ff0000 ff0000" },
                { "the same with a palette",    TargaFile(9, 2, 1, 8, 0, Hex("ff 01"), true, 3, 24, palette), "2x1: ff0000 ff0000" },
            });
        }

        BOOST_AUTO_TEST_CASE( FromTheRight )
        {
            // changes.txt: "Targa pictures whose rows are stored from right to left are no longer mirrored."
            auto fromTheRight = [](Bytes file) { file[17] = char(file[17] | 0x10); return file; };
            const Bytes palette = Hex("000000 0000ff 00ff00");
            CheckAll(Image::TGA, {
                { "24 bits",                    fromTheRight(TargaFile(2, 2, 2, 24, 0, Hex("0000ff 00ff00 ff0000 302010"))), "2x2: 00ff00 ff0000 / 102030 0000ff" },
                { "24 bits, from the bottom",   fromTheRight(TargaFile(2, 2, 2, 24, 0, Hex("0000ff 00ff00 ff0000 302010"), false)), "2x2: 102030 0000ff / 00ff00 ff0000" },
                { "32 bits, none declared",     fromTheRight(TargaFile(2, 2, 1, 32, 0, Hex("0000ff00 00ff0000"))), "2x1: 00ff00 ff0000" },
                { "32 bits, 8 declared",        fromTheRight(TargaFile(2, 2, 1, 32, 8, Hex("0000ff40 00ff00ff"))), "2x1: 00ff00 ff0000:40" },
                { "palette",                    fromTheRight(TargaFile(1, 3, 1, 8, 0, Hex("02 01 00"), true, 3, 24, palette)), "3x1: 000000 ff0000 00ff00" },
                { "packed",                     fromTheRight(TargaFile(10, 3, 1, 24, 0, Hex("81 0000ff  00 00ff00"))), "3x1: 00ff00 ff0000 ff0000" },
                { "palette, packed",            fromTheRight(TargaFile(9, 3, 1, 8, 0, Hex("81 01  00 02"), true, 3, 24, palette)), "3x1: 00ff00 ff0000 ff0000" },
            });
        }

        BOOST_AUTO_TEST_CASE( WithoutSpareBits )
        {
            // these worked before
            CheckAll(Image::TGA, {
                { "24 bits",                TargaFile(2, 2, 1, 24, 0, Hex("0000ff 302010")), "2x1: ff0000 102030" },
                { "grey",                   TargaFile(3, 3, 1, 8, 0, Hex("00 80 ff")), "3x1: 000000 808080 ffffff" },
                { "palette of 24 bits",     TargaFile(1, 3, 1, 8, 0, Hex("02 01 00"), true, 3, 24, Hex("000000 0000ff 00ff00")), "3x1: 00ff00 ff0000 000000" },
                { "palette of 32 bits",     TargaFile(1, 2, 1, 8, 0, Hex("01 00"), true, 2, 32, Hex("0000ffff 00ff0080")), "2x1: 00ff00:80 ff0000" },
                { "palette, packed",        TargaFile(9, 4, 1, 8, 0, Hex("82 01 00 00"), true, 2, 24, Hex("000000 0000ff")), "4x1: ff0000 ff0000 ff0000 000000" },
                { "a colour that the palette does not have", TargaFile(1, 1, 1, 8, 0, Hex("03"), true, 3, 24, Hex("000000 0000ff 00ff00")), "error" },
            });
        }

        BOOST_AUTO_TEST_CASE( CutShort )
        {
            for (unsigned attributeBits : { 0u, 8u })
            {
                const Bytes plain = TargaFile(2, 2, 2, 32, attributeBits, Hex("0000ff00 00ff0080 ff0000ff 30201000"));
                CheckCutShort(Image::TGA, plain, plain.size());
                const Bytes packed = TargaFile(10, 3, 2, 32, attributeBits, Hex("82 0000ff00  02 00ff0000 ff000000 30201000"));
                CheckCutShort(Image::TGA, packed, packed.size());
            }
            const Bytes thin = TargaFile(2, 2, 2, 16, 0, Hex("007c e003 1f00 0000"));
            CheckCutShort(Image::TGA, thin, thin.size());
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Gif )

        BOOST_AUTO_TEST_CASE( SortedPalette )
        {
            // changes.txt: "GIF pictures whose colour table is marked as sorted can now be read."
            for (unsigned colours : { 2u, 4u, 8u, 16u, 32u, 64u, 128u, 256u })
            {
                const std::string palette = ManyColours(colours);
                const Indices rows = { "0101", std::string("1") + char(colours > 3 ? '3' : '0') + "10", std::string(3, '0') + char(colours > 15 ? 'f' : '1') };
                for (bool sorted : { false, true })
                    for (bool gif89 : { false, true })
                        BOOST_TEST_CONTEXT(colours << " colours" << (sorted ? ", sorted" : "") << (gif89 ? ", 89a" : ", 87a"))
                            BOOST_CHECK_EQUAL(Read(Image::GIF, GifFile(rows, palette, sorted, Bytes(), gif89)), Expected(rows, palette));
            }
        }

        BOOST_AUTO_TEST_CASE( TransparentColour )
        {
            // the graphic control extension of version 89a names one transparent colour
            const Bytes control = Hex("21 f9 04 01 0000 02 00");
            const Bytes noControl = Hex("21 f9 04 00 0000 02 00");
            const Bytes remark = Hex("21 fe 03") + "abc" + Hex("00");
            for (bool sorted : { false, true })
                CheckAll(Image::GIF, {
                    { "transparent",        GifFile({ "0123" }, kFour, sorted, control), "4x1: 000000 ff0000 00ff00:00 ffffff" },
                    { "not transparent",    GifFile({ "0123" }, kFour, sorted, noControl), Expected({ "0123" }, kFour) },
                    { "a remark",           GifFile({ "0123" }, kFour, sorted, remark), Expected({ "0123" }, kFour) },
                });
        }

        BOOST_AUTO_TEST_CASE( HeightData )
        {
            // a POT file, from Fractint, has the lower half of each 16-bit value in the right half of the picture
            for (bool sorted : { false, true })
            {
                const Bytes file = GifFile({ "0112", "2100" }, ManyColours(256), sorted);
                std::unique_ptr<unsigned char[]> data(new unsigned char[file.size()]);
                std::copy(file.begin(), file.end(), data.get());
                pov_base::IMemStream stream(data.get(), file.size(), "test");
                std::unique_ptr<Image> image(Image::Read(Image::POT, &stream));
                BOOST_REQUIRE_EQUAL(image->GetWidth(), 2u);
                BOOST_REQUIRE_EQUAL(image->GetHeight(), 2u);
                const unsigned expected[2][2] = { { 0x0001, 0x0102 }, { 0x0200, 0x0100 } };
                for (unsigned y = 0; y < 2; ++y)
                    for (unsigned x = 0; x < 2; ++x)
                        BOOST_CHECK_EQUAL(std::lround(image->GetGrayValue(x, y) * 65535), long(expected[y][x]));
            }
            BOOST_CHECK_EQUAL(Read(Image::POT, GifFile({ "011", "210" }, ManyColours(256), false)), "error");           // it has no right half
        }

        BOOST_AUTO_TEST_CASE( CutShort )
        {
            for (bool sorted : { false, true })
            {
                const Bytes file = GifFile({ "0123", "3210" }, kFour, sorted);
                CheckCutShort(Image::GIF, file, file.size() - 2); // the reader stops with the code that ends the picture
            }
        }

    BOOST_AUTO_TEST_SUITE_END()

#ifndef LIBJPEG_MISSING

    BOOST_AUTO_TEST_SUITE( Jpeg )

        BOOST_AUTO_TEST_CASE( CutShort )
        {
            // changes.txt: "A file that ends within the image data is now loaded, with the warning "Premature end of JPEG file; part of the image may be
            // missing."; a file that ends before the image data, or is empty, is reported as an error."
            // (POV-Ray writes the file here, as packing it takes a whole encoder.)
            std::unique_ptr<Image> image(Image::Create(40, 24, ImageDataType::RGBFT_Float));
            for (unsigned y = 0; y < 24; ++y)
                for (unsigned x = 0; x < 40; ++x)
                    image->SetRGBValue(x, y, (x * 37 % 64) / 64.0f, (y * 29 % 32) / 32.0f, ((x + y) % 5) / 4.0f);
            WriteOptions writeOptions;
            writeOptions.workingGamma = pov_base::NeutralGammaCurve::Get();
            TemporaryFile output;
            Image::Write(Image::JPEG, &output, image.get(), writeOptions);
            const Bytes file = output.Content();

            const size_t scan = file.find("\xFF\xDA"); // the last segment before the image data
            BOOST_REQUIRE_LT(scan, file.size() - 4);
            const size_t data = scan + 2 + 256u * (unsigned char)(file[scan + 2]) + (unsigned char)(file[scan + 3]);
            BOOST_REQUIRE_LT(data, file.size());

            const auto read = [](const Bytes& bytes, bool& incomplete)
            {
                ReadOptions options;
                const std::string picture = Read(Image::JPEG, bytes, nullptr, options);
                incomplete = false;
                for (const std::string& warning : options.warnings)
                    incomplete = incomplete || (warning.find("Premature end of JPEG file") != std::string::npos);
                return picture.substr(0, picture.find(' '));
            };
            bool incomplete;
            BOOST_REQUIRE_EQUAL(read(file, incomplete), "40x24:");
            BOOST_CHECK(!incomplete);
            for (size_t length = 0; length < file.size(); ++length)
                BOOST_TEST_CONTEXT("cut after " << length << " of " << file.size() << " bytes")
                {
                    const std::string picture = read(file.substr(0, length), incomplete);
                    if ((length <= scan) || (length >= data)) // (within the last segment, what stands in for the missing data may happen to fit)
                        BOOST_CHECK_EQUAL(picture, (length <= scan) ? "error" : "40x24:");
                    BOOST_CHECK_EQUAL(incomplete, picture != "error");
                }
            // a comment that claims to be longer than the file
            BOOST_CHECK_EQUAL(read(file.substr(0, 2) + Hex("fffe ffff") + file.substr(2), incomplete), "error");
        }

    BOOST_AUTO_TEST_SUITE_END()

#endif // LIBJPEG_MISSING

#ifndef LIBPNG_MISSING

    BOOST_AUTO_TEST_SUITE( Png )

        using namespace PngFile;

        BOOST_AUTO_TEST_CASE( ColourSpaceLabel )
        {
            // changes.txt: "PNG files are labelled as sRGB again when `File_Gamma` is not given, as in v3.7.0."
            const unsigned kWidth = 256;
            std::unique_ptr<Image> image(Image::Create(kWidth, 1, ImageDataType::RGBFT_Float));
            for (unsigned x = 0; x < kWidth; ++x)
                image->SetRGBValue(x, 0, x / 255.0f, x / 1000.0f, x / 5000.0f);

            struct { const char *name; pov_base::SimpleGammaCurvePtr gamma; bool labelled; } table[] = {
                { "no File_Gamma",      pov_base::SimpleGammaCurvePtr(), true },
                { "File_Gamma=srgb",    pov_base::SRGBGammaCurve::Get(), true },
                { "File_Gamma=1.8",     pov_base::PowerLawGammaCurve::GetByDecodingGamma(1.8f), false },
            };
            std::string pixels;
            for (const auto& row : table)
                BOOST_TEST_CONTEXT(row.name)
                {
                    WriteOptions options;
                    options.workingGamma = pov_base::NeutralGammaCurve::Get();
                    options.encodingGamma = row.gamma;
                    TemporaryFile output;
                    Image::Write(Image::PNG, &output, image.get(), options);
                    const Bytes file = output.Content();

                    BOOST_CHECK_EQUAL(file.find("sRGB") != Bytes::npos, row.labelled);
                    BOOST_CHECK_NE(file.find("gAMA"), Bytes::npos);
                    const std::string read = Read(Image::PNG, file);
                    BOOST_REQUIRE_NE(read, "error");
                    if (!row.labelled)
                        continue;

                    // the pixels are the same with and without the setting
                    if (pixels.empty())
                        pixels = read;
                    BOOST_CHECK_EQUAL(read, pixels);

                    // and POV-Ray itself reads the colours that it has written
                    std::unique_ptr<unsigned char[]> data(new unsigned char[file.size()]);
                    std::copy(file.begin(), file.end(), data.get());
                    pov_base::IMemStream stream(data.get(), file.size(), "test");
                    ReadOptions readOptions;
                    readOptions.gammacorrect = true;
                    readOptions.workingGamma = pov_base::NeutralGammaCurve::Get();
                    std::unique_ptr<Image> back(Image::Read(Image::PNG, &stream, readOptions));
                    double largest = 0.0;
                    for (unsigned x = 0; x < kWidth; ++x)
                    {
                        float before[3], after[3];
                        image->GetRGBValue(x, 0, before[0], before[1], before[2]);
                        back->GetRGBValue(x, 0, after[0], after[1], after[2]);
                        for (int part = 0; part < 3; ++part)
                            largest = std::max(largest, std::fabs(255.0 * (pov_base::SRGBGammaCurve::Get()->Encode(before[part]) -
                                                                           pov_base::SRGBGammaCurve::Get()->Encode(after[part]))));
                    }
                    BOOST_CHECK_LE(largest, 0.51); // half a step of the 8 bits in the file
                }
        }

        BOOST_AUTO_TEST_CASE( NoWorkingGamma )
        {
            // The options for writing name no working gamma unless the caller gives one. The colours are linear then.
            std::unique_ptr<Image> image(Image::Create(2, 1, ImageDataType::RGBFT_Float));
            image->SetRGBValue(0, 0, 1.0f, 0.0f, 0.0f);
            image->SetRGBValue(1, 0, 0.0f, 1.0f, 1.0f);
            Bytes files[2];
            for (int given = 0; given < 2; ++given)
            {
                WriteOptions options;
                if (given)
                    options.workingGamma = pov_base::NeutralGammaCurve::Get();
                TemporaryFile output;
                Image::Write(Image::PNG, &output, image.get(), options);
                files[given] = output.Content();
                BOOST_CHECK_EQUAL(Read(Image::PNG, files[given]), "2x1: ff0000 00ffff");
            }
            const size_t at[2] = { files[0].find("gAMA"), files[1].find("gAMA") };
            BOOST_REQUIRE_NE(at[0], Bytes::npos);
            BOOST_REQUIRE_NE(at[1], Bytes::npos);
            BOOST_CHECK(files[0].substr(at[0], 8) == files[1].substr(at[1], 8));
        }

        BOOST_AUTO_TEST_CASE( KindsOfPixels )
        {
            // these worked before
            const Bytes palette = Chunk("PLTE", Hex(kFour));
            const std::string levels = "4x1: 000000 555555 aaaaaa ffffff";
            CheckAll(Image::PNG, {
                { "grey, 1 bit",            File(4, 1, 1, kGrey, { PackRow("0110", 1, 1) }), "4x1: 000000 ffffff ffffff 000000" },
                { "grey, 2 bits",           File(4, 1, 2, kGrey, { PackRow("0123", 2, 1) }), levels },
                { "grey, 4 bits",           File(4, 1, 4, kGrey, { PackRow("05af", 4, 1) }), levels },
                { "grey, 8 bits",           File(4, 1, 8, kGrey, { Hex("0055aaff") }), levels },
                { "grey, 16 bits",          File(4, 1, 16, kGrey, { Hex("0000 5555 aaaa ffff") }), levels },
                { "grey and alpha, 8 bits", File(2, 1, 8, kGreyAlpha, { Hex("3380 ffff") }), "2x1: 333333:80 ffffff" },
                { "grey and alpha, 16 bits", File(2, 1, 16, kGreyAlpha, { Hex("33338080 ffffffff") }), "2x1: 333333:80 ffffff" },
                { "colour, 8 bits",         File(2, 2, 8, kColour, { Hex("ff0000 102030"), Hex("00ff00 0000ff") }), "2x2: ff0000 102030 / 00ff00 0000ff" },
                { "colour, 16 bits",        File(2, 1, 16, kColour, { Hex("ffff00000000 101020203030") }), "2x1: ff0000 102030" },
                { "colour and alpha, 8 bits", File(2, 1, 8, kColourAlpha, { Hex("ff000080 102030ff") }), "2x1: ff0000:80 102030" },
                { "colour and alpha, 16 bits", File(2, 1, 16, kColourAlpha, { Hex("ffff000000008080 101020203030ffff") }), "2x1: ff0000:80 102030" },
                { "palette, 2 bits",        File(4, 2, 2, kPalette, { PackRow("0123", 2, 1), PackRow("3210", 2, 1) }, palette), Expected({ "0123", "3210" }, kFour) },
                { "palette, 8 bits",        File(4, 1, 8, kPalette, { Hex("00010203") }, palette), Expected({ "0123" }, kFour) },
                { "palette with alpha",     File(4, 1, 8, kPalette, { Hex("00010203") }, palette + Chunk("tRNS", Hex("ff80"))),
                                            "4x1: 000000 ff0000:80 00ff00 ffffff" },
            });
        }

        BOOST_AUTO_TEST_CASE( GreyLevels )
        {
            // changes.txt: "Greyscale PNG pictures of up to 8 bits keep all their levels when gamma is corrected."
            // The specification: a file without other information is taken to be sRGB.
            for (unsigned bits : { 1u, 2u, 4u, 8u })
                for (bool transparent : { false, true })
                    BOOST_TEST_CONTEXT(bits << " bits" << (transparent ? ", with a transparent level" : ""))
                    {
                        const unsigned levels = 1u << bits;
                        Bytes row;
                        unsigned byte = 0;
                        for (unsigned level = 0; level < levels; ++level)
                        {
                            byte = (byte << bits) | level;
                            if ((level + 1) * bits % 8 == 0)
                                row += Byte(byte);
                        }
                        if (bits == 1)
                            row = Byte(0x40); // 0 and 1, then the rest of the byte
                        const Bytes file = File(levels, 1, bits, kGrey, { row }, transparent ? Chunk("tRNS", Hex("0001")) : Bytes());

                        std::unique_ptr<unsigned char[]> data(new unsigned char[file.size()]);
                        std::copy(file.begin(), file.end(), data.get());
                        pov_base::IMemStream stream(data.get(), file.size(), "test");
                        ReadOptions options;
                        options.gammacorrect = true;
                        options.workingGamma = pov_base::NeutralGammaCurve::Get();
                        std::unique_ptr<Image> image(Image::Read(Image::PNG, &stream, options));
                        BOOST_REQUIRE_EQUAL(image->GetWidth(), levels);
                        for (unsigned level = 0; level < levels; ++level)
                        {
                            float grey, alpha;
                            image->GetGrayAValue(level, 0, grey, alpha);
                            BOOST_CHECK_SMALL(255.0 * pov_base::SRGBGammaCurve::Get()->Encode(grey) - level * (255.0 / (levels - 1)), 0.01);
                            BOOST_CHECK_EQUAL(alpha, (transparent && (level == 1)) ? 0.0f : 1.0f);
                        }
                    }
        }

        BOOST_AUTO_TEST_CASE( TransparentGrey )
        {
            // changes.txt: "Greyscale PNG pictures of up to 8 bits that name a transparent grey level can now be read."
            // The specification: only as many bits of the level count as the picture has per pixel.
            const auto level = [](const char *digits) { return Chunk("tRNS", Hex(digits)); };
            CheckAll(Image::PNG, {
                { "1 bit",                  File(4, 1, 1, kGrey, { PackRow("0110", 1, 1) }, level("0001")), "4x1: 000000 ffffff:00 ffffff:00 000000" },
                { "2 bits",                 File(4, 1, 2, kGrey, { PackRow("0123", 2, 1) }, level("0002")), "4x1: 000000 555555 aaaaaa:00 ffffff" },
                { "4 bits",                 File(4, 1, 4, kGrey, { PackRow("05af", 4, 1) }, level("0005")), "4x1: 000000 555555:00 aaaaaa ffffff" },
                { "4 bits, others are set", File(4, 1, 4, kGrey, { PackRow("05af", 4, 1) }, level("fff5")), "4x1: 000000 555555:00 aaaaaa ffffff" },
                { "8 bits",                 File(4, 1, 8, kGrey, { Hex("0055aaff") }, level("00aa")), "4x1: 000000 555555 aaaaaa:00 ffffff" },
                { "8 bits, black",          File(4, 1, 8, kGrey, { Hex("0055aaff") }, level("0000")), "4x1: 000000:00 555555 aaaaaa ffffff" },
                { "8 bits, white",          File(4, 1, 8, kGrey, { Hex("0055aaff") }, level("00ff")), "4x1: 000000 555555 aaaaaa ffffff:00" },
                { "8 bits, a level that no pixel has", File(4, 1, 8, kGrey, { Hex("0055aaff") }, level("0056")), "4x1: 000000 555555 aaaaaa ffffff" },
                // pins current behaviour, no documented rule: these are read without the transparency
                { "16 bits",                File(2, 1, 16, kGrey, { Hex("5555 ffff") }, level("5555")), "2x1: 555555 ffffff" },
                { "colour",                 File(2, 1, 8, kColour, { Hex("ff0000 102030") }, level("00ff00000000")), "2x1: ff0000 102030" },
            });
        }

        BOOST_AUTO_TEST_CASE( CutShort )
        {
            struct { const char *name; Bytes file; } table[] = {
                { "grey",       File(3, 2, 8, kGrey, { Hex("00aaff"), Hex("ff00aa") }) },
                { "colour",     File(2, 2, 16, kColour, { Hex("ffff00000000 101020203030"), Hex("0000ffff0000 00000000ffff") }) },
                { "palette",    File(4, 2, 2, kPalette, { PackRow("0123", 2, 1), PackRow("3210", 2, 1) }, Chunk("PLTE", Hex(kFour))) },
            };
            for (const auto& row : table)
            {
                BOOST_REQUIRE_NE(Read(Image::PNG, row.file), "error");
                // the pixels end 16 bytes before the end of the file; the versions of the library differ in what they want to see behind them
                for (size_t length = 0; length < row.file.size() - 16; ++length)
                    BOOST_TEST_CONTEXT(row.name << ", cut after " << length << " of " << row.file.size() << " bytes")
                        BOOST_CHECK_EQUAL(Read(Image::PNG, row.file.substr(0, length)), "error");
            }
        }


        BOOST_AUTO_TEST_CASE( TextsAndProfiles )
        {
            // Texts and a colour profile, packed or not, do not change the picture. (That large ones are not unpacked shows only in the memory
            // and the time that this takes.)
            const Bytes large = ZlibZeros(80000);   // 20 million bytes
            const Bytes small = ZlibZeros(1);
            const Bytes text = Chunk("tEXt", "Comment" + Byte(0) + "a text");
            const auto packedText = [](const Bytes& data) { return Chunk("zTXt", "Comment" + Byte(0) + Byte(0) + data); };
            const auto otherText = [](const Bytes& data) { return Chunk("iTXt", "Comment" + Byte(0) + Byte(1) + Byte(0) + "en" + Byte(0) + "Comment" + Byte(0) + data); };
            const auto profile = [](const Bytes& data) { return Chunk("iCCP", "Profile" + Byte(0) + Byte(0) + data); };
            Bytes many;
            for (int i = 0; i < 20; ++i)
                many += packedText(large);

            struct { const char *name; Bytes chunks; } table[] = {
                { "no text",            Bytes() },
                { "a text",             text },
                { "small ones, packed", packedText(small) + otherText(small) + profile(small) },
                { "a large text",       packedText(large) },
                { "a large text of the other kind", otherText(large) },
                { "a large profile",    profile(large) },
                { "all of them",        profile(large) + text + packedText(large) + otherText(large) },
                { "many large texts",   many },
            };
            for (const auto& row : table)
                BOOST_TEST_CONTEXT(row.name)
                    BOOST_CHECK_EQUAL(Read(Image::PNG, File(2, 1, 8, kColour, { Hex("ff0000 102030") }, row.chunks)), "2x1: ff0000 102030");
        }

    BOOST_AUTO_TEST_SUITE_END()

#endif // LIBPNG_MISSING

#ifndef OPENEXR_MISSING

    BOOST_AUTO_TEST_SUITE( Exr )

        const Indices kRows = { "012", "321", "102" };
        const std::string kColours = "000000 ff0000 00ff80 ffffff";

        BOOST_AUTO_TEST_CASE( LinesAndTiles )
        {
            // these worked before
            const std::string expected = Expected(kRows, kColours);
            CheckAll(Image::EXR, {
                { "scanlines",                      ExrFile(kRows, kColours).Make(), expected },
                { "tiles",                          ExrFile(kRows, kColours).Tiles(2, 2).Make(), expected },
                { "one tile",                       ExrFile(kRows, kColours).Tiles(3, 3).Make(), expected },
                { "a tile larger than the picture", ExrFile(kRows, kColours).Tiles(64, 32).Make(), expected },
                { "a picture that begins further right and further down", ExrFile(kRows, kColours).At(5, 7).Make(), expected },
                { "the first of two images", ExrFile::TwoImages(ExrFile(kRows, kColours), ExrFile({ "33" }, kColours)), expected },
                { "a picture that begins further left", ExrFile(kRows, kColours).At(-5, 0).Make(), expected },
            });
        }

        BOOST_AUTO_TEST_CASE( DataWindow )
        {
            // changes.txt: "OpenEXR pictures that begin above row 0 can now be read."
            // The upper left corner can be anywhere. It says where the picture belongs in a larger one, which POV-Ray does not use.
            const Indices rows = { "01230", "32101", "00112" };
            const std::string expected = Expected(rows, kColours);
            struct { int left, top; } table[] = {
                { 0, -1 }, { -3, -2 }, { 4, -3 }, { -100000, -200000 }, { 100000, -1000000000 }, { -1000000000, -1000000000 },
                { 0, 1000000000 }, { 1000000000, 1000000000 }, { -1000000000, 1000000000 },
            };
            for (const auto& corner : table)
                BOOST_TEST_CONTEXT(corner.left << ", " << corner.top)
                {
                    BOOST_CHECK_EQUAL(Read(Image::EXR, ExrFile(rows, kColours).At(corner.left, corner.top).Make()), expected);
                    BOOST_CHECK_EQUAL(Read(Image::EXR, ExrFile(rows, kColours).At(corner.left, corner.top).Tiles(2, 2).Make()), expected);
                }
        }

        BOOST_AUTO_TEST_CASE( CutShort )
        {
            // If only the last block of pixels is cut short and it is not compressed, newer versions of the OpenEXR library (such as 3.4) fill
            // it up with zeros; older ones refuse the file. What is in front of that block must be right in any case.
            struct { const char *name; Bytes file; size_t lastBlock; std::string before; } table[] = {
                { "scanlines", ExrFile(kRows, kColours).Make(),             3 * 6, "3x3: 000000 ff0000 00ff80 / ffffff 00ff80 ff0000 / " },
                { "tiles",     ExrFile(kRows, kColours).Tiles(2, 2).Make(), 6,     "3x3: 000000 ff0000 00ff80 / ffffff 00ff80 ff0000 / ff0000 000000 " },
            };
            for (const auto& row : table)
                for (size_t length = 0; length < row.file.size(); ++length)
                    BOOST_TEST_CONTEXT(row.name << ", cut after " << length << " of " << row.file.size() << " bytes")
                    {
                        const std::string read = Read(Image::EXR, row.file.substr(0, length));
                        if ((length < row.file.size() - row.lastBlock) || (read == "error"))
                            BOOST_CHECK_EQUAL(read, "error");
                        else
                            BOOST_CHECK_EQUAL(read.substr(0, row.before.size()), row.before);
                    }
        }

        BOOST_AUTO_TEST_CASE( BlockLength )
        {
            // the length of a block, as the file gives it, need not be right
            for (int length : { -1, -2, -18, -1000000, std::numeric_limits<int>::min(), 19, 1000, std::numeric_limits<int>::max() })
                BOOST_TEST_CONTEXT(length)
                {
                    BOOST_CHECK_EQUAL(Read(Image::EXR, ExrFile(kRows, kColours).FirstBlockLength(length).Make() + Bytes(1000, 'A')), "error");
                    BOOST_CHECK_EQUAL(Read(Image::EXR, ExrFile(kRows, kColours).Tiles(3, 1).FirstBlockLength(length).Make() + Bytes(1000, 'A')), "error");
                }
        }

        BOOST_AUTO_TEST_CASE( LargeBlocks )
        {
            // The OpenEXR library cannot handle a tile, a row of tiles or a block of rows of 2 gigabytes and more.
            std::string message;

            // a row of tiles of 64 by 67108865 pixels, which is 2^32 + 64
            const Indices wide = { std::string(64, '1'), std::string(64, '2') };
            BOOST_CHECK_EQUAL(Read(Image::EXR, ExrFile(wide, kColours).Tiles(1, 32).Make()), Expected(wide, kColours));
            BOOST_CHECK_EQUAL(Read(Image::EXR, ExrFile(wide, kColours).Tiles(1, 67108865).Make(), &message), "error");
            BOOST_CHECK_NE(message.find("blocks of pixels are too large"), std::string::npos);

            // Rows of 1048577 pixels with 1024 values of 4 bytes, which is 2^32 + 4096 bytes. (The limit has the header tested before the library
            // takes memory for a row.)
            Bytes channels;
            for (unsigned i = 0; i < 1024; ++i)
                channels += "c" + std::to_string(i) + Byte(0) + ExrFile::Channel(2);
            ReadOptions options;
            options.maxPixels = 2000000;
            BOOST_CHECK_EQUAL(Read(Image::EXR, ExrFile(kRows, kColours).ClaimSize(1048577, 1).Add(ExrFile::Attribute("channels", "chlist", channels + Byte(0))).Make(),
                                   &message, options), "error");
            BOOST_CHECK_NE(message.find("blocks of pixels are too large"), std::string::npos);
        }

        BOOST_AUTO_TEST_CASE( LargerThanAllowed )
        {
            // The limit for the number of pixels applies to a tile, and to a row of whole tiles, too. A file can claim any size, which must not
            // cost more than reading its header.
            const Bytes hugeWindow = ExrFile::Attribute("dataWindow", "box2i", ExrFile::Box(0, 0, 65536, 65535));
            const std::string expected = Expected(kRows, kColours);
            struct { const char *name; Bytes file; unsigned limit; bool allowed; } table[] = {
                { "tiles of 2 by 2",                    ExrFile(kRows, kColours).Tiles(2, 2).Make(), 9, true },
                { "a tile of 64 by 32",                 ExrFile(kRows, kColours).Tiles(64, 32).Make(), 64 * 32, true },
                { "a tile of 64 by 32, one too many",   ExrFile(kRows, kColours).Tiles(64, 32).Make(), 64 * 32 - 1, false },
                { "a row of tiles of 1 by 100",         ExrFile(kRows, kColours).Tiles(1, 100).Make(), 300, true },
                { "a row of tiles of 1 by 100, one too many", ExrFile(kRows, kColours).Tiles(1, 100).Make(), 299, false },
                { "very wide",                          ExrFile(kRows, kColours).ClaimSize(1000000000, 3).Make(), 1000000, false },
                { "very high",                          ExrFile(kRows, kColours).ClaimSize(3, 1000000000).Make(), 1000000, false },
                { "both",                               ExrFile(kRows, kColours).ClaimSize(1000000000, 1000000000).Make(), 1000000, false },
                { "a number of pixels that is small in 32 bits", ExrFile(kRows, kColours).ClaimSize(65537, 65536).Make(), 1000000, false },
                { "two sizes in one header",            ExrFile(kRows, kColours).Add(hugeWindow).Make(), 1000000, false },
                { "two images",                         ExrFile::TwoImages(ExrFile(kRows, kColours), ExrFile(kRows, kColours)), 9, true },
                { "two images, the second one very high", ExrFile::TwoImages(ExrFile(kRows, kColours), ExrFile(kRows, kColours).ClaimSize(3, 1000000000)), 1000000, false },
            };
            for (const auto& row : table)
                BOOST_TEST_CONTEXT(row.name)
                {
                    std::string message;
                    ReadOptions options;
                    options.maxPixels = row.limit;
                    BOOST_CHECK_EQUAL(Read(Image::EXR, row.file, &message, options), row.allowed ? expected : "error");
                    if (!row.allowed)
                        BOOST_CHECK_NE(message.find("too large"), std::string::npos);
                }
        }


    BOOST_AUTO_TEST_SUITE_END()

#endif // OPENEXR_MISSING

BOOST_AUTO_TEST_SUITE_END()
