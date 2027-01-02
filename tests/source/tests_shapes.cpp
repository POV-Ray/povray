//******************************************************************************
///
/// @file tests/source/tests_shapes.cpp
///
/// POV-Ray unit tests for the intersections that shapes report for a ray (`core/shape`).
///
/// The rule they check is stated with @ref pov::ObjectBase::CanStopAt() in `core/scene/object.h`:
/// a shape that is not part of a CSG object may leave out what lies behind its first
/// intersection, but only if that one is far enough from the start of the ray for every caller
/// to accept it. Otherwise the caller takes the ray to have missed the shape, and light passes
/// through it.
///
/// The tests build a shape with two walls a known distance apart, and start rays at different
/// distances in front of the first wall, and between the two. The caller is imitated: what counts
/// is the nearest intersection beyond the depth up to which it ignores them, @ref MIN_ISECT_DEPTH
/// for most rays and @ref SMALL_TOLERANCE for shadow rays. Where the shape can also be told to
/// report everything, as it does in a CSG object, the same is expected of that form.
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2021 Persistence of Vision Raytracer Pty. Ltd.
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
#include <limits>
#include <memory>
#include <new>
#include <sstream>
#include <string>
#include <vector>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"
#include "parsing.h"

#include "base/image/image.h"

#include "core/coretypes.h"
#include "core/math/matrix.h"
#include "core/render/ray.h"
#include "core/render/trace.h"
#include "core/scene/object.h"
#include "core/scene/scenedata.h"
#include "core/scene/tracethreaddata.h"
#include "core/shape/csg.h"
#include "core/shape/fractal.h"
#include "core/shape/heightfield.h"
#include "core/shape/isosurface.h"
#include "core/shape/lathe.h"
#include "core/shape/mesh.h"
#include "core/shape/parametric.h"
#include "core/shape/plane.h"
#include "core/shape/sor.h"
#include "core/shape/sphere.h"
#include "core/shape/superellipsoid.h"
#include "core/shape/triangle.h"
#include "core/support/imageutil.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov;

namespace
{

//******************************************************************************
// Helpers
//******************************************************************************

struct ObjectDeleter
{
    void operator()(ObjectBase *object) const { Destroy_Object(object); }
};

typedef std::unique_ptr<ObjectBase, ObjectDeleter> Shape;

/// What the shapes need in order to be tested outside a scene.
struct World
{
    std::shared_ptr<SceneData> scene;
    std::unique_ptr<TraceThreadData> thread;

    World() :
        scene(new SceneData())
    {
        scene->numberOfWaves = 0; // setting up the sources of the waves pattern would need the noise tables
        scene->Fractal_Iteration_Stack_Length = 100;
        thread.reset(new TraceThreadData(scene, 0));
    }
};

/// A ray that passes through two walls of a shape.
struct Crossing
{
    const char *what;
    Vector3d entry;     ///< where the ray meets the first wall
    Vector3d exit;      ///< where it meets the next one
};

/// The depths of all intersections a shape reports for a ray, nearest first.
std::vector<double> ReportedDepths(ObjectBase& shape, const Vector3d& origin, const Vector3d& direction, TraceThreadData& thread)
{
    TraceTicket ticket(5, 0.0);
    Ray ray(ticket, origin, direction);
    std::vector<double> depths;
    IStack found(thread.stackPool);

    shape.All_Intersections(ray, found, &thread);
    while (found->size() > 0)
    {
        depths.push_back(found->top().Depth);
        found->pop();
    }
    std::sort(depths.begin(), depths.end());
    return depths;
}

/// The intersection used by a caller that ignores everything up to the given depth; HUGE_VAL (which isn't infinite on Windows) if there is none.
double FirstBeyond(double ignored, const std::vector<double>& depths)
{
    for (double depth : depths)
        if (depth > ignored)
            return depth;
    return HUGE_VAL;
}

std::string List(const std::vector<double>& depths)
{
    std::ostringstream s;
    for (double depth : depths)
        s << " " << depth;
    return depths.empty() ? " nothing" : s.str();
}

/// How exact a shape is. Both values are distances in its own space.
struct Precision
{
    double blind;   ///< a wall this close to the start of a ray is not found
    double error;   ///< the depths it reports may be off by this much

    Precision(double b = 0.0, double e = 5e-7) : blind(b), error(e) { }
};

/// Checks what a shape reports for rays that start at different distances in front of its first wall, or behind it.
void CheckWallsAtScale(double scale, const std::function<Shape(World&)>& make, const std::vector<Crossing>& crossings, const Precision& precision)
{
    World world;
    Shape shape(make(world));

    if (scale != 1.0) // (some shapes have no transformation at all until they get one)
    {
        TRANSFORM transform;
        Compute_Scaling_Transform(&transform, Vector3d(scale));
        Scale_Object(shape.get(), Vector3d(scale), &transform);
    }

    for (const Crossing& crossing : crossings)
    {
        const Vector3d entry = crossing.entry * scale;
        const Vector3d direction = (crossing.exit - crossing.entry).normalized();
        const double thickness = (crossing.exit - crossing.entry).length() * scale;
        const double tolerance = 1e-5 + precision.error * scale;

        for (double distance : { 0.00002, 0.00005, 0.0002, 0.0005, 0.00095, 0.002, 0.05, -0.4 * thickness })
        {
            const std::vector<double> depths = ReportedDepths(*shape, entry - direction * distance, direction, *world.thread);

            for (double ignored : { MIN_ISECT_DEPTH, SMALL_TOLERANCE })
            {
                const double limit = std::max(ignored, precision.blind * scale);

                if (std::fabs(distance - limit) <= tolerance)
                    continue; // the shape is not exact enough to tell whether the first wall counts

                const bool firstWallCounts = (distance > limit);
                const double expected = (firstWallCounts ? distance : distance + thickness);
                const double found = FirstBeyond(ignored, depths);

                std::ostringstream message;
                message << crossing.what << ", scaled by " << scale << ", the ray starts " << distance << " in front of the first wall: "
                        << "a caller that ignores intersections up to " << ignored << " should get the "
                        << (firstWallCounts ? "first" : "second") << " wall at " << expected << ", but gets " << found
                        << " (reported:" << List(depths) << ")";
                BOOST_CHECK_MESSAGE(std::fabs(found - expected) <= tolerance, message.str());
            }
        }
    }
}

/// Distances and limits are in world units, so the size of the shape must make no difference.
void CheckWalls(const std::function<Shape(World&)>& make, const std::vector<Crossing>& crossings, const Precision& precision = Precision())
{
    for (double scale : { 1.0, 0.05, 40.0 })
        CheckWallsAtScale(scale, make, crossings, precision);
}

/// As @ref CheckWalls, for a shape on its own and for the same shape as part of a CSG object.
void CheckWallsAloneAndInCSG(const std::function<Shape(World&)>& make, const std::vector<Crossing>& crossings,
                             const Precision& precision = Precision())
{
    BOOST_TEST_CONTEXT("on its own")
        CheckWalls(make, crossings, precision);
    BOOST_TEST_CONTEXT("in a CSG object")
        CheckWalls([&make](World& world) { Shape shape(make(world)); shape->Type |= IS_CHILD_OBJECT; return shape; }, crossings, precision);
}

//******************************************************************************
// Shapes made from a curve
//******************************************************************************

/// A closed cylinder of radius 1 that reaches from height 0 to 8, in segments of height 1.
Shape MakeSor(World& world)
{
    std::vector<Vector2d> points;
    for (int i = -1; i <= 9; i++) // the first and the last point only set the slope at the ends
        points.push_back(Vector2d(1.0, i));

    Sor *sor = new Sor();
    Shape shape(sor);
    sor->Number = int(points.size()) - 3;
    sor->Compute_Sor(points.data(), world.thread.get());
    sor->Compute_BBox();
    return shape;
}

Shape MakeLathe(World& world, int splineType, std::vector<Vector2d> points)
{
    Lathe *lathe = new Lathe();
    Shape shape(lathe);
    lathe->Spline_Type = splineType;
    lathe->Number = int(points.size());
    lathe->Compute_Lathe(points.data(), world.thread.get());
    lathe->Compute_BBox();
    return shape;
}

/// An open tube of radius 1 that reaches from height 0 to 8, in segments of height 1.
Shape MakeTube(World& world, int splineType)
{
    std::vector<Vector2d> points;
    switch (splineType)
    {
        case LINEAR_SPLINE:
        case QUADRATIC_SPLINE:
        case CUBIC_SPLINE:
            // the first point of the quadratic spline and both end points of the cubic one only set the slope
            for (int i = (splineType == LINEAR_SPLINE ? 0 : -1); i <= (splineType == CUBIC_SPLINE ? 9 : 8); i++)
                points.push_back(Vector2d(1.0, i));
            break;

        case BEZIER_SPLINE:
            for (int i = 0; i < 8; i++)
                for (int k = 0; k <= 3; k++)
                    points.push_back(Vector2d(1.0, i + k / 3.0));
            break;
    }
    return MakeLathe(world, splineType, points);
}

//******************************************************************************
// Shapes made from functions
//******************************************************************************

/// A C++ function in the place of a user-defined one.
class NativeFunction : public GenericScalarFunction
{
    public:

        typedef std::function<double (const std::vector<double>& arguments)> Code;

        explicit NativeFunction(Code c) : code(c) { }

        virtual GenericFunctionContextPtr AcquireContext(TraceThreadData*) override { return new Context(); }
        virtual void ReleaseContext(GenericFunctionContextPtr context) override { delete context; }
        virtual void InitArguments(GenericFunctionContextPtr context) override { Arguments(context).clear(); }
        virtual void PushArgument(GenericFunctionContextPtr context, double argument) override { Arguments(context).push_back(argument); }
        virtual double Execute(GenericFunctionContextPtr context) override { return code(Arguments(context)); }
        virtual NativeFunction* Clone() const override { return new NativeFunction(code); }

    private:

        struct Context : public GenericFunctionContext
        {
            std::vector<double> arguments;
        };

        static std::vector<double>& Arguments(GenericFunctionContextPtr context) { return static_cast<Context *>(context)->arguments; }

        Code code;
};

double DistanceFromUnitSphere(const std::vector<double>& p) { return std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]) - 1.0; }
double DistanceFromSmallSphere(const std::vector<double>& p) { return DistanceFromUnitSphere(p) + 0.7; }
double XCoordinate(const std::vector<double>& p)            { return p[0]; }
double AlwaysInside(const std::vector<double>&)             { return -1.0; }
double ThinLayers(const std::vector<double>& p)             { return std::sin(p[0] * 1e5); }
double Layers(const std::vector<double>& p)                 { return std::sin(p[0] * 1e4); }

double V(const std::vector<double>& p)                      { return p[1]; }

/// How exactly the shapes made from functions look for the surface. Within a few times this distance of its start they
/// take a ray to lie on the surface, so with the default, 0.001, they never report an intersection that is too close.
const double kFineAccuracy = 0.00001;

/// Makes a new isosurface the volume in which a function is negative, contained by a box.
void SetUpIsosurface(IsoSurface& isosurface, NativeFunction::Code code, double boxSize, int maxTrace)
{
    std::shared_ptr<ContainedByBox> box(new ContainedByBox());
    box->corner1 = Vector3d(-boxSize);
    box->corner2 = Vector3d(boxSize);
    isosurface.container = box;
    isosurface.Function = new NativeFunction(code);
    isosurface.accuracy = kFineAccuracy;
    isosurface.max_trace = maxTrace;
    isosurface.Compute_BBox();
}

