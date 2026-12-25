//******************************************************************************
///
/// @file core/bounding/bsptree.cpp
///
/// @todo   What's in here?
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2018 Persistence of Vision Raytracer Pty. Ltd.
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
#include "core/bounding/bsptree.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>
#include <list>

#include "base/pov_err.h"

#include "core/render/ray.h"
#include "core/scene/object.h"

// this must be the last file included
#include "base/povdebug.h"

namespace pov
{

#ifndef BSP_READNODES
    #define BSP_READNODES     0
#endif

#ifndef BSP_WRITEBOUNDS
    #define BSP_WRITEBOUNDS   0
#endif

#ifndef BSP_WRITETREE
    #define BSP_WRITETREE     0
#endif

#define MAX_BSP_TREE_LEVEL  128
#define OBJECT_ISECT_COST   150.0f
#define BASE_ACCESS_COST    1.0f
#define CHILD_ACCESS_COST   5.0f
#define MISS_CHANCE         0.2f
#define BSP_TOLERANCE       0.00001f

// Unless the user sets a maximum depth, the tree gets no deeper than
// AUTO_DEPTH_BASE + AUTO_DEPTH_FACTOR * log2(number of objects).
#define AUTO_DEPTH_BASE     2.0f
#define AUTO_DEPTH_FACTOR   1.2f

// The tree holds no more than this many references to objects per object.
#define MAX_OBJECT_REFS     32.0f

const unsigned int NODE_PROGRESS_INTERVAL = 1000;

// Pad a bound outwards. Far from the origin single precision cannot hold the tolerance, so
// there the next representable number is taken instead (the next towards the largest number
// there is, whatever the size of the bound): every padded bound lies strictly beyond the bound
// it pads. The splits of the objects and the box around the whole tree are padded alike, so
// that the root box is the union of the objects' padded boxes.
static inline float PadDown(float v) { return min(v - BSP_TOLERANCE, nextafterf(v, -std::numeric_limits<float>::max())); }
static inline float PadUp(float v)   { return max(v + BSP_TOLERANCE, nextafterf(v, std::numeric_limits<float>::max())); }

// we allow the values to be set by users to promote experimentation with tree
// building. at a later date we may remove this facility since using compile-time
// constants is more efficient.
//
// we use 0.0f as defaults rather than making the defaults equal to the above
// #defines to avoid having to expose the above values to any code that wants
// to construct a BSPTree (e.g. if it only wanted to set mc, for example, it
// would have to know the other values).
//
// missChance is only ever used with 1.0f added to it, so we do that now as well
//
// NB all these values are declared const in the class definition
BSPTree::BSPTree(unsigned int md, float oic, float bac, float cac, float mc) :
    maxDepth(md > MAX_BSP_TREE_LEVEL ? MAX_BSP_TREE_LEVEL : md),
    objectIsectCost(oic == 0.0f ? OBJECT_ISECT_COST : oic),
    baseAccessCost(bac == 0.0f ? BASE_ACCESS_COST : bac),
    childAccessCost(cac == 0.0f ? CHILD_ACCESS_COST : cac),
    missChance(mc == 0.0f ? MISS_CHANCE + 1.0f : mc + 1.0f)
{
    depthLimit = (maxDepth == 0 ? MAX_BSP_TREE_LEVEL : maxDepth);
}

BSPTree::~BSPTree()
{
}

#if BSP_WRITETREE
static FILE *gFile = nullptr;
#endif

// The traversal misses no object whose padded box the ray passes through at a depth from mindist to
// maxdist: every distance along the ray, at the root box and at each split, is computed by the same
// expression (bound - origin) * inverse direction, in double, and the loop compares and stores those
// very numbers. That expression is monotone in the bound, so a ray parameter on one side of a plane
// stays on that side of every padded bound beyond it; its error, about 3e-16 times the distance, is
// far below the padding (see the review's trav/DESIGN.md). Do not rewrite it as plane * inverse -
// origin * inverse, and do not store the distances in float: either breaks the argument.
bool BSPTree::operator()(const BasicRay& ray, Intersect& isect, Mailbox& mailbox, double maxdist, double mindist)
{
    TraceStack tstack[MAX_BSP_TREE_LEVEL];
    Vector3d rayorigin(ray.GetOrigin());
    Vector3d raydir(ray.GetDirection());
    Vector3d invraydir(Vector3d(1.0) / raydir); // +/- infinity for a zero component, as intended
    double rentry = mindist; // never negative: the loop relies on it
    double rexit = maxdist;  // no hit beyond maxdist can be accepted
    unsigned int tstackpos = 0;

    // clip the ray to the padded box around all objects, with the expression the splits use
    for(unsigned int axis = 0; axis < 3; axis++)
    {
        if(raydir[axis] != 0.0)
        {
            double t0 = (bmin[axis] - rayorigin[axis]) * invraydir[axis];
            double t1 = (bmax[axis] - rayorigin[axis]) * invraydir[axis];

            if(invraydir[axis] < 0.0)
                std::swap(t0, t1);

            // plain comparisons rather than min and max, so that a NaN changes nothing
            if(t0 > rentry)
                rentry = t0;
            if(t1 < rexit)
                rexit = t1;
        }
        else if((rayorigin[axis] < bmin[axis]) || (rayorigin[axis] > bmax[axis]))
            return false; // parallel to this axis and outside the box: no objects hit
    }

    if(!(rentry <= rexit))
        return false; // misses the box, or leaves it before mindist: no objects hit

    unsigned int inode = 0;

    while(rentry < maxdist)
    {
        // descend into child
        if(nodes[inode].type == Node::Split)
        {
            unsigned int axis = nodes[inode].data;
            unsigned int ibelow = nodes[inode].index; // the left child, below the plane; the right child, above it, follows
            double d = double(nodes[inode].plane) - rayorigin[axis];

            if(d == 0.0)
            {
                // The origin is in the plane: at every depth beyond it the ray is on the side it moves
                // to. A ray that stays in the plane is inside the padded box of an object only if that
                // box reaches across the plane, and such an object is in both children.
                inode = (raydir[axis] > 0.0 ? ibelow + 1 : ibelow);
                continue;
            }

            // not NaN, as d is not zero; one subtraction, then one multiplication
            double rdist = d * invraydir[axis];

            // Determine which child is next. The near child is the one on the side of the origin. The two
            // sides are written out in full, and not as a swap of near and far followed by one decision: a
            // compiler turns the swap into conditional moves, and every node must then wait for the arithmetic
            // of the node before it, where a branch lets the processor go on to the child it predicts. On whole
            // scenes that cost 6 to 18 per cent of the trace time.
            if(d > 0.0)
            {
                // the origin is below the plane: the left child is the near one
                if(rdist < rentry)
                {
                    if(rdist < 0.0)
                        inode = ibelow;     // plane behind the origin: never crossed
                    else
                        inode = ibelow + 1; // plane crossed before the entry
                }
                else if(rdist <= rexit)
                {
                    // both children are intersected: remember the far one and continue with the near one
                    tstack[tstackpos].inode = ibelow + 1;
                    tstack[tstackpos].rentry = rdist;
                    tstack[tstackpos].rexit = rexit;
                    tstackpos++;

                    inode = ibelow;
                    rexit = rdist;
                }
                else
                    inode = ibelow;         // plane beyond the exit
            }
            else
            {
                // the origin is above the plane: the right child is the near one
                if(rdist < rentry)
                {
                    if(rdist < 0.0)
                        inode = ibelow + 1; // plane behind the origin: never crossed
                    else
                        inode = ibelow;     // plane crossed before the entry
                }
                else if(rdist <= rexit)
                {
                    // both children are intersected: remember the far one and continue with the near one
                    tstack[tstackpos].inode = ibelow;
                    tstack[tstackpos].rentry = rdist;
                    tstack[tstackpos].rexit = rexit;
                    tstackpos++;

                    inode = ibelow + 1;
                    rexit = rdist;
                }
                else
                    inode = ibelow + 1;     // plane beyond the exit
            }
        }
        else
        {
            // insert objects into mailbox
            switch(nodes[inode].data)
            {
                case Node::Empty:
                    // nothing to do
                    break;
                case Node::SingleObject:
                    if(mailbox.insert(nodes[inode].index) == true)
                        isect(nodes[inode].index, maxdist);
                    break;
                case Node::DoubleObject:
                    if(mailbox.insert(nodes[inode].index) == true)
                        isect(nodes[inode].index, maxdist);
                    if(mailbox.insert(nodes[inode].index2) == true)
                        isect(nodes[inode].index2, maxdist);
                    break;
                case Node::ObjectList:
                    for(unsigned int i = nodes[inode].index2, e = i + nodes[inode].index; i < e; i++)
                    {
                        if(mailbox.insert(lists[i]) == true)
                            isect(lists[i], maxdist);
                    }
                    break;
            }

            // see if there is another node to process
            if(tstackpos > 0)
            {
                tstackpos--;
                inode = tstack[tstackpos].inode;
                rentry = tstack[tstackpos].rentry;
                rexit = tstack[tstackpos].rexit;
            }
            // no nodes left, so terminate loop
            else
                break;
        }
    }

    return isect(); // see if any objects were hit
}

bool BSPTree::operator()(const Vector3d& origin, Inside& inside, Mailbox& mailbox, bool earlyExit)
{
    unsigned int tstackpos = 0;
    unsigned int tstack[MAX_BSP_TREE_LEVEL];

    // make sure the origin is within the bounded volume
    if ((origin[X] < bmin[X]) || (origin[Y] < bmin[Y]) || (origin[Z] < bmin[Z]) ||
        (origin[X] > bmax[X]) || (origin[Y] > bmax[Y]) || (origin[Z] > bmax[Z]))
        return false;

    tstack[tstackpos++] = 0;
    while(tstackpos > 0)
    {
        unsigned int inode = tstack[--tstackpos];
        if(nodes[inode].type == Node::Split)
        {
            if(origin[nodes[inode].data] <= nodes[inode].plane)
                tstack[tstackpos++] = nodes[inode].index;
            if(origin[nodes[inode].data] >= nodes[inode].plane)
                tstack[tstackpos++] = nodes[inode].index + 1;
        }
        else
        {
            // insert objects into mailbox
            switch(nodes[inode].data)
            {
                case Node::Empty:
                    // nothing to do
                    break;
                case Node::SingleObject:
                    if(mailbox.insert(nodes[inode].index) == true)
                        inside(nodes[inode].index);
                    break;
                case Node::DoubleObject:
                    if(mailbox.insert(nodes[inode].index) == true)
                        inside(nodes[inode].index);
                    if(mailbox.insert(nodes[inode].index2) == true)
                        inside(nodes[inode].index2);
                    break;
                case Node::ObjectList:
                    for(unsigned int i = nodes[inode].index2, e = i + nodes[inode].index; i < e; i++)
                        if(mailbox.insert(lists[i]) == true)
                            inside(lists[i]);
                    break;
            }
            if (earlyExit && inside())
                return true;
        }
    }

    return inside();
}

//******************************************************************************
// The tree build.
//
// The build is divided into jobs, which an Executor runs on one thread or many. The tree does not
// depend on how many threads there are: every decision that shapes it is taken by the same
// function on the same data whichever thread takes it, the splits are sorted by a total order,
// and the parts built by separate jobs are put together in the order the serial build creates
// them. The result is the same node and list arrays, byte for byte, on any number of threads.
//
// 1. The bounds of all objects are read once, by jobs over ranges of objects.
// 2. The splits of each axis are created and sorted: chunks are sorted by jobs, then merged.
// 3. One job per node builds the tree. A node with fewer objects than BSP_JOB_GRAIN is built to
//    the bottom by its job, with the serial recursion, into nodes and lists of its own. A larger
//    node is weighed (three sweeps, one per axis), divided (its object list and its three split
//    lists, four jobs), and its two children are spawned as jobs.
// 4. When all jobs are done, the pieces are put together depth first into the final arrays.

// Nodes with fewer objects than this are built to the bottom by one job. The tree does not depend
// on it, nor on any other of the constants below: they only divide the work.
const unsigned int BSP_JOB_GRAIN = 2048;

// Nodes with at least this many objects sweep their three axes in parallel.
const unsigned int BSP_PARALLEL_SWEEP = 8192;

// Least number of objects whose bounds one job reads, and of splits one job sorts or merges.
const unsigned int BSP_BOUNDS_CHUNK = 16384;
const unsigned int BSP_SORT_CHUNK = 16384;
const size_t BSP_MERGE_CHUNK = 65536;

// Least number of splits per chunk when a large node's lists are divided in chunks.
const size_t BSP_DIVIDE_CHUNK = 65536;

// The functions that score split planes and share out the budget are compiled once, so that every
// node is weighed by the same machine code, whichever job weighs it: with floating-point
// optimisations, one expression compiled at two places can round differently, and move a node.
// With GCC they are also compiled without the floating-point optimisations of -ffast-math, so that
// the tree is the one that strict arithmetic builds (as with MSVC, where POV-Ray is compiled with
// /fp:precise) and no longer depends on how the compiler happened to arrange the cost expression.
// Not done for clang, which does not take the attribute.
#if defined(_MSC_VER)
    #define BSP_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) && !defined(__clang__)
    #define BSP_NOINLINE __attribute__((noinline, noclone, optimize("no-fast-math", "fp-contract=off")))
#elif defined(__GNUC__)
    #define BSP_NOINLINE __attribute__((noinline))
#else
    #define BSP_NOINLINE
#endif

struct BSPTree::Subtree
{
    /// nodes; the first is the root of the subtree, and child indices count from it
    vector<Node> nodes;
    /// object lists; list offsets count from the first entry
    vector<unsigned int> lists;
    /// maximum objects in node
    unsigned int maxObjectsInNode;
    /// maximum tree depth
    unsigned int maxTreeDepth;
    /// maximum tree depth nodes
    unsigned int maxTreeDepthNodes;
    /// empty node counter
    unsigned int emptyNodeCounter;
    /// object node counter
    unsigned int objectNodeCounter;
    /// objects in tree counter
    POV_LONG objectsInTreeCounter;
    /// objects at maximum depth counter
    POV_LONG objectsAtMaxDepthCounter;
    /// tree depth counter
    POV_LONG treeDepthCounter;

