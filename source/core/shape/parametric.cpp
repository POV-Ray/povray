//******************************************************************************
///
/// @file core/shape/parametric.cpp
///
/// Implementation of the parametric geometric primitive.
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
#include "core/shape/parametric.h"

// C++ variants of C standard header files
//  (none at the moment)

// C++ standard header files
#include <algorithm>
#include <array>

// POV-Ray header files (base module)
#include "base/mathutil.h"

// POV-Ray header files (core module)
#include "core/math/matrix.h"
#include "core/render/ray.h"
#include "core/scene/tracethreaddata.h"
#include "core/support/statistics.h"

// this must be the last file included
#include "base/povdebug.h"

namespace pov
{

using std::min;
using std::max;

/*****************************************************************************
 * Local preprocessor defines
 ******************************************************************************/

const int Max_intNumber = 10000000;
#define close(x, y) (fabs(x-y) < EPSILON ? 1 : 0)

const int INDEX_U = 0;
const int INDEX_V = 1;

const int OK_X     =   1;
const int OK_Y     =   2;
const int OK_Z     =   4;
const int OK_R     =   8;
const int OK_S     =  16;
const int OK_T     =  32;
const int OK_U     =  64;
const int OK_V     = 128;

/// If a patch of the surface is divided and the one beside it isn't, there may be a gap between the triangles that stand for them. So a
/// ray that passes a triangle at less than this part of its sides crosses it as well.
const DBL TRIANGLE_TOLERANCE = 0.01;


/*****************************************************************************
 *
 * FUNCTION
 *
 *   All_Parametric_Intersections
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

bool Parametric::All_Intersections(const Ray& ray, IStack& Depth_Stack, TraceThreadData *Thread)
{
    Vector3d P, D, IPoint;
    Vector2d uv;
    DBL Depth1, Depth2, TResult;
    int Side1, Side2;
    bool Found = false;

    Thread->Stats()[Ray_Par_Bound_Tests]++;

    if (!container->Intersect(ray, Trans, Depth1, Depth2, Side1, Side2))
        return false;

    Thread->Stats()[Ray_Par_Bound_Tests_Succeeded]++;
    Thread->Stats()[Ray_Parametric_Tests]++;

    if (Trans != nullptr)
    {
        MInvTransPoint(P, ray.Origin, Trans);
        MInvTransDirection(D, ray.Direction, Trans);
    }
    else
    {
        P = ray.Origin;
        D = ray.Direction;
    }

    // The ray may start inside the container. (A box then reports the same depth twice, and a sphere one behind the start.)
    if ((Depth1 == Depth2) || (Depth1 < 0.0))
        Depth1 = 0.0;

    // The surface may lie in a face of its container, and must not get lost there because of a rounding error.
    Depth1 -= 0.01 * accuracy;
    Depth2 += 0.01 * accuracy;

    TResult = Find_Nearest(P, D, Depth1, Depth2, 0.0, uv, Thread);

    if (TResult < Depth2)
        Thread->Stats()[Ray_Parametric_Tests_Succeeded]++;

    while (TResult < Depth2)
    {
        IPoint = ray.Direction * TResult;
        IPoint += ray.Origin;

        const bool Visible = (Clip.empty() || Point_In_Clip(IPoint, Clip, Thread));
        if (Visible)
        {
            /*
              compute_param_normal( Par, UResult, VResult , &N);
              push_normal_entry( TResult ,IPoint, N, reinterpret_cast<ObjectPtr>(Object), Depth_Stack);
            */
            Depth_Stack->push(Intersection(TResult, IPoint, uv, this));

            Found = true;
        }

        if (Visible && CanStopAt(TResult))
            break;

        // The next one is needed as well if this one is clipped away, or if the surface is part of a CSG object. And the caller may
        // ignore an intersection this close to the start of the ray.
        TResult = Find_Nearest(P, D, TResult, Depth2, TResult, uv, Thread);
    }

    return Found;
}