/// The volume in which a function is negative, contained by a box.
Shape MakeIsosurface(NativeFunction::Code code, double boxSize, int maxTrace)
{
    IsoSurface *isosurface = new IsoSurface();
    Shape shape(isosurface);
    SetUpIsosurface(*isosurface, code, boxSize, maxTrace);
    return shape;
}

/// An open cylinder of radius 1 around the z axis.
/// @param ballRadius   the size of the ball that contains it, or 0 for a box
/// @param steepness    how fast the surface runs around the axis with its first parameter
Shape MakeParametric(double ballRadius, double accuracy, double maxGradient = 1.0, double steepness = 1.0)
{
    Parametric *parametric = new Parametric();
    Shape shape(parametric);
    if (ballRadius > 0.0)
    {
        std::shared_ptr<ContainedBySphere> ball(new ContainedBySphere());
        ball->radius = ballRadius;
        parametric->container = ball;
    }
    else
    {
        std::shared_ptr<ContainedByBox> box(new ContainedByBox());
        box->corner1 = Vector3d(-1.5);
        box->corner2 = Vector3d(1.5);
        parametric->container = box;
    }
    parametric->Function[0] = new NativeFunction([steepness](const std::vector<double>& p) { return std::cos(steepness * p[0]); });
    parametric->Function[1] = new NativeFunction([steepness](const std::vector<double>& p) { return std::sin(steepness * p[0]); });
    parametric->Function[2] = new NativeFunction(V);
    parametric->umin = -1.0 / steepness; // (once around, but without a seam where the test rays pass)
    parametric->umax = (2.0 * M_PI - 1.0) / steepness;
    parametric->vmin = -1.0;
    parametric->vmax = 1.0;
    parametric->accuracy = accuracy;
    parametric->max_gradient = maxGradient;
    parametric->Compute_BBox();
    return shape;
}

/// How far the sheet of @ref MakeSpiral() is from the z axis, by the angle around it.
double SpiralRadius(double angle) { return 0.2 + 0.05 * angle; }

/// A sheet that is rolled up four times around the z axis, so that a ray across it meets up to eight walls.
Shape MakeSpiral(double ballRadius)
{
    Shape shape(MakeParametric(ballRadius, 0.001, 1.5));
    Parametric *parametric = static_cast<Parametric *>(shape.get());
    parametric->Function[0] = new NativeFunction([](const std::vector<double>& p) { return SpiralRadius(p[0]) * std::cos(p[0]); });
    parametric->Function[1] = new NativeFunction([](const std::vector<double>& p) { return SpiralRadius(p[0]) * std::sin(p[0]); });
    parametric->umin = 0.0;
    parametric->umax = 8.0 * M_PI;
    return shape;
}

/// Any parametric surface, contained by a box.
Shape MakeParametricOf(const NativeFunction::Code& x, const NativeFunction::Code& y, const NativeFunction::Code& z,
                       const Vector2d& low, const Vector2d& high, const Vector3d& corner1, const Vector3d& corner2, double accuracy, double maxGradient)
{
    Parametric *parametric = new Parametric();
    Shape shape(parametric);
    std::shared_ptr<ContainedByBox> box(new ContainedByBox());
    box->corner1 = corner1;
    box->corner2 = corner2;
    parametric->container = box;
    parametric->Function[0] = new NativeFunction(x);
    parametric->Function[1] = new NativeFunction(y);
    parametric->Function[2] = new NativeFunction(z);
    parametric->umin = low.u();
    parametric->umax = high.u();
    parametric->vmin = low.v();
    parametric->vmax = high.v();
    parametric->accuracy = accuracy;
    parametric->max_gradient = maxGradient;
    parametric->Compute_BBox();
    return shape;
}

//******************************************************************************
// Other shapes
//******************************************************************************

/// A superellipsoid with the exponents as in the scene language.
Shape MakeSuperellipsoid(double e, double n)
{
    Superellipsoid *superellipsoid = new Superellipsoid();
    Shape shape(superellipsoid);
    superellipsoid->Power = Vector3d(2.0 / e, e / n, 2.0 / n);
    superellipsoid->Compute_BBox();
    return shape;
}

/// The quaternion Julia set of the given real number.
Shape MakeJuliaFractal(double parameter)
{
    Fractal *fractal = new Fractal();
    Shape shape(fractal);
    fractal->Julia_Parm[X] = parameter;
    fractal->SetUp_Fractal();
    return shape;
}

/// A hypercomplex Julia set of the arc tangent. Nothing ever escapes, so it takes up all of the sphere of radius 4 that bounds
/// the search for such sets.
Shape MakeFullJuliaFractal()
{
    Fractal *fractal = new Fractal();
    Shape shape(fractal);
    fractal->Algebra = HYPERCOMPLEX_TYPE;
    fractal->Sub_Type = ATAN_STYPE;
    fractal->Julia_Parm[X] = fractal->Julia_Parm[Y] = fractal->Julia_Parm[Z] = 0.1;
    fractal->SetUp_Fractal();
    return shape;
}

/// A height field with cells of size 1 and plateaus of height 1. Along the first axis its height is 1 at the points 11 and
/// 12 and from 20 to 44, and 0 elsewhere; along the other one it does not change.
Shape MakeHeightField(bool alongX, bool smooth)
{
    const int size = 65;
    ImageData image;
    image.iwidth = image.iheight = size;
    image.width = image.height = float(size);
    image.data = Image::Create(size, size, Image::Gray_Int16);
    for (int z = 0; z < size; z++)
    {
        for (int x = 0; x < size; x++)
        {
            const int i = (alongX ? x : z);
            const bool high = ((i >= 11) && (i <= 12)) || ((i >= 20) && (i <= 44));
            image.data->SetGrayValue(x, size - 1 - z, high ? 1.0f : 0.0f); // (the first row of the image is the far edge)
        }
    }

    HField *field = new HField();
    Shape shape(field);
    field->bounding_corner1 = Vector3d(0.0, 0.0, 0.0);
    field->bounding_corner2 = Vector3d(size - 1.0, 65536.0, size - 1.0);
    Compute_Scaling_Transform(field->Trans, Vector3d(1.0, 1.0 / 65535.0, 1.0));
    if (smooth)
        Set_Flag(field, SMOOTHED_FLAG);
    field->Compute_HField(&image);
    field->Compute_BBox();
    return shape;
}

/// Two parallel walls of triangles, at x = 0 and x = 2, that reach from 0 to 1 along the other axes.
Shape MakeMesh(bool insideVector)
{
    const int cells = 4; // along each side of a wall
    const int vertices = 2 * (cells + 1) * (cells + 1);
    const int triangles = 2 * cells * cells * 2;

    Mesh *mesh = new Mesh();
    mesh->Data = reinterpret_cast<MESH_DATA *>(POV_MALLOC(sizeof(MESH_DATA), "test mesh"));
    Shape shape(mesh);
    mesh->Data->References = 1;
    mesh->Data->Tree = nullptr;
    mesh->Data->UVCoords = nullptr;
    mesh->Data->Vertices = reinterpret_cast<MeshVector *>(POV_MALLOC(vertices * sizeof(MeshVector), "test mesh"));
    mesh->Data->Normals = reinterpret_cast<MeshVector *>(POV_MALLOC(triangles * sizeof(MeshVector), "test mesh"));
    mesh->Data->Triangles = reinterpret_cast<MESH_TRIANGLE *>(POV_MALLOC(triangles * sizeof(MESH_TRIANGLE), "test mesh"));
    mesh->Data->Number_Of_UVCoords = 0;
    mesh->Data->Number_Of_Vertices = vertices;
    mesh->Data->Number_Of_Normals = triangles;
    mesh->Data->Number_Of_Triangles = triangles;
    mesh->Data->Inside_Vect = Vector3d(1.0, 0.0, 0.0);
    mesh->has_inside_vector = insideVector;

    int triangle = 0;
    for (int wall = 0; wall < 2; wall++)
    {
        const int first = wall * (cells + 1) * (cells + 1);
        for (int i = 0; i <= cells; i++)
            for (int k = 0; k <= cells; k++)
                mesh->Data->Vertices[first + i * (cells + 1) + k] = MeshVector(2.0 * wall, double(i) / cells, double(k) / cells);
        for (int i = 0; i < cells; i++)
        {
            for (int k = 0; k < cells; k++)
            {
                const int a = first + i * (cells + 1) + k;
                const int corners[2][3] = { { a, a + 1, a + cells + 2 }, { a, a + cells + 2, a + cells + 1 } };
                for (int half = 0; half < 2; half++)
                {
                    MESH_TRIANGLE *t = &mesh->Data->Triangles[triangle];
                    Vector3d normal;
                    mesh->Init_Mesh_Triangle(t);
                    t->P1 = corners[half][0];
                    t->P2 = corners[half][1];
                    t->P3 = corners[half][2];
                    mesh->Compute_Mesh_Triangle(t, false, Vector3d(mesh->Data->Vertices[t->P1]), Vector3d(mesh->Data->Vertices[t->P2]),
                                                Vector3d(mesh->Data->Vertices[t->P3]), normal);
                    t->Normal_Ind = triangle;
                    mesh->Data->Normals[triangle] = MeshVector(normal);
                    triangle++;
                }
            }
        }
    }

    mesh->Compute_BBox();
    mesh->Build_Mesh_BBox_Tree();
    return shape;
}

}

BOOST_AUTO_TEST_SUITE( Shapes )

//******************************************************************************
// Intersections too close to the start of the ray
//******************************************************************************

BOOST_AUTO_TEST_SUITE( WallBehindWall )

BOOST_AUTO_TEST_CASE( SurfaceOfRevolution )
{
    CheckWallsAloneAndInCSG(MakeSor,
    {
        { "in through the side, out through another segment", Vector3d(-1.0, 1.5, 0.0), Vector3d(1.0, 5.5, 0.0) },
        { "in through the base, out through the side",        Vector3d(0.5, 0.0, 0.0),  Vector3d(1.0, 3.5, 0.0) },
        { "in through the cap, out through the side",         Vector3d(0.5, 8.0, 0.0),  Vector3d(1.0, 3.5, 0.0) },
        { "in through the side, out through the cap",         Vector3d(-1.0, 2.5, 0.0), Vector3d(0.2, 8.0, 0.0) },
        { "in through the base, out through the cap",         Vector3d(0.3, 0.0, 0.2),  Vector3d(0.3, 8.0, 0.2) }
    });
}

BOOST_AUTO_TEST_CASE( LatheTube )
{
    for (int splineType : { LINEAR_SPLINE, QUADRATIC_SPLINE, CUBIC_SPLINE, BEZIER_SPLINE })
    {
        BOOST_TEST_CONTEXT("spline type " << splineType)
        {
            CheckWallsAloneAndInCSG([splineType](World& world) { return MakeTube(world, splineType); },
            {
                { "in through one segment, out through another one", Vector3d(-1.0, 1.5, 0.0), Vector3d(1.0, 5.5, 0.0) }
            });
        }
    }
}

