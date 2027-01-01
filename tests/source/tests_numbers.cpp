//******************************************************************************
///
/// @file tests/source/tests_numbers.cpp
///
/// Tests for numbers beyond 32 bits and for the cache of the crackle pattern.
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

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/mathutil.h"

#include "core/coretypes.h"
#include "core/lighting/subsurface.h"
#include "core/material/noise.h"
#include "core/material/pattern.h"
#include "core/scene/scenedata.h"
#include "core/scene/tracethreaddata.h"

#include "vm/fnpovfpu.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov;

BOOST_AUTO_TEST_SUITE( LargeNumbers )

    // The manual, "Float Functions": `int(A)` is the integer part of A, rounded towards zero; `div(A,B)` is the integer part of A/B.
    // changes.txt: "`int`, `div` and the bitwise functions now give correct results beyond 2^31."

    struct Row { double value, expected; };

    static const double k31 = 2147483648.0, k32 = 4294967296.0, k53 = 9007199254740992.0;

    static const Row kIntegerParts[] = {
        // these worked before
        { 0.0, 0.0 }, { 0.5, 0.0 }, { -0.5, 0.0 }, { 0.9999999, 0.0 }, { 1.0, 1.0 }, { -1.0, -1.0 }, { 2.7, 2.0 }, { -2.7, -2.0 },
        { 1e6 + 0.25, 1e6 }, { k31 - 1, k31 - 1 }, { k31 - 0.5, k31 - 1 }, { -k31, -k31 },
        // these did not
        { k31, k31 }, { k31 + 0.5, k31 }, { -k31 - 1, -k31 - 1 }, { -k31 - 1.5, -k31 - 1 }, { 3e9, 3e9 }, { -3e9 - 0.75, -3e9 },
        { k32 - 1, k32 - 1 }, { k32, k32 }, { k32 + 1.5, k32 + 1 }, { 1e15 + 0.5, 1e15 }, { -1e15 - 0.5, -1e15 },
        // from 2^52 up there are no fractions, and from 2^63 up not even an integer type for them
        { k53 / 2 + 0.5, k53 / 2 }, { k53 - 1, k53 - 1 }, { k53, k53 }, { k53 + 2, k53 + 2 }, { -k53, -k53 }, { 1e18, 1e18 }, { 1e19, 1e19 },
        { -1e19, -1e19 }, { 1e300, 1e300 }, { std::numeric_limits<double>::max(), std::numeric_limits<double>::max() },
    };

    BOOST_AUTO_TEST_CASE( CutFraction )
    {
        for (const Row& row : kIntegerParts)
            BOOST_CHECK_EQUAL(pov_base::CutFraction(row.value), row.expected);
        const double infinity = std::numeric_limits<double>::infinity();
        BOOST_CHECK_EQUAL(pov_base::CutFraction(infinity), infinity);
        BOOST_CHECK_EQUAL(pov_base::CutFraction(-infinity), -infinity);
        BOOST_CHECK(std::isnan(pov_base::CutFraction(std::numeric_limits<double>::quiet_NaN())));
    }

    BOOST_AUTO_TEST_CASE( InFunctions )
    {
        // `int` and `div` as a user-defined function calls them; the numbers are their places in the tables
        BOOST_REQUIRE_EQUAL(POVFPU_Sys1TableSize, 19u);
        BOOST_REQUIRE_EQUAL(POVFPU_Sys2TableSize, 4u);
        for (const Row& row : kIntegerParts)
            BOOST_CHECK_EQUAL(POVFPU_Sys1Table[18](row.value), row.expected);

        struct { double a, b, expected; } divisions[] = {
            { 7, 2, 3 }, { -7, 2, -3 }, { 7, -2, -3 }, { 1, 3, 0 }, { 0, 5, 0 }, { 6, 2, 3 }, { 7.5, 2.5, 3 },
            { 1e10, 3, 3333333333.0 }, { -1e10, 3, -3333333333.0 }, { k53, 2, k53 / 2 }, { k32, 1, k32 }, { 1e300, 1e10, 1e290 },
        };
        for (const auto& row : divisions)
            BOOST_TEST_CONTEXT("div(" << row.a << ", " << row.b << ")")
                BOOST_CHECK_EQUAL(POVFPU_Sys2Table[3](row.a, row.b), row.expected);
    }