/// Where a ray crosses a triangle.
///
/// @param[in]  P, D            Ray.
/// @param[in]  Corner          One of the corners of the triangle.
/// @param[in]  Side1, Side2    The sides that start there.
/// @param[out] Part1, Part2    The point where the ray crosses it, as parts of the two sides.
/// @param[out] Depth           Depth of that point.
/// @return                     Whether the ray crosses it: never if it has no area, nor if one of its corners is not a number.
///
static bool Cross_Triangle(const Vector3d& P, const Vector3d& D, const Vector3d& Corner, const Vector3d& Side1, const Vector3d& Side2,
                           DBL& Part1, DBL& Part2, DBL& Depth)
{
    const Vector3d From = P - Corner;
    const Vector3d Q = cross(D, Side2);
    const DBL Volume = dot(Side1, Q);
    if (Volume == 0.0)
        return false;

    Part1 = dot(From, Q) / Volume;
    Part2 = dot(D, cross(From, Side1)) / Volume;
    if (!((Part1 >= -TRIANGLE_TOLERANCE) && (Part2 >= -TRIANGLE_TOLERANCE) && (Part1 + Part2 <= 1.0 + TRIANGLE_TOLERANCE)))
        return false;

    // Taken from the point in the triangle, it can't be far off, no matter how thin the triangle is.
    const Vector3d Point = Part1 * Side1 + Part2 * Side2 - From;
    Depth = dot(Point, D) / D.lengthSqr();

    // At a pole, one side of the triangle has no length, but for rounding errors. The point is then anywhere, and not on the ray.
    return ((Point - Depth * D).lengthSqr() <= Sqr(TRIANGLE_TOLERANCE) * max(Side1.lengthSqr(), Side2.lengthSqr()));
}


/// Whether a ray starts on the surface in the place of a triangle that it crosses, and not only near it.
///
/// @param[in]  fn0, fn1, fn2   Functions of the surface.
/// @param[in]  low, high       Patch that the triangle belongs to.
/// @param[in]  along           Parameter that changes along the first side of the triangle.
/// @param[in]  Corner          Corner that the triangle and the patch have in common.
/// @param[in]  Side, Across    The sides that start there. The second one goes across the patch.
/// @param[in]  Way             From where the ray starts, or has met the surface before, to where it crosses the triangle.
///
bool Parametric::Starts_On_Triangle(GenericScalarFunctionInstance& fn0, GenericScalarFunctionInstance& fn1, GenericScalarFunctionInstance& fn2,
                                    const Vector2d& low, const Vector2d& high, int along,
                                    const Vector3d& Corner, const Vector3d& Side, const Vector3d& Across, const Vector3d& Way) const
{
    // (All distances from the plane of the triangle are multiplied by the length of this normal.)
    const Vector3d Normal = cross(Side, Across);
    const DBL Distance = fabs(dot(Way, Normal));

    // The ray that has found this point may have had larger patches, above all if it went along an axis. So the point can be off the surface
    // by the accuracy, which is a length in the space of the scene. And a ray may meet the surface beside a triangle, at a corner by almost
    // three times the tolerance.
    Vector3d SceneNormal = Normal;
    if (Trans != nullptr)
        MTransNormal(SceneNormal, Normal, Trans);
    const DBL Inexact = accuracy * SceneNormal.length() +
                        3.0 * TRIANGLE_TOLERANCE * sqrt(max(Side.lengthSqr(), Across.lengthSqr())) * Normal.length();
    if (Distance <= Inexact)
        return true;

    // A curved surface bulges from the triangle, by the most halfway along one of its sides. Near its edge, the next triangle is up to four
    // times as far from the plane of this one, or up to six times if it is twice as long.
    const int other = (along == U ? V : U);
    for (int side = 0; side < 3; side++)
    {
        Vector2d Halfway;
        Halfway[along] = (side == 2 ? high[along] : (low[along] + high[along]) / 2.0);
        Halfway[other] = (side == 0 ? low[other] : (low[other] + high[other]) / 2.0);
        const Vector3d Point(fn0.Evaluate(Halfway), fn1.Evaluate(Halfway), fn2.Evaluate(Halfway));
        if (!(Distance > Inexact + 6.0 * fabs(dot(Point - Corner, Normal)))) // (true as well if the point is not a number)
            return true;
    }
    return false;
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Find_Nearest
 *
 * INPUT
 *
 *   P, D           - Ray in the space of the parametric surface
 *   Depth1, Depth2 - Part of the ray to look at
 *   Wall           - Depth at which the ray starts, or has met the surface before
 *
 * OUTPUT
 *
 *   uv             - Parameters of the point found
 *
 * RETURNS
 *
 *   DBL - Depth of the nearest intersection beyond Depth1 and Wall, or HUGE_VAL if there is none
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   Divides the surface into smaller and smaller patches, and drops those that
 *   the ray can't meet. A patch that is smaller than the accuracy (either in u
 *   and v, or along the ray) counts as two triangles between its corners.
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

