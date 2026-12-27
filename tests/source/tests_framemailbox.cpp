//******************************************************************************
///
/// @file tests/source/tests_framemailbox.cpp
///
/// POV-Ray unit tests for the conversion of a finished real-time frame into the pixels of an
/// 8-bit display (@ref pov_base::FrameMailbox::EncodeRGBA8(), `base/framemailbox.h`).
///
/// The rule is the one stated with that function: the pixels are those the 8-bit display path
/// would have shown for the frame, with the same gamma, quantization and dithering. So the
/// expected values are computed with the functions that path uses for every pixel
/// (`imagemessagehandler.cpp`): @ref pov_base::IntEncode() with the display gamma, and
/// @ref pov_base::GetDitherOffset().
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

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/framemailbox.h"
#include "base/image/colourspace.h"
#include "base/image/dither.h"
#include "base/image/encoding.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov_base;

namespace
{

// Wider and higher than the dither pattern (64 by 64), and not square, so that every dither
// offset occurs and a mistake in a pixel's position shows.
const unsigned int kWidth  = 67;
const unsigned int kHeight = 65;

/// A gamma curve of the scene and one of the display, as a mailbox is given them.
struct GammaPair
{
    const char*     name;
    GammaCurvePtr   working;
    GammaCurvePtr   display;    ///< For values encoded with the working gamma.
};

GammaPair MakePair(const char *name, const GammaCurvePtr& working, const GammaCurvePtr& display)
{
    GammaPair pair;
    pair.name    = name;
    pair.working = working;
    pair.display = TranscodingGammaCurve::Get(working, display);
    return pair;
}

std::vector<GammaPair> GammaPairs()
{
    const GammaCurvePtr linear;
    const GammaCurvePtr srgb  = SRGBGammaCurve::Get();
    const GammaCurvePtr bt709 = BT709GammaCurve::Get();
    std::vector<GammaPair> pairs;

    pairs.push_back(MakePair("linear scene, sRGB display",          linear, srgb));
    pairs.push_back(MakePair("linear scene, BT.709 display",        linear, bt709));
    pairs.push_back(MakePair("linear scene, display of gamma 1.8",  linear, PowerLawGammaCurve::GetByDecodingGamma(1.8f)));
    // With a gamma this high, the values of the lowest levels lie very close together.
    pairs.push_back(MakePair("linear scene, display of gamma 5",    linear, PowerLawGammaCurve::GetByDecodingGamma(5.0f)));
    pairs.push_back(MakePair("linear scene, linear display",        linear, NeutralGammaCurve::Get()));
    pairs.push_back(MakePair("sRGB scene, sRGB display",            srgb,   srgb));
    pairs.push_back(MakePair("sRGB scene, display of gamma 2.2",    srgb,   PowerLawGammaCurve::GetByDecodingGamma(2.2f)));
    return pairs;
}

/// What the 8-bit display path shows for a colour value of the back end's.
unsigned int DisplayPath(const GammaPair& gamma, float value, float dither)
{
    const float* table = (GammaCurve::IsNeutral(gamma.display) ? nullptr : gamma.display->GetLookupTable(255));
    return IntEncode(gamma.display, table, GammaCurve::Encode(gamma.working, value), 255, dither);
}

/// Hands a frame through a mailbox and compares each pixel with what the 8-bit display path
/// shows. Returns the number of values that differ, and reports the first of them.
unsigned int CountDifferences(const GammaPair& gamma, const std::vector<RGBAFloat>& frame)
{
    FrameMailbox mailbox(kWidth, kHeight, gamma.working, gamma.display, false);
    mailbox.Open();
    std::copy(frame.begin(), frame.end(), mailbox.GetWriteBuffer());
    mailbox.Publish();
    const RGBAFloat* taken = mailbox.TakeFrame();
    BOOST_REQUIRE(taken != nullptr);

    std::vector<unsigned char> encoded(size_t(kWidth) * kHeight * 4, 0);
    mailbox.EncodeRGBA8(taken, encoded.data());

    unsigned int differences = 0;
    for (unsigned int y = 0; y < kHeight; y++)
    {
        for (unsigned int x = 0; x < kWidth; x++)
        {
            const RGBAFloat& pixel = frame[size_t(y) * kWidth + x];
            const float values[4] = { pixel.red, pixel.green, pixel.blue, pixel.alpha };
            const float dither = GetDitherOffset(x, y);

            for (unsigned int c = 0; c < 4; c++)
            {
                unsigned int expected = (c < 3 ? DisplayPath(gamma, values[c], dither) : IntEncode(values[c], 255, dither));
                unsigned int found = encoded[(size_t(y) * kWidth + x) * 4 + c];
                if ((found != expected) && (differences++ == 0))
                    BOOST_TEST_MESSAGE("first difference: pixel " << x << "," << y << " channel " << c << ": value " << values[c]
                                       << ", dither offset " << dither << ": " << found << " where the display path shows " << expected);
            }
        }
    }
    return differences;
}

RGBAFloat MakePixel(float red, float green, float blue, float alpha)
{
    RGBAFloat pixel;
    pixel.red   = red;
    pixel.green = green;
    pixel.blue  = blue;
    pixel.alpha = alpha;
    return pixel;
}

/// A pixel with the given value, the next lower and the next higher one a `float` can hold.
RGBAFloat Around(float value, float alpha)
{
    return MakePixel(std::nextafter(value, -1.0f), value, std::nextafter(value, 2.0f), alpha);
}

/// A pixel with values on both sides of the one at which it changes from the given level to the
/// next one up.
RGBAFloat AroundChange(const GammaPair& gamma, unsigned int level, float dither)
{
    // On a linear scale, alpha's included, the change comes where a sum with the dither offset is
    // rounded, and in which order that sum is made is up to the compiler. So the values stay a
    // hundredth of a level away from it. (Half of the offsets have alpha below, half above.)
    const float change = (float(level) + 0.5f - dither) / 255.0f;
    const float little = 0.01f / 255.0f;
    const float alpha  = (dither < 0.0f ? change - little : change + little);

    if (GammaCurve::IsNeutral(gamma.display))
        return MakePixel(GammaCurve::Decode(gamma.working, change - little),
                         GammaCurve::Decode(gamma.working, change + little),
                         GammaCurve::Decode(gamma.working, change - 2 * little), alpha);

    // With a transfer function it comes at a value between those of the two levels, and that value
    // itself still belongs to the lower one.
    const float between = (0.5 - dither) * IntDecode(gamma.display, level, 255) + (0.5 + dither) * IntDecode(gamma.display, level + 1, 255);
    return Around(GammaCurve::Decode(gamma.working, between), alpha);
}

}