BOOST_AUTO_TEST_SUITE_END()

namespace
{

/// A thread's data, which hold the cache for the crackle pattern.
struct Thread
{
    std::shared_ptr<SceneData> scene;
    std::unique_ptr<TraceThreadData> data;

    Thread() :
        scene(new SceneData())
    {
        static const bool ready = (Initialize_Noise(), InitializePatternGenerators(), true);
        (void)ready;
        scene->numberOfWaves = 0;
        data.reset(new TraceThreadData(scene, 0));
    }
};

struct Setting
{
    int x, y, z;        ///< `repeat`; 0 for none
    bool solid;
    double metric;
};

CracklePattern Crackle(const Setting& setting)
{
    CracklePattern result;
    result.crackleForm = Vector3d(-1.0, 1.0, 0.0);
    result.crackleMetric = setting.metric;
    result.crackleOffset = 0.0;
    result.crackleIsSolid = setting.solid;
    result.repeat = IntVector3d(setting.x, setting.y, setting.z);
    return result;
}

double Value(const Setting& setting, const Vector3d& point, Thread& thread)
{
    return Crackle(setting).EvaluateRaw(point, nullptr, nullptr, thread.data.get());
}

/// Points in and around a block of 5 x 5 x 5 cells, those on the borders between cells among them.
std::vector<Vector3d> Points()
{
    std::vector<Vector3d> result;
    for (double z : { 0.0, 2.4 })
        for (double y = -1.5; y <= 6.0; y += 0.5)
            for (double x = -1.5; x <= 6.0; x += 0.25)
                result.push_back(Vector3d(x, y, z));
    return result;
}

const Setting kSettings[] = {
    { 0, 0, 0, false, 2.0 }, { 5, 5, 5, false, 2.0 }, { 4, 4, 4, false, 2.0 }, { 5, 0, 0, false, 2.0 }, { 0, 5, 0, false, 2.0 }, { 0, 0, 5, false, 2.0 },
    { 1, 1, 1, false, 2.0 }, { 2, 3, 0, false, 2.0 }, { 5, 5, 5, true, 2.0 }, { 5, 5, 0, false, 1.0 }, { 5, 5, 0, false, 3.0 },
};

std::string Name(const Setting& s)
{
    return "repeat <" + std::to_string(s.x) + "," + std::to_string(s.y) + "," + std::to_string(s.z) + ">" + (s.solid ? " solid" : "") +
           " metric " + std::to_string(int(s.metric));
}

/// How many of the points get another value from a thread that has just drawn a different pattern than from a new thread.
int Changed(const Setting& drawnBefore, const Setting& setting, const std::vector<Vector3d>& points)
{
    Thread fresh, used;
    int result = 0;
    for (const Vector3d& p : points)
        Value(drawnBefore, p, used);
    for (const Vector3d& p : points)
        result += (Value(setting, p, used) != Value(setting, p, fresh)) ? 1 : 0;
    return result;
}

}

