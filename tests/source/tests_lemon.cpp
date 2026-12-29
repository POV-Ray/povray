//******************************************************************************
///
/// @file tests/source/tests_lemon.cpp
///
/// Tests for the intersections of rays with a lemon.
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
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <vector>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "core/coretypes.h"
#include "core/math/matrix.h"
#include "core/render/ray.h"
#include "core/scene/object.h"
#include "core/scene/scenedata.h"
#include "core/scene/tracethreaddata.h"
#include "core/shape/lemon.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov;

namespace
{

/// A lemon that stands on the origin and is 1 high, as `lemon { 0, bottom, z, top, arc }`.
struct Form
{
    const char *name;
    double bottom, top;     ///< radii of the two flat ends
    double arc;             ///< radius of the arc that forms the side
};

const Form kForms[] = {
    { "pointed at both ends",               0.0,  0.0,  0.7 },
    { "slim and pointed",                   0.0,  0.0,  3.0 },
    { "blunt at both ends",                 0.3,  0.3,  1.0 },
    { "pointed at the top",                 0.4,  0.0,  1.2 },
    { "wider at the top",                   0.1,  0.6,  2.0 },
    { "with sides that are nearly straight", 0.3,  0.2,  50.0 },
    { "with sides that are almost straight", 0.25, 0.25, 1000.0 },
    { "like a cone",                        0.4,  0.05, 200.0 },
};

/// What the side of a lemon is by the manual: an arc of the given radius through the rims of both ends, turned around the axis.
/// Worked out here from the triangle of the two rims and the center of the arc.
class Body
{
    public:

        explicit Body(const Form& form) :
            radius(form.arc)
        {
            const double slope = form.top - form.bottom;
            const double chord = std::sqrt(1.0 + slope * slope);
            const double away = std::sqrt(form.arc * form.arc - chord * chord / 4.0); // from the middle of the chord to the center
            center = (form.bottom + form.top) / 2.0 - away / chord;
            height = 0.5 + away * slope / chord;
        }

        /// Negative inside of the lemon, zero on it. This is a convex function, so any line is inside in a single stretch only.
        double Outside(const Vector3d& p) const
        {
            const double fromAxis = std::sqrt(p[X] * p[X] + p[Y] * p[Y]);
            const double side = std::sqrt((fromAxis - center) * (fromAxis - center) + (p[Z] - height) * (p[Z] - height)) - radius;
            return std::max(side, std::max(-p[Z], p[Z] - 1.0));
        }

        double center, height, radius;
};

/// Where a line passes through a lemon, measured from a point that is inside or near.
struct Passage
{
    double in, out;
    double depth;   ///< how far inside the line gets; negative if it misses
};

Passage FindPassage(const Body& body, const Vector3d& point, const Vector3d& direction)
{
    auto outside = [&](double t) { return body.Outside(point + direction * t); };
    double low = -10.0, high = 10.0;
    for (int i = 0; i < 200; i++)
    {
        const double a = low + (high - low) / 3.0, b = high - (high - low) / 3.0;
        if (outside(a) < outside(b)) high = b; else low = a;
    }
    const double deepest = (low + high) / 2.0;
    Passage result = { deepest, deepest, -outside(deepest) };
    if (result.depth <= 0.0)
        return result;
    double beyond = -10.0;
    for (int i = 0; i < 80; i++) { const double t = (beyond + result.in) / 2.0;  (outside(t) < 0.0 ? result.in : beyond) = t; }
    beyond = 10.0;
    for (int i = 0; i < 80; i++) { const double t = (beyond + result.out) / 2.0; (outside(t) < 0.0 ? result.out : beyond) = t; }
    return result;
}

struct ObjectDeleter
{
    void operator()(ObjectBase *object) const { Destroy_Object(object); }
};

/// What a lemon needs in order to be tested outside of a scene, and the lemon itself.
struct Specimen
{
    std::shared_ptr<SceneData> scene;
    std::unique_ptr<TraceThreadData> thread;
    std::unique_ptr<ObjectBase, ObjectDeleter> lemon;

    explicit Specimen(const Form& form) :
        scene(new SceneData())
    {
        scene->numberOfWaves = 0; // setting up the sources of the waves pattern would need the noise tables
        thread.reset(new TraceThreadData(scene, 0));

        const Body body(form);
        Lemon *made = new Lemon();
        lemon.reset(made);
        made->base = Vector3d(0.0, 0.0, 0.0);
        made->apex = Vector3d(0.0, 0.0, 1.0);
        made->base_radius = form.bottom;
        made->apex_radius = form.top;
        made->inner_radius = form.arc;
        made->HorizontalPosition = body.center;
        made->VerticalPosition = body.height;
        Compute_Scaling_Transform(made->Trans, Vector3d(1.0, 1.0, 1.0));
        made->Compute_BBox();
    }