BOOST_AUTO_TEST_SUITE( FrameMailboxEncoding )

    // For every 8-bit level and every dither offset: values on both sides of the one at which a
    // pixel changes from that level to the next.
    BOOST_AUTO_TEST_CASE( MatchesDisplayPathWhereALevelChangesToTheNext )
    {
        const std::vector<GammaPair> pairs = GammaPairs();
        std::vector<RGBAFloat> frame(size_t(kWidth) * kHeight);

        for (const GammaPair& gamma : pairs)
        {
            BOOST_TEST_CONTEXT(gamma.name)
            {
                unsigned int differences = 0;
                for (unsigned int level = 0; level < 255; level++)
                {
                    for (unsigned int y = 0; y < kHeight; y++)
                    {
                        for (unsigned int x = 0; x < kWidth; x++)
                            frame[size_t(y) * kWidth + x] = AroundChange(gamma, level, GetDitherOffset(x, y));
                    }
                    differences += CountDifferences(gamma, frame);
                }
                BOOST_CHECK_EQUAL(differences, 0u);
            }
        }
    }

    // The values that stand for the levels themselves: between two levels it is these the
    // level below a value is found from.
    BOOST_AUTO_TEST_CASE( MatchesDisplayPathAtTheLevelsThemselves )
    {
        const std::vector<GammaPair> pairs = GammaPairs();
        std::vector<RGBAFloat> frame(size_t(kWidth) * kHeight);

        for (const GammaPair& gamma : pairs)
        {
            BOOST_TEST_CONTEXT(gamma.name)
            {
                unsigned int differences = 0;
                for (unsigned int level = 0; level <= 255; level++)
                {
                    const float value = GammaCurve::Decode(gamma.working, IntDecode(gamma.display, level, 255));
                    frame.assign(frame.size(), Around(value, IntDecode(level, 255)));
                    differences += CountDifferences(gamma, frame);
                }
                BOOST_CHECK_EQUAL(differences, 0u);
            }
        }
    }

    // The mailbox holds values that are not clipped.
    BOOST_AUTO_TEST_CASE( MatchesDisplayPathOutsideTheRangeOfTheDisplay )
    {
        const float infinity = std::numeric_limits<float>::infinity();
        const float values[] = { -infinity, -1e30f, -1.0f, -1e-30f, -0.0f, 0.0f, 1e-30f, 1.0f, 1.0000001f, 1.5f, 100.0f, 1e30f, infinity };
        const size_t count = sizeof(values) / sizeof(values[0]);
        std::vector<RGBAFloat> frame(size_t(kWidth) * kHeight);

        for (size_t i = 0; i < frame.size(); i++)
        {
            frame[i].red   = values[i % count];
            frame[i].green = values[(i + i / count) % count];
            frame[i].blue  = values[(i + 5) % count];
            frame[i].alpha = values[(i + 7) % count];
        }

        const std::vector<GammaPair> pairs = GammaPairs();
        for (const GammaPair& gamma : pairs)
        {
            BOOST_TEST_CONTEXT(gamma.name)
            {
                BOOST_CHECK_EQUAL(CountDifferences(gamma, frame), 0u);
            }
        }
    }

    // Something that is not a number has no place on the display's scale. It is shown as black
    // (EncodeWithLevelTable() in framemailbox.cpp), and leaves the pixels around it alone.
    BOOST_AUTO_TEST_CASE( ShowsWhatIsNotANumberAsBlack )
    {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const GammaCurvePtr srgb = SRGBGammaCurve::Get();
        FrameMailbox mailbox(3, 1, GammaCurvePtr(), srgb, false);
        RGBAFloat frame[3];
        unsigned char encoded[3 * 4];

        for (int i = 0; i < 3; i++)
            frame[i].red = frame[i].green = frame[i].blue = frame[i].alpha = 1.0f;
        frame[1].red = frame[1].green = frame[1].blue = nan;
        mailbox.EncodeRGBA8(frame, encoded);

        const unsigned int expected[3 * 4] = { 255, 255, 255, 255,  0, 0, 0, 255,  255, 255, 255, 255 };
        for (int i = 0; i < 3 * 4; i++)
        {
            BOOST_TEST_CONTEXT("byte " << i)
            {
                BOOST_CHECK_EQUAL(static_cast<unsigned int>(encoded[i]), expected[i]);
            }
        }
    }

BOOST_AUTO_TEST_SUITE_END()