    Subtree() :
        maxObjectsInNode(0),
        maxTreeDepth(0),
        maxTreeDepthNodes(0),
        emptyNodeCounter(0),
        objectNodeCounter(0),
        objectsInTreeCounter(0),
        objectsAtMaxDepthCounter(0),
        treeDepthCounter(0)
    {
    }

    void AddCounters(const Subtree& s)
    {
        maxObjectsInNode = max(maxObjectsInNode, s.maxObjectsInNode);
        maxTreeDepth = max(maxTreeDepth, s.maxTreeDepth);
        maxTreeDepthNodes += s.maxTreeDepthNodes;
        emptyNodeCounter += s.emptyNodeCounter;
        objectNodeCounter += s.objectNodeCounter;
        objectsInTreeCounter += s.objectsInTreeCounter;
        objectsAtMaxDepthCounter += s.objectsAtMaxDepthCounter;
        treeDepthCounter += s.treeDepthCounter;
    }
};

class BSPTree::Build
{
    public:

        /// The objects of a node, in ascending order, and the splits of each axis, sorted.
        struct Lists
        {
            vector<unsigned int> indices;
            vector<Split> splits[3];

            void Release()
            {
                vector<unsigned int>().swap(indices);
                vector<Split>().swap(splits[X]);
                vector<Split>().swap(splits[Y]);
                vector<Split>().swap(splits[Z]);
            }
        };

        /// The best split found on one axis, if any beats not splitting the node.
        struct SweepResult
        {
            float cost;
            size_t split;
            bool found;
        };

        class Piece;
        class SweepJob;
        class DivideJob;
        class BoundsJob;
        class SortJob;
        class MergeJob;

        Build(BSPTree& t, Executor& e, unsigned int count);

        void ReadBounds(const Progress& progress, const Objects& objects, MinMaxBoundingBox& bbox);
        void BuildTree(const Progress& progress, const MinMaxBoundingBox& bbox, Subtree& total);

        static void Sweep(const BSPTree& tree, const Split *s, size_t i, size_t e, unsigned int cnt,
                          const MinMaxBoundingBox& cell, unsigned int axis, double budget, SweepResult& result);
        static void Choose(const SweepResult *result, unsigned int& bestaxis, size_t& bestsplit);
        static void ShareBudget(double budget, double leftcount, double rightcount, double& leftbudget, double& rightbudget);
        static void Classify(const Split *s, size_t splitbegin, size_t splitend, size_t bestsplit,
                             const unsigned int *indices, unsigned int indexbegin, unsigned int indexend, unsigned char *sides);
        static void SetObjectNode(Subtree& st, unsigned int inode, const unsigned int *objects, unsigned int count);

        void BuildRecursive(Subtree& st, Lists& lists, unsigned char *sides, unsigned int inode, unsigned int indexbegin, unsigned int indexend,
                            const size_t *splitbegin, const size_t *splitend, MinMaxBoundingBox& cell, unsigned int maxlevel, double budget);
        unsigned char *Sides(unsigned int thread);
        void Assemble(Piece& piece, unsigned int inode, Subtree& total);
        static void Count(const Piece& piece, size_t& nodecount, size_t& listcount);

        BSPTree& tree;
        Executor& executor;
        unsigned int objectCount;
        /// bounds of all objects: minimum x, y, z, then maximum x, y, z, per object
        vector<float> bounds;
        /// splits of all objects per axis, sorted
        vector<Split> splits[3];
        /// child sides per object, one array per thread
        vector< vector<unsigned char> > sides;
};

/// The part of the tree below one node: the job that builds it, and what it built.
class BSPTree::Build::Piece : public Job
{
    public:

        Piece(Build& b) : build(b), maxlevel(0), budget(0.0), split(false), axis(0), plane(0.0f) { }

        virtual void Run(unsigned int thread);

        Build& build;

        // the node (released once the node is built)
        Lists lists;
        MinMaxBoundingBox cell;
        unsigned int maxlevel;
        double budget;

        // what was built: a split, with the pieces below it ...
        bool split;
        unsigned int axis;
        float plane;
        std::unique_ptr<Piece> left;
        std::unique_ptr<Piece> right;
        // ... or a finished subtree (of a split, only the counters are used)
        Subtree subtree;
};

/// Weigh the split planes of one axis of a node.
class BSPTree::Build::SweepJob : public Job
{
    public:

        SweepJob(const BSPTree& t, const Split *sp, size_t b, size_t e, unsigned int c, const MinMaxBoundingBox& cl, unsigned int a, double bu, SweepResult& r) :
            tree(t), s(sp), begin(b), end(e), cnt(c), cell(cl), axis(a), budget(bu), result(r)
        {
        }

        // NB the only call of Sweep: every node is weighed through here.
        virtual void Run(unsigned int) { Sweep(tree, s, begin, end, cnt, cell, axis, budget, result); }

    private:

        const BSPTree& tree;
        const Split *s;
        size_t begin;
        size_t end;
        unsigned int cnt;
        const MinMaxBoundingBox& cell;
        unsigned int axis;
        double budget;
        SweepResult& result;
};

/// Divide part of a node's object list (which == 3) or of the split list of one of its axes between
/// its children. A list is divided either by one job, which appends to the children's lists, or in
/// chunks, which are counted first and then written in place. Either way each child's list keeps the
/// order of the node's.
class BSPTree::Build::DivideJob : public Job
{
    public:

        enum Mode
        {
            Append, ///< append to the children's lists
            Count,  ///< count what goes into each child
            Write   ///< write into the children's lists, from positions leftcount and rightcount on
        };

        DivideJob(const Lists& f, const unsigned char *sd, Lists& l, Lists& r, unsigned int w, size_t b, size_t e, Mode m) :
            leftcount(0), rightcount(0), mode(m), from(f), sides(sd), left(l), right(r), which(w), begin(b), end(e)
        {
        }

        virtual void Run(unsigned int)
        {
            if(which == 3)
                Divide(from.indices, left.indices, right.indices);
            else
                Divide(from.splits[which], left.splits[which], right.splits[which]);
        }

        size_t leftcount;
        size_t rightcount;
        Mode mode;

    private:

        const Lists& from;
        const unsigned char *sides;
        Lists& left;
        Lists& right;
        unsigned int which;
        size_t begin;
        size_t end;

        static unsigned int Object(unsigned int index) { return index; }
        static unsigned int Object(const Split& s) { return s.index; }

        template<typename T> void Divide(const vector<T>& list, vector<T>& leftlist, vector<T>& rightlist)
        {
            const T *l = list.data();

            switch(mode)
            {
                case Append:
                    for(size_t i = begin; i < end; i++)
                    {
                        unsigned int side = sides[Object(l[i])];

                        if((side & InLeft) != 0)
                            leftlist.push_back(l[i]);
                        if((side & InRight) != 0)
                            rightlist.push_back(l[i]);
                    }
                    break;
                case Count:
                    for(size_t i = begin; i < end; i++)
                    {
                        unsigned int side = sides[Object(l[i])];

                        leftcount += ((side & InLeft) != 0 ? 1 : 0);
                        rightcount += ((side & InRight) != 0 ? 1 : 0);
                    }
                    break;
                case Write:
                {
                    T *lw = leftlist.data() + leftcount;
                    T *rw = rightlist.data() + rightcount;

                    for(size_t i = begin; i < end; i++)
                    {
                        unsigned int side = sides[Object(l[i])];

                        if((side & InLeft) != 0)
                            *lw++ = l[i];
                        if((side & InRight) != 0)
                            *rw++ = l[i];
                    }
                    break;
                }
            }
        }
};

/// Read the bounds of a range of objects, and find the box around them.
class BSPTree::Build::BoundsJob : public Job
{
    public:

        BoundsJob(const Objects& o, float *bd, unsigned int b, unsigned int e) : objects(&o), bounds(bd), begin(b), end(e)
        {
            box.pmin[X] = box.pmin[Y] = box.pmin[Z] = BOUND_HUGE;
            box.pmax[X] = box.pmax[Y] = box.pmax[Z] = -BOUND_HUGE;
        }

        virtual void Run(unsigned int)
        {
            for(unsigned int i = begin; i < end; i++)
            {
                for(unsigned int axis = 0; axis < 3; axis++)
                {
                    float omin = objects->GetMin(axis, i);
                    float omax = objects->GetMax(axis, i);

                    bounds[size_t(i) * 6 + axis] = omin;
                    bounds[size_t(i) * 6 + 3 + axis] = omax;
                    box.pmin[axis] = min(box.pmin[axis], omin);
                    box.pmax[axis] = max(box.pmax[axis], omax);
                }
            }
        }

        MinMaxBoundingBox box;

    private:

        const Objects *objects;
        float *bounds;
        unsigned int begin;
        unsigned int end;
};

/// Create the splits of a range of objects on one axis, and sort them.
class BSPTree::Build::SortJob : public Job
{
    public:

        SortJob(const float *bd, Split *sp, unsigned int a, unsigned int b, unsigned int e) : bounds(bd), splits(sp), axis(a), begin(b), end(e) { }

        virtual void Run(unsigned int)
        {
            for(unsigned int i = begin; i < end; i++)
            {
                float omin = bounds[size_t(i) * 6 + axis];
                float omax = bounds[size_t(i) * 6 + 3 + axis];

                // Padded so that every object reaches beyond its own bounds and none is thinner
                // than nothing. Every object then overlaps the cell of the root node, and of each
                // node it is put into.
                float smin = PadDown(omin);
                float smax = PadUp(omax);

                splits[size_t(i) * 2] = Split(Split::Min, i, smin);
                splits[size_t(i) * 2 + 1] = Split(Split::Max, i, smax);
            }

            std::sort(splits + size_t(begin) * 2, splits + size_t(end) * 2);
        }

    private:

        const float *bounds;
        Split *splits;
        unsigned int axis;
        unsigned int begin;
        unsigned int end;
};

/// Write part of the merge of two sorted runs: the elements at output positions [outbegin, outend)
/// of the merged sequence. As the order is total, the merged sequence is unique.
class BSPTree::Build::MergeJob : public Job
{
    public:

        MergeJob(const Split *a, size_t m, const Split *b, size_t n, Split *o, size_t ob, size_t oe) :
            runa(a), sizea(m), runb(b), sizeb(n), out(o), outbegin(ob), outend(oe)
        {
        }

        virtual void Run(unsigned int)
        {
            size_t abegin = Rank(outbegin);
            size_t aend = Rank(outend);

            std::merge(runa + abegin, runa + aend, runb + (outbegin - abegin), runb + (outend - aend), out + outbegin);
        }

    private:

        /// how many of the first k elements of the merged sequence come from run a
        size_t Rank(size_t k) const
        {
            size_t lo = (k > sizeb ? k - sizeb : 0);
            size_t hi = min(k, sizea);

            while(lo < hi)
            {
                size_t i = lo + (hi - lo) / 2;

                // i is enough once the element of b before position k - i precedes a[i]
                if((i + 1 > k) || (runb[k - i - 1] < runa[i]))
                    hi = i;
                else
                    lo = i + 1;
            }
            return lo;
        }