    /// All intersections that the lemon reports for a ray, nearest first.
    std::vector<Intersection> Ask(const Vector3d& origin, const Vector3d& direction)
    {
        TraceTicket ticket(5, 0.0);
        Ray ray(ticket, origin, direction);
        std::vector<Intersection> result;
        IStack found(thread->stackPool);
        lemon->All_Intersections(ray, found, thread.get());
        while (found->size() > 0)
        {
            result.push_back(found->top());
            found->pop();
        }
        std::sort(result.begin(), result.end(), [](const Intersection& a, const Intersection& b) { return a.Depth < b.Depth; });
        return result;
    }
};

/// Random numbers that are the same everywhere (the distributions of the standard library are not).
class Dice
{
    public:

        explicit Dice(unsigned int seed) : engine(seed) { }
        double Between(double a, double b) { return a + (b - a) * (engine() / 4294967296.0); }

        Vector3d Direction()
        {
            for (;;)
            {
                const Vector3d v(Between(-1.0, 1.0), Between(-1.0, 1.0), Between(-1.0, 1.0));
                if ((v.length() < 1.0) && (v.length() > 0.1))
                    return v.normalized();
            }
        }

        Vector3d Inside(const Body& body, double depth)
        {
            for (int i = 0; i < 100000; i++)
            {
                const Vector3d p(Between(-1.0, 1.0), Between(-1.0, 1.0), Between(0.0, 1.0));
                if (body.Outside(p) < -depth)
                    return p;
            }
            return Vector3d(0.0, 0.0, 0.5);
        }

    private:

        std::mt19937 engine;
};

/// How exact a crossing must be. The program takes a point as being on the side of a lemon if it is off by less than 0.0001 there
/// (as a difference of squares); along a ray that only grazes the lemon, this is a longer way.
double Tolerance(const Passage& passage)
{
    return 1e-5 + 2e-4 * (passage.out - passage.in) / passage.depth;
}

std::string Describe(const Vector3d& origin, const Vector3d& direction, const std::vector<Intersection>& found, double in, double out)
{
    std::ostringstream s;
    s.precision(12);
    s << "ray from <" << origin[X] << "," << origin[Y] << "," << origin[Z] << "> along <" << direction[X] << "," << direction[Y] << "," << direction[Z]
      << ">: expected " << in << " and " << out << ", reported";
    for (const Intersection& i : found)
        s << " " << i.Depth;
    return s.str();
}

}