BOOST_AUTO_TEST_CASE( LatheRing )
{
    // A ring with a wall of thickness 1. Rays at a right angle to the axis are solved in another way than the others.
    CheckWallsAloneAndInCSG([](World& world)
    {
        return MakeLathe(world, LINEAR_SPLINE, { Vector2d(2, 0), Vector2d(2, 1), Vector2d(1, 1), Vector2d(1, 0), Vector2d(2, 0) });
    },
    {
        { "in from outside, at a right angle to the axis", Vector3d(-2.0, 0.5, 0.0), Vector3d(-1.0, 0.5, 0.0) },
        { "in from outside, at a slant",                   Vector3d(-2.0, 0.3, 0.0), Vector3d(-1.0, 0.7, 0.0) },
        { "in from the hole, at a right angle",            Vector3d(1.0, 0.5, 0.0),  Vector3d(2.0, 0.5, 0.0) }
    });
}

BOOST_AUTO_TEST_CASE( SuperellipsoidShape )
{
    const Precision precision(0.0001); // it looks for intersections only from there on

    BOOST_TEST_CONTEXT("nearly a cube")
    {
        CheckWallsAloneAndInCSG([](World&) { return MakeSuperellipsoid(0.1, 0.1); },
        {
            { "from side to side", Vector3d(0.3, 0.2, -1.0), Vector3d(0.3, 0.2, 1.0) }
        }, precision);
    }
    BOOST_TEST_CONTEXT("a sphere")
    {
        // The intersections are looked for piece by piece between the planes through the axes and the diagonals. The second
        // ray passes in and out within one such piece.
        CheckWallsAloneAndInCSG([](World&) { return MakeSuperellipsoid(1.0, 1.0); },
        {
            { "through the middle", Vector3d(-1.0, 0.0, 0.0),                            Vector3d(1.0, 0.0, 0.0) },
            { "within one piece",   Vector3d(0.80, 0.15, 0.45).normalized(),             Vector3d(0.75, 0.25, 0.55).normalized() }
        }, precision);
    }
}

BOOST_AUTO_TEST_CASE( JuliaFractal )
{
    // For a real number c from -3/4 to 1/4, the Julia set of z^2 + c takes up the x axis between the two points where
    // |x| = (1 + sqrt(1 - 4c)) / 2, and nothing beyond them.
    const double end = 0.5 * (1.0 + std::sqrt(3.0));
    BOOST_TEST_CONTEXT("c = -1/2")
    {
        CheckWallsAloneAndInCSG([](World&) { return MakeJuliaFractal(-0.5); },
        {
            { "along the x axis", Vector3d(-end, 0.0, 0.0), Vector3d(end, 0.0, 0.0) }
        });
    }
    // For c = 0 it is the unit ball, which is also what the search is bounded by: the ray leaves both at the same point.
    BOOST_TEST_CONTEXT("c = 0")
    {
        CheckWallsAloneAndInCSG([](World&) { return MakeJuliaFractal(0.0); },
        {
            { "through the middle", Vector3d(-1.0, 0.0, 0.0), Vector3d(1.0, 0.0, 0.0) },
            { "off the middle",     Vector3d(-0.8, 0.6, 0.0), Vector3d(0.6, 0.0, 0.8) }
        });
    }
}

BOOST_AUTO_TEST_CASE( JuliaFractalCutOffByItsBound )
{
    // Whether a point on the sphere counts as inside is up to rounding, so this takes a number of rays.
    std::vector<Crossing> crossings;
    for (double angle = 0.1; angle < 3.0; angle += 0.37)
    {
        crossings.push_back({ "across the sphere", Vector3d(-std::cos(angle), std::sin(angle), 0.0) * 4.0,
                                                   Vector3d(0.6, -0.8 * std::cos(angle), 0.8 * std::sin(angle)) * 4.0 });
    }
    CheckWallsAloneAndInCSG([](World&) { return MakeFullJuliaFractal(); }, crossings);
}

BOOST_AUTO_TEST_CASE( JuliaFractalAtTheRimOfItsBound )
{
    // Close to the rim of the sphere, the way through the set is shorter than one step of the search (0.05).
    World world;
    Shape shape(MakeFullJuliaFractal());
    for (double way : { 0.04, 0.01, 0.001 })
    {
        for (double angle = 0.1; angle < 3.0; angle += 0.37)
        {
            const Vector3d across(std::cos(angle), std::sin(angle), 0.0), direction(-0.6 * std::sin(angle), 0.6 * std::cos(angle), 0.8);
            const Vector3d origin = across * std::sqrt(16.0 - Sqr(0.5 * way)) - direction * 10.0;
            const double entry = 10.0 - 0.5 * way;
            shape->Type |= IS_CHILD_OBJECT; // (so that it reports both walls)
            const std::vector<double> depths = ReportedDepths(*shape, origin, direction, *world.thread);
            BOOST_CHECK_MESSAGE((depths.size() == 2) && (std::fabs(depths[0] - entry) < 1e-6) && (std::fabs(depths[1] - entry - way) < 1e-6),
                                "the ray should enter the set at " << entry << " and leave it at " << entry + way << ", reported:" << List(depths));
        }
    }
}

BOOST_AUTO_TEST_CASE( JuliaFractalLeftByRays )
{
    // A ray that starts where another one met the set, and leads away from it at a small angle, must not meet it again, however
    // large the set is. These sets take up all of the sphere that bounds them, so there is nothing else to meet.
    for (bool full : { false, true })
    {
        const double radius = (full ? 4.0 : 1.0);
        for (double scale : { 0.05, 1.0, 100.0, 10000.0 })
        {
            World world;
            Shape shape(full ? MakeFullJuliaFractal() : MakeJuliaFractal(0.0));
            TRANSFORM transform;
            Compute_Scaling_Transform(&transform, Vector3d(scale));
            Scale_Object(shape.get(), Vector3d(scale), &transform);

            int metAgain = 0;
            for (int i = 0; i < 400; i++)
            {
                const double u = 0.0157 * i, slant = 0.0025 * i, angle = 0.001 + 0.0007 * i;
                const Vector3d normal(std::cos(u), std::sin(u), 0.0), along(-std::sin(u), std::cos(u), 0.0);
                const Vector3d inwards = along * std::sin(slant) - normal * std::cos(slant);
                const Vector3d eye = normal * (radius * scale) - inwards * (3.0 * radius * scale);
                const double seen = FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*shape, eye, inwards, *world.thread));
                const Vector3d leaving = along * std::cos(angle) + normal * std::sin(angle);
                if (FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*shape, eye + inwards * seen, leaving, *world.thread)) < HUGE_VAL)
                    metAgain++;
            }
            BOOST_CHECK_MESSAGE(metAgain == 0, "radius " << radius << ", scaled by " << scale << ": " << metAgain << " of 400 rays that leave the set meet it again");
        }
    }
}

