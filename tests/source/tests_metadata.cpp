//******************************************************************************
///
/// @file tests/source/tests_metadata.cpp
///
/// POV-Ray unit tests for what an output file says besides the picture itself
/// (`base/image/metadata.h` and the writers in `base/image`): the software and its version,
/// the date and time, the platform and the compiler.
///
/// The expectations are:
///
/// - `Software` has the version of the source code, for programs that read it.
/// - A build that says which commit it was made from has one line more, with the full version.
///   Any other build does without that line, as it would only repeat what `Software` says.
/// - The texts fit in a Targa file, which has the least room for them: 40 characters for the
///   software, and 80 for each of the other lines (one less each, for the final NUL).
/// - With `metadata` switched off (`Output_Metadata=off` in an INI file) none of this is
///   written, so that the same picture always gives the same file. The picture itself and its
///   transparency are not affected.
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2026 Persistence of Vision Raytracer Pty. Ltd.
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

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
    #include <process.h>
#else
    #include <unistd.h>
#endif

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/fileinputoutput.h"
#include "base/stringutilities.h"
#include "base/version_build.h"
#include "base/image/colourspace.h"
#include "base/image/image.h"
#include "base/image/metadata.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov_base;

namespace
{

typedef Image::WriteOptions WriteOptions;
const Image::ImageDataType kPixelType = Image::RGBA_Int8;
const Image::AlphaMode     kWithAlpha = Image::kAlphaMode_Default;

struct Format
{
    Image::ImageFileType    type;
    const char*             name;
    bool                    describes; ///< Whether POV-Ray writes any metadata in this format.
};

const Format kFormats[] =
{
    { Image::BMP,   "BMP",          false },
    { Image::HDR,   "Radiance HDR", true },
    { Image::PPM,   "PPM",          true },
    { Image::TGA,   "Targa",        true },
#ifndef LIBJPEG_MISSING
    { Image::JPEG,  "JPEG",         true },
#endif
#ifndef LIBPNG_MISSING
    { Image::PNG,   "PNG",          true },
#endif
#ifndef OPENEXR_MISSING
    { Image::EXR,   "OpenEXR",      true },
#endif
};

/// A name for a file in the system's place for temporary files; the destructor removes the file.
class ScratchFile
{
    public:
        ScratchFile()
        {
            const char *base = std::getenv("TMPDIR");
            if (base == nullptr || *base == '\0') base = std::getenv("TEMP");
            if (base == nullptr || *base == '\0') base = std::getenv("TMP");
#ifdef _WIN32
            if (base == nullptr || *base == '\0') base = ".";
            int process = _getpid();
#else
            if (base == nullptr || *base == '\0') base = "/tmp";
            int process = int(getpid());
#endif
            static int counter = 0;
            char leaf[64];
            std::snprintf(leaf, sizeof(leaf), "povtests-%d-picture%d", process, ++counter);
            name = std::string(base) + POV_PATH_SEPARATOR + leaf;
        }

        ~ScratchFile() { std::remove(name.c_str()); }

        std::string name;
};

/// A picture as written to a file in one of the formats, and as read from there again.
struct Written
{
    std::string                 bytes;
    std::vector<float>          pixels;
};

/// A small picture in which every pixel is different, and which is transparent in part.
std::unique_ptr<Image> Picture()
{
    std::unique_ptr<Image> image(Image::Create(16, 9, kPixelType));
    for (unsigned int y = 0; y < image->GetHeight(); ++y)
        for (unsigned int x = 0; x < image->GetWidth(); ++x)
            image->SetRGBAValue(x, y, 16 * x, 28 * y, 8 * x + 14 * y, 255 - 7 * x);
    return image;
}

Written Write(const Format& format, bool metadata)
{
    ScratchFile scratch;
    const UCS2String name = ASCIItoUCS2String(scratch.name.c_str());
    std::unique_ptr<Image> image = Picture();

    WriteOptions options;
    options.workingGamma = NeutralGammaCurve::Get();
    options.alphaMode = kWithAlpha;
    options.metadata = metadata;
    {
        OStream file(name);
        BOOST_REQUIRE_MESSAGE(bool(file), "cannot write " << scratch.name);
        Image::Write(format.type, &file, image.get(), options);
    }

    Written result;
    {
        std::ifstream file(scratch.name.c_str(), std::ios::binary);
        result.bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
    {
        IFileStream file(name);
        std::unique_ptr<Image> again(Image::Read(format.type, &file));
        BOOST_REQUIRE_EQUAL(again->GetWidth(), image->GetWidth());
        BOOST_REQUIRE_EQUAL(again->GetHeight(), image->GetHeight());
        for (unsigned int y = 0; y < again->GetHeight(); ++y)
        {
            for (unsigned int x = 0; x < again->GetWidth(); ++x)
            {
                float value[4];
                again->GetRGBAValue(x, y, value[0], value[1], value[2], value[3]);
                result.pixels.insert(result.pixels.end(), value, value + 4);
            }
        }
    }
    return result;
}

bool Contains(const std::string& bytes, const std::string& text)
{
    return bytes.find(text) != std::string::npos;
}

} // end of anonymous namespace

BOOST_AUTO_TEST_SUITE( OutputMetadata )