BOOST_AUTO_TEST_SUITE( LemonShape )

    // changes.txt: "A `lemon` is no longer drawn with holes, nor does it disappear when the camera is far away or photons come from a
    // distant light source."

    BOOST_AUTO_TEST_CASE( RaysFromNearAndFar )
    {
        for (const Form& form : kForms)
        {
            const Body body(form);
            Specimen specimen(form);
            for (double distance : { 2.0, 10.0, 100.0, 1000.0, 1e4, 1e5, 1e6 })
            {
                Dice dice(4711);
                int wrong = 0;
                std::string first;
                for (int i = 0; i < 400; i++)
                {
                    const Vector3d inside = dice.Inside(body, 0.004), direction = dice.Direction();
                    const Passage passage = FindPassage(body, inside, direction);
                    const std::vector<Intersection> found = specimen.Ask(inside - direction * distance, direction);
                    const double tolerance = Tolerance(passage) + distance * 1e-13;
                    if ((found.size() == 2) && (std::fabs(found[0].Depth - distance - passage.in) < tolerance) &&
                        (std::fabs(found[1].Depth - distance - passage.out) < tolerance))
                        continue;
                    if (wrong++ == 0)
                        first = Describe(inside - direction * distance, direction, found, distance + passage.in, distance + passage.out);
                }
                BOOST_TEST_CONTEXT("a lemon " << form.name << ", from a distance of " << distance << "; the first one: " << first)
                    BOOST_CHECK_EQUAL(wrong, 0);
            }
        }
    }

    BOOST_AUTO_TEST_CASE( NoHoles )
    {
        // Rays in a dense, regular grid, as from a camera. Single ones of them went straight through.
        for (const Form& form : kForms)
        {
            const Body body(form);
            Specimen specimen(form);
            int rays = 0, holes = 0;
            const Vector3d camera(3.0, -2.0, 1.5);
            for (double y = -0.9; y < 0.9; y += 0.006)
                for (double z = 0.05; z < 0.95; z += 0.006)
                {
                    const Vector3d target(0.0, y, z);
                    const Vector3d direction = (target - camera).normalized();
                    if (FindPassage(body, target, direction).depth < 0.004)
                        continue;
                    rays++;
                    holes += (specimen.Ask(camera, direction).size() == 2) ? 0 : 1;
                }
            BOOST_TEST_CONTEXT("a lemon " << form.name)
            {
                BOOST_CHECK_GT(rays, 1000);
                BOOST_CHECK_EQUAL(holes, 0);
            }
        }
    }

    BOOST_AUTO_TEST_CASE( OpenEnds )
    {
        // `open` leaves the flat ends away. A ray that passes through the lemon then meets the side twice, once or not at all.
        for (const Form& form : kForms)
        {
            const Body body(form);
            Specimen specimen(form);
            Clear_Flag(specimen.lemon.get(), CLOSED_FLAG);
            for (double distance : { 2.0, 1000.0 })
            {
                Dice dice(8);
                int wrong = 0, tried = 0;
                std::string first;
                for (int i = 0; i < 1000; i++)
                {
                    const Vector3d inside = dice.Inside(body, 0.004), direction = dice.Direction();
                    const Passage passage = FindPassage(body, inside, direction);
                    std::vector<double> expected;
                    bool rim = false;   // so close to the edge of an end that either answer would do
                    for (double t : { passage.in, passage.out })
                    {
                        const double height = (inside + direction * t)[Z], fromEnd = std::min(std::fabs(height), std::fabs(height - 1.0));
                        rim = rim || ((fromEnd > 1e-9) && (fromEnd < 1e-3));
                        if (fromEnd > 1e-9)
                            expected.push_back(distance + t);
                    }
                    if (rim)
                        continue;
                    tried++;
                    const std::vector<Intersection> found = specimen.Ask(inside - direction * distance, direction);
                    bool right = (found.size() == expected.size());
                    for (size_t k = 0; right && (k < expected.size()); k++)
                        right = (std::fabs(found[k].Depth - expected[k]) < Tolerance(passage) + distance * 1e-13);
                    if (!right && (wrong++ == 0))
                        first = Describe(inside - direction * distance, direction, found, distance + passage.in, distance + passage.out);
                }
                BOOST_TEST_CONTEXT("a lemon " << form.name << ", from a distance of " << distance << "; the first one: " << first)
                {
                    BOOST_CHECK_GT(tried, 900);
                    BOOST_CHECK_EQUAL(wrong, 0);
                }
            }
        }
    }

    BOOST_AUTO_TEST_CASE( RaysFromInside )
    {
        // Only the way out lies ahead. This worked before from most places, and must not turn into two crossings.
        for (const Form& form : kForms)
        {
            const Body body(form);
            Specimen specimen(form);
            Dice dice(17);
            int wrong = 0;
            std::string first;
            for (int i = 0; i < 2000; i++)
            {
                const Vector3d inside = dice.Inside(body, 0.01), direction = dice.Direction();
                const Passage passage = FindPassage(body, inside, direction);
                std::vector<Intersection> found = specimen.Ask(inside, direction);
                found.erase(std::remove_if(found.begin(), found.end(), [](const Intersection& i) { return i.Depth < 0.0; }), found.end());
                if ((found.size() == 1) && (std::fabs(found[0].Depth - passage.out) < Tolerance(passage)))
                    continue;
                if (wrong++ == 0)
                    first = Describe(inside, direction, found, passage.in, passage.out);
            }
            BOOST_TEST_CONTEXT("a lemon " << form.name << "; the first one: " << first)
                BOOST_CHECK_EQUAL(wrong, 0);
        }
    }

    BOOST_AUTO_TEST_CASE( RaysThatStartOnTheSurface )
    {
        // Shadow rays and reflected rays start on the lemon. Those that lead away must not meet it again, or it would shade itself; those
        // that lead through it meet the other side.
        for (const Form& form : kForms)
        {
            const Body body(form);
            Specimen specimen(form);
            Dice dice(99);
            int away = 0, through = 0;
            for (int i = 0; i < 2000; i++)
            {
                const Vector3d inside = dice.Inside(body, 0.02), direction = dice.Direction();
                const Passage passage = FindPassage(body, inside, direction);

                for (const Intersection& isect : specimen.Ask(inside + direction * passage.out, direction))
                    away += (isect.Depth > SMALL_TOLERANCE + Tolerance(passage)) ? 1 : 0;

                int ahead = 0;
                for (const Intersection& isect : specimen.Ask(inside + direction * passage.in, direction))
                    if (isect.Depth > SMALL_TOLERANCE + Tolerance(passage))
                        ahead += (std::fabs(isect.Depth - (passage.out - passage.in)) < Tolerance(passage)) ? 1 : 100;
                through += (ahead == 1) ? 0 : 1;
            }
            BOOST_TEST_CONTEXT("a lemon " << form.name)
            {
                BOOST_CHECK_EQUAL(away, 0);
                BOOST_CHECK_EQUAL(through, 0);
            }
        }
    }

    BOOST_AUTO_TEST_CASE( RaysThatMiss )
    {
        for (const Form& form : kForms)
        {
            const Body body(form);
            Specimen specimen(form);
            for (double distance : { 3.0, 1000.0, 1e5 })
            {
                Dice dice(5);
                int tried = 0, met = 0;
                for (int i = 0; i < 3000; i++)
                {
                    const Vector3d near(dice.Between(-1.2, 1.2), dice.Between(-1.2, 1.2), dice.Between(-0.4, 1.4)), direction = dice.Direction();
                    if (FindPassage(body, near, direction).depth > -0.01)
                        continue;
                    tried++;
                    met += specimen.Ask(near - direction * distance, direction).empty() ? 0 : 1;
                }
                BOOST_TEST_CONTEXT("a lemon " << form.name << ", from a distance of " << distance)
                {
                    BOOST_CHECK_GT(tried, 300);
                    BOOST_CHECK_EQUAL(met, 0);
                }
            }
        }
    }

    BOOST_AUTO_TEST_CASE( Normals )
    {
        // A normal is as long as 1 and points outwards, the way in which the distance from the lemon grows fastest.
        for (const Form& form : kForms)
        {
            const Body body(form);
            Specimen specimen(form);
            Dice dice(31);
            int wrong = 0;
            for (int i = 0; i < 1000; i++)
            {
                const Vector3d inside = dice.Inside(body, 0.02), direction = dice.Direction();
                for (const Intersection& isect : specimen.Ask(inside - direction * 20.0, direction))
                {
                    const Vector3d p = isect.IPoint;
                    const double fromAxis = std::sqrt(p[X] * p[X] + p[Y] * p[Y]);
                    if ((fromAxis < 0.02) || (std::fabs(p[Z]) < 0.002) || (std::fabs(p[Z] - 1.0) < 0.002))
                    {
                        // on a flat end, or so close to its rim or to a tip that either normal would do
                        if ((std::fabs(p[Z]) > 0.002) && (std::fabs(p[Z] - 1.0) > 0.002))
                            continue;
                        const double up = isect.INormal[Z];
                        const bool side = (std::fabs(body.Outside(Vector3d(p[X], p[Y], p[Z] < 0.5 ? 0.0 : 1.0))) < 0.01);
                        wrong += (side || (std::fabs(up - (p[Z] < 0.5 ? -1.0 : 1.0)) < 1e-6)) ? 0 : 1;
                        continue;
                    }
                    const Vector3d expected = Vector3d(p[X] * (1.0 - body.center / fromAxis), p[Y] * (1.0 - body.center / fromAxis), p[Z] - body.height).normalized();
                    wrong += ((isect.INormal - expected).length() < 1e-3) ? 0 : 1;
                }
            }
            BOOST_TEST_CONTEXT("a lemon " << form.name)
                BOOST_CHECK_EQUAL(wrong, 0);
        }
    }

    BOOST_AUTO_TEST_CASE( Transformed )
    {
        // Distances are measured in the scene, whatever the size of the lemon in it and wherever it stands.
        const Form& form = kForms[4];
        const Body body(form);
        for (double size : { 0.01, 1.0, 300.0 })
            for (double distance : { 4.0, 20000.0 })
            {
                Specimen specimen(form);
                TRANSFORM all, step;
                Compute_Scaling_Transform(&all, Vector3d(size, size, size));
                Compute_Rotation_Transform(&step, Vector3d(30.0, -70.0, 110.0));
                Compose_Transforms(&all, &step);
                Compute_Translation_Transform(&step, Vector3d(5.0, -3.0, 2.0) * size);
                Compose_Transforms(&all, &step);
                Transform_Object(specimen.lemon.get(), &all);

                Dice dice(8);
                int wrong = 0;
                std::string first;
                for (int i = 0; i < 500; i++)
                {
                    const Vector3d inside = dice.Inside(body, 0.004), direction = dice.Direction();
                    const Passage passage = FindPassage(body, inside, direction);
                    Vector3d origin, there;
                    MTransPoint(origin, inside - direction * distance, &all);
                    MTransPoint(there, inside, &all);
                    const std::vector<Intersection> found = specimen.Ask(origin, (there - origin).normalized());
                    const double tolerance = (Tolerance(passage) + distance * 1e-13) * size;
                    if ((found.size() == 2) && (std::fabs(found[0].Depth - (distance + passage.in) * size) < tolerance) &&
                        (std::fabs(found[1].Depth - (distance + passage.out) * size) < tolerance))
                        continue;
                    if (wrong++ == 0)
                        first = Describe(origin, (there - origin).normalized(), found, (distance + passage.in) * size, (distance + passage.out) * size);
                }
                BOOST_TEST_CONTEXT("size " << size << ", from " << distance << " times its height; the first one: " << first)
                    BOOST_CHECK_EQUAL(wrong, 0);
            }
    }

BOOST_AUTO_TEST_SUITE_END()