BOOST_AUTO_TEST_CASE( HeightField )
{
    // The rays pass at half the height, so they meet each slope in the middle of a cell.
    for (bool alongX : { true, false })
    {
        for (bool smooth : { false, true })
        {
            BOOST_TEST_CONTEXT((alongX ? "along x" : "along z") << (smooth ? ", smooth" : ""))
            {
                std::vector<Crossing> crossings;
                for (double slant : { 0.0, 0.4, -0.7 })
                {
                    for (double side : { 30.1, 31.45, 33.8 })
                    {
                        const Vector3d walls[2][2] = {
                            { Vector3d(10.5, 0.5, side), Vector3d(12.5, 0.5, side + slant * 2.0) },
                            { Vector3d(19.5, 0.5, side), Vector3d(44.5, 0.5, side + slant * 25.0) }
                        };
                        for (int i = 0; i < 2; i++)
                        {
                            Vector3d in = walls[i][0];
                            Vector3d out = walls[i][1];
                            if (!alongX)
                            {
                                std::swap(in[X], in[Z]);
                                std::swap(out[X], out[Z]);
                            }
                            crossings.push_back({ i == 0 ? "through a narrow ridge" : "through a wide plateau", in, out });
                        }
                    }
                }
                CheckWallsAloneAndInCSG([alongX, smooth](World&) { return MakeHeightField(alongX, smooth); }, crossings);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE( TriangleMesh )
{
    for (bool insideVector : { false, true })
    {
        BOOST_TEST_CONTEXT((insideVector ? "with" : "without") << " an inside vector")
        {
            CheckWallsAloneAndInCSG([insideVector](World&) { return MakeMesh(insideVector); },
            {
                { "straight through both walls", Vector3d(0.0, 0.37, 0.61), Vector3d(2.0, 0.37, 0.61) },
                { "at a slant",                  Vector3d(0.0, 0.13, 0.27), Vector3d(2.0, 0.83, 0.71) }
            });
        }
    }
}

BOOST_AUTO_TEST_CASE( Isosurface )
{
    // How many surfaces an isosurface reports is up to `max_trace`, also in a CSG object.
    for (int maxTrace : { 1, ISOSURFACE_MAXTRACE })
    {
        BOOST_TEST_CONTEXT("max_trace " << maxTrace)
        {
            CheckWalls([maxTrace](World&) { return MakeIsosurface(DistanceFromUnitSphere, 1.5, maxTrace); },
            {
                { "in and out through the surface", Vector3d(-1.0, 0.0, 0.0), Vector3d(1.0, 0.0, 0.0) }
            });
            CheckWalls([maxTrace](World&) { return MakeIsosurface(XCoordinate, 1.0, maxTrace); },
            {
                { "in through the container, out through the surface", Vector3d(-1.0, 0.2, 0.3), Vector3d(0.0, 0.2, 0.3) },
                { "in through the surface, out through the container", Vector3d(0.0, 0.2, 0.3),  Vector3d(-1.0, 0.2, 0.3) }
            });
            CheckWalls([maxTrace](World&) { return MakeIsosurface(AlwaysInside, 1.0, maxTrace); },
            {
                { "in and out through the container", Vector3d(-1.0, 0.2, 0.3), Vector3d(1.0, 0.2, 0.3) }
            });
        }
    }
}

BOOST_AUTO_TEST_CASE( IsosurfaceOfThinLayers )
{
    // Surfaces that are too close to count do not use up `max_trace`...
    const double distance = M_PI * 1e-4;
    World world;
    Shape layers(MakeIsosurface(Layers, 1.0, 1));
    static_cast<IsoSurface *>(layers.get())->accuracy = 1e-7;
    static_cast<IsoSurface *>(layers.get())->max_gradient = 1.1e4;
    const std::vector<double> found = ReportedDepths(*layers, Vector3d(0.5 * distance, 0.0, 0.0), Vector3d(1.0, 0.0, 0.0), *world.thread);
    BOOST_CHECK_MESSAGE(std::fabs(FirstBeyond(SMALL_TOLERANCE, found) - 3.5 * distance) < 1e-6,
                        "the first surface that counts is at " << 3.5 * distance << ", reported:" << List(found));

    // ... but there is a limit to how many of them are passed over. Here there are 31 within SMALL_TOLERANCE.
    Shape thinLayers(MakeIsosurface(ThinLayers, 1.0, 1));
    static_cast<IsoSurface *>(thinLayers.get())->accuracy = 1e-6;
    static_cast<IsoSurface *>(thinLayers.get())->max_gradient = 1.1e5;
    const std::vector<double> depths = ReportedDepths(*thinLayers, Vector3d(-0.5, 0.0, 0.0), Vector3d(1.0, 0.0, 0.0), *world.thread);
    BOOST_CHECK_GE(depths.size(), 1);
    BOOST_CHECK_LE(depths.size(), 1 + ISOSURFACE_MAXTRACE);
}

BOOST_AUTO_TEST_CASE( IsosurfaceMissedByTheSameRayAsAnother )
{
    // An isosurface remembers the last ray that missed it, and is done sooner with the next one if that is close by. Another
    // isosurface must not take this for its own, not even if it has the same address because the first one is gone. (That happens
    // if a macro makes one isosurface after the other and looks at each of them with `trace()`.)
    World world;
    const Vector3d origin(0.5, 0.0, -1.4), direction(0.0, 0.0, 1.0);
    const double depth = 1.4 - std::sqrt(0.75);
    alignas(IsoSurface) unsigned char place[sizeof(IsoSurface)];

    IsoSurface *small = new (place) IsoSurface();
    SetUpIsosurface(*small, DistanceFromSmallSphere, 1.5, 1);
    BOOST_CHECK(ReportedDepths(*small, origin, direction, *world.thread).empty());
    small->~IsoSurface();

    IsoSurface *large = new (place) IsoSurface();
    SetUpIsosurface(*large, DistanceFromUnitSphere, 1.5, 1);
    const std::vector<double> inItsPlace = ReportedDepths(*large, origin, direction, *world.thread);
    large->~IsoSurface();
    BOOST_CHECK_MESSAGE(std::fabs(FirstBeyond(SMALL_TOLERANCE, inItsPlace) - depth) < 1e-4,
                        "in the place of one that the ray missed: expected at " << depth << ", reported:" << List(inItsPlace));

    // A copy is another isosurface, too. (This one gets a higher threshold, which makes it as large as the ball above.)
    Shape original(MakeIsosurface(DistanceFromSmallSphere, 1.5, 1));
    Shape copy(original->Copy());
    static_cast<IsoSurface *>(copy.get())->threshold = 0.7;
    BOOST_CHECK(ReportedDepths(*original, origin, direction, *world.thread).empty());
    const std::vector<double> ofTheCopy = ReportedDepths(*copy, origin, direction, *world.thread);
    BOOST_CHECK_MESSAGE(std::fabs(FirstBeyond(SMALL_TOLERANCE, ofTheCopy) - depth) < 1e-4,
                        "a copy of one that the ray missed: expected at " << depth << ", reported:" << List(ofTheCopy));
}

BOOST_AUTO_TEST_CASE( IsosurfaceNextToARayThatMissesIt )
{
    // An isosurface is done sooner with a ray that is close to the last one that missed it. How close that has to be depends on the
    // lowest value that the function can have anywhere on that last ray, and not only at the points where it was evaluated: a ray
    // that passes a ball need not be looked at right beside the ball.
    World world;
    Shape ball(MakeIsosurface(DistanceFromUnitSphere, 3.0, 1));
    int wrong = 0;
    std::string example;
    for (double start : { -4.0, -2.5, -1.0 })
    {
        for (double missing = 1.05; missing < 2.95; missing += 0.05)
        {
            for (double hitting = 0.05; hitting < 0.98; hitting += 0.05)
            {
                BOOST_CHECK(ReportedDepths(*ball, Vector3d(missing, 0.0, start), Vector3d(0.0, 0.0, 1.0), *world.thread).empty());
                const std::vector<double> depths = ReportedDepths(*ball, Vector3d(hitting, 0.0, start), Vector3d(0.0, 0.0, 1.0), *world.thread);
                if (std::fabs(FirstBeyond(SMALL_TOLERANCE, depths) - (-start - std::sqrt(1.0 - hitting * hitting))) > 1e-4)
                {
                    wrong++;
                    example = "at x = " + std::to_string(hitting) + " after one at x = " + std::to_string(missing);
                }
            }
        }
    }
    BOOST_CHECK_MESSAGE(wrong == 0, wrong << " rays miss the ball because another one did before, the last of them " << example);
}

BOOST_AUTO_TEST_CASE( ParametricSurface )
{
    for (double ballRadius : { 0.0, 1.5 })
    {
        BOOST_TEST_CONTEXT("contained by a " << (ballRadius > 0.0 ? "sphere" : "box"))
        {
            CheckWalls([ballRadius](World&) { return MakeParametric(ballRadius, kFineAccuracy); },
            {
                { "in and out through the surface", Vector3d(-1.0, 0.0, 0.3), Vector3d(1.0, 0.0, 0.3) }
            });
        }
    }
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceOfDefaultAccuracy )
{
    // These checks only ask which wall a ray meets, not where exactly.
    const double accuracy = 0.001;

    for (double ballRadius : { 0.0, 1.5 })
    {
        for (double scale : { 1.0, 0.02, 20.0 })
        {
            for (double maxGradient : { 1.0, 4.0 })
            {
                World world;
                Shape shape(MakeParametric(ballRadius, accuracy, maxGradient));
                TRANSFORM transform;
                Compute_Scaling_Transform(&transform, Vector3d(scale));
                Scale_Object(shape.get(), Vector3d(scale), &transform);

                const std::vector<double> distances = { 2.0, 4.0, 12.0, 24.0, 48.0, 100.0 };
                const double unit = accuracy * std::max(1.0, scale);
                int missed = 0, passed = 0;
                for (int i = 0; i < 40; i++)
                {
                    const double u = 0.3 + 0.137 * i, v = -0.6 + 0.03 * i, slant = 0.02 * i; // up to 45 degrees
                    const Vector3d normal(std::cos(u), std::sin(u), 0.0), along(-0.6 * std::sin(u), 0.6 * std::cos(u), 0.8);
                    const Vector3d wall = Vector3d(std::cos(u), std::sin(u), v) * scale;
                    const Vector3d inwards = along * std::sin(slant) - normal * std::cos(slant);

                    // A ray that starts outside, not far from the wall, must find it and not only the opposite one.
                    for (double distance : distances)
                    {
                        const std::vector<double> depths = ReportedDepths(*shape, wall - inwards * (distance * unit), inwards, *world.thread);
                        if (FirstBeyond(SMALL_TOLERANCE, depths) > (distance + 1.0) * unit)
                            missed++;
                    }

                    // A ray that goes on from where another one met the wall must find the opposite wall (unless it leaves at the open end).
                    const Vector3d eye = wall - inwards * (0.5 * scale);
                    const Vector3d seen = eye + inwards * FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*shape, eye, inwards, *world.thread));
                    const double across = 2.0 * std::cos(slant) / (1.0 - Sqr(0.8 * std::sin(slant)));
                    if (std::fabs(v + 0.8 * std::sin(slant) * across) < 0.9 &&
                        FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*shape, seen, inwards, *world.thread)) > (across + 0.1) * scale)
                        passed++;
                }
                BOOST_TEST_CONTEXT("contained by a " << (ballRadius > 0.0 ? "sphere" : "box") << ", scaled by " << scale << ", max_gradient " << maxGradient)
                {
                    BOOST_CHECK_MESSAGE(missed == 0, missed << " of " << 40 * distances.size() << " rays miss a wall not far ahead of them");
                    BOOST_CHECK_MESSAGE(passed == 0, passed << " rays from one wall pass through the opposite one");
                }
            }
        }
    }
}

/// A ray across the tube that @ref MakeParametric() makes. It passes the axis at the given distance.
struct RayAcross
{
    Vector3d origin, direction;
    double firstWall, secondWall;   ///< the depths of the two walls

    RayAcross(double angle, double fromAxis, double slope, double scale)
    {
        const Vector3d forwards(std::cos(angle), std::sin(angle), 0.0), sideways(-std::sin(angle), std::cos(angle), 0.0);
        const double halfway = std::sqrt(1.0 - fromAxis * fromAxis) / std::cos(slope);
        direction = forwards * std::cos(slope) + Vector3d(0.0, 0.0, std::sin(slope));
        origin = (sideways * fromAxis - direction * 3.0) * scale;
        firstWall = (3.0 - halfway) * scale;
        secondWall = (3.0 + halfway) * scale;
    }
};