        const Split *runa;
        size_t sizea;
        const Split *runb;
        size_t sizeb;
        Split *out;
        size_t outbegin;
        size_t outend;
};

BSPTree::Build::Build(BSPTree& t, Executor& e, unsigned int count) :
    tree(t),
    executor(e),
    objectCount(count),
    sides(e.Threads())
{
}

unsigned char *BSPTree::Build::Sides(unsigned int thread)
{
    vector<unsigned char>& s = sides[thread];

    if(s.size() < objectCount)
        s.resize(objectCount);
    return s.data();
}

// Read the bounds of all objects once, and find the box around them all.
void BSPTree::Build::ReadBounds(const Progress& progress, const Objects& objects, MinMaxBoundingBox& bbox)
{
    unsigned int jobcount = max(1u, min(executor.Threads(), (objectCount + BSP_BOUNDS_CHUNK - 1) / BSP_BOUNDS_CHUNK));
    vector<BoundsJob> jobs;
    vector<Job *> run;

    bounds.resize(size_t(objectCount) * 6);
    jobs.reserve(jobcount);
    for(unsigned int i = 0; i < jobcount; i++)
        jobs.push_back(BoundsJob(objects, bounds.data(), (unsigned int)((((POV_ULONG) objectCount) * i) / jobcount),
                                 (unsigned int)((((POV_ULONG) objectCount) * (i + 1)) / jobcount)));
    for(unsigned int i = 0; i < jobcount; i++)
        run.push_back(&jobs[i]);

    executor.RunAll(0, run.data(), jobcount);
    executor.WaitAll(progress); // rethrows what a job threw

    // NB min and max keep the first of equal values, so ranges taken in order give the same box
    // as one pass over all objects
    for(unsigned int i = 0; i < jobcount; i++)
    {
        for(unsigned int axis = 0; axis < 3; axis++)
        {
            bbox.pmin[axis] = min(bbox.pmin[axis], jobs[i].box.pmin[axis]);
            bbox.pmax[axis] = max(bbox.pmax[axis], jobs[i].box.pmax[axis]);
        }
    }
}

// Build the tree into the tree's node and list arrays.
void BSPTree::Build::BuildTree(const Progress& progress, const MinMaxBoundingBox& bbox, Subtree& total)
{
    const unsigned int threads = executor.Threads();
    const size_t splitcount = size_t(objectCount) * 2;

    // Create the splits of all objects and sort them, once. Each child node is handed the splits
    // of its objects in the same order, so no node ever needs to sort again. The order is total,
    // so the sorted sequence does not depend on how the work is divided: each axis is cut into
    // chunks, which are sorted, then merged pairwise in rounds.
    {
        unsigned int chunks = (unsigned int) max(size_t(1), min(size_t(threads), (splitcount + BSP_SORT_CHUNK - 1) / BSP_SORT_CHUNK));
        vector<SortJob> jobs;
        vector<Job *> run;
        vector<size_t> runs; // boundaries of the sorted runs, the same on every axis

        for(unsigned int axis = 0; axis < 3; axis++)
            splits[axis].resize(splitcount);

        jobs.reserve(chunks * 3);
        for(unsigned int i = 0; i <= chunks; i++)
            runs.push_back(size_t((((POV_ULONG) objectCount) * i) / chunks) * 2);
        for(unsigned int axis = 0; axis < 3; axis++)
            for(unsigned int i = 0; i < chunks; i++)
                jobs.push_back(SortJob(bounds.data(), splits[axis].data(), axis, (unsigned int)(runs[i] / 2), (unsigned int)(runs[i + 1] / 2)));
        for(size_t i = 0; i < jobs.size(); i++)
            run.push_back(&jobs[i]);

        executor.RunAll(0, run.data(), (unsigned int) run.size());
        executor.WaitAll(progress);

        vector<float>().swap(bounds);

        vector<Split> merged[3];

        while(runs.size() > 2)
        {
            vector<MergeJob> merges;
            vector<size_t> next;

            for(unsigned int axis = 0; axis < 3; axis++)
                merged[axis].resize(splitcount);

            for(size_t r = 0; r + 1 < runs.size(); r += 2)
            {
                size_t abegin = runs[r];
                size_t bbegin = (r + 2 < runs.size() ? runs[r + 1] : runs[r + 1]);
                size_t bend = (r + 2 < runs.size() ? runs[r + 2] : runs[r + 1]);
                size_t length = bend - abegin;
                size_t parts = max(size_t(1), min(size_t(threads), (length + BSP_MERGE_CHUNK - 1) / BSP_MERGE_CHUNK));

                next.push_back(abegin);
                for(unsigned int axis = 0; axis < 3; axis++)
                {
                    const Split *s = splits[axis].data();

                    for(size_t p = 0; p < parts; p++)
                        merges.push_back(MergeJob(s + abegin, bbegin - abegin, s + bbegin, bend - bbegin, merged[axis].data() + abegin,
                                                  (length * p) / parts, (length * (p + 1)) / parts));
                }
            }
            next.push_back(runs.back());

            run.clear();
            for(size_t i = 0; i < merges.size(); i++)
                run.push_back(&merges[i]);

            executor.RunAll(0, run.data(), (unsigned int) run.size());
            executor.WaitAll(progress);

            for(unsigned int axis = 0; axis < 3; axis++)
                splits[axis].swap(merged[axis]);
            runs.swap(next);
        }
    }

    progress(0);

    // build the tree, as jobs
    std::unique_ptr<Piece> root(new Piece(*this));

    root->lists.indices.resize(objectCount);
    for(unsigned int i = 0; i < objectCount; i++)
        root->lists.indices[i] = i;
    for(unsigned int axis = 0; axis < 3; axis++)
        root->lists.splits[axis].swap(splits[axis]);
    root->cell = bbox;
    root->maxlevel = tree.depthLimit;
    root->budget = double(MAX_OBJECT_REFS) * double(objectCount);

    executor.Spawn(root.get());
    executor.WaitAll(progress);

    // put the pieces together, in the order the serial build creates the nodes
    size_t nodecount = 1;
    size_t listcount = 0;

    Count(*root, nodecount, listcount);

    // A node holds the position of its children, or the number of an object, in 29 bits, and the
    // position of its list of objects in 32: a tree beyond that cannot be put together.
    if((nodecount > (size_t(1) << 29)) || (size_t(objectCount) > (size_t(1) << 29)) ||
       (listcount > size_t(std::numeric_limits<unsigned int>::max())))
        throw POV_EXCEPTION(kInternalLimitErr, "Too many objects for a BSP tree; use another bounding method.");

    tree.nodes.reserve(nodecount);
    tree.lists.reserve(listcount);
    tree.nodes.push_back(Node());
    Assemble(*root, 0, total);
}

void BSPTree::Build::Count(const Piece& piece, size_t& nodecount, size_t& listcount)
{
    if(piece.split)
    {
        nodecount += 2;
        Count(*piece.left, nodecount, listcount);
        Count(*piece.right, nodecount, listcount);
    }
    else
    {
        nodecount += piece.subtree.nodes.size() - 1;
        listcount += piece.subtree.lists.size();
    }
}

// Put a piece into place at node inode, which has been allocated. A split appends its two children,
// then the whole left subtree follows, then the whole right subtree, as in the serial build.
void BSPTree::Build::Assemble(Piece& piece, unsigned int inode, Subtree& total)
{
    total.AddCounters(piece.subtree);

    if(piece.split)
    {
        unsigned int ichild = (unsigned int) tree.nodes.size(); // child node position

        tree.nodes.push_back(Node());
        tree.nodes.push_back(Node());

        tree.nodes[inode].type = Node::Split;
        tree.nodes[inode].data = piece.axis;
        tree.nodes[inode].index = ichild;
        tree.nodes[inode].plane = piece.plane;

        Assemble(*piece.left, ichild, total);
        Assemble(*piece.right, ichild + 1, total);
    }
    else
    {
        // The nodes of a finished subtree are in the order they were created. Its root goes into
        // place, the others are appended: node i > 0 of the subtree becomes node base + i.
        unsigned int base = (unsigned int) tree.nodes.size() - 1;
        unsigned int listbase = (unsigned int) tree.lists.size();
        const vector<Node>& sn = piece.subtree.nodes;

        for(size_t i = 0; i < sn.size(); i++)
        {
            Node n = sn[i];

            if(n.type == Node::Split)
                n.index = n.index + base;
            else if(n.data == Node::ObjectList)
                n.index2 = n.index2 + listbase;

            if(i == 0)
                tree.nodes[inode] = n;
            else
                tree.nodes.push_back(n);
        }
        tree.lists.insert(tree.lists.end(), piece.subtree.lists.begin(), piece.subtree.lists.end());

        vector<Node>().swap(piece.subtree.nodes);
        vector<unsigned int>().swap(piece.subtree.lists);
    }
}

// Build the part of the tree below one node.
void BSPTree::Build::Piece::Run(unsigned int thread)
{
    Executor& executor = build.executor;
    const BSPTree& tree = build.tree;

    if(executor.Aborted())
        return;

    unsigned int cnt = (unsigned int) lists.indices.size(); // number of objects

    // A small node is built to the bottom here, with the serial recursion.
    if((cnt < BSP_JOB_GRAIN) || (maxlevel == 0))
    {
        size_t splitbegin[3];
        size_t splitend[3];

        // the lists are used as stacks, which grow to about four entries per object
        if((maxlevel > 0) && (lists.indices.capacity() < size_t(cnt) * 4))
            lists.indices.reserve(size_t(cnt) * 4);
        for(unsigned int axis = 0; axis < 3; axis++)
        {
            if((maxlevel > 0) && (lists.splits[axis].capacity() < size_t(cnt) * 4))
                lists.splits[axis].reserve(size_t(cnt) * 4);
            splitbegin[axis] = 0;
            splitend[axis] = lists.splits[axis].size();
        }

        subtree.nodes.push_back(Node());
        build.BuildRecursive(subtree, lists, build.Sides(thread), 0, 0, cnt, splitbegin, splitend, cell, maxlevel, budget);
        lists.Release();

        executor.AddNodes((unsigned int) subtree.nodes.size());
        return;
    }

    // A large node is weighed and divided by jobs, and its children are spawned.
    const unsigned int depth = tree.depthLimit - maxlevel;

    subtree.maxTreeDepth = depth;

#if BSP_WRITETREE
    if (gFile != nullptr)
        fprintf(gFile, "%*s", depth * 2, "");
#endif

    SweepResult result[3];
    SweepJob sweepx(tree, lists.splits[X].data(), 0, lists.splits[X].size(), cnt, cell, X, budget, result[X]);
    SweepJob sweepy(tree, lists.splits[Y].data(), 0, lists.splits[Y].size(), cnt, cell, Y, budget, result[Y]);
    SweepJob sweepz(tree, lists.splits[Z].data(), 0, lists.splits[Z].size(), cnt, cell, Z, budget, result[Z]);
    Job *sweeps[3] = { &sweepx, &sweepy, &sweepz };

    if(cnt >= BSP_PARALLEL_SWEEP)
        executor.RunAll(thread, sweeps, 3);
    else
    {
        for(unsigned int axis = 0; axis < 3; axis++)
            sweeps[axis]->Run(thread);
    }
    if(executor.Aborted())
        return;

    unsigned int bestaxis;
    size_t bestsplit;

    Choose(result, bestaxis, bestsplit);

    if(bestaxis == Node::NoAxis) // no better split found, so stop at this node
    {
        subtree.nodes.push_back(Node());
        SetObjectNode(subtree, 0, lists.indices.data(), cnt);
        subtree.treeDepthCounter += depth;
        lists.Release();

        executor.AddNodes(1);
        return;
    }

    unsigned char *sides = build.Sides(thread);
    float bestplane = lists.splits[bestaxis][bestsplit].plane;
    unsigned int leftcount = 0;
    unsigned int rightcount = 0;

    Classify(lists.splits[bestaxis].data(), 0, lists.splits[bestaxis].size(), bestsplit, lists.indices.data(), 0, cnt, sides);
    for(unsigned int i = 0; i < cnt; i++)
    {
        unsigned int side = sides[lists.indices[i]];

        leftcount += ((side & InLeft) != 0 ? 1 : 0);
        rightcount += ((side & InRight) != 0 ? 1 : 0);
    }

#if BSP_WRITETREE
    if (gFile != nullptr)
    {
        fprintf(gFile, "| %c = %g ", (int)('x' + bestaxis), bestplane);
        fprintf(gFile, "[%g,%g,%g -> %g,%g,%g]\n",
                cell.pmin[0], cell.pmin[1], cell.pmin[2],
                cell.pmax[0], cell.pmax[1], cell.pmax[2]);
    }
#endif

    left.reset(new Piece(build));
    right.reset(new Piece(build));

    // a child that is built to the bottom by one job uses its lists as stacks, which grow to about
    // four entries per object
    left->lists.indices.reserve(size_t(leftcount) * (leftcount < BSP_JOB_GRAIN ? 4 : 1));
    right->lists.indices.reserve(size_t(rightcount) * (rightcount < BSP_JOB_GRAIN ? 4 : 1));
    for(unsigned int axis = 0; axis < 3; axis++)
    {
        left->lists.splits[axis].reserve(size_t(leftcount) * (leftcount < BSP_JOB_GRAIN ? 4 : 2));
        right->lists.splits[axis].reserve(size_t(rightcount) * (rightcount < BSP_JOB_GRAIN ? 4 : 2));
    }

    // Divide the four lists: each by one job, or, on a large node, in chunks that are counted
    // first, then written. NB this thread's sides stay in use until the divide jobs have run: while
    // it waits for them, the executor lets this thread run no job that could be using them.
    size_t splitcount = lists.splits[X].size(); // the same on every axis
    size_t chunks = max(size_t(1), min(size_t(executor.Threads()), splitcount / BSP_DIVIDE_CHUNK));
    vector<DivideJob> divides;
    vector<Job *> run;

    divides.reserve(chunks * 4);
    for(unsigned int which = 0; which < 4; which++)
    {
        size_t size = (which == 3 ? lists.indices.size() : splitcount);

        for(size_t c = 0; c < chunks; c++)
            divides.push_back(DivideJob(lists, sides, left->lists, right->lists, which, (size * c) / chunks, (size * (c + 1)) / chunks,
                                        chunks == 1 ? DivideJob::Append : DivideJob::Count));
    }
    for(size_t i = 0; i < divides.size(); i++)
        run.push_back(&divides[i]);

    executor.RunAll(thread, run.data(), (unsigned int) run.size());
    if(executor.Aborted())
        return;

    if(chunks > 1)
    {
        for(unsigned int which = 0; which < 4; which++)
        {
            size_t leftsize = 0;
            size_t rightsize = 0;

            for(size_t c = 0; c < chunks; c++)
            {
                DivideJob& job = divides[which * chunks + c];
                size_t l = job.leftcount;
                size_t r = job.rightcount;

                job.leftcount = leftsize;
                job.rightcount = rightsize;
                job.mode = DivideJob::Write;
                leftsize += l;
                rightsize += r;
            }
            if(which == 3)
            {
                left->lists.indices.resize(leftsize);
                right->lists.indices.resize(rightsize);
            }
            else
            {
                left->lists.splits[which].resize(leftsize);
                right->lists.splits[which].resize(rightsize);
            }
        }

        executor.RunAll(thread, run.data(), (unsigned int) run.size());
        if(executor.Aborted())
            return;
    }

    lists.Release();

    // the children share the budget in proportion to their objects
    ShareBudget(budget, double(leftcount), double(rightcount), left->budget, right->budget);

    left->cell = cell;
    left->cell.pmax[bestaxis] = bestplane;
    left->maxlevel = maxlevel - 1;
    right->cell = cell;
    right->cell.pmin[bestaxis] = bestplane;
    right->maxlevel = maxlevel - 1;

    split = true;
    axis = bestaxis;
    plane = bestplane;

    executor.AddNodes(2);

    // NB from here on, the children may be running: nothing of theirs may be touched
    executor.Spawn(right.get());
    executor.Spawn(left.get());
}

// Weigh the split planes of one axis of a node: find the first split that reaches the lowest cost,
// among the splits the node can afford, if it beats the cost of not splitting the node.
//
// The node's objects number cnt, s[i..e) are their splits on this axis, sorted, and budget is the
// number of references to objects the node's subtree may hold.
BSP_NOINLINE void BSPTree::Build::Sweep(const BSPTree& tree, const Split *s, size_t i, size_t e, unsigned int cnt,
                                        const MinMaxBoundingBox& cell, unsigned int axis, double budget, SweepResult& result)
{
    // baseAccessCost is TK1 in Eric's article
    // objectIsectCost is TP in Eric's article
    // childAccessCost is TK3 in Eric's article

    // set bestcost to estimated time for processing unsplit node
    float bestcost = tree.baseAccessCost + (cnt * tree.objectIsectCost);
    float cellsize[5];

    cellsize[X] = cellsize[X + 3] = cell.pmax[X] - cell.pmin[X];
    cellsize[Y] = cellsize[Y + 3] = cell.pmax[Y] - cell.pmin[Y];
    cellsize[Z] =                   cell.pmax[Z] - cell.pmin[Z];

    // enh is node hit expectance
    float enh = cellsize[X] * cellsize[Y] + cellsize[X] * cellsize[Z] + cellsize[Y] * cellsize[Z];
    float enhinv = 1.0f / enh;

    unsigned int pa = 0; // objects only in left side
    unsigned int pb = cnt; // objects only in right side
    unsigned int pab = 0; // objects in both
    float bmin = cell.pmin[axis];
    float bmax = cell.pmax[axis];

    // eph is plane hit expectance
    float eph = cellsize[axis + 1] * cellsize[axis + 2];

    // cph is plane hit relative chance (eph / enh)
    float cph = eph * enhinv;

    // relmul is used to calculate 'r' given the offset into the node
    float relmul = 1.0f / cellsize[axis];

    // chmul is used to calculate cah and cbh once we know r
    float chmul = cellsize[axis] * (cellsize[axis + 1] + cellsize[axis + 2]) * enhinv;

    // constcost is TK1 + TK2 + (1 + CPH) * TK3 in Eric's article
    float constcost = tree.baseAccessCost + ((1.0f + cph) * tree.childAccessCost);

    // since cph/2 is used in the main cost calculation we do the division here to avoid
    // doing it multiple times in the below loop.
    cph *= 0.5;

    result.found = false;
    result.split = 0;

    // Every object of the node overlaps the cell, so all splits up to the near side of
    // the cell are minimum sides: these objects are in the cell from its near side on.
    // NB each is counted once. The previous implementation counted an object that began
    // before the cell twice, which made every split look dearer than it is and so held
    // the tree back; the limits on depth and on references now do that deliberately.
    for(; (i < e) && (s[i].plane <= bmin); i++)
    {
        pab++;
        pb--;
    }

    // the splits inside the cell; none beyond the far side of the cell can be a candidate
    for(; (i < e) && (s[i].plane < bmax); i++)
    {
        float plane = s[i].plane;

        if(s[i].se == Split::Max) // leaving object
        {
            pa++;
            pab--;
        }

        float r = (plane - cell.pmin[axis]) * relmul; // range 0.0 (close boundary) to 1.0 (far boundary)
        float cah = r * chmul;                        // chance of 'a' hit
        float cbh = (1.0f - r) * chmul;               // chance of 'b' hit

        // cost function as presented in Ray Tracing News Vol. 17 No. 1 by Eric Haines [trf]
        // NB cph has been pre-divided by 2 and missChance has had 1.0 added to it.
        float cost = constcost + (tree.objectIsectCost * (pab + (cph  * ((tree.missChance * pa) + (tree.missChance * pb))) + (cah * pa) + (cbh * pb)));

        // the node must be able to afford the objects that go into both children
        if((cost < bestcost) && ((double(cnt) + double(pab)) <= budget))
        {
            bestcost = cost;
            result.split = i;
            result.found = true;
        }

        if(s[i].se == Split::Min) // entering object
        {
            pab++;
            pb--;
        }
    }

    result.cost = bestcost;
}

// Choose the split from the best of each axis, exactly as one running minimum over the axes in turn
// would: an axis's best replaces the best so far only if it is strictly cheaper.
void BSPTree::Build::Choose(const SweepResult *result, unsigned int& bestaxis, size_t& bestsplit)
{
    float bestcost = 0.0f;

    bestaxis = Node::NoAxis;
    bestsplit = 0;
    for(unsigned int axis = 0; axis < 3; axis++)
    {
        if((result[axis].found == true) && ((bestaxis == Node::NoAxis) || (result[axis].cost < bestcost)))
        {
            bestcost = result[axis].cost;
            bestsplit = result[axis].split;
            bestaxis = axis;
        }
    }
}

// The children share the budget in proportion to their objects.
BSP_NOINLINE void BSPTree::Build::ShareBudget(double budget, double leftcount, double rightcount, double& leftbudget, double& rightbudget)
{
    leftbudget = budget * (leftcount / (leftcount + rightcount));
    rightbudget = budget - leftbudget;
}

// Find the side of each object from where its splits are: the splits before the mid-point
// belong to the left child, the others to the right child.
//
// The mid-point goes between the maximum sides and the minimum sides at the split plane
// (in sorted order the maximum sides come first). An object that ends at the plane thus
// goes into the left child only and one that starts there into the right child only,
// whichever of them the best split happened to be found at.
void BSPTree::Build::Classify(const Split *s, size_t splitbegin, size_t splitend, size_t bestsplit,
                              const unsigned int *indices, unsigned int indexbegin, unsigned int indexend, unsigned char *sides)
{
    float bestplane = s[bestsplit].plane;

    // if the best split is at the maximum side, the split goes
    // into the left child, otherwise it goes into the right side
    // and thus the mid-point for sorting has to be moved [trf]
    if(s[bestsplit].se == Split::Max)
        bestsplit++;

    while((bestsplit < splitend) && (s[bestsplit].plane == bestplane) && (s[bestsplit].se == Split::Max))
        bestsplit++;
    while((bestsplit > splitbegin) && (s[bestsplit - 1].plane == bestplane) && (s[bestsplit - 1].se == Split::Min))
        bestsplit--;

    for(unsigned int i = indexbegin; i < indexend; i++)
        sides[indices[i]] = 0;
    for(size_t i = splitbegin; i < bestsplit; i++)
        sides[s[i].index] |= InLeft;
    for(size_t i = bestsplit; i < splitend; i++)
        sides[s[i].index] |= InRight;
}

void BSPTree::build(const Progress& progress, Executor& executor, const Objects& objects,
                    unsigned int& totalnodes, unsigned int& splitnodes, unsigned int& objectnodes, unsigned int& emptynodes,
                    unsigned int& maxobjects, float& averageobjects, unsigned int& maxdepth, float& averagedepth,
                    unsigned int& aborts, float& averageaborts, float& averageabortobjects, const UCS2String& inputFile)
{
    MinMaxBoundingBox bbox;
    Subtree total;

    lastProgressNodeCounter = 0;

    progress(0);

    bbox.pmin[X] = BOUND_HUGE;
    bbox.pmin[Y] = BOUND_HUGE;
    bbox.pmin[Z] = BOUND_HUGE;

    bbox.pmax[X] = -BOUND_HUGE;
    bbox.pmax[Y] = -BOUND_HUGE;
    bbox.pmax[Z] = -BOUND_HUGE;

#if BSP_WRITEBOUNDS || BSP_READNODES || BSP_WRITETREE
    string tempstr = UCS2toASCIIString(inputFile);
    if (tempstr.empty() == true)
        tempstr = "default";
    string::size_type pos = tempstr.find_last_of('.');
    if (pos != string::npos)
        tempstr.erase(pos);
#endif

#if BSP_READNODES
    // find bounding box containing all objects
    for(unsigned int i = 0; i < objects.size(); i++)
    {
        bbox.pmin[X] = min(bbox.pmin[X], objects.GetMin(X, i));
        bbox.pmin[Y] = min(bbox.pmin[Y], objects.GetMin(Y, i));
        bbox.pmin[Z] = min(bbox.pmin[Z], objects.GetMin(Z, i));

        bbox.pmax[X] = max(bbox.pmax[X], objects.GetMax(X, i));
        bbox.pmax[Y] = max(bbox.pmax[Y], objects.GetMax(Y, i));
        bbox.pmax[Z] = max(bbox.pmax[Z], objects.GetMax(Z, i));
    }
#else
    Build treebuild(*this, executor, objects.size());

    // find bounding box containing all objects
    treebuild.ReadBounds(progress, objects, bbox);
#endif

#if BSP_WRITEBOUNDS
    FILE *bb = fopen(string(tempstr + ".bounds").c_str(), "w");

    if (bb != nullptr)
    {
        fprintf(bb, "%d\n", objects.size());
        for(unsigned int i = 0; i < objects.size(); i++)
            fprintf(bb, "%f %f %f %f %f %f\n",
                    objects.GetMin(X, i), objects.GetMin(Y, i), objects.GetMin(Z, i),
                    objects.GetMax(X, i), objects.GetMax(Y, i), objects.GetMax(Z, i));
        fprintf(bb, "%f %f %f %f %f %f\n",
                bbox.pmin[X], bbox.pmin[Y], bbox.pmin[Z], bbox.pmax[X], bbox.pmax[Y], bbox.pmax[Z]);
        fflush(bb);
        fclose(bb);
    }
#endif

    // remember the box for intersection testing, padded as the splits are; the padding is monotone,
    // so the padded box around all objects is the box around all padded objects (the build itself
    // keeps the unpadded box as the cell of the root node)
    bmin = Vector3d(PadDown(bbox.pmin[X]), PadDown(bbox.pmin[Y]), PadDown(bbox.pmin[Z]));
    bmax = Vector3d(PadUp(bbox.pmax[X]), PadUp(bbox.pmax[Y]), PadUp(bbox.pmax[Z]));

#if BSP_WRITETREE
    // NB with more than one thread, the lines of different subtrees are interleaved
    gFile = fopen(string(tempstr + ".tree").c_str(), "w");

    if (gFile != nullptr)
    {
        fprintf(gFile, "> %f %f %f %f %f %f\n", bbox.pmin[X], bbox.pmin[Y], bbox.pmin[Z], bbox.pmax[X], bbox.pmax[Y], bbox.pmax[Z]);
        fprintf(gFile, "T %d\n", objects.size());
    }
#endif

#if BSP_READNODES
    FILE *infile = fopen(string(tempstr + ".nodes").c_str(), "r");
    if (infile == nullptr)
        throw POV_EXCEPTION(kCannotOpenFileErr, "Cannot open BSP nodes file (BSP_READNODES == true, tree generation disabled)");
    try
    {
        ValidateBounds(infile, objects);
    }
    catch(pov_base::Exception& e)
    {
#if BSP_WRITETREE
        if (gFile != nullptr)
            fclose (gFile);
#endif
        if ((e.codevalid() != false) && (e.code() == kFileDataErr))
        {
            int line = 0;
            char str[1024];
            long pos = ftell(infile);
            fseek(infile, 0, SEEK_SET);
            while (fgets(str, sizeof(str) - 1, infile) != nullptr)
            {
                line++;
                if (ftell(infile) >= pos)
                {
                    fclose (infile);
                    sprintf (str, "%s.nodes line %d: %s", tempstr.c_str(), line, e.what());
                    throw POV_EXCEPTION(e.code(), str);
                }
            }
        }
        fclose (infile);
        throw;
    }
    total.nodes.push_back(Node());
    ReadRecursive(progress, infile, total, 0, 0, objects.size() - 1);
    fclose(infile);
    nodes.swap(total.nodes);
    lists.swap(total.lists);
#else
    // Unless the user sets a maximum depth, let it follow the number of objects. A tree that
    // divides its objects evenly needs log2(objects) levels; the factor leaves room for the
    // uneven divisions a good tree makes, and for cutting off empty space.
    depthLimit = maxDepth;
    if(depthLimit == 0)
    {
        float levels = AUTO_DEPTH_BASE + AUTO_DEPTH_FACTOR * (log(float(max(objects.size(), 1u))) / log(2.0f));

        depthLimit = min((unsigned int) MAX_BSP_TREE_LEVEL, (unsigned int) ceil(levels));
    }

    treebuild.BuildTree(progress, bbox, total);
#endif

#if BSP_WRITETREE
    if (gFile != nullptr)
    {
        fflush(gFile);
        fclose(gFile);
    }
#endif

    progress((unsigned int) nodes.size());

    unsigned int nodesoftypeobject = total.emptyNodeCounter + total.objectNodeCounter; // number of terminal nodes

    totalnodes = (unsigned int) nodes.size();
    splitnodes = totalnodes - nodesoftypeobject;
    objectnodes = total.objectNodeCounter;
    emptynodes = total.emptyNodeCounter;
    maxobjects = total.maxObjectsInNode;
    averageobjects = float(double(total.objectsInTreeCounter) / double(nodesoftypeobject));
    maxdepth = total.maxTreeDepth;
    averagedepth = float(double(total.treeDepthCounter) / double(nodesoftypeobject));
    aborts = total.maxTreeDepthNodes;
    if(aborts > 0)
    {
        averageaborts = float(double(aborts) / double(nodesoftypeobject));
        averageabortobjects = float(double(total.objectsAtMaxDepthCounter) / double(aborts));
    }
    else
    {
        averageaborts = 0.0f;
        averageabortobjects = 0.0f;
    }

    // free up unused allocation in lists and nodes
    if(lists.capacity() > lists.size())
    {
        vector<unsigned int> tmplists;
        tmplists.swap(lists);
        lists = tmplists;
    }

    if(nodes.capacity() > nodes.size())
    {
        vector<Node> tmpnodes;
        tmpnodes.swap(nodes);
        nodes = tmpnodes;
    }
}

void BSPTree::clear()
{
    nodes.clear();
    lists.clear();
}

// Build the subtree of a node, with the serial recursion.
//
// The node's objects are lists.indices[indexbegin..indexend), in ascending order. For each axis,
// lists.splits[axis][splitbegin[axis]..splitend[axis]) holds the splits (the minimum and the maximum
// side) of the node's objects, sorted. Every object of the node overlaps the node's cell on all
// three axes: the splits are padded, and an object is only put into a child it reaches into.
//
// budget is the number of references to objects the subtree may hold. Splitting a node puts
// the objects that cross the plane into both children; a plane is only a candidate if the node
// can afford that, and the children share the node's budget in proportion to their objects.
// Together with the depth limit this bounds the tree where objects overlap heavily: there the
// cost function alone keeps finding a split worth making, down to cells that no ray is likely
// to visit, and the tree outgrows the scene by orders of magnitude.
//
// The node's ranges are consumed: the left child's lists are formed in place and the right
// child's lists are pushed onto the ends of the vectors, which thus work as stacks.
void BSPTree::Build::BuildRecursive(Subtree& st, Lists& lists, unsigned char *sides, unsigned int inode, unsigned int indexbegin, unsigned int indexend,
                                    const size_t *splitbegin, const size_t *splitend, MinMaxBoundingBox& cell, unsigned int maxlevel, double budget)
{
    const unsigned int depth = tree.depthLimit - maxlevel;

    st.maxTreeDepth = max(st.maxTreeDepth, depth);

#if BSP_WRITETREE
    if (gFile != nullptr)
        fprintf(gFile, "%*s", depth * 2, "");
#endif

    unsigned int cnt = indexend - indexbegin; // number of objects

    // stop if there are no more objects
    if(cnt == 0)
    {
#if BSP_WRITETREE
        if (gFile != nullptr)
            fprintf(gFile, "*\n");
#endif

        st.nodes[inode].type = Node::Object;
        st.nodes[inode].data = Node::Empty;
        st.nodes[inode].index = 0;

        st.emptyNodeCounter++;
        st.treeDepthCounter += depth;
        return;
    }

    // stop if maximum split recursion level reached or we only have one object
    if((maxlevel == 0) || (cnt == 1))
    {
        SetObjectNode(st, inode, &lists.indices[indexbegin], cnt);

        if(maxlevel == 0)
        {
            st.maxTreeDepthNodes++;
            st.objectsAtMaxDepthCounter += cnt;
        }
        st.treeDepthCounter += depth;
        return;
    }

    // find best split axis and plane
    SweepResult result[3];
    unsigned int bestaxis;
    size_t bestsplit;

    for(unsigned int axis = 0; axis < 3; axis++)
    {
        SweepJob sweep(tree, lists.splits[axis].data(), splitbegin[axis], splitend[axis], cnt, cell, axis, budget, result[axis]);

        sweep.Run(0);
    }

    Choose(result, bestaxis, bestsplit);

    if(bestaxis == Node::NoAxis) // no better split found, so stop at this node
    {
        SetObjectNode(st, inode, &lists.indices[indexbegin], cnt);

        st.treeDepthCounter += depth;
    }
    else // better split found, so create child nodes
    {
        unsigned int ichild = (unsigned int) st.nodes.size(); // child node position
        float bestplane = lists.splits[bestaxis][bestsplit].plane;
        float ptemp = 0.0f;

        // create child nodes
        st.nodes.push_back(Node());
        st.nodes.push_back(Node());

        // set current node
        st.nodes[inode].type = Node::Split;
        st.nodes[inode].data = bestaxis;
        st.nodes[inode].index = ichild;
        st.nodes[inode].plane = bestplane;

        Classify(lists.splits[bestaxis].data(), splitbegin[bestaxis], splitend[bestaxis], bestsplit, lists.indices.data(), indexbegin, indexend, sides);

#if BSP_WRITETREE
        if (gFile != nullptr)
        {
            fprintf(gFile, "| %c = %g ", (int)('x' + bestaxis), bestplane);
            fprintf(gFile, "[%g,%g,%g -> %g,%g,%g]\n",
                    cell.pmin[0], cell.pmin[1], cell.pmin[2],
                    cell.pmax[0], cell.pmax[1], cell.pmax[2]);
        }
#endif

        // Divide the objects: the left child's list replaces this node's list in place, the right
        // child's list goes onto the end. Both stay in ascending order.
        // NB push_back may move the vector, so no pointers or iterators are kept here.
        vector<unsigned int>& indices = lists.indices;
        unsigned int leftend = indexbegin;
        unsigned int rightbegin = (unsigned int) indices.size();
        for(unsigned int i = indexbegin; i < indexend; i++)
        {
            unsigned int index = indices[i];
            unsigned int side = sides[index];

            if((side & InRight) != 0)
                indices.push_back(index);
            if((side & InLeft) != 0)
                indices[leftend++] = index;
        }
        unsigned int rightend = (unsigned int) indices.size();

        // Divide the splits of each axis the same way. A list that is filtered stays sorted.
        size_t leftsplitend[3];
        size_t rightsplitbegin[3];
        size_t rightsplitend[3];

        for(unsigned int axis = 0; axis < 3; axis++)
        {
            vector<Split>& sp = lists.splits[axis];
            size_t lend = splitbegin[axis];

            rightsplitbegin[axis] = sp.size();
            for(size_t i = splitbegin[axis], e = splitend[axis]; i < e; i++)
            {
                Split s = sp[i];
                unsigned int side = sides[s.index];

                if((side & InRight) != 0)
                    sp.push_back(s);
                if((side & InLeft) != 0)
                    sp[lend++] = s;
            }
            leftsplitend[axis] = lend;
            rightsplitend[axis] = sp.size();
        }

        // the children share the budget in proportion to their objects
        double leftbudget;
        double rightbudget;

        ShareBudget(budget, double(leftend - indexbegin), double(rightend - rightbegin), leftbudget, rightbudget);

        // split left cell
        ptemp = cell.pmax[bestaxis];
        cell.pmax[bestaxis] = bestplane;
        BuildRecursive(st, lists, sides, ichild, indexbegin, leftend, splitbegin, leftsplitend, cell, maxlevel - 1, leftbudget);
        cell.pmax[bestaxis] = ptemp;

        // split right cell
        ptemp = cell.pmin[bestaxis];
        cell.pmin[bestaxis] = bestplane;
        BuildRecursive(st, lists, sides, ichild + 1, rightbegin, rightend, rightsplitbegin, rightsplitend, cell, maxlevel - 1, rightbudget);
        cell.pmin[bestaxis] = ptemp;

        // the efficiency of this code depends on the assumption that resize() does not
        // de-allocate memory when truncating a vector.
        indices.resize(rightbegin);
        lists.splits[X].resize(rightsplitbegin[X]);
        lists.splits[Y].resize(rightsplitbegin[Y]);
        lists.splits[Z].resize(rightsplitbegin[Z]);
    }
}

void BSPTree::Build::SetObjectNode(Subtree& st, unsigned int inode, const unsigned int *objects, unsigned int count)
{
#if BSP_WRITETREE
    if (gFile != nullptr)
    {
        fprintf(gFile, "# (%d) ", count);
        for(unsigned int i = 0; i < count; i++)
            fprintf(gFile, " %d", objects[i]);
        fprintf(gFile, "\n");
    }
#endif

    st.objectNodeCounter++;

    // single object
    if(count == 1)
    {
        st.nodes[inode].type = Node::Object;
        st.nodes[inode].data = Node::SingleObject;
        st.nodes[inode].index = objects[0];

        st.maxObjectsInNode = max(st.maxObjectsInNode, (unsigned int)1);
        st.objectsInTreeCounter += 1;
    }
    // double object
    else if(count == 2)
    {
        st.nodes[inode].type = Node::Object;
        st.nodes[inode].data = Node::DoubleObject;
        st.nodes[inode].index = objects[0];
        st.nodes[inode].index2 = objects[1];

        st.maxObjectsInNode = max(st.maxObjectsInNode, (unsigned int)2);
        st.objectsInTreeCounter += 2;
    }
    // object list
    else
    {
        unsigned int s((unsigned int) st.lists.size());

        st.nodes[inode].type = Node::Object;
        st.nodes[inode].data = Node::ObjectList;
        st.nodes[inode].index = count; // length of list
        st.nodes[inode].index2 = s; // list offset

        // Note: It is actually *much* faster with the Microsoft STL for large trees to not call lists.reserve() here! [cjc] Need to check this for other STL implementations... [trf]
        // lists.reserve(s + c);

        // Note: This could first search for an already existing sequence of the same objects
        // and then adjust the value of index2 accordingly, which would reduce memory consumption [trf]
        st.lists.insert(st.lists.end(), objects, objects + count);

        st.maxObjectsInNode = max(st.maxObjectsInNode, count);
        st.objectsInTreeCounter += count;
    }
}

char *BSPTree::GetLine(char *str, int len, FILE *infile)
{
    char *s;

    while ((s = fgets(str, len, infile)) != nullptr)
    {
        while(isspace(*s))
            s++;
        if(*s == '\0')
            continue;
        if(*s != '/')
            break;
        if(*++s != '/')
            throw POV_EXCEPTION(kFileDataErr, "Invalid character in node file");
    }
    if (s == nullptr)
        throw POV_EXCEPTION(kFileDataErr, "Unexpected EOF in node file");
    return s;
}

void BSPTree::ValidateBounds(FILE *infile, const Objects& objects)
{
    int count;
    char str[1024];

    if(sscanf(GetLine(str, sizeof(str), infile), "%d\n", &count) != 1)
        throw POV_EXCEPTION(kFileDataErr, "Expected count of objects at start of node file");
    if(count != objects.size())
        throw POV_EXCEPTION(kFileDataErr, "Object count in node file does not match parsed file");
    for(unsigned int i = 0; i < objects.size(); i++)
    {
        // since runtime libraries use double internally when dealing with float
        // types, we scan in and compare as double rather than float to avoid
        // additional float->double->float conversions, which make comparison
        // less precise.
        double llx1, lly1, llz1, urx1, ury1, urz1;
        if (sscanf(GetLine(str, sizeof(str), infile), "%lf %lf %lf %lf %lf %lf\n", &llx1, &lly1, &llz1, &urx1, &ury1, &urz1) != 6)
            throw POV_EXCEPTION(kFileDataErr, "Failed to parse bounds line in node file");

        double llx2, lly2, llz2, urx2, ury2, urz2;
        llx2 = objects.GetMin(X, i);
        lly2 = objects.GetMin(Y, i);
        llz2 = objects.GetMin(Z, i);
        urx2 = objects.GetMax(X, i);
        ury2 = objects.GetMax(Y, i);
        urz2 = objects.GetMax(Z, i);

        if ((fabs (llx1 - llx2) > 0.00001) ||
            (fabs (lly1 - lly2) > 0.00001) ||
            (fabs (llz1 - llz2) > 0.00001) ||
            (fabs (urx1 - urx2) > 0.00001) ||
            (fabs (ury1 - ury2) > 0.00001) ||
            (fabs (urz1 - urz2) > 0.00001))
            throw POV_EXCEPTION(kFileDataErr, "Node file bounds do not match that of parsed file");
    }
    GetLine(str, sizeof(str), infile);
    if (*GetLine(str, sizeof(str), infile) != '-')
        throw POV_EXCEPTION(kFileDataErr, "Invalid separator line in node file");
}

void BSPTree::ReadRecursive(const Progress& progress, FILE *infile, Subtree& tree, unsigned int inode, unsigned int level, unsigned int maxIndex)
{
    if (level == MAX_BSP_TREE_LEVEL)
        throw POV_EXCEPTION(kFileDataErr, "Depth in node file exceeded MAX_BSP_TREE_LEVEL");

    if((tree.nodes.size() - lastProgressNodeCounter) > NODE_PROGRESS_INTERVAL)
    {
        lastProgressNodeCounter = (unsigned int) tree.nodes.size();
        progress(lastProgressNodeCounter);
    }

    tree.maxTreeDepth = max(tree.maxTreeDepth, level);
    int c = fgetc(infile); // read node type

    if(c == '|') // split node
    {
        unsigned int ichild = (unsigned int) tree.nodes.size(); // child node position
        unsigned int bestaxis = 0;
        float bestplane = 0.0f;

        if(fscanf(infile, " %u %f\n", &bestaxis, &bestplane) != 2) // read axis and plane
            throw POV_EXCEPTION(kFileDataErr, "Expected axis and plane whilst reading node file");

#if BSP_WRITETREE
        if (gFile != nullptr)
            fprintf(gFile, "%*s| %c = %g\n", level * 2, "", 'x' + bestaxis, bestplane);
#endif

        // create child nodes
        tree.nodes.push_back(Node());
        tree.nodes.push_back(Node());

        // set current node
        tree.nodes[inode].type = Node::Split;
        tree.nodes[inode].data = bestaxis;
        tree.nodes[inode].index = ichild;
        tree.nodes[inode].plane = bestplane;

        // left cell
        ReadRecursive(progress, infile, tree, ichild, level + 1, maxIndex);

        // right cell
        ReadRecursive(progress, infile, tree, ichild + 1, level + 1, maxIndex);
    }
    else if(c == '#') // object node
    {
        unsigned int cnt = 0;

        if(fscanf(infile, " %u", &cnt) != 1) // read number of objects
            throw POV_EXCEPTION(kFileDataErr, "Expected number of objects whilst reading node file");

        vector<unsigned int> ind(cnt);

        tree.treeDepthCounter += level;

        if (cnt == 0)
        {
#if BSP_WRITETREE
            if (gFile != nullptr)
                fprintf(gFile, "%*s*\n", level * 2, "");
#endif
            tree.nodes[inode].type = Node::Object;
            tree.nodes[inode].data = Node::Empty;
            tree.nodes[inode].index = 0;
            tree.emptyNodeCounter++;
            fscanf(infile, "\n");
            return;
        }

        if(level == MAX_BSP_TREE_LEVEL - 1)
        {
            tree.maxTreeDepthNodes++;
            tree.objectsAtMaxDepthCounter += cnt;
        }

        for(unsigned int i = 0; i < cnt; i++)
        {
            if(fscanf(infile, " %u", &ind[i]) != 1) // read object index
                throw POV_EXCEPTION(kFileDataErr, "Expected object index whilst reading node file");
            if(ind[i] > maxIndex)
                throw POV_EXCEPTION(kFileDataErr, "Invalid object index in node file");
        }

        fscanf(infile, "\n");

#if BSP_WRITETREE
        if (gFile != nullptr)
            fprintf(gFile, "%*s", level * 2, "");
#endif

        Build::SetObjectNode(tree, inode, ind.data(), (unsigned int) ind.size());
    }
    else
    {
        throw POV_EXCEPTION(kFileDataErr, "Unexpected character in node file");
    }
}


BSPIntersectFunctor::BSPIntersectFunctor(Intersection& bi, const Ray& r, vector<ObjectPtr>& objs, TraceThreadData *t) :
    found(false),
    bestisect(bi),
    ray(r),
    objects(objs),
    traceThreadData(t)
{
    Vector3d tmp(1.0 / ray.GetDirection()[X], 1.0 / ray.GetDirection()[Y], 1.0 /ray.GetDirection()[Z]);
    origin = BBoxVector3d(ray.Origin);
    invdir = BBoxVector3d(tmp);
    variant = (BBoxDirection)((int(invdir[X] < 0.0) << 2) | (int(invdir[Y] < 0.0) << 1) | int(invdir[Z] < 0.0));
}

bool BSPIntersectFunctor::operator()(unsigned int index, double& maxdist)
{
    ObjectPtr object = objects[index];
    Intersection isect;

    if(Find_Intersection(&isect, object, ray, variant, origin, invdir, traceThreadData) && (isect.Depth <= maxdist))
    {
        if(isect.Depth < bestisect.Depth)
        {
            bestisect = isect;
            found = true;
            maxdist = bestisect.Depth;
        }
    }

    return found;
}

bool BSPIntersectFunctor::operator()() const
{
    return found;
}


BSPIntersectCondFunctor::BSPIntersectCondFunctor(Intersection& bi, const Ray& r, vector<ObjectPtr>& objs, TraceThreadData *t,
                                                 const RayObjectCondition& prec, const RayObjectCondition& postc) :
    found(false),
    bestisect(bi),
    ray(r),
    objects(objs),
    traceThreadData(t),
    precondition(prec),
    postcondition(postc)
{
    Vector3d tmp(1.0 / ray.GetDirection()[X], 1.0 / ray.GetDirection()[Y], 1.0 /ray.GetDirection()[Z]);
    origin = BBoxVector3d(ray.Origin);
    invdir = BBoxVector3d(tmp);
    variant = (BBoxDirection)((int(invdir[X] < 0.0) << 2) | (int(invdir[Y] < 0.0) << 1) | int(invdir[Z] < 0.0));
}

bool BSPIntersectCondFunctor::operator()(unsigned int index, double& maxdist)
{
    ObjectPtr object = objects[index];

    if(precondition(ray, object, 0.0) == true)
    {
        Intersection isect;

        if(Find_Intersection(&isect, object, ray, variant, origin, invdir, postcondition, traceThreadData) && (isect.Depth <= maxdist))
        {
            if(isect.Depth < bestisect.Depth)
            {
                bestisect = isect;
                found = true;
                maxdist = bestisect.Depth;
            }
        }
    }

    return found;
}

bool BSPIntersectCondFunctor::operator()() const
{
    return found;
}


BSPInsideCondFunctor::BSPInsideCondFunctor(Vector3d o, vector<ObjectPtr>& objs, TraceThreadData *t,
                                           const PointObjectCondition& prec, const PointObjectCondition& postc) :
    found(false),
    origin(o),
    objects(objs),
    precondition(prec),
    postcondition(postc),
    threadData(t)
{
}

bool BSPInsideCondFunctor::operator()(unsigned int index)
{
    ObjectPtr object = objects[index];
    if(precondition(origin, object))
        if(Inside_BBox(origin, object->BBox) && object->Inside(origin, threadData))
            if(postcondition(origin, object))
                found = true;
    return found;
}

bool BSPInsideCondFunctor::operator()() const
{
    return found;
}

}