    BOOST_AUTO_TEST_CASE( Texts )
    {
        Metadata metadata;
        BOOST_CHECK_EQUAL(metadata.getSoftware(), "POV-Ray v" POV_RAY_SOURCE_VERSION);
        BOOST_CHECK_LT(metadata.getSoftware().size(), 41u);
#ifdef POV_RAY_BUILD_ID
        BOOST_CHECK_EQUAL(metadata.getComment3(), "Version: " POV_RAY_SOURCE_VERSION "+" POV_RAY_BUILD_ID);
#else
        BOOST_CHECK_EQUAL(metadata.getComment3(), "");
#endif
        BOOST_CHECK_LT(metadata.getComment1().size(), 80u);
        BOOST_CHECK_LT(metadata.getComment2().size(), 80u);
        BOOST_CHECK_LT(metadata.getComment3().size(), 80u);
        BOOST_CHECK_LT(metadata.getComment4().size(), 80u);
    }

    BOOST_AUTO_TEST_CASE( InTheFile )
    {
        for (const Format& format : kFormats)
        {
            BOOST_TEST_MESSAGE(format.name);
            const std::string bytes = Write(format, true).bytes;
            BOOST_CHECK_MESSAGE(Contains(bytes, Metadata().getSoftware()) == format.describes,
                                format.name << ": software");
            BOOST_CHECK_MESSAGE(Contains(bytes, "Platform: ") == format.describes, format.name << ": platform");
            BOOST_CHECK_MESSAGE(Contains(bytes, "Compiler: ") == format.describes, format.name << ": compiler");
#ifdef POV_RAY_BUILD_ID
            BOOST_CHECK_MESSAGE(Contains(bytes, "Version: " POV_RAY_SOURCE_VERSION "+" POV_RAY_BUILD_ID) == format.describes,
                                format.name << ": full version");
#else
            BOOST_CHECK_MESSAGE(!Contains(bytes, "Version: "), format.name << ": full version");
#endif
        }
    }

    BOOST_AUTO_TEST_CASE( LeftOut )
    {
        for (const Format& format : kFormats)
        {
            const Written with = Write(format, true);
            const Written without = Write(format, false);
            for (const char* text : { "POV-Ray", POV_RAY_SOURCE_VERSION, "Platform: ", "Compiler: ", "Version: " })
                BOOST_CHECK_MESSAGE(!Contains(without.bytes, text), format.name << " contains \"" << text << "\"");
            BOOST_CHECK_MESSAGE(!without.pixels.empty() && (without.pixels == with.pixels),
                                format.name << ": the picture is another one without metadata");
        }
    }

    BOOST_AUTO_TEST_CASE( SameFileAtAnotherTime )
    {
        std::vector<std::string> with;
        std::vector<std::string> without;
        for (const Format& format : kFormats)
        {
            with.push_back(Write(format, true).bytes);
            without.push_back(Write(format, false).bytes);
        }

        // The files give the time in seconds.
        const std::string now = Metadata().getDateTime();
        while (Metadata().getDateTime() == now)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));

        size_t i = 0;
        for (const Format& format : kFormats)
        {
            BOOST_CHECK_MESSAGE((Write(format, true).bytes == with[i]) != format.describes,
                                format.name << ": with metadata, the time makes " << (format.describes ? "no" : "a") << " difference");
            BOOST_CHECK_MESSAGE(Write(format, false).bytes == without[i],
                                format.name << ": without metadata, the same picture gives another file later");
            ++i;
        }
    }

BOOST_AUTO_TEST_SUITE_END()