BOOST_AUTO_TEST_CASE( ParametricSurfaceDepth )
{
    // The corners of the smallest patches are points of the surface, and between them it is nearly flat. So the depth must be right to
    // a small part of the accuracy.
    for (double ballRadius : { 0.0, 1.5 })
    {
        for (double scale : { 1.0, 0.02, 20.0 })
        {
            for (double maxGradient : { 1.0, 4.0 })
            {
                const double accuracy = 0.001;
                World world;
                Shape shape(MakeParametric(ballRadius, accuracy, maxGradient));
                TRANSFORM transform;
                Compute_Scaling_Transform(&transform, Vector3d(scale));
                Scale_Object(shape.get(), Vector3d(scale), &transform);

                double error = 0.0;
                for (int i = 0; i < 100; i++)
                {
                    const RayAcross ray(0.0628 * i, 0.7 * std::sin(0.77 * i), 0.3 * std::sin(0.31 * i), scale); // (up to 45 degrees)
                    const double depth = FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*shape, ray.origin, ray.direction, *world.thread));
                    error = std::max(error, std::fabs(depth - ray.firstWall));
                }
                const double unit = accuracy * std::max(1.0, scale);
                BOOST_TEST_CONTEXT("contained by a " << (ballRadius > 0.0 ? "sphere" : "box") << ", scaled by " << scale << ", max_gradient " << maxGradient)
                    BOOST_CHECK_MESSAGE(error <= 0.02 * unit, "found up to " << error / unit << " times the accuracy away from its place");
            }
        }
    }
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceOfGlass )
{
    // A ray that goes on from each wall it meets, as it does through glass, must meet each of the two once.
    const int rays = 100;
    for (double ballRadius : { 0.0, 1.5 })
    {
        for (double scale : { 1.0, 0.02, 20.0 })
        {
            for (double steepness : { 1.0, 20.0 })
            {
                World world;
                Shape shape(MakeParametric(ballRadius, 0.001, steepness, steepness));
                TRANSFORM transform;
                Compute_Scaling_Transform(&transform, Vector3d(scale));
                Scale_Object(shape.get(), Vector3d(scale), &transform);

                int tooMany = 0, tooFew = 0;
                for (int i = 0; i < rays; i++)
                {
                    const RayAcross ray(0.0628 * i, 0.95 * std::sin(0.77 * i), 0.3 * std::sin(0.31 * i), scale); // (up to 72 degrees)
                    Vector3d from = ray.origin;
                    int walls = 0;
                    for (; walls < 5; walls++)
                    {
                        const double depth = FirstBeyond(MIN_ISECT_DEPTH, ReportedDepths(*shape, from, ray.direction, *world.thread));
                        if (depth == HUGE_VAL)
                            break;
                        from += ray.direction * depth;
                    }
                    tooMany += (walls > 2);
                    tooFew += (walls < 2);
                }
                BOOST_TEST_CONTEXT("contained by a " << (ballRadius > 0.0 ? "sphere" : "box") << ", scaled by " << scale << ", steepness " << steepness)
                {
                    BOOST_CHECK_MESSAGE(tooMany == 0, tooMany << " of " << rays << " rays meet more than two walls");
                    BOOST_CHECK_MESSAGE(tooFew == 0, tooFew << " of " << rays << " rays meet less than two walls");
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceWithoutGaps )
{
    // The patches are of different sizes, and no ray may slip through between them, nor meet both sides of an edge. These rays aim at
    // the edges and corners of patches of a closed ball. It is so small that its patches are large, up to 25 times the accuracy.
    typedef const std::vector<double> Uv;
    const double scale = 0.04;
    World world;
    Shape ball(MakeParametricOf([](Uv& p) { return std::cos(p[0]) * std::cos(p[1]); },
                                [](Uv& p) { return std::sin(p[0]) * std::cos(p[1]); },
                                [](Uv& p) { return std::sin(p[1]); },
                                Vector2d(0.0, -M_PI / 2.0), Vector2d(2.0 * M_PI, M_PI / 2.0), Vector3d(-1.1), Vector3d(1.1), 0.002, 1.0));
    TRANSFORM transform;
    Compute_Scaling_Transform(&transform, Vector3d(scale));
    Scale_Object(ball.get(), Vector3d(scale), &transform);

    const int rays = 8000;
    int passed = 0, tooMany = 0, tooFew = 0;
    for (int i = 0; i < rays; i++)
    {
        // a corner, or somewhere along an edge of constant u or of constant v; the last ones aim at a pole, where one side of the patches
        // has no length, and start close to it
        const bool pole = (i >= 6000);
        const double u = 2.0 * M_PI * ((i % 3 == 1) ? std::fmod(0.618034 * i, 1.0) : ((i * 7) % 64) / 64.0);
        const double v = M_PI * (pole ? i % 2 : (i % 3 == 2) ? std::fmod(0.618034 * i, 1.0) : ((i * 11) % 65) / 64.0) - M_PI / 2.0;
        const Vector3d normal(std::cos(u) * std::cos(v), std::sin(u) * std::cos(v), std::sin(v));
        const Vector3d alongU(-std::sin(u), std::cos(u), 0.0), alongV = cross(normal, alongU);
        const double slant = 1.3 * std::fmod(0.7548777 * i, 1.0), around = 2.0 * M_PI * std::fmod(0.5698403 * i, 1.0); // up to 75 degrees
        const Vector3d back = normal * std::cos(slant) + (alongU * std::cos(around) + alongV * std::sin(around)) * std::sin(slant);

        const double distance = (pole ? 0.1 : 2.0) * scale;
        Vector3d from = normal * scale + back * distance;
        int walls = 0;
        for (; walls < 5; walls++)
        {
            const double depth = FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*ball, from, -back, *world.thread));
            if (walls == 0)
                passed += (std::fabs(depth - distance) > 0.001 * scale);
            if (depth == HUGE_VAL)
                break;
            from -= back * depth;
        }
        tooMany += (walls > 2);
        tooFew += (walls < 2);
    }
    BOOST_CHECK_MESSAGE(passed == 0, passed << " of " << rays << " rays do not meet the front of the ball where it is");
    BOOST_CHECK_MESSAGE(tooMany == 0, tooMany << " of " << rays << " rays meet more than two walls");
    BOOST_CHECK_MESSAGE(tooFew == 0, tooFew << " of " << rays << " rays meet less than two walls");
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceNearTheStart )
{
    // These surfaces are large for their range of u and v, and so are their smallest patches. A ray that starts closer to a wall than
    // half the length of a patch must still meet it, but not if it starts on that wall.
    typedef const std::vector<double> Uv;
    const int rays = 400;
    World world;
    auto part = [](int i, double step) { return std::fmod(step * i, 1.0); };
    {
        // A flat sheet. Its patches are 1 unit long.
        Shape sheet(MakeParametricOf([](Uv& p) { return 1000.0 * p[0]; }, [](Uv& p) { return 1000.0 * p[1]; }, [](Uv&) { return 0.0; },
                                     Vector2d(0.0, 0.0), Vector2d(1.0, 1.0), Vector3d(-1.0), Vector3d(1001.0, 1001.0, 1.0), 0.001, 1000.0));
        int metAgain = 0;
        for (double distance : { 0.05, 0.1, 0.2, 0.5, 2.0 })
        {
            int missed = 0;
            for (int i = 0; i < rays; i++)
            {
                const double slant = 1.4 * part(i, 0.7548777), around = 2.0 * M_PI * part(i, 0.5698403); // up to 80 degrees
                const Vector3d direction(std::sin(slant) * std::cos(around), std::sin(slant) * std::sin(around), std::cos(slant));
                const Vector3d place(std::fmod(253.197 + 618.034 * i, 1000.0), std::fmod(318.324 + 754.8777 * i, 1000.0), 0.0);
                const double depth = distance / std::cos(slant);
                const std::vector<double> depths = ReportedDepths(*sheet, place - direction * depth, direction, *world.thread);
                missed += !(std::fabs(FirstBeyond(SMALL_TOLERANCE, depths) - depth) <= 1e-6);
                metAgain += (FirstBeyond(MIN_ISECT_DEPTH, ReportedDepths(*sheet, place, direction, *world.thread)) < HUGE_VAL);
            }
            BOOST_CHECK_MESSAGE(missed == 0, missed << " of " << rays << " rays that start " << distance << " from a flat sheet miss it");
        }
        BOOST_CHECK_MESSAGE(metAgain == 0, metAgain << " rays that start on a flat sheet meet it again");
    }
    {
        // Two such sheets, 0.3 apart. The patches are 2 units long.
        Shape sheets(MakeParametricOf([](Uv& p) { return 1000.0 * std::fabs(2.0 * p[0] - 1.0); }, [](Uv& p) { return 1000.0 * p[1]; },
                                      [](Uv& p) { return (p[0] < 0.5 ? 0.0 : 0.3); },
                                      Vector2d(0.0, 0.0), Vector2d(1.0, 1.0), Vector3d(-1.0), Vector3d(1001.0, 1001.0, 1.0), 0.001, 2000.0));
        int notTwo = 0;
        for (int i = 0; i < rays; i++)
        {
            const double slant = 1.2 * part(i, 0.7548777), around = 2.0 * M_PI * part(i, 0.5698403);
            const Vector3d direction(std::sin(slant) * std::cos(around), std::sin(slant) * std::sin(around), std::cos(slant));
            Vector3d from = Vector3d(50.0 + 900.0 * part(i, 0.618034), 50.0 + 900.0 * part(i, 0.4142136), 0.0) - direction * 10.0;
            int walls = 0;
            for (; walls < 5; walls++)
            {
                const double depth = FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*sheets, from, direction, *world.thread));
                if (depth == HUGE_VAL)
                    break;
                from += direction * depth;
            }
            notTwo += (walls != 2);
        }
        BOOST_CHECK_MESSAGE(notTwo == 0, notTwo << " of " << rays << " rays do not meet each of two sheets once");
    }
    {
        // A tube with a radius of 100. Its patches are 20 units long, and up to half a unit off the round surface.
        const double turn = 2.0 * M_PI;
        Shape tube(MakeParametricOf([turn](Uv& p) { return 100.0 * std::cos(turn * p[0]); }, [turn](Uv& p) { return 100.0 * std::sin(turn * p[0]); },
                                    [](Uv& p) { return 200.0 * p[1]; },
                                    Vector2d(0.0, 0.0), Vector2d(1.0, 1.0), Vector3d(-101.0, -101.0, -1.0), Vector3d(101.0, 101.0, 201.0), 0.05, 630.0));
        int missed = 0, metAgain = 0;
        for (int i = 0; i < rays; i++)
        {
            const double u = turn * part(i, 0.618034), slant = 0.8 * part(i, 0.7548777), angle = 0.005 + 0.045 * part(i, 0.5698403);
            const Vector3d normal(std::cos(u), std::sin(u), 0.0), around(-std::sin(u), std::cos(u), 0.0), height(0.0, 0.0, 20.0 + 160.0 * part(i, 0.4142136));
            const Vector3d direction = Vector3d(0.0, 0.0, std::sin(slant)) - normal * std::cos(slant);
            const double depth = 5.0 / std::cos(slant);
            const double found = FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*tube, normal * 100.0 + height - direction * depth, direction, *world.thread));
            missed += !(std::fabs(found - depth) <= 1.0);

            // from where the wall has been found, away from it at up to three degrees: the surface is round, so there is nothing to meet
            const Vector3d start = normal * 100.0 + height - direction * (depth - found);
            const Vector3d leaving = around * ((i & 1) != 0 ? std::cos(angle) : -std::cos(angle)) + normal * std::sin(angle);
            metAgain += (FirstBeyond(MIN_ISECT_DEPTH, ReportedDepths(*tube, start, leaving, *world.thread)) < HUGE_VAL);
        }
        BOOST_CHECK_MESSAGE(missed == 0, missed << " of " << rays << " rays that start 5 units from a tube miss it");
        BOOST_CHECK_MESSAGE(metAgain == 0, metAgain << " of " << rays << " rays that start on a tube and leave it meet it again");
    }
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceInDegrees )
{
    // With u and v in degrees, only the extent of a patch along the ray decides on whether it is small enough, and a ray along an axis gets
    // the largest ones. So it meets this ball a little below its round surface. The next ray starts there, and has smaller patches in front
    // of it. They are not another wall.
    typedef const std::vector<double> Uv;
    const double degree = M_PI / 180.0;
    const int rays = 1000;
    for (double scale : { 1.0, 0.0005 })
    {
        // (in the scene it is always the same ball)
        const double radius = 1.0 / scale;
        World world;
        Shape ball(MakeParametricOf([=](Uv& p) { return radius * std::cos(degree * p[0]) * std::cos(degree * p[1]); },
                                    [=](Uv& p) { return radius * std::sin(degree * p[0]) * std::cos(degree * p[1]); },
                                    [=](Uv& p) { return radius * std::sin(degree * p[1]); },
                                    Vector2d(-180.0, -90.0), Vector2d(180.0, 90.0), Vector3d(-1.1 * radius), Vector3d(1.1 * radius), 0.1, 1.4 * degree * radius));
        TRANSFORM transform;
        Compute_Scaling_Transform(&transform, Vector3d(scale));
        Scale_Object(ball.get(), Vector3d(scale), &transform);

        int missed = 0, metAgain = 0;
        for (int i = 0; i < rays; i++)
        {
            const double u = 2.8 * std::fmod(0.4142136 * i, 1.0) - 1.4, v = 2.8 * std::fmod(0.7320508 * i, 1.0) - 1.4; // up to 80 degrees
            const Vector3d normal(std::cos(u) * std::cos(v), std::sin(u) * std::cos(v), std::sin(v)), axis(-1.0, 0.0, 0.0);
            const double found = FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*ball, normal - axis * 2.0, axis, *world.thread));
            missed += !(std::fabs(found - 2.0) <= 0.1);

            const Vector3d alongU(-std::sin(u), std::cos(u), 0.0), alongV = cross(normal, alongU);
            const double slant = 1.3 * std::fmod(0.2360680 * i, 1.0), around = 2.0 * M_PI * std::fmod(0.6457513 * i, 1.0); // up to 75 degrees
            const Vector3d leaving = normal * std::cos(slant) + (alongU * std::cos(around) + alongV * std::sin(around)) * std::sin(slant);
            metAgain += (FirstBeyond(MIN_ISECT_DEPTH, ReportedDepths(*ball, normal + axis * (found - 2.0), leaving, *world.thread)) < HUGE_VAL);
        }
        BOOST_TEST_CONTEXT("scaled by " << scale)
        {
            BOOST_CHECK_MESSAGE(missed == 0, missed << " of " << rays << " rays do not meet the front of the ball where it is");
            BOOST_CHECK_MESSAGE(metAgain == 0, metAgain << " of " << rays << " rays that start on the ball and leave it meet it again");
        }
    }
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceWithFolds )
{
    // A sheet that is folded like a fan. Close to an edge a ray may meet the triangles of both faces, but that is one wall.
    typedef const std::vector<double> Uv;
    const int folds = 64, rays = 4000;
    const double width = 1000.0 / folds, patch = 1000.0 / 1024.0;
    World world;
    Shape fan(MakeParametricOf([](Uv& p) { return 1000.0 * p[0]; }, [](Uv& p) { return 1000.0 * p[1]; },
                               [=](Uv& p) { return width * std::fabs(std::remainder(folds * p[0], 2.0)); },
                               Vector2d(0.0, 0.0), Vector2d(1.0, 1.0), Vector3d(-1.0), Vector3d(1001.0, 1001.0, width + 1.0), 0.001, 1000.0));
    Shape asPart(Copy_Object(fan.get()));
    asPart->Type |= IS_CHILD_OBJECT;

    int notOnce = 0, notOnceInCSG = 0;
    for (int i = 0; i < rays; i++)
    {
        // The rays are steeper than the faces, and aim at an edge or up to a thirtieth of a patch beside it, half of them where a corner
        // of the patches is.
        const int edge = 1 + i % (folds - 1);
        const double beside = patch * (std::fmod(0.7548777 * i, 1.0) - 0.5) / 15.0;
        const double along = (i & 1) != 0 ? 100.0 + 800.0 * std::fmod(0.5698403 * i, 1.0) : patch * (100 + i % 800 + (std::fmod(0.5698403 * i, 1.0) - 0.5) / 15.0);
        const double slant = 0.3 * std::fmod(0.618034 * i, 1.0), around = 2.0 * M_PI * std::fmod(0.4142136 * i, 1.0);
        const Vector3d direction(std::sin(slant) * std::cos(around), std::sin(slant) * std::sin(around), -std::cos(slant));
        Vector3d from = Vector3d(width * edge + beside, along, (edge & 1) != 0 ? width : 0.0) - direction * 100.0;

        notOnceInCSG += (ReportedDepths(*asPart, from, direction, *world.thread).size() != 1);
        int walls = 0;
        for (; walls < 5; walls++)
        {
            const double depth = FirstBeyond(MIN_ISECT_DEPTH, ReportedDepths(*fan, from, direction, *world.thread));
            if (depth == HUGE_VAL)
                break;
            from += direction * depth;
        }
        notOnce += (walls != 1);
    }
    BOOST_CHECK_MESSAGE(notOnce == 0, notOnce << " of " << rays << " rays do not meet the sheet once");
    BOOST_CHECK_MESSAGE(notOnceInCSG == 0, notOnceInCSG << " of " << rays << " rays do not meet the sheet once in a CSG object");
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceInAFaceOfItsContainer )
{
    // A flat square lies in the lower face of its container, and rounding errors must not decide on whether a ray meets it.
    typedef const std::vector<double> Uv;
    World world;
    Shape square(MakeParametricOf([](Uv& p) { return p[0]; }, [](Uv& p) { return p[1]; }, [](Uv&) { return 0.0; },
                                  Vector2d(-0.9, -0.9), Vector2d(0.9, 0.9), Vector3d(-1.0, -1.0, 0.0), Vector3d(1.0, 1.0, 1.0), 0.001, 1.0));
    TRANSFORM transform;
    Compute_Rotation_Transform(&transform, Vector3d(20.0, 30.0, 40.0));
    Rotate_Object(square.get(), Vector3d(20.0, 30.0, 40.0), &transform);

    for (double side : { 1.0, -1.0 })
    {
        const int rays = 400;
        int missed = 0;
        for (int i = 0; i < rays; i++)
        {
            const Vector3d target(1.7 * std::fmod(0.7548777 * i, 1.0) - 0.85, 1.7 * std::fmod(0.5698403 * i, 1.0) - 0.85, 0.0);
            const Vector3d back = Vector3d(std::sin(0.77 * i), std::sin(0.31 * i), side).normalized();
            Vector3d origin, direction;
            MTransPoint(origin, target + back * 3.0, &transform);
            MTransDirection(direction, -back, &transform);
            missed += (std::fabs(FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*square, origin, direction, *world.thread)) - 3.0) > 1e-6);
        }
        BOOST_CHECK_MESSAGE(missed == 0, missed << " of " << rays << " rays miss it from " << (side > 0.0 ? "inside" : "outside") << " the container");
    }
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceInATightContainer )
{
    // A ball in a round container that is hardly larger than itself, or not at all: a ray meets its front as soon as it enters the
    // container, and must not see the inside of its back instead.
    typedef const std::vector<double> Uv;
    const double accuracy = 0.001;
    World world;
    for (double room : { 0.01, 0.001, 0.0 })
    {
        Shape ball(MakeParametricOf([](Uv& p) { return std::cos(p[0]) * std::cos(p[1]); },
                                    [](Uv& p) { return std::sin(p[0]) * std::cos(p[1]); },
                                    [](Uv& p) { return std::sin(p[1]); },
                                    Vector2d(0.0, -M_PI / 2.0), Vector2d(2.0 * M_PI, M_PI / 2.0), Vector3d(-1.1), Vector3d(1.1), accuracy, 1.0));
        std::shared_ptr<ContainedBySphere> container(new ContainedBySphere());
        container->radius = 1.0 + room;
        static_cast<Parametric *>(ball.get())->container = container;

        const int rays = 500;
        int missed = 0;
        for (int i = 0; i < rays; i++)
        {
            // from all around, and past the center at up to 0.9 times the radius
            const double around = 2.0 * M_PI * std::fmod(0.618034 * i, 1.0), up = 1.9 * std::fmod(0.7548777 * i, 1.0) - 0.95;
            const double fromCenter = 0.9 * std::fmod(0.5698403 * i, 1.0);
            const Vector3d back(std::cos(around) * std::sqrt(1.0 - up * up), std::sin(around) * std::sqrt(1.0 - up * up), up);
            const Vector3d sideways(-std::sin(around), std::cos(around), 0.0);
            const double front = 3.0 - std::sqrt(1.0 - fromCenter * fromCenter);
            missed += (std::fabs(FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*ball, back * 3.0 + sideways * fromCenter, -back, *world.thread)) - front) > accuracy);
        }
        BOOST_CHECK_MESSAGE(missed == 0, missed << " of " << rays << " rays do not meet the front of the ball in a container that is larger by " << room);
    }
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceOfUndefinedFunctions )
{
    // The square root is not a number in the corners of the range of u and v, and there is no surface there. What is left is half a ball.
    typedef const std::vector<double> Uv;
    for (int axis : { X, Y, Z })
    {
        World world;
        const int first = (axis + 1) % 3, second = (axis + 2) % 3;
        NativeFunction::Code functions[3];
        functions[first] = [](Uv& p) { return p[0]; };
        functions[second] = [](Uv& p) { return p[1]; };
        functions[axis] = [](Uv& p) { return std::sqrt(1.0 - p[0] * p[0] - p[1] * p[1]); };
        Shape half(MakeParametricOf(functions[X], functions[Y], functions[Z],
                                    Vector2d(-1.0, -1.0), Vector2d(1.0, 1.0), Vector3d(-1.1), Vector3d(1.1), 0.002, 3.0));
        int missed = 0, nothingThere = 0;
        for (double a = -0.98; a < 1.0; a += 0.07)
        {
            for (double b = -0.97; b < 1.0; b += 0.07)
            {
                const double distance = std::sqrt(a * a + b * b);
                Vector3d origin, direction(0.0);
                origin[first] = a;
                origin[second] = b;
                origin[axis] = 3.0;
                direction[axis] = -1.0;
                const double depth = FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*half, origin, direction, *world.thread));
                if (distance < 0.95)
                    missed += (std::fabs(depth - (3.0 - std::sqrt(1.0 - distance * distance))) > 1e-4);
                else if (distance > 1.0)
                    nothingThere += (depth < HUGE_VAL);
            }
        }
        BOOST_TEST_CONTEXT("undefined along " << "xyz"[axis])
        {
            BOOST_CHECK_MESSAGE(missed == 0, missed << " rays do not meet the half ball where it is");
            BOOST_CHECK_MESSAGE(nothingThere == 0, nothingThere << " rays meet a surface where there is none");
        }
    }
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceAtTheEndOfItsFunctions )
{
    // Half a tube around the z axis. Two of its functions end where the range of u and v does, and are not a number beyond that. The surface goes right to its edges, and has a direction there.
    typedef const std::vector<double> Uv;
    World world;
    Shape half(MakeParametricOf([](Uv& p) { return p[0]; }, [](Uv& p) { return std::sqrt(1.0 - p[0] * p[0]); }, [](Uv& p) { return std::asin(p[1]); },
                                Vector2d(-1.0, -1.0), Vector2d(1.0, 1.0), Vector3d(-1.7), Vector3d(1.7), 0.01, 10.0));
    int seen = 0, wrong = 0;
    for (double angle = 0.01; angle < M_PI; angle += 0.02)
    {
        for (double z = -1.56; z < 1.57; z += 0.06)
        {
            const Vector3d normal(std::cos(angle), std::sin(angle), 0.0);
            TraceTicket ticket(5, 0.0);
            Ray ray(ticket, normal * 3.0 + Vector3d(0.0, 0.0, z), -normal);
            IStack found(world.thread->stackPool);
            half->All_Intersections(ray, found, world.thread.get());
            if (found->size() > 0)
            {
                Vector3d result;
                half->Normal(result, &found->top(), world.thread.get());
                seen++;
                wrong += !(std::fabs(dot(result, normal)) > 0.99); // (a parametric surface has no inside, so its normal may point either way)
                while (found->size() > 0)
                    found->pop();
            }
        }
    }
    BOOST_CHECK_GT(seen, 7500);
    BOOST_CHECK_MESSAGE(wrong == 0, wrong << " of " << seen << " points have a normal that is wrong, or none at all");
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceOfSteepFunctions )
{
    // The steeper the functions, the larger the smallest patches of the surface that the search looks at, and the farther away
    // from its start it takes what it finds for the surface that the ray starts on. The opposite wall must not be taken for that.
    for (double scale : { 1.0, 0.02, 20.0 })
    {
        for (double steepness : { 5.0, 20.0 })
        {
            World world;
            Shape shape(MakeParametric(1.5, 0.001, steepness, steepness));
            TRANSFORM transform;
            Compute_Scaling_Transform(&transform, Vector3d(scale));
            Scale_Object(shape.get(), Vector3d(scale), &transform);

            int passed = 0;
            for (int i = 0; i < 100; i++)
            {
                const double u = 0.3 + 0.0548 * i, slant = 0.008 * i; // up to 45 degrees
                const Vector3d normal(std::cos(u), std::sin(u), 0.0), along(-std::sin(u), std::cos(u), 0.0);
                const Vector3d inwards = along * std::sin(slant) - normal * std::cos(slant);
                if (FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*shape, normal * scale, inwards, *world.thread)) == HUGE_VAL)
                    passed++;
            }
            BOOST_CHECK_MESSAGE(passed == 0, passed << " of 100 rays from one wall pass through the opposite one, scaled by " << scale << ", steepness " << steepness);
        }
    }
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceClippedOrInCSG )
{
    for (double ballRadius : { 0.0, 1.8 })
    {
        BOOST_TEST_CONTEXT("contained by a " << (ballRadius > 0.0 ? "sphere" : "box"))
        {
            // If a wall is clipped away, the one behind it has to be found.
            World world;
            Shape tube(MakeParametric(ballRadius, 0.001));
            Plane *plane = new Plane(); // of the tube, it leaves the half with x > 0.1
            plane->Normal_Vector = Vector3d(-1.0, 0.0, 0.0);
            plane->Distance = 0.1;
            tube->Clip.push_back(plane);
            for (double y : { -0.9, -0.5, 0.0, 0.3, 0.7 })
            {
                const double halfway = std::sqrt(1.0 - y * y);
                const std::vector<double> behind = ReportedDepths(*tube, Vector3d(-3.0, y, 0.2), Vector3d(1.0, 0.0, 0.0), *world.thread);
                const std::vector<double> front = ReportedDepths(*tube, Vector3d(3.0, y, 0.2), Vector3d(-1.0, 0.0, 0.0), *world.thread);
                BOOST_CHECK_MESSAGE(std::fabs(FirstBeyond(SMALL_TOLERANCE, behind) - (3.0 + halfway)) < 0.01,
                                    "at y = " << y << ", expected at " << 3.0 + halfway << ", behind the wall that is clipped away, reported:" << List(behind));
                BOOST_CHECK_MESSAGE(std::fabs(FirstBeyond(SMALL_TOLERANCE, front) - (3.0 - halfway)) < 0.01,
                                    "at y = " << y << ", expected at " << 3.0 - halfway << ", in front of what is clipped away, reported:" << List(front));
            }

            // As part of a CSG object it must report every wall, because another part may take the nearest ones away; and each of them
            // once, or the inside and outside of a merge or an intersection would be mixed up.
            Shape spiral(MakeSpiral(ballRadius));
            spiral->Type |= IS_CHILD_OBJECT;
            int wrong = 0;
            std::string example;
            for (int i = 0; i < 100; i++)
            {
                const double angle = 0.0628 * i, fromAxis = 0.9 * std::sin(0.77 * i);
                const Vector3d forwards(std::cos(angle), std::sin(angle), 0.0), sideways(-std::sin(angle), std::cos(angle), 0.0);

                // where the ray crosses the sheet, by the sheet's own formula
                auto beside = [&](double a) { return SpiralRadius(a) * std::sin(a - angle) - fromAxis; };
                std::vector<double> expected;
                bool touches = (std::fabs(beside(0.0)) < 0.02) || (std::fabs(beside(8.0 * M_PI)) < 0.02); // meets an end of the sheet
                const double step = 1e-3;
                for (double a = step; a + step < 8.0 * M_PI; a += step)
                {
                    const double before = beside(a - step), here = beside(a), after = beside(a + step);
                    if ((here < 0.0) != (after < 0.0))
                        expected.push_back(3.0 + SpiralRadius(a) * std::cos(a - angle));
                    if ((here - before) * (after - here) <= 0.0)
                        touches = touches || (std::fabs(here) < 0.02); // runs along the sheet for a while, or just misses it
                }
                if (touches)
                    continue;
                std::sort(expected.begin(), expected.end());

                const Vector3d origin = sideways * fromAxis - forwards * 3.0 + Vector3d(0.0, 0.0, 0.2);
                const std::vector<double> found = ReportedDepths(*spiral, origin, forwards, *world.thread);
                bool right = (found.size() == expected.size());
                for (size_t k = 0; right && k < found.size(); k++)
                    right = (std::fabs(found[k] - expected[k]) < 0.02);
                if (!right)
                {
                    wrong++;
                    example = "expected:" + List(expected) + ", reported:" + List(found);
                }
            }
            BOOST_CHECK_MESSAGE(wrong == 0, wrong << " of 100 rays do not meet each wall once, the last of them " << example);
        }
    }
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceReflectingRays )
{
    // The surface is round, so a ray that it reflects must not meet it again.
    struct { double ballRadius, scale, steepness; } const cases[] =
    {
        { 0.0, 1.0, 1.0 }, { 0.0, 0.02, 1.0 }, { 0.0, 1.0, 20.0 },
        { 1.5, 1.0, 1.0 }, { 1.5, 0.02, 1.0 }, { 1.5, 1.0, 20.0 }
    };
    for (const auto& c : cases)
    {
        World world;
        Shape shape(MakeParametric(c.ballRadius, 0.001, c.steepness, c.steepness));
        TRANSFORM transform;
        Compute_Scaling_Transform(&transform, Vector3d(c.scale));
        Scale_Object(shape.get(), Vector3d(c.scale), &transform);

        int metAgain = 0;
        for (int i = 0; i < 400; i++)
        {
            const double u = 0.3 + 0.0137 * i, v = -0.6 + 0.003 * i, slant = 1.3 * i / 400; // up to 75 degrees
            const Vector3d normal(std::cos(u), std::sin(u), 0.0), along(-0.96 * std::sin(u), 0.96 * std::cos(u), 0.28);
            const Vector3d inwards = along * std::sin(slant) - normal * std::cos(slant);
            const Vector3d outwards = along * std::sin(slant) + normal * std::cos(slant);
            const Vector3d eye = Vector3d(std::cos(u), std::sin(u), v) * c.scale - inwards * (0.5 * c.scale);
            const double seen = FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*shape, eye, inwards, *world.thread));
            if (FirstBeyond(MIN_ISECT_DEPTH, ReportedDepths(*shape, eye + inwards * seen, outwards, *world.thread)) < HUGE_VAL)
                metAgain++;
        }
        BOOST_TEST_CONTEXT("contained by a " << (c.ballRadius > 0.0 ? "sphere" : "box") << ", scaled by " << c.scale << ", steepness " << c.steepness)
            BOOST_CHECK_MESSAGE(metAgain == 0, metAgain << " of 400 reflected rays meet the surface again");
    }
}