DBL Parametric::Find_Nearest(const Vector3d& P, const Vector3d& D, DBL Depth1, DBL Depth2, DBL Wall, Vector2d& uv, TraceThreadData *Thread) const
{
    Vector2d low_vect, hi_vect;
    DBL XRayMin, XRayMax, YRayMin, YRayMax, ZRayMin, ZRayMax, TLen;
    DBL temp, Len, TResult = HUGE_VAL;
    DBL low, hi;
    int MaxPrecompX, MaxPrecompY, MaxPrecompZ;
    int split, i = 0;
    int parX, parY;
    DBL Intervals_Low[2][32];
    DBL Intervals_Hi[2][32];
    int SectorNum[32];
    PatchValues Value[3][32];

    GenericScalarFunctionInstance fn0(Function[0], Thread);
    GenericScalarFunctionInstance fn1(Function[1], Thread);
    GenericScalarFunctionInstance fn2(Function[2], Thread);

    Intervals_Low[INDEX_U][0] = umin;
    Intervals_Hi[INDEX_U][0] = umax;

    Intervals_Low[INDEX_V][0] = vmin;
    Intervals_Hi[INDEX_V][0] = vmax;
    /* Fri 09-27-1996 0. */
    SectorNum[0] = 1;

    MaxPrecompX = MaxPrecompY = MaxPrecompZ = 0;
    if (PData != nullptr)
    {
        if (((PData->flags) & OK_X) != 0)
            MaxPrecompX = 1 << (PData->depth);
        if (((PData->flags) & OK_Y) != 0)
            MaxPrecompY = 1 << (PData->depth);
        if (((PData->flags) & OK_Z) != 0)
            MaxPrecompZ = 1 << (PData->depth);
    }
    /* 0 */
    while (i >= 0)
    {
        low_vect[U] = Intervals_Low[INDEX_U][i];
        hi_vect[U] = Intervals_Hi[INDEX_U][i];
        Len = hi_vect[U] - low_vect[U];
        split = INDEX_U;

        low_vect[V] = Intervals_Low[INDEX_V][i];
        hi_vect[V] = Intervals_Hi[INDEX_V][i];
        temp = hi_vect[V] - low_vect[V];
        if (temp > Len)
        {
            Len = temp;
            split = INDEX_V;
        }
        parX = parY = 0;
        TLen = 0;

        /* X */
        if (SectorNum[i] < MaxPrecompX)
        {
            low = PData->Low[0][SectorNum[i]];
            hi = PData->Hi[0][SectorNum[i]];
        }
        else
            Evaluate_Function_Interval_UV(fn0, low_vect, hi_vect, max_gradient, Value[X][i], low, hi);
        /* fabs(D[X] *(T2-T1)) is not OK with new method */

        if (close(D[X], 0))
        {
            parX = 1;
            if ((hi < P[X]) || (low > P[X]))
            {
                i--;
                continue;
            }
        }
        else
        {
            XRayMin = (hi - P[X]) / D[X];
            XRayMax = (low - P[X]) / D[X];
            if (XRayMin > XRayMax)
            {
                temp = XRayMin;
                XRayMin = XRayMax;
                XRayMax = temp;
            }

            if ((XRayMin > Depth2) || (XRayMax < Depth1))
            {
                i--;
                continue;
            }

            if (XRayMin > TResult)
            {
                i--;
                continue;
            }

            TLen = XRayMax - XRayMin;
        }

        /* Y */
        if (SectorNum[i] < MaxPrecompY)
        {
            low = PData->Low[1][SectorNum[i]];
            hi = PData->Hi[1][SectorNum[i]];
        }
        else
            Evaluate_Function_Interval_UV(fn1, low_vect, hi_vect, max_gradient, Value[Y][i], low, hi);

        if (close(D[Y], 0))
        {
            parY = 1;
            if ((hi < P[Y]) || (low > P[Y]))
            {
                i--;
                continue;
            }
        }
        else
        {
            YRayMin = (hi - P[Y]) / D[Y];
            YRayMax = (low - P[Y]) / D[Y];
            if (YRayMin > YRayMax)
            {
                temp = YRayMin;
                YRayMin = YRayMax;
                YRayMax = temp;
            }
            if ((YRayMin > Depth2) || (YRayMax < Depth1))
            {
                i--;
                continue;
            }
            if (YRayMin > TResult)
            {
                i--;
                continue;
            }
            if (parX == 0)
            {
                if ((YRayMin > XRayMax) || (YRayMax < XRayMin))
                {
                    i--;
                    continue;
                }
            }
            if ((temp = YRayMax - YRayMin) > TLen)
                TLen = temp;
        }

        /* Z */
        if ((SectorNum[i] < MaxPrecompZ) && (0 < SectorNum[i]))
        {
            low = PData->Low[2][SectorNum[i]];
            hi = PData->Hi[2][SectorNum[i]];
        }
        else
            Evaluate_Function_Interval_UV(fn2, low_vect, hi_vect, max_gradient, Value[Z][i], low, hi);

        if (close(D[Z], 0))
        {
            if ((hi < P[Z]) || (low > P[Z]))
            {
                i--;
                continue;
            }
        }
        else
        {
            ZRayMin = (hi - P[Z]) / D[Z];
            ZRayMax = (low - P[Z]) / D[Z];
            if (ZRayMin > ZRayMax)
            {
                temp = ZRayMin;
                ZRayMin = ZRayMax;
                ZRayMax = temp;
            }
            if ((ZRayMin > Depth2) || (ZRayMax < Depth1))
            {
                i--;
                continue;
            }
            if (ZRayMin > TResult)
            {
                i--;
                continue;
            }
            if (parX == 0)
            {
                if ((ZRayMin > XRayMax) || (ZRayMax < XRayMin))
                {
                    i--;
                    continue;
                }
            }
            if (parY == 0)
            {
                if ((ZRayMin > YRayMax) || (ZRayMax < YRayMin))
                {
                    i--;
                    continue;
                }
            }
            if ((temp = ZRayMax - ZRayMin) > TLen)
                TLen = temp;
        }

        if (Len > TLen)
            Len = TLen;
        // Treat the deepest level the interval stacks can hold as fine enough: a further split would write past
        // Intervals_Low/Hi and SectorNum (32 entries; a split writes entry i + 1).
        if ((Len < accuracy) || (i >= 31))
        {
            // (The values at the corners are still missing where the precomputed bounds have been used.)
            if (!Value[X][i].known)
                Evaluate_Function_Interval_UV(fn0, low_vect, hi_vect, max_gradient, Value[X][i], low, hi);
            if (!Value[Y][i].known)
                Evaluate_Function_Interval_UV(fn1, low_vect, hi_vect, max_gradient, Value[Y][i], low, hi);
            if (!Value[Z][i].known)
                Evaluate_Function_Interval_UV(fn2, low_vect, hi_vect, max_gradient, Value[Z][i], low, hi);

            const Vector3d Corner(Value[X][i].f_0_0, Value[Y][i].f_0_0, Value[Z][i].f_0_0);
            const Vector3d Side[2] = { Vector3d(Value[X][i].f_1_0, Value[Y][i].f_1_0, Value[Z][i].f_1_0) - Corner,
                                       Vector3d(Value[X][i].f_0_1, Value[Y][i].f_0_1, Value[Z][i].f_0_1) - Corner };
            const Vector3d Across = Vector3d(Value[X][i].f_1_1, Value[Y][i].f_1_1, Value[Z][i].f_1_1) - Corner;

            for (int along : { U, V }) // the triangle with a side along u, then the one with a side along v
            {
                DBL PartAlong, PartAcross, Depth;
                if (Cross_Triangle(P, D, Corner, Side[along], Across, PartAlong, PartAcross, Depth) &&
                    (Depth >= Depth1) && (Depth <= Depth2) && (Depth < TResult))
                {
                    // A ray that runs along a curved surface may cross the triangles in its place up to half their length farther on.
                    // So whatever is this close behind a wall that the ray starts on, or has met before, is that wall once more. But the ray
                    // may also start near the surface, not on it, or two walls may be this close together.
                    const DBL Length = sqrt(max(Side[along].lengthSqr(), Across.lengthSqr()) / D.lengthSqr());
                    if ((Depth > Wall + 0.5 * Length) ||
                        !Starts_On_Triangle(fn0, fn1, fn2, low_vect, hi_vect, along, Corner, Side[along], Across, (Depth - Wall) * D))
                    {
                        const int other = (along == U ? V : U);
                        TResult = Depth;
                        uv[along] = low_vect[along] + clip(PartAlong + PartAcross, 0.0, 1.0) * (hi_vect[along] - low_vect[along]);
                        uv[other] = low_vect[other] + clip(PartAcross, 0.0, 1.0) * (hi_vect[other] - low_vect[other]);
                    }
                }
            }
            i--;
        }
        else
        {
            /* 1 copy */
            if ((SectorNum[i] *= 2) >= Max_intNumber)
                SectorNum[i] = Max_intNumber;
            SectorNum[i + 1] = SectorNum[i];
            SectorNum[i]++;
            i++;
            Intervals_Low[INDEX_U][i] = low_vect[U];
            Intervals_Hi[INDEX_U][i] = hi_vect[U];

            Intervals_Low[INDEX_V][i] = low_vect[V];
            Intervals_Hi[INDEX_V][i] = hi_vect[V];

            /* 2 split */
            temp = (Intervals_Hi[split][i] + Intervals_Low[split][i]) / 2.0;
            Intervals_Hi[split][i] = temp;
            Intervals_Low[split][i - 1] = temp;
            Split_Patch_Values(fn0, split, temp, low_vect, hi_vect, Value[X][i - 1], Value[X][i]);
            Split_Patch_Values(fn1, split, temp, low_vect, hi_vect, Value[Y][i - 1], Value[Y][i]);
            Split_Patch_Values(fn2, split, temp, low_vect, hi_vect, Value[Z][i - 1], Value[Z][i]);
        }
    }

    return TResult;
}
/* 0 */


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Inside_Parametric
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

