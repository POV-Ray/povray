//******************************************************************************
///
/// @file core/bounding/boundingbox.h
///
/// Declarations related to bounding boxes.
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

#ifndef POVRAY_CORE_BOUNDINGBOX_H
#define POVRAY_CORE_BOUNDINGBOX_H

// Module config header file must be the first file included within POV-Ray unit header files
#include "core/configcore.h"
#include "core/bounding/boundingbox_fwd.h"

// C++ variants of C standard header files
#include <cfloat>
#include <cmath>

// C++ standard header files
#include <limits>
#include <vector>

// POV-Ray header files (base module)
//  (none at the moment)

// POV-Ray header files (core module)
#include "core/coretypes.h"
#include "core/math/matrix.h"
#include "core/render/ray_fwd.h"

namespace pov
{

//##############################################################################
///
/// @defgroup PovCoreBoundingBox Bounding Boxes
/// @ingroup PovCoreBounding
///
/// @{

struct RayObjectCondition;
class RenderStatistics;

/*****************************************************************************
* Global preprocessor defines
******************************************************************************/

/* Generate additional bbox statistics. */

#define BBOX_EXTRA_STATS 1


/*****************************************************************************
* Global typedefs
******************************************************************************/

/// The arithmetic of the bounding code (a ray against a box, unions of boxes, the bounding hierarchy's build) is
/// done in double precision; the boxes themselves are stored in single precision, rounded outwards, so that a
/// stored box always contains the box it was made from.
typedef DBL BBoxScalar;
typedef GenericVector3d<BBoxScalar> BBoxVector3d;
typedef SNGL BBoxStoredScalar;
typedef GenericVector3d<BBoxStoredScalar> BBoxStoredVector3d;

/// v as a single-precision number, rounded to nearest. Where the compiler keeps floating-point values at more
/// than the precision of their type (x87 arithmetic), a conversion alone need not round; a stored value is rounded.
inline SNGL NearestSNGL(DBL v)
{
#if defined(FLT_EVAL_METHOD) && (FLT_EVAL_METHOD == 0)
    return SNGL(v);
#else
    volatile SNGL f = SNGL(v);
    return f;
#endif
}

/// The largest single-precision number not above v.
///
/// A build that treats numbers smaller than the smallest normal one as zero (GCC's `-ffast-math` sets the
/// processor up that way) cannot hold such a v, and one step outwards from zero lands on a number it reads as
/// zero again. The step is therefore checked, and the smallest normal number taken where it fell short.
inline SNGL RoundDownToSNGL(DBL v)
{
    SNGL f = NearestSNGL(v);
    if (DBL(f) > v)
    {
        f = nextafterf(f, -std::numeric_limits<SNGL>::infinity());
        if (!(DBL(f) <= v))
            f = -std::numeric_limits<SNGL>::min();
    }
    return f;
}

/// The smallest single-precision number not below v (see @ref RoundDownToSNGL for the smallest numbers).
inline SNGL RoundUpToSNGL(DBL v)
{
    SNGL f = NearestSNGL(v);
    if (DBL(f) < v)
    {
        f = nextafterf(f, std::numeric_limits<SNGL>::infinity());
        if (!(DBL(f) >= v))
            f = std::numeric_limits<SNGL>::min();
    }
    return f;
}

/// Structure holding bounding box data.
///
/// @note       The box is stored as its minimum and maximum corner, in single precision, with the minimum rounded
///             down and the maximum rounded up from the double-precision values it was made from, so that the
///             stored box contains them. (It was stored as lower left corner and size, each rounded to nearest, so
///             that the maximum, read back as their sum, could fall short of the object.)
///
struct BoundingBox final
{
    BBoxStoredVector3d pmin;    ///< minimum corner, rounded down
    BBoxStoredVector3d pmax;    ///< maximum corner, rounded up

    SNGL GetMinX() const { return pmin.x(); }
    SNGL GetMinY() const { return pmin.y(); }
    SNGL GetMinZ() const { return pmin.z(); }

    SNGL GetMaxX() const { return pmax.x(); }
    SNGL GetMaxY() const { return pmax.y(); }
    SNGL GetMaxZ() const { return pmax.z(); }