BOOST_AUTO_TEST_CASE( ParametricSurfaceLeftByRays )
{
    // The rays start on the surface and leave it at a small angle, so there is nothing to find. In the smaller sphere they also
    // leave the container soon.
    for (double ballRadius : { 0.0, 1.002, 1.5 })
    {
        for (double scale : { 1.0, 0.02, 20.0 })
        {
            for (double steepness : { 1.0, 20.0 })
            {
                World world;
                Shape shape(MakeParametric(ballRadius, 0.001, steepness, steepness));
                TRANSFORM transform;
                Compute_Scaling_Transform(&transform, Vector3d(scale));
                Scale_Object(shape.get(), Vector3d(scale), &transform);

                int metAgain = 0;
                for (int i = 0; i < 400; i++)
                {
                    const double u = 0.3 + 0.0137 * i, angle = 0.02 + 0.0007 * i;
                    const Vector3d normal(std::cos(u), std::sin(u), 0.0), along(-std::sin(u), std::cos(u), 0.0);
                    const Vector3d leaving = along * std::cos(angle) + normal * std::sin(angle);
                    if (FirstBeyond(SMALL_TOLERANCE, ReportedDepths(*shape, normal * scale, leaving, *world.thread)) < HUGE_VAL)
                        metAgain++;
                }
                BOOST_TEST_CONTEXT("contained by a sphere of radius " << ballRadius << " (0 for a box), scaled by " << scale << ", steepness " << steepness)
                    BOOST_CHECK_MESSAGE(metAgain <= 4, metAgain << " of 400 rays that leave the surface meet it again");
            }
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

//******************************************************************************
// Shapes in a CSG object
//******************************************************************************

BOOST_AUTO_TEST_SUITE( TexturesOfTriangles )

    BOOST_AUTO_TEST_CASE( SharesOfTheCorners )
    {
        // How much of the texture of each corner is seen at a point: 1 at the corner itself, 0 on the opposite side.
        const auto check = [](const Vector3d& a, const Vector3d& b, const Vector3d& c, double tolerance) {
            const double shares[][3] = { { 0.1, 0.3, 0.6 }, { 0.6, 0.1, 0.3 }, { 0.3, 0.6, 0.1 }, { 0.98, 0.01, 0.01 }, { 0.01, 0.01, 0.98 }, { 1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0 } };
            for (const auto& share : shares)
            {
                const Vector3d point = a * share[0] + b * share[1] + c * share[2];
                BOOST_CHECK_SMALL(1.0 - SmoothTriangle::Calculate_Smooth_T(point, a, b, c) - share[0], tolerance);
                BOOST_CHECK_SMALL(1.0 - SmoothTriangle::Calculate_Smooth_T(point, b, c, a) - share[1], tolerance);
                BOOST_CHECK_SMALL(1.0 - SmoothTriangle::Calculate_Smooth_T(point, c, a, b) - share[2], tolerance);
            } };

        const Vector3d axes[] = { Vector3d(1.0, 0.0, 0.0), Vector3d(0.0, 1.0, 0.0), Vector3d(0.0, 0.0, 1.0), Vector3d(0.6, 0.8, 0.0), Vector3d(2.0, -1.0, 2.0) / 3.0 };
        for (const Vector3d& along : axes)
            for (const Vector3d& across : { cross(along, Vector3d(0.3, 0.1, 0.9)).normalized(), cross(along, Vector3d(0.1, 0.9, 0.3)).normalized() })
                for (double length : { 1.0e-6, 1.0, 20000.0, 1.0e7 })
                    for (double narrow : { 1.0, 1.0e-3, 1.0e-5, 5.0e-8, 1.0e-9 })
                        BOOST_TEST_CONTEXT("along <" << along[X] << ", " << along[Y] << ", " << along[Z] << ">, " << length << " long, height " << narrow << " of that")
                        {
                            const Vector3d height = across * (length * narrow);
                            check(Vector3d(0.0, 0.0, 0.0), along * (0.5 * length) + height, along * length + height, 1.0e-6);
                            check(Vector3d(0.0, 0.0, 0.0), along * (0.5 * length) + height, along * length, 1.0e-6);
                        }

        // A triangle without any area has no shares that make sense, but gives numbers.
        const Vector3d a(0.0, 0.0, 0.0), b(1.0, 1.0, 0.0), c(3.0, 3.0, 0.0);
        BOOST_CHECK_EQUAL(SmoothTriangle::Calculate_Smooth_T(Vector3d(2.0, 2.0, 0.0), a, b, c), 0.0);
        BOOST_CHECK_EQUAL(SmoothTriangle::Calculate_Smooth_T(a, a, a, a), 0.0);
    }

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE( InCSG )

BOOST_AUTO_TEST_CASE( MeshInAClippedUnion )
{
    // The union keeps what is beyond x = 1, so the first wall of the mesh is cut away and the second is what the ray meets.
    for (bool insideVector : { false, true })
    {
        World world;
        Shape mesh(MakeMesh(insideVector));
        CSGUnion *csg = new CSGUnion();
        Shape shape(csg);
        Plane *clip = new Plane();
        clip->Normal_Vector = Vector3d(-1.0, 0.0, 0.0);
        clip->Distance = 1.0;
        csg->Clip.push_back(clip);
        mesh->Type |= IS_CHILD_OBJECT;
        csg->children.push_back(mesh.release());

        BOOST_TEST_CONTEXT((insideVector ? "with" : "without") << " an inside vector")
        {
            for (const Vector3d& direction : { Vector3d(1.0, 0.0, 0.0), Vector3d(1.0, 0.1, -0.1).normalized() })
            {
                const std::vector<double> depths = ReportedDepths(*shape, Vector3d(-1.0, 0.37, 0.61), direction, *world.thread);
                BOOST_REQUIRE_MESSAGE(depths.size() == 1, "reported:" << List(depths));
                BOOST_CHECK_SMALL(depths[0] - 3.0 / direction.x(), 1e-6);
            }
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

//******************************************************************************
// Shapes far away
//******************************************************************************

/// A limit for the distance must not depend on how a shape was made: large and then scaled down, or small and scaled up.
BOOST_AUTO_TEST_SUITE( FarAway )

/// How many surfaces a scene's `trace` finds in front of and behind the middle of a shape that is 2 units large, seen from the given distance.
/// The shape is written as `shape { ... }` in units of `S`, scaled by `1/S` and then by `Size`.
std::string SeenFrom(const std::string& shape, double made, double size, double distance)
{
    std::ostringstream scene;
    scene << "#declare S = " << made << "; #declare Size = " << size << "; #declare From = " << distance << " * Size;\n"
          << "#declare O = object { " << shape << " scale Size / S }\n"
          << "#declare N = <0, 0, 0>; #declare A = trace(O, <0.1, 0.2, 0> * Size - From * z, z, N);\n"
          << "#debug #if (vlength(N) = 0) \"nothing\" #else str(A.z / Size + 0.0001, 0, 2) #end";
    return pov_tests::Debug(scene.str());
}

BOOST_AUTO_TEST_CASE( LargeEllipsoid )
{
    const std::string ellipsoid = "sphere { 0, S scale <1, 0.99, 1> }";
    for (double made : { 1.0, 100000.0 })
        for (double size : { 1.0, 1000.0, 1000000.0 })
            for (double distance : { 5.0, 25.0, 2000.0 })
                BOOST_TEST_CONTEXT("made " << made << " units large, scaled to " << size << ", seen from " << distance << " times its size")
                    BOOST_CHECK_EQUAL(SeenFrom(ellipsoid, made, size, distance), "-0.97");
}

BOOST_AUTO_TEST_CASE( ThinCylindersAndCones )
{
    // In the space in which it is looked for, a cylinder is 1 unit long, however thin it is in the scene.
    for (const char *shape : { "cylinder { 0, S * T * z, S }", "cone { 0, S, S * T * z, 0.9 * S }", "cylinder { 0, S * T * z, S open }" })
        for (double thickness : { 1.0, 0.001, 0.00001 })
            for (double distance : { 5.0, 150.0, 1000.0, 100000.0 })
            {
                std::ostringstream s;
                s << "union { #declare T = " << thickness << "; " << shape << " sphere { 100 * S * x, S } }";
                BOOST_TEST_CONTEXT(shape << " with T = " << thickness << ", seen from " << distance)
                    BOOST_CHECK_EQUAL(SeenFrom(s.str(), 1.0, 1.0, distance), (std::string(shape).find("open") == std::string::npos) ? "0.00" : "nothing");
            }

    // Large ones have been seen from more than ten million units away before, and still have to.
    for (double size : { 1000.0, 1000000.0 })
    {
        BOOST_CHECK_EQUAL(SeenFrom("cylinder { -S * y, S * y, S }", 1.0, size, 25.0), "-0.99");
        BOOST_CHECK_EQUAL(SeenFrom("cone { -S * y, S, S * y, S / 2 }", 1.0, size, 25.0), "-0.69");
    }
}

BOOST_AUTO_TEST_CASE( ShapesMadeLarge )
{
    struct Row { const char *shape, *expected; };
    for (const Row& row : std::vector<Row>{
            { "mesh { triangle { <-S, -S, 0>, <S, -S, 0>, <0, S, 0> } }",                                               "0.00" },
            { "polygon { 5, <-S, -S>, <S, -S>, <S, S>, <-S, S>, <-S, -S> }",                                            "0.00" },
            { "prism { -S, S, 5, <-S, -S>, <S, -S>, <S, S>, <-S, S>, <-S, -S> rotate 90 * x }",                         "-1.00" },
            { "prism { linear_sweep cubic_spline -S, S, 6, <-S, S>, <0, -S>, <S, S>, <-S, S>, <0, -S>, <S, S> rotate 90 * x }", "-1.00" },
            { "sphere { 0, S scale <1, 0.99, 1> }",                                                                     "-0.97" } })
    {
        for (double made : { 1.0, 1000.0, 10000.0, 1000000.0 })
            for (double distance : { 5.0, 900.0, 2000.0, 20000.0, 1000000.0 })
            {
                if (made * distance > 1.0e10)
                    continue; // a mesh has another limit at twice this distance in its own space
                BOOST_TEST_CONTEXT(row.shape << ", S = " << made << ", seen from " << distance)
                    BOOST_CHECK_EQUAL(SeenFrom(row.shape, made, 1.0, distance), row.expected);
            }
    }
    // Large ones have been seen from more than ten million units away before, and still have to. (A prism has not.)
    BOOST_CHECK_EQUAL(SeenFrom("mesh { triangle { <-S, -S, 0>, <S, -S, 0>, <0, S, 0> } }", 1.0, 1000000.0, 25.0), "0.00");
    BOOST_CHECK_EQUAL(SeenFrom("polygon { 5, <-S, -S>, <S, -S>, <S, S>, <-S, S>, <-S, -S> }", 1.0, 1000000.0, 25.0), "0.00");
}

BOOST_AUTO_TEST_CASE( OvusFromAfar )
{
    // The same rays, once from near by and once from afar, have to hit the same places.
    for (const char *ovus : { "ovus { S, 0.5 * S }", "ovus { S, 0.5 * S sturm }", "ovus { 0.6 * S, S }", "ovus { 0.4 * S, S }" })
        for (double made : { 1.0, 100.0 })
            for (double distance : { 100.0, 3000.0, 10000.0, 100000.0 })
            {
                std::ostringstream scene;
                scene << "#declare S = " << made << "; #declare O = object { " << ovus << " scale 1/S } #declare R = seed(1);\n"
                      << "#declare Hit = 0; #declare Lost = 0; #declare Wrong = 0;\n"
                      << "#for (I, 1, 2000)\n"
                      << "  #declare A = <rand(R) * 360, rand(R) * 360, 0>; #declare P = vrotate(<rand(R) * 2.4 - 1.2, rand(R) * 2.4 - 1.2, 0>, A) + 0.4 * y;\n"
                      << "  #declare N = <0, 0, 0>; #declare Near = trace(O, P - 3 * vrotate(z, A), vrotate(z, A), N); #declare M = <0, 0, 0>;\n"
                      << "  #declare Far = trace(O, P - " << distance << " * vrotate(z, A), vrotate(z, A), M);\n"
                      << "  #if (vlength(N) > 0 & abs(vdot(N, vrotate(z, A))) > 0.01) #declare Hit = Hit + 1;\n"
                      << "    #if (vlength(M) = 0) #declare Lost = Lost + 1; #else #if (vlength(Near - Far) > 0.0001) #declare Wrong = Wrong + 1; #end #end\n"
                      << "  #end\n"
                      << "#end\n"
                      << "#debug concat(#if (Hit > 800) \"many hit, \" #else \"few hit, \" #end, str(Lost, 0, 0), \" lost, \", str(Wrong, 0, 0), \" wrong\")";
                BOOST_TEST_CONTEXT(ovus << ", S = " << made << ", seen from " << distance)
                    BOOST_CHECK_EQUAL(pov_tests::Debug(scene.str()), "many hit, 0 lost, 0 wrong");
            }
}

BOOST_AUTO_TEST_SUITE_END()

//******************************************************************************
// Sphere sweeps
//******************************************************************************

/// A ray can meet a part of a sphere sweep, and the whole of it, much more often than twice.
BOOST_AUTO_TEST_SUITE( SphereSweeps )

BOOST_AUTO_TEST_CASE( CurveThatFoldsBack )
{
    // One segment that runs to and fro, so that a ray can meet it in up to 22 places.
    const std::string sweep = "#declare O = sphere_sweep { b_spline 4, <9, -1, 0>, 1, <-3, 0, 0>, 1, <3, 0, 0>, 1, <-9, 1, 0>, 1 }\n";

    BOOST_CHECK_EQUAL(pov_tests::Debug(sweep +
        "#declare From = <0.06, 0.51, -10>; #declare D = vnormalize(<0.00009, 0.00008, 1>); #declare N = <0, 0, 0>; #declare A = trace(O, From, D, N);\n"
        "#debug concat(str(vlength(A - From), 0, 4), \" \", str(inside(O, From + 9.062 * D), 0, 0), \" \", str(inside(O, From + 9.064 * D), 0, 0))"), "9.0630 0 1");

    // What `trace` finds first has to be where `inside`, which works in another way, sees the surface.
    // (Not for rays as the one above, that are nearly at right angles to the whole curve: a few of them find another place. See GitHub issue 147.)
    BOOST_CHECK_EQUAL(pov_tests::Debug(sweep +
        "#declare R = seed(1); #declare Hit = 0; #declare Missed = 0; #declare Wrong = 0;\n"
        "#for (I, 1, 400)\n"
        "  #declare From = <rand(R) * 2 - 1, rand(R) * 1.8 - 0.9, -3>; #declare D = vnormalize(<rand(R) * 0.3, rand(R) * 0.3, 1>);\n"
        "  #declare N = <0, 0, 0>; #declare A = trace(O, From, D, N); #declare T = 0;\n"
        "  #while (T < 3 & !inside(O, From + T * D)) #declare T = T + 0.01; #end\n"
        "  #if (T < 3) #declare Hit = Hit + 1;\n"
        "    #if (vlength(N) = 0) #declare Missed = Missed + 1; #else #if (abs(vlength(A - From) - T + 0.005) > 0.0051) #declare Wrong = Wrong + 1; #end #end\n"
        "  #end\n"
        "#end\n"
        "#debug concat(#if (Hit > 200) \"many hit, \" #else \"few hit, \" #end, str(Missed, 0, 0), \" missed, \", str(Wrong, 0, 0), \" wrong\")"),
        "many hit, 0 missed, 0 wrong");
}

BOOST_AUTO_TEST_CASE( LongChain )
{
    // A ray along a chain, which leaves it and comes in again at each of its thin places, one more than it has links.
    for (int links : { 1, 10, 40, 200 })
        for (int direction : { 1, -1 })
        {
            std::ostringstream scene;
            scene << "#declare Links = " << links << "; #declare D = " << direction << " * z;\n"
                  << "#declare O = sphere_sweep { cubic_spline 3 * Links + 4, #for (I, 0, 3 * Links + 3) <0, 0, 5 * I>, (mod(I, 3) = 0 ? 2 : 1) #end }\n"
                  << "#declare From = <0.94, 0, (D.z > 0 ? -10 : 15 * Links + 40)>; #declare N = <0, 0, 0>; #declare A = trace(O, From, D, N); #declare Count = 0;\n"
                  << "#while (vlength(N) > 0) #declare Count = Count + 1; #declare From = A + 0.001 * D; #declare N = <0, 0, 0>; #declare A = trace(O, From, D, N); #end\n"
                  << "#debug str(Count, 0, 0)";
            BOOST_TEST_CONTEXT(links << " links, " << (direction > 0 ? "from the first" : "from the last"))
                BOOST_CHECK_EQUAL(pov_tests::Debug(scene.str()), std::to_string(2 * (links + 1) + 2));
        }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