bool Parametric::Inside(const Vector3d&, TraceThreadData *Thread) const
{
    return false;
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Parametric_Normal
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

void Parametric::Normal(Vector3d& Result, Intersection *Inter, TraceThreadData *Thread) const
{
    Vector3d Along[2]; // from the point to those a little farther on in u and in v

    std::array<GenericScalarFunctionInstance,3> aFn = {
        GenericScalarFunctionInstance(Function[0], Thread),
        GenericScalarFunctionInstance(Function[1], Thread),
        GenericScalarFunctionInstance(Function[2], Thread)
    };

    const Vector3d Here(aFn[X].Evaluate(Inter->Iuv), aFn[Y].Evaluate(Inter->Iuv), aFn[Z].Evaluate(Inter->Iuv));

    for (int i : { U, V })
    {
        Vector2d uv_vect(Inter->Iuv);
        uv_vect[i] += accuracy;
        Along[i] = Vector3d(aFn[X].Evaluate(uv_vect), aFn[Y].Evaluate(uv_vect), aFn[Z].Evaluate(uv_vect)) - Here;

        // This close to its edge the surface may not go on that far: beyond it, a function such as sqrt(1-u*u) is not a number.
        // (Any of the three makes the sum one that isn't, either.) Then the other side of the point has to do.
        if (!IsFinite(Along[i][X] + Along[i][Y] + Along[i][Z]))
        {
            uv_vect[i] = Inter->Iuv[i] - accuracy;
            Along[i] = Here - Vector3d(aFn[X].Evaluate(uv_vect), aFn[Y].Evaluate(uv_vect), aFn[Z].Evaluate(uv_vect));
        }
    }

    Result = cross(Along[U], Along[V]);
    if (Trans != nullptr)
        MTransNormal(Result, Result, Trans);
    Result.normalize();
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Compute_Parametric_BBox
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

void Parametric::Compute_BBox()
{
    container->ComputeBBox(BBox);
    if (Trans != nullptr)
    {
        Recompute_BBox(&BBox, Trans);
    }
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Translate_Parametric
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

void Parametric::Translate(const Vector3d&, const TRANSFORM* tr)
{
    Transform(tr);
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Rotate_Parametric
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

void Parametric::Rotate(const Vector3d&, const TRANSFORM* tr)
{
    Transform(tr);
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Scale_Parametric
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

void Parametric::Scale(const Vector3d&, const TRANSFORM* tr)
{
    Transform(tr);
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Transform_Parametric
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

void Parametric::Transform(const TRANSFORM* tr)
{
    if (Trans == nullptr)
        Trans = Create_Transform();
    Compose_Transforms(Trans, tr);
    Compute_BBox();
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Copy_Parametric
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

ObjectPtr Parametric::Copy()
{
    Parametric *New = new Parametric();
    Destroy_Transform(New->Trans);
    *New = *this;

    New->Function[0] = Function[0]->Clone();
    New->Function[1] = Function[1]->Clone();
    New->Function[2] = Function[2]->Clone();
    New->Trans = Copy_Transform(Trans);
    New->PData = Copy_PrecompParVal();

    New->container = std::shared_ptr<ContainedByShape>(container->Copy());

    return (New);
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Destroy_Parametric
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

Parametric::~Parametric()
{
    delete Function[0];
    delete Function[1];
    delete Function[2];
    Destroy_PrecompParVal();
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Create_Parametric
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

Parametric::Parametric() : NonsolidObject(PARAMETRIC_OBJECT)
{
    container = std::shared_ptr<ContainedByShape>(new ContainedByBox());

    Make_BBox(BBox, -1.0, -1.0, -1.0, 2.0, 2.0, 2.0);

    Trans = Create_Transform();

    Function[0] = nullptr;
    Function[1] = nullptr;
    Function[2] = nullptr;
    accuracy = 0.001;
    max_gradient = 1;
    PData = nullptr;
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Parametric_UVCoord
 *
 * INPUT
 *
 *   As for all UVCoord methods object and interstcion structure
 *
 * OUTPUT
 *
 *   As for all UVCoord methods 2D vector with UV coordinates
 *
 * RETURNS
 *
 * AUTHOR
 *
 *   Wlodzimierz ABX Skiba
 *
 * DESCRIPTION
 *
 * CHANGES
 *
 *   -
 *
******************************************************************************/

void Parametric::UVCoord(Vector2d& Result, const Intersection *inter) const
{
    Result = inter->Iuv;
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Precomp_Par_Int
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

void Parametric::Precomp_Par_Int(int depth, DBL umin, DBL vmin, DBL umax, DBL vmax, GenericScalarFunctionInstance aFn[3])
{
    int j;

    if(depth >= PrecompLastDepth)
    {
        for(j = 0; j < 3; j++)
        {
            if(PData->flags & (1 << j))
            {
                Vector2d low,hi;
                PatchValues Value;

                low[U] = umin;
                hi[U] = umax;
                low[V] = vmin;
                hi[V] = vmax;

                Evaluate_Function_Interval_UV(aFn[j],
                                              low,
                                              hi,
                                              max_gradient,
                                              Value,
                                              PData->Low[j][depth],
                                              PData->Hi[j][depth]);
            }
        }
    }
    else                    /* split */
    {
        if(umax - umin < vmax - vmin)
        {
            Precomp_Par_Int(2 * depth, umin, vmin, umax, (vmin + vmax) / 2.0, aFn);
            Precomp_Par_Int(2 * depth + 1, umin, (vmin + vmax) / 2.0, umax, vmax, aFn);
        }
        else
        {
            Precomp_Par_Int(2 * depth, umin, vmin, (umin + umax) / 2.0, vmax, aFn);
            Precomp_Par_Int(2 * depth + 1, (umin + umax) / 2.0, vmin, umax, vmax, aFn);
        }
        for(j = 0; j < 3; j++)
        {
            if(PData->flags & (1 << j))
            {
                if(PData->Hi[j][2 * depth] > PData->Hi[j][2 * depth + 1])
                    PData->Hi[j][depth] = PData->Hi[j][2 * depth];
                else
                    PData->Hi[j][depth] = PData->Hi[j][2 * depth + 1];
                if(PData->Low[j][2 * depth] < PData->Low[j][2 * depth + 1])
                    PData->Low[j][depth] = PData->Low[j][2 * depth];
                else
                    PData->Low[j][depth] = PData->Low[j][2 * depth + 1];
            }
        }
    }
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Precompute_Parametric_Values
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

void Parametric::Precompute_Parametric_Values(char flags, int depth, TraceThreadData *Thread)
{
    const char* es = "precompute";
    int nmb;

    if ((depth < 1) || (depth > 20))
        throw POV_EXCEPTION_STRING("Precompute: invalid depth");
    nmb = 1 << depth;

    PData = new PRECOMP_PAR_DATA;
    PData->flags = flags;
    PData->depth = depth;
    PData->use = 1;

    if (flags & OK_X)
    {
        PData->Low[0] = new DBL[nmb];
        PData->Hi[0] = new DBL[nmb];
    }
    if (flags & OK_Y)
    {
        PData->Low[1] = new DBL[nmb];
        PData->Hi[1] = new DBL[nmb];
    }
    if (flags & OK_Z)
    {
        PData->Low[2] = new DBL[nmb];
        PData->Hi[2] = new DBL[nmb];
    }

    PrecompLastDepth = 1 << (depth - 1);
    std::array<GenericScalarFunctionInstance,3> aFn = {
        GenericScalarFunctionInstance(Function[0], Thread),
        GenericScalarFunctionInstance(Function[1], Thread),
        GenericScalarFunctionInstance(Function[2], Thread)
    };
    Precomp_Par_Int(1, umin, vmin, umax, vmax, aFn.data());
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Copy_PrecompParVal
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

PRECOMP_PAR_DATA* Parametric::Copy_PrecompParVal()
{
    if (PData == nullptr)
        return nullptr;

    (PData->use)++;

    return (PData);
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Destroy_PrecompParVal
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

void Parametric::Destroy_PrecompParVal()
{
    if (PData == nullptr)
        return;

    PData->use--;
    if (PData->use == 0)
    {
        if (PData->flags & OK_X)
        {
            delete[] PData->Low[0];
            delete[] PData->Hi[0];
        }
        if (PData->flags & OK_Y)
        {
            delete[] PData->Low[1];
            delete[] PData->Hi[1];
        }
        if (PData->flags & OK_Z)
        {
            delete[] PData->Low[2];
            delete[] PData->Hi[2];
        }
        delete PData;
    }
}


/// Works out the values at the corners of the two halves of a patch. They have them from the patch, apart from the two in the middle.
///
/// @param[in]      fn                      Function.
/// @param[in]      split                   Whether the patch is split in u or in v (INDEX_U or INDEX_V).
/// @param[in]      middle                  Where it is split.
/// @param[in]      fnvec_low, fnvec_hi     The patch.
/// @param[in,out]  Upper                   The values of the patch, then those of its upper half.
/// @param[out]     Lower                   The values of its lower half.
///
void Parametric::Split_Patch_Values(GenericScalarFunctionInstance& fn, int split, DBL middle, const Vector2d& fnvec_low, const Vector2d& fnvec_hi, PatchValues& Upper, PatchValues& Lower)
{
    if (!Upper.known)
    {
        Lower.known = false;
        return;
    }

    Lower = Upper;
    if (split == INDEX_U)
    {
        Lower.f_1_0 = Upper.f_0_0 = fn.Evaluate(middle, fnvec_low[V]);
        Lower.f_1_1 = Upper.f_0_1 = fn.Evaluate(middle, fnvec_hi[V]);
    }
    else
    {
        Lower.f_0_1 = Upper.f_0_0 = fn.Evaluate(fnvec_low[U], middle);
        Lower.f_1_1 = Upper.f_1_0 = fn.Evaluate(fnvec_hi[U],  middle);
    }
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Interval
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 *   Ron Parker
 *
 * DESCRIPTION
 *
 *   Assume that the function attains its maximum gradient over the whole
 *   range and determine its minimum and maximum (really lower and upper
 *   bounds, not strict maxima and minima) accordingly.
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

void Parametric::Interval(DBL dx, DBL a, DBL b, DBL max_gradient, DBL *Min, DBL *Max)
{
    DBL dy = fabs(a-b);
    DBL ofs = max_gradient*(dx-dy/max_gradient)/2;
    if ( ofs < 0 ) {
        ofs=0;
    }
    *Max = max(a,b)+ofs;
    *Min = min(a,b)-ofs;
}


/*****************************************************************************
 *
 * FUNCTION
 *
 *   Evaluate_Function_Interval
 *
 * INPUT
 *
 * OUTPUT
 *
 * RETURNS
 *
 * AUTHOR
 *
 * DESCRIPTION
 *
 *   -
 *
 * CHANGES
 *
 *   -
 *
 ******************************************************************************/

void Parametric::Evaluate_Function_Interval_UV(GenericScalarFunctionInstance& fn, const Vector2d& fnvec_low, const Vector2d& fnvec_hi, DBL max_gradient, PatchValues& Value, DBL& low, DBL& hi)
{
    DBL f_0_min, f_0_max;
    DBL f_1_min, f_1_max;
    DBL junk;

    /* Calculate the values at each corner, unless they are known already */

    if (!Value.known)
    {
        Value.f_0_0 = fn.Evaluate(fnvec_low[U], fnvec_low[V]);
        Value.f_0_1 = fn.Evaluate(fnvec_low[U], fnvec_hi[V]);
        Value.f_1_0 = fn.Evaluate(fnvec_hi[U],  fnvec_low[V]);
        Value.f_1_1 = fn.Evaluate(fnvec_hi[U],  fnvec_hi[V]);
        Value.known = true;
    }
    const DBL f_0_0 = Value.f_0_0, f_0_1 = Value.f_0_1, f_1_0 = Value.f_1_0, f_1_1 = Value.f_1_1;

    /* Determine a min and a max along the left edge of the patch */
    Interval( fnvec_hi[V]-fnvec_low[V], f_0_0, f_0_1, max_gradient, &f_0_min, &f_0_max);

    /* Determine a min and a max along the right edge of the patch */
    Interval( fnvec_hi[V]-fnvec_low[V], f_1_0, f_1_1, max_gradient, &f_1_min, &f_1_max);

    /* Assume that the upper bounds of both edges are attained at the same
     u coordinate and determine what an upper bound along that line would
     be if it existed.  That's the worst-case maximum value we can reach. */
    Interval( fnvec_hi[U]-fnvec_low[U], f_0_max, f_1_max, max_gradient, &junk, &hi);

    /* same as above to get a lower bound from the two edge lower bounds */
    Interval( fnvec_hi[U]-fnvec_low[U], f_0_min, f_1_min, max_gradient, &low, &junk);

    // If the function is not a number at one of the corners, nothing is known about its values between them.
    if (!(low <= hi))
    {
        low = -HUGE_VAL;
        hi = HUGE_VAL;
    }

    /*
    char str[200];
    int its=0;
    its++;
    if (its>20) Error("Boom!");
    sprintf( str, "%lf     %lf %lf %lf %lf   %lf %lf\n%lf %lf %lf %lf    %lf %lf    %lf %lf    %lf %lf\n",
        max_gradient,
        fnvec_low[U], fnvec_low[V],
        fnvec_hi[U], fnvec_hi[V],
        fnvec_hi[U]-fnvec_low[U],
        fnvec_hi[V]-fnvec_low[V],

        f_0_0,f_0_1,f_1_0,f_1_1,
        f_0_min,f_0_max,
        f_1_min,f_1_max,
        low,hi);
    Warning( 0, str );
    */
    /* f_min and f_max now contain the maximum interval. */
}

}
// end of namespace pov