    bool isEmpty() const { return (pmax.x() < pmin.x()) || (pmax.y() < pmin.y()) || (pmax.z() < pmin.z()); }
};

/// Store one axis of a box from lo to hi, rounded outwards. A box that is empty on that axis (hi below lo) is
/// rounded inwards instead, so that it stays empty.
/// @relates BoundingBox
inline void Store_BBox_Axis(BoundingBox& BBox, int axis, DBL lo, DBL hi)
{
    if (hi >= lo)
    {
        BBox.pmin[axis] = RoundDownToSNGL(lo);
        BBox.pmax[axis] = RoundUpToSNGL(hi);
    }
    else
    {
        BBox.pmin[axis] = RoundUpToSNGL(lo);
        BBox.pmax[axis] = RoundDownToSNGL(hi);
    }
}

/// @relates BoundingBox
inline void Make_BBox(BoundingBox& BBox, const DBL llx, const DBL lly, const DBL llz, const DBL lex, const DBL ley, const DBL lez)
{
    Store_BBox_Axis(BBox, X, llx, llx + lex);
    Store_BBox_Axis(BBox, Y, lly, lly + ley);
    Store_BBox_Axis(BBox, Z, llz, llz + lez);
}

/// @relates BoundingBox
inline void Make_BBox_from_min_max(BoundingBox& BBox, const BBoxVector3d& mins, const BBoxVector3d& maxs)
{
    Store_BBox_Axis(BBox, X, mins.x(), maxs.x());
    Store_BBox_Axis(BBox, Y, mins.y(), maxs.y());
    Store_BBox_Axis(BBox, Z, mins.z(), maxs.z());
}

// (the Vector3d overload is the one above, now that BBoxVector3d is Vector3d)

/// @relates BoundingBox
inline void Make_min_max_from_BBox(BBoxVector3d& mins, BBoxVector3d& maxs, const BoundingBox& BBox)
{
    mins = BBoxVector3d(BBox.pmin);
    maxs = BBoxVector3d(BBox.pmax);
}

// (likewise for the Vector3d overload)

/// @relates BoundingBox
inline bool Inside_BBox(const Vector3d& point, const BoundingBox& bbox)
{
    if (point.x() < (DBL)bbox.pmin.x())
        return(false);
    if (point.y() < (DBL)bbox.pmin.y())
        return(false);
    if (point.z() < (DBL)bbox.pmin.z())
        return(false);
    if (point.x() > (DBL)bbox.pmax.x())
        return(false);
    if (point.y() > (DBL)bbox.pmax.y())
        return(false);
    if (point.z() > (DBL)bbox.pmax.z())
        return(false);

    return(true);
}

/// Structure holding bounding box data in min/max format.
///
struct MinMaxBoundingBox final
{
    // NB single precision whatever BBoxScalar is: only the BSP tree uses this, and it keeps its planes in float
    GenericVector3d<SNGL> pmin;
    GenericVector3d<SNGL> pmax;
};

struct BBox_Tree_Struct final
{
    BBox_Tree_Struct **Node; // If node: children; if leaf: element
    BoundingBox BBox; // Bounding box of this node
    int Entries;      // Number of sub-nodes in this node
    bool Infinite;    // Flag if node is infinite
};

typedef bool VECTORB[3];

class Rayinfo final
{
    public:
        BBoxVector3d origin;        ///< Ray's origin.
        BBoxVector3d invDirection;  ///< Per-dimension inverse of the ray's direction.
        VECTORB nonzero;
        VECTORB positive;
        BBoxScalar minDepth;        ///< Least depth at which a hit can be accepted.

