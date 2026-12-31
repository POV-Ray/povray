//******************************************************************************
///
/// @file tests/source/tests_bounds.cpp
///
/// Tests for the bounding boxes of planes and polynomials, and of intersections.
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
#include <functional>
#include <memory>
#include <vector>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"
#include "parsing.h"

#include "core/coretypes.h"
#include "core/bounding/boundingbox.h"
#include "core/lighting/lightsource.h"
#include "core/lighting/photons.h"
#include "core/math/matrix.h"
#include "core/scene/object.h"
#include "core/scene/scenedata.h"
#include "core/scene/tracethreaddata.h"
#include "core/shape/csg.h"
#include "core/shape/disc.h"
#include "core/shape/plane.h"
#include "core/shape/polynomial.h"
#include "core/shape/quadric.h"
#include "core/shape/sphere.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov;

namespace
{

struct ObjectDeleter
{
    void operator()(ObjectBase *object) const { Destroy_Object(object); }
};

typedef std::unique_ptr<ObjectBase, ObjectDeleter> Shape;

/// What objects need in order to be asked whether a point is inside, outside of a scene.
struct World
{
    std::shared_ptr<SceneData> scene;
    std::unique_ptr<TraceThreadData> thread;

    World() :
        scene(new SceneData())
    {
        scene->numberOfWaves = 0; // setting up the sources of the waves pattern would need the noise tables
        thread.reset(new TraceThreadData(scene, 0));
    }
};

/// A transformation made of single steps, as they are written one after the other in a scene.
class Steps
{
    public:

        Steps() { Compute_Scaling_Transform(&all, Vector3d(1.0, 1.0, 1.0)); }

        Steps& Move(double x, double y, double z)  { TRANSFORM t; Compute_Translation_Transform(&t, Vector3d(x, y, z)); return Add(t); }
        Steps& Turn(double x, double y, double z)  { TRANSFORM t; Compute_Rotation_Transform(&t, Vector3d(x, y, z)); return Add(t); }
        Steps& Scale(double x, double y, double z) { TRANSFORM t; Compute_Scaling_Transform(&t, Vector3d(x, y, z)); return Add(t); }
        Steps& Matrix(const MATRIX& matrix)        { TRANSFORM t; Compute_Matrix_Transform(&t, matrix); return Add(t); }

        const TRANSFORM *Get() const { return &all; }

        Vector3d Apply(const Vector3d& point) const
        {
            Vector3d result;
            MTransPoint(result, point, &all);
            return result;
        }

    private:

        TRANSFORM all;