BOOST_AUTO_TEST_SUITE( CrackleCache )

    // changes.txt: "A `crackle` pattern with `repeat` no longer changes other crackle patterns in the scene, nor shows a row of wrong
    // cells at the edge of its block." The cache only saves time: what is in it must never change a value.

    BOOST_AUTO_TEST_CASE( OtherPatterns )
    {
        const std::vector<Vector3d> points = Points();
        for (const Setting& first : kSettings)
            for (const Setting& second : kSettings)
                BOOST_TEST_CONTEXT(Name(second) << " after " << Name(first))
                    BOOST_CHECK_EQUAL(Changed(first, second, points), 0);
    }

    BOOST_AUTO_TEST_CASE( SamePattern )
    {
        // every point by itself, each in a new thread, against all of them in one, forwards and backwards
        const std::vector<Vector3d> points = Points();
        for (const Setting& setting : kSettings)
        {
            Thread forwards, backwards;
            std::vector<double> there, back(points.size());
            for (const Vector3d& p : points)
                there.push_back(Value(setting, p, forwards));
            for (size_t i = points.size(); i-- > 0; )
                back[i] = Value(setting, points[i], backwards);
            int wrong = 0;
            for (size_t i = 0; i < points.size(); i += 7)
            {
                Thread alone;
                const double value = Value(setting, points[i], alone);
                wrong += ((there[i] != value) || (back[i] != value)) ? 1 : 0;
            }
            BOOST_TEST_CONTEXT(Name(setting))
                BOOST_CHECK_EQUAL(wrong, 0);
        }
    }

    BOOST_AUTO_TEST_CASE( Repetition )
    {
        // `repeat` makes the pattern the same again after so many units
        for (const Setting& setting : kSettings)
        {
            Thread thread;
            double largest = 0.0;
            for (double y = 0.1; y < 5.0; y += 0.45)
                for (double x = 0.1; x < 5.0; x += 0.35)
                {
                    const Vector3d p(x, y, 1.3);
                    const double value = Value(setting, p, thread);
                    for (int n : { -2, -1, 1, 3 })
                        largest = std::max(largest, std::fabs(value - Value(setting, p + Vector3d(n * setting.x, n * setting.y, n * setting.z), thread)));
                }
            BOOST_TEST_CONTEXT(Name(setting))
                BOOST_CHECK_SMALL(largest, 1e-9);
        }
    }

    BOOST_AUTO_TEST_CASE( InsideTheBlock )
    {
        // Two cells and more from its border, a block looks like the pattern without `repeat`. This worked before.
        Thread thread;
        for (bool solid : { false, true })
            for (double y = 2.05; y < 8.0; y += 0.45)
                for (double x = 2.05; x < 8.0; x += 0.35)
                {
                    const Vector3d p(x, y, 4.3);
                    BOOST_CHECK_CLOSE(Value(Setting{ 10, 10, 10, solid, 2.0 }, p, thread) + 1.0, Value(Setting{ 0, 0, 0, solid, 2.0 }, p, thread) + 1.0, 1e-7);
                }
    }

    BOOST_AUTO_TEST_CASE( BordersBetweenCells )
    {
        // A value right on the border between two cells is that of the points next to it (the pattern itself is continuous, unless it is `solid`).
        for (const Setting& setting : kSettings)
        {
            if (setting.solid)
                continue;
            Thread thread;
            double largest = 0.0;
            for (int border = -5; border <= 10; ++border)
                for (double y = 0.1; y < 5.0; y += 0.3)
                {
                    const double value = Value(setting, Vector3d(border, y, 1.3), thread);
                    largest = std::max(largest, std::fabs(value - Value(setting, Vector3d(border - 1e-6, y, 1.3), thread)));
                    largest = std::max(largest, std::fabs(value - Value(setting, Vector3d(border + 1e-6, y, 1.3), thread)));
                }
            BOOST_TEST_CONTEXT(Name(setting))
                BOOST_CHECK_SMALL(largest, 1e-4);
        }
    }

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE( SubsurfaceTables )

    BOOST_AUTO_TEST_CASE( ReducedAlbedo )
    {
        // changes.txt: "With subsurface light transport, a pigment colour times `diffuse` outside the range 0 to 1 (e.g. a `diffuse` above 1) read
        // outside a table ... Such a value is now treated as 0 or 1 in that lookup."
        const SubsurfaceInterior interior(1.3f);
        const auto albedo = [&](double reflectance) { return double(interior.GetReducedAlbedo(MathColour(ColourChannel(reflectance)))[0]); };
        const double none = albedo(0.0), all = albedo(1.0);
        BOOST_CHECK_SMALL(none, 0.01);
        BOOST_CHECK_CLOSE(all, 1.0, 1.0);
        for (double value : { -0.001, -0.25, -1.0, -20.0, -1e6 })
            BOOST_TEST_CONTEXT(value)
                BOOST_CHECK_EQUAL(albedo(value), none);
        for (double value : { 1.001, 1.25, 2.0, 20.0, 1e6 })
            BOOST_TEST_CONTEXT(value)
                BOOST_CHECK_EQUAL(albedo(value), all);
        BOOST_CHECK_EQUAL(albedo(std::numeric_limits<double>::quiet_NaN()), none);

        // between them it grows
        for (int i = 1; i <= 1000; ++i)
            BOOST_CHECK_GE(albedo(i / 1000.0), albedo((i - 1) / 1000.0));
    }

BOOST_AUTO_TEST_SUITE_END()