        /// @param[in]  ray         The ray.
        /// @param[in]  mindepth    The least depth at which the caller accepts a hit. A box that the ray
        ///                         leaves before this depth is not entered, as no hit inside it could be
        ///                         accepted. The default rejects only boxes at or behind the ray's origin.
        explicit Rayinfo(const BasicRay& ray, BBoxScalar mindepth = EPSILON) :
            minDepth(mindepth)
        {
            DBL t;

            origin[X] = ray.Origin[X];
            origin[Y] = ray.Origin[Y];
            origin[Z] = ray.Origin[Z];

            if((nonzero[X] = ((t = ray.Direction[X]) != 0.0)) != 0)
            {
                invDirection[X] = 1.0 / t;
                positive[X] = (ray.Direction[X] > 0.0);
            }

            if((nonzero[Y] = ((t = ray.Direction[Y]) != 0.0)) != 0)
            {
                invDirection[Y] = 1.0 / t;
                positive[Y] = (ray.Direction[Y] > 0.0);
            }

            if((nonzero[Z] = ((t = ray.Direction[Z]) != 0.0)) != 0)
            {
                invDirection[Z] = 1.0 / t;
                positive[Z] = (ray.Direction[Z] > 0.0);
            }
        }
};

enum BBoxDirection
{
    BBOX_DIR_X0Y0Z0 = 0,
    BBOX_DIR_X0Y0Z1 = 1,
    BBOX_DIR_X0Y1Z0 = 2,
    BBOX_DIR_X0Y1Z1 = 3,
    BBOX_DIR_X1Y0Z0 = 4,
    BBOX_DIR_X1Y0Z1 = 5,
    BBOX_DIR_X1Y1Z0 = 6,
    BBOX_DIR_X1Y1Z1 = 7
};


/// Container for BBox subtrees prioritized by depth (distance to ray origin).
///
/// The current implementation is based on a so-called _min heap_ stored in a
/// (resizable) array, obeying the following rules:
///   - Element 0 is unused.
///   - If both element N and element 2*N are non-empty, element N has the
///     smaller depth of the two.
///   - If both element N and element 2*N+1 are non-empty, element N has the
///     smaller depth of the two.
///   - If element N is empty, so is element N+1.
/// This implementation guarantees execution time of O(log N) or better both
/// for inserting a new element and for extracting the one with the smallest
/// depth.
///
/// @note   We're using a custom priority queue class for now rather than
///         `std::priority_queue` becase we make use of Clear(), an operation
///         which `std::priority_queue` does not support.
///
class BBoxPriorityQueue final
{
    public:

        BBoxPriorityQueue();
        ~BBoxPriorityQueue();

        void Insert(DBL depth, ConstBBoxTreePtr node);
        bool RemoveMin(DBL& depth, ConstBBoxTreePtr& node);
        bool IsEmpty() const;
        void Clear();

    protected:

        struct Qelem final
        {
            DBL depth;
            ConstBBoxTreePtr node;
        };

        std::vector<Qelem> mQueue;
};


/*****************************************************************************
* Global functions
******************************************************************************/

void Build_BBox_Tree(BBOX_TREE **Root, size_t numOfFiniteObjects, BBOX_TREE **&Finite, size_t numOfInfiniteObjects, BBOX_TREE **Infinite, size_t& maxfinitecount);
void Build_Bounding_Slabs(BBOX_TREE **Root, std::vector<ObjectPtr>& objects, unsigned int& numberOfFiniteObjects, unsigned int& numberOfInfiniteObjects, unsigned int& numberOfLightSources);

void Recompute_BBox(BoundingBox *bbox, const TRANSFORM *trans);
bool Intersect_BBox_Tree(BBoxPriorityQueue& pqueue, const BBOX_TREE *Root, const Ray& ray, Intersection *Best_Intersection, TraceThreadData *Thread);
bool Intersect_BBox_Tree(BBoxPriorityQueue& pqueue, const BBOX_TREE *Root, const Ray& ray, Intersection *Best_Intersection, const RayObjectCondition& precondition, const RayObjectCondition& postcondition, TraceThreadData *Thread);
void Check_And_Enqueue(BBoxPriorityQueue& Queue, const BBOX_TREE *Node, const BoundingBox *BBox, const Rayinfo *rayinfo, RenderStatistics& Stats);
void Destroy_BBox_Tree(BBOX_TREE *Node);


/*****************************************************************************
* Inline functions
******************************************************************************/

// Calculate the volume of a bounding box. [DB 8/94]
inline void BOUNDS_VOLUME(DBL& a, const BoundingBox& b)
{
    a = (DBL(b.pmax[X]) - DBL(b.pmin[X])) * (DBL(b.pmax[Y]) - DBL(b.pmin[Y])) * (DBL(b.pmax[Z]) - DBL(b.pmin[Z]));
}

/// @}
///
//##############################################################################

}
// end of namespace pov

#endif // POVRAY_CORE_BOUNDINGBOX_H