        Steps& Add(const TRANSFORM& step) { Compose_Transforms(&all, &step); return *this; }
};

struct Transformation
{
    const char *name;
    Steps steps;
};

std::vector<Transformation> Transformations()
{
    static const MATRIX leanAlongX = { { 1, 0, 0, 0 }, { 2, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } }; // x' = x + 2 y
    static const MATRIX leanAlongY = { { 1, 2, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } }; // y' = y + 2 x
    return {
        // for these, the limits were right before
        { "translate <0.5, 1, -2>",                         Steps().Move(0.5, 1.0, -2.0) },
        { "rotate 180*x",                                   Steps().Turn(180.0, 0.0, 0.0) },
        // changes.txt: "An intersection with a plane that has a rotating or scaling `transform` block is no longer cut off."
        { "rotate 90*x",                                    Steps().Turn(90.0, 0.0, 0.0) },
        { "rotate 90*y",                                    Steps().Turn(0.0, 90.0, 0.0) },
        { "rotate 90*z",                                    Steps().Turn(0.0, 0.0, 90.0) },
        { "rotate -90*z",                                   Steps().Turn(0.0, 0.0, -90.0) },
        { "rotate <90, 90, 0>",                             Steps().Turn(90.0, 90.0, 0.0) },
        { "rotate <30, 40, 50>",                            Steps().Turn(30.0, 40.0, 50.0) },
        { "scale 2",                                        Steps().Scale(2.0, 2.0, 2.0) },
        { "scale 0.25",                                     Steps().Scale(0.25, 0.25, 0.25) },
        { "scale <1, 3, 1>",                                Steps().Scale(1.0, 3.0, 1.0) },
        { "scale <3, 1, 0.5>",                              Steps().Scale(3.0, 1.0, 0.5) },
        { "rotate 90*z translate x",                        Steps().Turn(0.0, 0.0, 90.0).Move(1.0, 0.0, 0.0) },
        { "translate y rotate 90*z",                        Steps().Move(0.0, 1.0, 0.0).Turn(0.0, 0.0, 90.0) },
        { "translate y scale 2",                            Steps().Move(0.0, 1.0, 0.0).Scale(2.0, 2.0, 2.0) },
        { "scale 2 translate y",                            Steps().Scale(2.0, 2.0, 2.0).Move(0.0, 1.0, 0.0) },
        { "scale <1, 2, 3> rotate 90*x translate <1, 1, 1>", Steps().Scale(1.0, 2.0, 3.0).Turn(90.0, 0.0, 0.0).Move(1.0, 1.0, 1.0) },
        { "a matrix that makes x lean on y",                Steps().Matrix(leanAlongX) },
        { "a matrix that makes y lean on x",                Steps().Matrix(leanAlongY) },
    };
}

/// A plane as in the scene language: everything on the far side of the normal, up to the given distance, is inside.
ObjectPtr MakePlane(const Vector3d& normal, double distance)
{
    Plane *plane = new Plane();
    plane->Normal_Vector = normal.normalized();
    plane->Distance = -distance;
    plane->Compute_BBox();
    return plane;
}

/// The floor y = 0, as a plane or as a polynomial.
ObjectPtr MakeFloor(bool polynomial)
{
    if (!polynomial)
        return MakePlane(Vector3d(0.0, 1.0, 0.0), 0.0);

    Poly *poly = new Poly(2);
    poly->Set_Coeff(0, 1, 0, 1.0);
    poly->Compute_BBox();
    return poly;
}

ObjectPtr MakeSphere(const Vector3d& center, double radius, bool inverted = false)
{
    Sphere *sphere = new Sphere();
    sphere->Center = center;
    sphere->Radius = radius;
    sphere->Compute_BBox();
    return inverted ? sphere->Invert() : sphere;
}

/// A disc in the plane y = 0, which faces up.
ObjectPtr MakeDisc(double radius)
{
    Disc *disc = new Disc();
    disc->center = Vector3d(0.0, 0.0, 0.0);
    disc->normal = Vector3d(0.0, 1.0, 0.0);
    disc->iradius2 = 0.0;
    disc->oradius2 = radius * radius;
    disc->Compute_Disc();
    return disc;
}

ObjectPtr MakeCSG(CSG *csg, const std::vector<ObjectPtr>& members)
{
    csg->children = members;
    csg->Compute_BBox();
    return csg;
}

bool Contains(const BoundingBox& box, const Vector3d& point)
{
    Vector3d low, high;
    Make_min_max_from_BBox(low, high, box);
    for (int i = X; i <= Z; i++)
        if ((point[i] < low[i]) || (point[i] > high[i]))
            return false;
    return true;
}

bool SameBox(const BoundingBox& a, const BoundingBox& b)
{
    Vector3d low[2], high[2];
    Make_min_max_from_BBox(low[0], high[0], a);
    Make_min_max_from_BBox(low[1], high[1], b);
    for (int i = X; i <= Z; i++)
        if ((low[0][i] != low[1][i]) || (high[0][i] != high[1][i]))
            return false;
    return true;
}

/// Adds an object to a scene, which owns it from then on. As in the parser, it counts as infinite if the volume of its box is above a limit.
ObjectPtr AddObject(SceneData& scene, ObjectPtr object)
{
    double volume;
    BOUNDS_VOLUME(volume, object->BBox);
    if (volume > BOUND_HUGE)
        Set_Flag(object, INFINITE_FLAG);
    scene.objects.push_back(object);
    return object;
}

/// How many points of the floor that none of its clip objects takes away lie outside its bounding box. The points are given
/// where they were before the transformation; the clip objects have been transformed along with the floor.
int PointsLost(ObjectPtr floor, const Steps& steps, TraceThreadData *thread, int *seen = nullptr)
{
    int lost = 0;
    for (double far : { 0.5, 1.0, 1.9, 2.1, 3.0, 5.0, 60.0, 4000.0 })
        for (int direction = 0; direction < 8; direction++)
        {
            const double angle = 0.1 + direction * M_PI / 4.0;
            const Vector3d point = steps.Apply(Vector3d(far * std::cos(angle), 0.0, far * std::sin(angle)));
            bool there = true;
            for (ObjectPtr clip : floor->Clip)
                there = there && clip->Inside(point, thread);
            if (seen != nullptr)
                *seen += (there ? 1 : 0);
            lost += (there && !Contains(floor->BBox, point)) ? 1 : 0;
        }
    return lost;
}

}

// A bounding box may be larger than what it bounds, but never smaller: what lies outside of it is not drawn.

BOOST_AUTO_TEST_SUITE( Bounds )

    BOOST_AUTO_TEST_CASE( FloorWithHole )
    {
        // changes.txt: "A plane or polynomial that is clipped by an inverted object and then moved no longer disappears in large part."
        World world;
        for (bool polynomial : { false, true })
            for (const Transformation& transformation : Transformations())
            {
                Shape floor(MakeFloor(polynomial));
                floor->Clip.push_back(MakeSphere(Vector3d(0.0, 0.0, 0.0), 2.0, true));
                floor->Compute_BBox();
                BOOST_TEST_CONTEXT((polynomial ? "polynomial" : "plane") << ", as it stands")
                    BOOST_CHECK_EQUAL(PointsLost(floor.get(), Steps(), world.thread.get()), 0);

                int seen = 0;
                Transform_Object(floor.get(), transformation.steps.Get());
                BOOST_TEST_CONTEXT((polynomial ? "polynomial" : "plane") << " with transform { " << transformation.name << " }")
                {
                    BOOST_CHECK_EQUAL(PointsLost(floor.get(), transformation.steps, world.thread.get(), &seen), 0);
                    BOOST_CHECK_EQUAL(seen, 5 * 8); // all but those in the hole
                }
            }
    }

    BOOST_AUTO_TEST_CASE( FloorWithHoleMovedStepByStep )
    {
        // Without a `transform` block, a plane takes every step into its own numbers instead of keeping a transformation.
        World world;
        const Vector3d v(2.5, -1.5, 7.0), turn(20.0, 30.0, 40.0), size(2.0, 0.5, 3.0);
        for (bool polynomial : { false, true })
        {
            Shape floor(MakeFloor(polynomial));
            floor->Clip.push_back(MakeSphere(Vector3d(0.0, 0.0, 0.0), 2.0, true));
            Steps steps;
            BOOST_TEST_CONTEXT((polynomial ? "polynomial" : "plane") << ", step by step")
            {
                Translate_Object(floor.get(), v, Steps().Move(v[X], v[Y], v[Z]).Get());
                steps.Move(v[X], v[Y], v[Z]);
                BOOST_CHECK_EQUAL(PointsLost(floor.get(), steps, world.thread.get()), 0);

                Rotate_Object(floor.get(), turn, Steps().Turn(turn[X], turn[Y], turn[Z]).Get());
                steps.Turn(turn[X], turn[Y], turn[Z]);
                BOOST_CHECK_EQUAL(PointsLost(floor.get(), steps, world.thread.get()), 0);

                Scale_Object(floor.get(), size, Steps().Scale(size[X], size[Y], size[Z]).Get());
                steps.Scale(size[X], size[Y], size[Z]);
                BOOST_CHECK_EQUAL(PointsLost(floor.get(), steps, world.thread.get()), 0);
            }
        }
    }

    BOOST_AUTO_TEST_CASE( FloorCutToSize )
    {
        // An object that is not inverted does limit the floor, and its box is used, so that a small piece of floor is not looked at
        // for every ray. This worked before, and still has to.
        World world;
        for (bool polynomial : { false, true })
            for (const Transformation& transformation : Transformations())
                BOOST_TEST_CONTEXT((polynomial ? "polynomial" : "plane") << " with transform { " << transformation.name << " }")
                {
                    Shape floor(MakeFloor(polynomial));
                    floor->Clip.push_back(MakeSphere(Vector3d(0.0, 0.0, 0.0), 2.0));
                    Transform_Object(floor.get(), transformation.steps.Get());
                    BOOST_CHECK(SameBox(floor->BBox, floor->Clip[0]->BBox));
                    BOOST_CHECK_EQUAL(PointsLost(floor.get(), transformation.steps, world.thread.get()), 0);
                }
    }

    BOOST_AUTO_TEST_CASE( FloorCutByObjectsWithEndlessInsides )
    {
        // The same objects as in `IntersectionsWithEndlessInsides` limit a floor no more than an intersection.
        World world;
        const Vector3d o(0.0, 0.0, 0.0), aside(1.0, 0.0, 0.0), up(0.0, 1.0, 0.0);
        const auto raisedDisc = [&]() { ObjectPtr disc = MakeDisc(1.0); Translate_Object(disc, up, Steps().Move(0.0, 1.0, 0.0).Get()); return disc; };
        const std::vector<std::pair<const char *, std::function<ObjectPtr()>>> partners = {
            { "a disc above it",                 raisedDisc },
            { "a union with a disc",             [&]() { return MakeCSG(new CSGUnion(), { MakeSphere(aside, 0.5), raisedDisc() }); } },
            { "a union with an inverted sphere", [&]() { return MakeCSG(new CSGUnion(), { MakeSphere(aside, 0.5), MakeSphere(o, 1.0, true) }); } },
            { "a merge with an inverted sphere", [&]() { return MakeCSG(new CSGMerge(), { MakeSphere(aside, 0.5), MakeSphere(o, 1.0, true) }); } },
            { "an ordinary union",               [&]() { return MakeCSG(new CSGUnion(), { MakeSphere(aside, 0.5), MakeSphere(o, 1.0) }); } },
        };
        for (const auto& partner : partners)
            for (const char *kind : { "plane", "polynomial", "quadric" })
                BOOST_TEST_CONTEXT(kind << " clipped by " << partner.first)
                {
                    const bool isQuadric = (std::string(kind) == "quadric");
                    Shape floor(isQuadric ? new Quadric() : MakeFloor(std::string(kind) == "polynomial"));
                    floor->Clip.push_back(partner.second());
                    if (isQuadric)
                    {
                        Quadric& quadric = dynamic_cast<Quadric&>(*floor);
                        Vector3d low(-BOUND_HUGE), high(BOUND_HUGE);
                        quadric.Square_Terms = o;
                        quadric.Terms = up;
                        quadric.Constant = 0.0;
                        quadric.Compute_BBox(low, high);
                    }
                    else
                        floor->Compute_BBox();
                    int seen = 0;
                    BOOST_CHECK_EQUAL(PointsLost(floor.get(), Steps(), world.thread.get(), &seen), 0);
                    if (std::string(partner.first) == "an ordinary union")
                        BOOST_CHECK(SameBox(floor->BBox, floor->Clip[0]->BBox)); // this one does limit it
                    else
                        BOOST_CHECK_GE(seen, 6 * 8);
                }
    }

    BOOST_AUTO_TEST_CASE( ClippedAndBoundedByObjectsWithEndlessInsides )
    {
        // The same in a scene, with `clipped_by` and `bounded_by`: the ordinary union gives its box to the ball, and so does a height field. All
        // that is below one is inside it as well, but scenes rely on its box cutting off what it clips (scenes/objects/csg/hfclip.pov).
        const std::vector<std::pair<std::string, std::string>> partners = {
            { "union { box { -1, 1 inverse } box { <-0.5, -4, -0.5>, <0.5, 4, 0.5> } }", "2.5 2.5" },
            { "disc { 0, y, 1 }",                                                        "2.5 2.5" },
            { "union { sphere { 0, 1 } disc { 0, y, 1 } }",                              "2.5 2.5" },
            { "height_field { function 4, 4 { x } inverse }",                            "2.5 2.5" },
            { "height_field { function 4, 4 { x } }",                                    "1.0 1.0" },
            { "union { sphere { 0, 0.5 } height_field { function 4, 4 { x } } }",        "1.0 1.0" },
            { "union { box { -1, 1 } box { <-0.5, -4, -0.5>, <0.5, 4, 0.5> } }",         "1.0 4.0" },
        };
        for (const auto& partner : partners)
            for (const char *modifier : { "clipped_by { Limit }", "bounded_by { Limit }", "bounded_by { Limit } clipped_by { bounded_by }" })
                BOOST_TEST_CONTEXT(modifier << " with " << partner.first)
                    BOOST_CHECK_EQUAL(pov_tests::Debug("#declare Limit = " + partner.first + "\n"
                                                       "#declare Ball = sphere { 0, 2.5 " + modifier + " }\n"
                                                       "#debug concat(str(max_extent(Ball).x, 0, 1), \" \", str(max_extent(Ball).y, 0, 1))"),
                                      partner.second);
    }

    BOOST_AUTO_TEST_CASE( SeveralClipObjects )
    {
        World world;
        struct Row { const char *name; std::vector<bool> inverted; int limitedBy; };
        const Row rows[] = {
            { "none",                              { },                     -1 },
            { "two, neither inverted",             { false, false },        0 },
            { "the second one inverted",           { false, true },         0 },
            { "the first one inverted",            { true, false },         1 },
            { "both inverted",                     { true, true },          -1 },
            { "the first two of three inverted",   { true, true, false },   2 },
        };
        const Steps steps = Steps().Move(30.0, 2.0, -10.0);
        for (bool polynomial : { false, true })
            for (const Row& row : rows)
                BOOST_TEST_CONTEXT((polynomial ? "polynomial" : "plane") << ", clip objects: " << row.name)
                {
                    Shape floor(MakeFloor(polynomial));
                    for (size_t i = 0; i < row.inverted.size(); i++)
                        floor->Clip.push_back(MakeSphere(Vector3d(0.7 * i, 0.0, 0.0), 4.0 - i, row.inverted[i]));
                    Transform_Object(floor.get(), steps.Get());
                    BOOST_CHECK_EQUAL(PointsLost(floor.get(), steps, world.thread.get()), 0);
                    if (row.limitedBy >= 0)
                        BOOST_CHECK(SameBox(floor->BBox, floor->Clip[row.limitedBy]->BBox));
                }
    }

    BOOST_AUTO_TEST_CASE( LimitsOfTransformedPlanes )
    {
        // A plane limits an axis only if it stands at a right angle to it; then the limit is where the plane crosses the axis.
        // Where that is comes from the plane's own points here, not from its normal.
        struct Row { Vector3d normal, alongside, across; double distance; };
        const Row rows[] = {
            { Vector3d(0.0, 1.0, 0.0),  Vector3d(1.0, 0.0, 0.0), Vector3d(0.0, 0.0, 1.0), 0.0 },
            { Vector3d(0.0, 1.0, 0.0),  Vector3d(1.0, 0.0, 0.0), Vector3d(0.0, 0.0, 1.0), 1.5 },
            { Vector3d(0.0, -1.0, 0.0), Vector3d(1.0, 0.0, 0.0), Vector3d(0.0, 0.0, 1.0), 0.5 },
            { Vector3d(1.0, 0.0, 0.0),  Vector3d(0.0, 1.0, 0.0), Vector3d(0.0, 0.0, 1.0), -2.0 },
            { Vector3d(0.0, 0.0, 1.0),  Vector3d(1.0, 0.0, 0.0), Vector3d(0.0, 1.0, 0.0), 3.0 },
            { Vector3d(0.6, 0.8, 0.0),  Vector3d(-0.8, 0.6, 0.0), Vector3d(0.0, 0.0, 1.0), 1.0 },
        };
        std::vector<Transformation> transformations = Transformations();
        transformations.push_back({ "", Steps() });
        for (const Transformation& transformation : transformations)
            for (const Row& row : rows)
                BOOST_TEST_CONTEXT("plane { " << row.normal[X] << "*x + " << row.normal[Y] << "*y + " << row.normal[Z] << "*z, " << row.distance <<
                                   " transform { " << transformation.name << " } }")
                {
                    Shape plane(MakePlane(row.normal, row.distance));
                    if (transformation.name[0] != '\0')
                        Transform_Object(plane.get(), transformation.steps.Get());

                    Vector3d low, high;
                    Quadric::Compute_Plane_Min_Max(static_cast<Plane *>(plane.get()), low, high);

                    const Vector3d on = transformation.steps.Apply(row.normal * row.distance);
                    const Vector3d alongside = transformation.steps.Apply(row.normal * row.distance + row.alongside) - on;
                    const Vector3d across = transformation.steps.Apply(row.normal * row.distance + row.across) - on;
                    const Vector3d inside = transformation.steps.Apply(row.normal * (row.distance - 1.0)) - on;
                    for (int i = X; i <= Z; i++)
                    {
                        const bool limited = (std::fabs(alongside[i]) < 1e-9) && (std::fabs(across[i]) < 1e-9);
                        const double limit = on[i];
                        if (limited && (inside[i] < 0.0))
                        {
                            BOOST_CHECK_SMALL(high[i] - limit, 1e-9);
                            BOOST_CHECK_LE(low[i], -BOUND_HUGE / 2);
                        }
                        else if (limited)
                        {
                            BOOST_CHECK_SMALL(low[i] - limit, 1e-9);
                            BOOST_CHECK_GE(high[i], BOUND_HUGE / 2);
                        }
                        else
                        {
                            BOOST_CHECK_LE(low[i], -BOUND_HUGE / 2);
                            BOOST_CHECK_GE(high[i], BOUND_HUGE / 2);
                        }
                    }
                }
    }

    BOOST_AUTO_TEST_CASE( IntersectionsWithTransformedPlanes )
    {
        // Every point that is inside an intersection has to be inside its box.
        World world;
        enum Partner { kSphere, kCylinder, kDifference };
        static const char *const names[] = { "a sphere", "a cylinder made as a quadric", "a sphere, in a difference" };
        for (Partner partner : { kSphere, kCylinder, kDifference })
            for (const Transformation& transformation : Transformations())
                BOOST_TEST_CONTEXT(names[partner] << " with plane { y, 0.5 transform { " << transformation.name << " } }")
                {
                    CSGIntersection *csg = new CSGIntersection(partner == kDifference);
                    Shape shape(csg);

                    if (partner == kCylinder) // endless along the y axis
                    {
                        Quadric *quadric = new Quadric();
                        csg->children.push_back(quadric);
                        quadric->Square_Terms = Vector3d(1.0, 0.0, 1.0);
                        quadric->Constant = -1.0;
                    }
                    else
                        csg->children.push_back(MakeSphere(Vector3d(0.5, 0.0, 0.0), 2.0));

                    ObjectPtr plane = MakePlane(Vector3d(0.0, 1.0, 0.0), 0.5);
                    csg->children.push_back(plane);
                    Transform_Object(plane, transformation.steps.Get());
                    if (partner == kDifference)
                        csg->children.back() = plane->Invert();
                    csg->Compute_BBox();

                    int inside = 0, lost = 0;
                    for (double x = -3.95; x < 4.0; x += 0.3)
                        for (double y = -3.95; y < 4.0; y += 0.3)
                            for (double z = -3.95; z < 4.0; z += 0.3)
                            {
                                const Vector3d point(x, y, z);
                                if (!csg->Inside(point, world.thread.get()))
                                    continue;
                                inside++;
                                lost += Contains(csg->BBox, point) ? 0 : 1;
                            }
                    BOOST_CHECK_EQUAL(lost, 0);
                    if (partner != kDifference) // some of the planes take the whole sphere away
                        BOOST_CHECK_GT(inside, 100);
                }
    }

    BOOST_AUTO_TEST_CASE( IntersectionsWithEndlessInsides )
    {
        // The inside of some objects goes on beyond the box around their surface. Manual, "Disc": "The inside of a disc is the inside
        // of the plane that contains the disc. Also note that it is not constrained by the radius of the disc."
        World world;
        const Vector3d o(0.0, 0.0, 0.0), aside(1.0, 0.0, 0.0);
        const std::vector<std::pair<const char *, ObjectPtr>> partners = {
            { "a disc",                                    MakeDisc(1.0) },
            { "an inverted disc",                          MakeDisc(1.0)->Invert() },
            { "a union with a disc",                       MakeCSG(new CSGUnion(), { MakeSphere(aside, 0.5), MakeDisc(1.0) }) },
            { "a union with an inverted sphere",           MakeCSG(new CSGUnion(), { MakeSphere(aside, 0.5), MakeSphere(o, 1.0, true) }) },
            { "a merge with an inverted sphere",           MakeCSG(new CSGMerge(), { MakeSphere(aside, 0.5), MakeSphere(o, 1.0, true) }) },
            { "a union in a union with an inverted sphere", MakeCSG(new CSGUnion(), { MakeSphere(aside, 0.5),
                                                            MakeCSG(new CSGUnion(), { MakeSphere(o, 1.0, true) }) }) },
            { "an intersection of a disc and an inverted sphere", MakeCSG(new CSGIntersection(false), { MakeDisc(1.0), MakeSphere(o, 1.0, true) }) },
        };
        for (const auto& partner : partners)
            BOOST_TEST_CONTEXT("intersection of a sphere and " << partner.first)
            {
                Shape shape(MakeCSG(new CSGIntersection(false), { MakeSphere(o, 2.0), partner.second }));
                int inside = 0, lost = 0;
                for (double x = -1.95; x < 2.0; x += 0.3)
                    for (double y = -1.95; y < 2.0; y += 0.3)
                        for (double z = -1.95; z < 2.0; z += 0.3)
                        {
                            const Vector3d point(x, y, z);
                            if (!shape->Inside(point, world.thread.get()))
                                continue;
                            inside++;
                            lost += Contains(shape->BBox, point) ? 0 : 1;
                        }
                BOOST_CHECK_EQUAL(lost, 0);
                BOOST_CHECK_GT(inside, 100);
            }
    }

    BOOST_AUTO_TEST_CASE( IntersectionWithUnionStaysTight )
    {
        // A union of members that are not inverted does limit an intersection, and its box is used.
        Shape shape(MakeCSG(new CSGIntersection(false), { MakeSphere(Vector3d(0.0, 0.0, 0.0), 2.0),
                    MakeCSG(new CSGUnion(), { MakeSphere(Vector3d(0.0, 0.0, 0.0), 0.5), MakeSphere(Vector3d(1.0, 0.0, 0.0), 0.5) }) }));
        BOOST_CHECK(SameBox(shape->BBox, static_cast<CSG *>(shape.get())->children[1]->BBox));
    }

    BOOST_AUTO_TEST_CASE( SubsurfaceRaysNearASideOfABox )
    {
        // Rays for subsurface light transport start just below a surface, and that surface may lie in a side of the object's box.
        World world;
        for (const Vector3d& up : { Vector3d(1.0, 0.0, 0.0), Vector3d(0.0, 1.0, 0.0), Vector3d(0.0, 0.0, -1.0) })
            for (double below : { 0.1, 0.0002, 0.00005, 0.00001 })
                BOOST_TEST_CONTEXT("start " << below << " below the surface at <" << up[X] << ", " << up[Y] << ", " << up[Z] << ">")
                {
                    const Shape shape(new Quadric());
                    dynamic_cast<Quadric&>(*shape).Square_Terms = Vector3d(1.0, 1.0, 1.0);
                    dynamic_cast<Quadric&>(*shape).Constant = -1.0;
                    Make_BBox(shape->BBox, -1.0, -1.0, -1.0, 2.0, 2.0, 2.0);
                    TraceTicket ticket(1, 0.0);
                    Intersection hit;
                    const Ray inside(ticket, up * (1.0 - below), up, Ray::SubsurfaceRay);
                    BOOST_REQUIRE(Find_Intersection(&hit, shape.get(), inside, world.thread.get()));
                    BOOST_CHECK_CLOSE_FRACTION(hit.Depth, below, 1e-6);
                    const Ray ordinary(ticket, up * (1.0 - below), up, Ray::OtherRay);
                    BOOST_CHECK_EQUAL(Find_Intersection(&hit, shape.get(), ordinary, world.thread.get()), below > 0.0001);
                }
    }

    BOOST_AUTO_TEST_CASE( PhotonTargets )
    {
        // Photons are shot at a circle around the box of the target. If the target is infinite, only the finite objects of the scene count.
        const Vector3d above(0.0, 3.0e6, 0.0);
        const double small = 10.0 * std::sqrt(3.0);                                 // the radius for a ball of 10 units
        for (bool parallel : { true, false })
            for (double radius : { 1.0, 1000.0, 1300.0, 1400.0, 5000.0, 400000.0, 0.0 })
                BOOST_TEST_CONTEXT((parallel ? "parallel" : "point") << " light, " << (radius > 0.0 ? "ball with a radius of " : "plane ") << radius)
                {
                    World world;
                    world.scene->photonSettings.surfaceCount = 10000;
                    AddObject(*world.scene, MakeSphere(Vector3d(200.0, -10.0, 0.0), 10.0));
                    const ObjectPtr target = AddObject(*world.scene, (radius > 0.0) ? MakeSphere(Vector3d(0.0, 0.0, 0.0), radius) : MakeFloor(false));
                    target->Ph_Density = 1.0;
                    Shape owner(new LightSource());
                    LightSource& light = dynamic_cast<LightSource&>(*owner);
                    light.Center = above;
                    light.Direction = Vector3d(0.0, -1.0, 0.0);
                    light.Parallel = parallel;

                    BOOST_CHECK_EQUAL(IsInfinitePhotonTarget(*target), radius == 0.0);
                    LightTargetCombo combo(&light, target);
                    combo.computeAnglesAndDeltas(world.scene);
                    const double reach = parallel ? combo.maxtheta : std::sin(combo.maxtheta) * combo.shootingDirection.dist;
                    if (radius > 0.0)
                        BOOST_CHECK_CLOSE_FRACTION(reach, radius * std::sqrt(3.0), 1e-5);
                    else
                        BOOST_CHECK_LT(reach, small + 0.01);
                }

        // A plane that is cut to size is not infinite any more, even if it is still large.
        World world;
        ObjectPtr floor = MakeFloor(false);
        floor->Clip.push_back(MakeSphere(Vector3d(0.0, 0.0, 0.0), 5000.0));
        floor->Compute_BBox();
        AddObject(*world.scene, floor);
        BOOST_CHECK(Test_Flag(floor, INFINITE_FLAG));
        BOOST_CHECK(!IsInfinitePhotonTarget(*floor));
    }

    BOOST_AUTO_TEST_CASE( LightInsideAPhotonTarget )
    {
        // The separation of the photons on the target's surface is the one that was asked for, or up to twice as large, where the light is inside.
        struct Row { Vector3d size, light; double reach; };                         // half the size of the target, the light, how far away its surface counts as
        const Row rows[] = {
            { Vector3d(1.0, 1.0, 1.0),    Vector3d(0.0, 0.0, 0.0),     1.0 },       // in the center
            { Vector3d(1.0, 1.0, 1.0),    Vector3d(1.0e-12, 0.0, 0.0), 1.0 },
            { Vector3d(1.0, 1.0, 1.0),    Vector3d(0.0, 0.01, 0.0),    0.99 },
            { Vector3d(1.0, 1.0, 1.0),    Vector3d(0.0, 0.0, 0.5),     0.5 },
            { Vector3d(4.0, 0.5, 3.0),    Vector3d(0.0, 0.0, 0.0),     0.5 },
            { Vector3d(4.0, 0.5, 3.0),    Vector3d(0.0, 0.2, 0.1),     0.3 },
            { Vector3d(1.0, 1.0, 1.0),    Vector3d(0.0, 0.0, 0.9),     0.9 },       // from here on, the distance to the center, as before
            { Vector3d(4.0, 0.5, 3.0),    Vector3d(3.0, 0.0, 0.0),     3.0 },
            { Vector3d(4.0, 0.5, 3.0),    Vector3d(0.0, 1.0, 0.0),     1.0 },
            { Vector3d(1.0, 1.0, 1.0),    Vector3d(30.0, 40.0, 0.0),   50.0 },
            { Vector3d(4.0, 0.0, 3.0),    Vector3d(0.0, 0.0, 0.0),     5.0 },       // in the center of something flat
        };
        for (const Row& row : rows)
            BOOST_TEST_CONTEXT("half the size <" << row.size[X] << ", " << row.size[Y] << ", " << row.size[Z] << ">, light at <" << row.light[X] << ", " << row.light[Y] << ", " << row.light[Z] << ">")
            {
                World world;
                world.scene->photonSettings.surfaceSeparation = 0.01;
                const Vector3d center(7.0, -2.0, 5.0);
                const ObjectPtr target = AddObject(*world.scene, MakeSphere(center, 1.0));
                target->Ph_Density = 1.0;
                const Vector3d corner = center - row.size;
                Make_BBox(target->BBox, corner[X], corner[Y], corner[Z], 2.0 * row.size[X], 2.0 * row.size[Y], 2.0 * row.size[Z]);
                Shape owner(new LightSource());
                LightSource& light = dynamic_cast<LightSource&>(*owner);
                light.Center = center + row.light;
                light.Parallel = false;

                LightTargetCombo combo(&light, target);
                combo.computeAnglesAndDeltas(world.scene);
                BOOST_CHECK_CLOSE_FRACTION(combo.photonSpread, 0.01 / row.reach, 1.0e-5);
                BOOST_CHECK_CLOSE_FRACTION(combo.dtheta, std::atan(0.01 / row.reach), 1.0e-5);

                // Three directions at right angles, whatever the place of the light.
                ShootingDirection direction(&light, target);
                direction.compute();
                BOOST_CHECK_CLOSE_FRACTION(direction.toctr.length(), 1.0, 1.0e-9);
                BOOST_CHECK_CLOSE_FRACTION(direction.left.length(), 1.0, 1.0e-9);
                BOOST_CHECK_SMALL(dot(direction.toctr, direction.left), 1.0e-9);
            }
    }

    BOOST_AUTO_TEST_CASE( HalfSphere )
    {
        // The examples from the message of the commit "Bound an intersection with a transformed plane correctly", and the half sphere
        // without a transformation, for which the box was right before: it is cut in half, and not larger than needed.
        struct Row { const char *name; Steps steps; bool transformed; Vector3d low, high; };
        const Row rows[] = {
            { "plane { y, 0 }",                             Steps(),                          false, Vector3d(-2.0, -2.0, -2.0), Vector3d(2.0, 0.0, 2.0) },
            { "plane { y, 0 transform { rotate 90*z } }",   Steps().Turn(0.0, 0.0, 90.0),     true,  Vector3d(0.0, -2.0, -2.0),  Vector3d(2.0, 2.0, 2.0) },
            { "plane { y, 0 transform { scale 2 } }",       Steps().Scale(2.0, 2.0, 2.0),     true,  Vector3d(-2.0, -2.0, -2.0), Vector3d(2.0, 0.0, 2.0) },
            { "plane { y, 0 transform { translate y } }",   Steps().Move(0.0, 1.0, 0.0),      true,  Vector3d(-2.0, -2.0, -2.0), Vector3d(2.0, 1.0, 2.0) },
            { "plane { y, 0 transform { rotate 45*z } }",   Steps().Turn(0.0, 0.0, 45.0),     true,  Vector3d(-2.0, -2.0, -2.0), Vector3d(2.0, 2.0, 2.0) },
        };
        for (const Row& row : rows)
            BOOST_TEST_CONTEXT("intersection { sphere { 0, 2 } " << row.name << " }")
            {
                CSGIntersection *csg = new CSGIntersection(false);
                Shape shape(csg);
                csg->children.push_back(MakeSphere(Vector3d(0.0, 0.0, 0.0), 2.0));
                csg->children.push_back(MakePlane(Vector3d(0.0, 1.0, 0.0), 0.0));
                if (row.transformed)
                    Transform_Object(csg->children.back(), row.steps.Get());
                csg->Compute_BBox();

                Vector3d low, high;
                Make_min_max_from_BBox(low, high, csg->BBox);
                for (int i = X; i <= Z; i++)
                {
                    BOOST_CHECK_SMALL(low[i] - row.low[i], 1e-5);
                    BOOST_CHECK_SMALL(high[i] - row.high[i], 1e-5);
                }
            }
    }

BOOST_AUTO_TEST_SUITE_END()
