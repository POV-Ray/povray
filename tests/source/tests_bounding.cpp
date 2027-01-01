//******************************************************************************
///
/// @file tests/source/tests_bounding.cpp
///
/// POV-Ray unit tests for bounding: how bounding boxes are stored
/// (@ref core/bounding/boundingbox.h) and the BSP tree (@ref core/bounding/bsptree.h).
///
/// The BSP tests build trees over boxes made by a fixed generator, without a scene: the
/// tree only ever sees its objects through @ref pov::BSPTree::Objects. What they check
/// is the one promise the traversal makes: it hands over every object whose box the ray
/// passes through. Which objects those are is worked out here by testing every box.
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
#include <limits>
#include <sstream>
#include <string>
#include <vector>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "core/coretypes.h"
#include "core/bounding/boundingbox.h"
#include "core/bounding/bsptree.h"

// this must be the last file included
#include "base/povdebug.h"

using pov::BasicRay;
using pov::BoundingBox;
using pov::BSPTree;
using pov::Vector3d;
using pov_base::UCS2String;

namespace
{

//******************************************************************************
// Helpers
//******************************************************************************

/// A random number generator that gives the same numbers on every platform.
class Generator
{
    public:
        explicit Generator(unsigned long long seed) : state(seed) { }

        /// A number from 0 (included) to 1 (excluded).
        double Next()
        {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            return double(state >> 11) * (1.0 / 9007199254740992.0);
        }

        double Range(double low, double high) { return low + (high - low) * Next(); }
        unsigned int Index(unsigned int count) { return (unsigned int) (Next() * count); }

    private:
        unsigned long long state;
};

/// The boxes a tree is built over. Each is stored as the renderer stores a bounding box.
class Boxes : public BSPTree::Objects
{
    public:
        std::vector<BoundingBox> boxes;
        std::vector<int> flatAxis; ///< the axis along which a box has no thickness, or -1

        virtual unsigned int size() const override { return (unsigned int) boxes.size(); }
        virtual float GetMin(unsigned int axis, unsigned int i) const override { return boxes[i].pmin[axis]; }
        virtual float GetMax(unsigned int axis, unsigned int i) const override { return boxes[i].pmax[axis]; }

        void Add(const Vector3d& low, const Vector3d& high, int flat = -1)
        {
            BoundingBox box;
            Make_BBox_from_min_max(box, low, high);
            boxes.push_back(box);
            flatAxis.push_back(flat);
        }
};

/// A test scene: mostly small boxes near the origin, some flat ones (also far out, where single
/// precision can no longer hold a small padding), and some large ones that reach across the origin.
void MakeBoxes(Boxes& set, unsigned int count, unsigned long long seed)
{
    Generator g(seed);
    for (unsigned int i = 0; i < count; i++)
    {
        unsigned int kind = i % 10;
        if (kind == 8)
        {
            // flat, axis-aligned; every other one lies at a coordinate beyond 256
            int axis = int(g.Index(3));
            Vector3d centre(g.Range(-60, 60), g.Range(-60, 60), g.Range(-60, 60));
            if ((i / 10) % 2 == 1)
                centre[axis] = (g.Next() < 0.5 ? -1.0 : 1.0) * g.Range(256, 400);
            Vector3d half(g.Range(0.5, 4), g.Range(0.5, 4), g.Range(0.5, 4));
            half[axis] = 0.0;
            set.Add(centre - half, centre + half, axis);
        }
        else if (kind == 9)
        {
            // large, placed so that many reach across the origin from far away
            Vector3d a(g.Range(-500, 20), g.Range(-500, 20), g.Range(-500, 20));
            Vector3d b(g.Range(-20, 500), g.Range(-20, 500), g.Range(-20, 500));
            Vector3d centre = (a + b) * 0.5;
            Vector3d half = (b - a) * 0.5 * g.Range(0.02, 0.2);
            for (int k = 0; k < 3; k++)
                half[k] = std::fabs(half[k]); // (near the origin, the two corners may be the other way round)
            set.Add(centre - half, centre + half);
        }
        else
        {
            Vector3d centre(g.Range(-60, 60), g.Range(-60, 60), g.Range(-60, 60));
            Vector3d half(g.Range(0.05, 3), g.Range(0.05, 3), g.Range(0.05, 3));
            set.Add(centre - half, centre + half);
        }
    }
}

class NoProgress : public BSPTree::Progress
{
    public:
        virtual void operator()(unsigned int) const override { }
};

/// Runs every job of the build on the calling thread, while telling the build that it has
/// @a reported threads. The build divides its work by that number, so this shows whether
/// the tree depends on the division, without the test depending on how threads are scheduled.
class SerialExecutor : public BSPTree::Executor
{
    public:
        explicit SerialExecutor(unsigned int reported) : threads(reported), nodes(0) { }

        virtual unsigned int Threads() const override { return threads; }
        virtual void Spawn(BSPTree::Job *job) override { spawned.push_back(job); }

        virtual void RunAll(unsigned int thread, BSPTree::Job **jobs, unsigned int count) override
        {
            for (unsigned int i = 0; i < count; i++)
                jobs[i]->Run(thread);
        }

        virtual void WaitAll(const BSPTree::Progress& progress) override
        {
            while (spawned.empty() == false)
            {
                BSPTree::Job *job = spawned.back();
                spawned.pop_back();
                job->Run(0);
                progress(nodes);
            }
        }

        virtual bool Aborted() const override { return false; }
        virtual void AddNodes(unsigned int count) override { nodes += count; }

    private:
        std::vector<BSPTree::Job *> spawned;
        unsigned int threads;
        unsigned int nodes;
};

/// What a build reports about its tree.
struct TreeFigures
{
    unsigned int nodes, splitNodes, objectNodes, emptyNodes, maxObjects, maxDepth, aborts;
    float averageObjects, averageDepth, averageAborts, averageAbortObjects;

    std::string Text() const
    {
        std::ostringstream s;
        s << nodes << " nodes (" << splitNodes << " split, " << objectNodes << " object, " << emptyNodes << " empty), "
          << "max objects " << maxObjects << ", max depth " << maxDepth << ", average depth " << averageDepth
          << ", average objects " << averageObjects << ", stopped " << aborts;
        return s.str();
    }
};

void BuildTree(BSPTree& tree, const Boxes& set, unsigned int reportedThreads, TreeFigures& f)
{
    NoProgress progress;
    SerialExecutor executor(reportedThreads);
    tree.build(progress, executor, set,
               f.nodes, f.splitNodes, f.objectNodes, f.emptyNodes,
               f.maxObjects, f.averageObjects, f.maxDepth, f.averageDepth,
               f.aborts, f.averageAborts, f.averageAbortObjects, UCS2String());
}

/// Records the objects a traversal hands over, in order, and never claims a hit, so that
/// the traversal goes on to the end of the ray.
class Recorder : public BSPTree::Intersect
{
    public:
        std::vector<unsigned int> visited;

        virtual bool operator()(unsigned int index, double&) override { visited.push_back(index); return false; }
        virtual bool operator()() const override { return false; }
};

std::vector<unsigned int> Traverse(BSPTree& tree, BSPTree::Mailbox& mailbox, const BasicRay& ray, double maxdist)
{
    Recorder recorder;
    mailbox.clear();
    tree(ray, recorder, mailbox, maxdist);
    return recorder.visited;
}

/// Whether the ray certainly passes through the box between depth 0 and @a maxdist: through its
/// inside, for a stretch of some length. A ray that only touches a box, or runs along one of its
/// faces, is left out: there the answer rests on rounding, and the tree may take either view.
/// A flat box has no inside; for it the ray must cross its plane at a clear angle, at a point
/// well within the box's other two extents.
bool CertainlyThrough(const BoundingBox& box, int flat, const BasicRay& ray, double maxdist)
{
    if (flat >= 0)
    {
        double d = ray.Direction[flat];
        if (std::fabs(d) < 1.0e-3)
            return false;
        double t = (0.5 * (double(box.pmin[flat]) + double(box.pmax[flat])) - ray.Origin[flat]) / d;
        if ((t < 1.0e-3) || (t > maxdist - 1.0e-3))
            return false;
        for (int k = 0; k < 3; k++)
        {
            if (k != flat)
            {
                double p = ray.Origin[k] + t * ray.Direction[k];
                if ((p < double(box.pmin[k]) + 1.0e-4) || (p > double(box.pmax[k]) - 1.0e-4))
                    return false;
            }
        }
        return true;
    }

    double t0 = 0.0, t1 = maxdist;
    for (int k = 0; k < 3; k++)
    {
        double lo = box.pmin[k], hi = box.pmax[k];
        double o = ray.Origin[k], d = ray.Direction[k];
        if (d == 0.0)
        {
            if ((o <= lo) || (o >= hi))
                return false;
        }
        else
        {
            double ta = (lo - o) / d, tb = (hi - o) / d;
            t0 = std::max(t0, std::min(ta, tb));
            t1 = std::min(t1, std::max(ta, tb));
        }
    }
    return (t1 - t0 > 1.0e-6);
}

/// Checks one ray: every box the ray certainly passes through must be among those handed over.
/// Returns the number of boxes that were required.
unsigned int CheckRay(BSPTree& tree, BSPTree::Mailbox& mailbox, const Boxes& set, const BasicRay& ray, const char *what)
{
    const double maxdist = 5000.0;
    std::vector<unsigned int> visited = Traverse(tree, mailbox, ray, maxdist);
    std::vector<char> seen(set.size(), 0);
    for (std::vector<unsigned int>::const_iterator i = visited.begin(); i != visited.end(); ++i)
    {
        BOOST_REQUIRE_MESSAGE(*i < set.size(), what << ": the traversal handed over object " << *i << " of " << set.size());
        BOOST_CHECK_MESSAGE(seen[*i] == 0, what << ": object " << *i << " was handed over twice for one ray");
        seen[*i] = 1;
    }
    unsigned int required = 0;
    for (unsigned int i = 0; i < set.size(); i++)
    {
        if (CertainlyThrough(set.boxes[i], set.flatAxis[i], ray, maxdist))
        {
            required++;
            BOOST_CHECK_MESSAGE(seen[i] != 0,
                                what << ": the ray from <" << ray.Origin[0] << ", " << ray.Origin[1] << ", " << ray.Origin[2]
                                     << "> along <" << ray.Direction[0] << ", " << ray.Direction[1] << ", " << ray.Direction[2]
                                     << "> passes through box " << i << " (<" << set.boxes[i].pmin[0] << ", " << set.boxes[i].pmin[1]
                                     << ", " << set.boxes[i].pmin[2] << "> to <" << set.boxes[i].pmax[0] << ", " << set.boxes[i].pmax[1]
                                     << ", " << set.boxes[i].pmax[2] << ">), which the traversal did not hand over");
        }
    }
    return required;
}

Vector3d RandomDirection(Generator& g)
{
    for (;;)
    {
        Vector3d d(g.Range(-1, 1), g.Range(-1, 1), g.Range(-1, 1));
        double length = d.length();
        if ((length > 0.1) && (length <= 1.0))
            return d / length;
    }
}

}
// end of anonymous namespace

//******************************************************************************
// How bounding boxes are stored
//******************************************************************************

BOOST_AUTO_TEST_SUITE( BoundingBoxStorage )

// A stored corner is in single precision. Rounding to the nearest value could leave it inside
// the object by up to half a step; rounding outwards cannot.
BOOST_AUTO_TEST_CASE( RoundingIsOutwardsAndByAtMostOneStep )
{
    const double values[] = {
        0.0, 0.5, 2.0, 256.0, -1024.0,                      // held exactly
        0.1, -0.1, 1.0 / 3.0, 123456.789, -98765.4321,      // not held exactly
        256.00001, 1.0e-7, -1.0e-7, 1.0e10 + 1.0, 16777217.0, -16777217.0,
        // below the smallest normal single-precision number, which some builds read as zero
        3.0e-39, -3.0e-39, 1.0e-45, -1.0e-45, 1.0e-300, -1.0e-300, 1.1754943e-38, -1.1754943e-38
    };
    const double smallest = std::numeric_limits<float>::min();
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++)
    {
        double v = values[i];
        float down = pov::RoundDownToSNGL(v), up = pov::RoundUpToSNGL(v);
        BOOST_CHECK_MESSAGE(double(down) <= v, "rounded down, " << v << " must not come out above itself");
        BOOST_CHECK_MESSAGE(double(up) >= v, "rounded up, " << v << " must not come out below itself");
        if (std::fabs(v) < smallest)
            // the build may or may not hold such numbers; either way the result stays within the smallest normal one
            BOOST_CHECK_MESSAGE((double(down) >= -smallest) && (double(up) <= smallest),
                                v << " must be stored no further out than the smallest normal number");
        else if (double(float(v)) == v)
            BOOST_CHECK_MESSAGE((down == float(v)) && (up == float(v)), v << " is held exactly and must be stored unchanged");
        else
            BOOST_CHECK_MESSAGE(nextafterf(down, std::numeric_limits<float>::infinity()) == up,
                                v << " must be stored as the two single-precision values next to it");
    }
}

BOOST_AUTO_TEST_CASE( AStoredBoxContainsTheBoxItWasMadeFrom )
{
    Generator g(20261225);
    for (int n = 0; n < 2000; n++)
    {
        double scale = std::pow(10.0, g.Range(-3, 7));
        Vector3d low(g.Range(-1, 1) * scale, g.Range(-1, 1) * scale, g.Range(-1, 1) * scale);
        Vector3d high = low + Vector3d(g.Next() * scale, g.Next() * scale, g.Next() * scale);
        BoundingBox box;
        Make_BBox_from_min_max(box, low, high);
        for (int k = 0; k < 3; k++)
        {
            BOOST_CHECK_MESSAGE(double(box.pmin[k]) <= low[k], "minimum corner " << low[k] << " stored as " << box.pmin[k]);
            BOOST_CHECK_MESSAGE(double(box.pmax[k]) >= high[k], "maximum corner " << high[k] << " stored as " << box.pmax[k]);
        }
        BOOST_CHECK(Inside_BBox(low, box));
        BOOST_CHECK(Inside_BBox(high, box));
    }
}

// A box given as a corner and a size, far from the origin on one side and reaching across it:
// the far corner (corner + size) must still be inside what is stored.
BOOST_AUTO_TEST_CASE( ABoxGivenAsCornerAndSizeKeepsItsFarSide )
{
    const double corners[] = { -1.0e6, -123456.7, -16777217.0, -3.0e7 };
    const double beyond[]  = { 0.3, 1.0e-3, 0.7, 1.9 };
    for (size_t i = 0; i < sizeof(corners) / sizeof(corners[0]); i++)
    {
        double low = corners[i], size = -corners[i] + beyond[i];
        BoundingBox box;
        Make_BBox(box, low, low, low, size, size, size);
        for (int k = 0; k < 3; k++)
        {
            BOOST_CHECK_MESSAGE(double(box.pmin[k]) <= low, "near corner " << low << " stored as " << box.pmin[k]);
            BOOST_CHECK_MESSAGE(double(box.pmax[k]) >= low + size, "far corner " << (low + size) << " stored as " << box.pmax[k]);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

//******************************************************************************
// The BSP tree's record of the objects a ray has been tested against
//******************************************************************************

BOOST_AUTO_TEST_SUITE( BSPMailbox )

BOOST_AUTO_TEST_CASE( AnObjectIsTakenOncePerRay )
{
    BSPTree::Mailbox mailbox(1000);
    const unsigned int objects[] = { 0, 1, 31, 32, 33, 500, 999, 1000 };
    for (size_t i = 0; i < sizeof(objects) / sizeof(objects[0]); i++)
        BOOST_CHECK_MESSAGE(mailbox.insert(objects[i]), "object " << objects[i] << " must be taken the first time");
    for (size_t i = 0; i < sizeof(objects) / sizeof(objects[0]); i++)
        BOOST_CHECK_MESSAGE(mailbox.insert(objects[i]) == false, "object " << objects[i] << " must be refused the second time");
    BOOST_CHECK_EQUAL(mailbox.size(), (unsigned int) (sizeof(objects) / sizeof(objects[0])));
}

// The record is cleared only where a ray used it; nothing of an earlier ray may be left behind.
BOOST_AUTO_TEST_CASE( ClearingForgetsEveryObject )
{
    const unsigned int range = 5000;
    BSPTree::Mailbox mailbox(range);
    Generator g(7);
    for (int ray = 0; ray < 300; ray++)
    {
        std::vector<char> taken(range + 1, 0);
        unsigned int count = 0;
        for (int n = 0, e = int(g.Index(60)); n < e; n++)
        {
            unsigned int i = g.Index(range + 1);
            bool fresh = mailbox.insert(i);
            BOOST_CHECK_MESSAGE(fresh == (taken[i] == 0), "ray " << ray << ", object " << i << ": taken " << fresh << " where " << (taken[i] == 0) << " was expected");
            if (taken[i] == 0)
                count++;
            taken[i] = 1;
        }
        BOOST_CHECK_EQUAL(mailbox.size(), count);
        mailbox.clear();
        BOOST_CHECK_EQUAL(mailbox.size(), 0u);
    }
}

BOOST_AUTO_TEST_SUITE_END()

//******************************************************************************
// The BSP tree
//******************************************************************************

BOOST_AUTO_TEST_SUITE( BSPTreeBuildAndTraversal )

// Unless a depth is set, the tree is no deeper than 2 + 1.2 log2(N) levels for N objects.
BOOST_AUTO_TEST_CASE( TheTreeIsLimitedByTheNumberOfObjects )
{
    const unsigned int counts[] = { 1, 2, 7, 60, 500, 4000 };
    for (size_t c = 0; c < sizeof(counts) / sizeof(counts[0]); c++)
    {
        Boxes set;
        MakeBoxes(set, counts[c], 100 + c);
        BSPTree tree;
        TreeFigures f;
        BuildTree(tree, set, 1, f);
        double limit = std::ceil(2.0 + 1.2 * std::log(double(counts[c])) / std::log(2.0));
        BOOST_CHECK_MESSAGE(double(f.maxDepth) <= limit, counts[c] << " objects: depth " << f.maxDepth << " is over the limit of " << limit);
        BOOST_CHECK_MESSAGE(f.nodes == f.splitNodes + f.objectNodes + f.emptyNodes, counts[c] << " objects: " << f.Text());
    }
}

// The build divides its work by the number of threads it is given. The tree must not depend on it.
BOOST_AUTO_TEST_CASE( TheTreeIsTheSameForAnyNumberOfThreads )
{
    Boxes set;
    MakeBoxes(set, 3000, 42);
    BSPTree one, two, eight, many;
    TreeFigures f1, f2, f8, f64;
    BuildTree(one, set, 1, f1);
    BuildTree(two, set, 2, f2);
    BuildTree(eight, set, 8, f8);
    BuildTree(many, set, 64, f64);
    BOOST_CHECK_EQUAL(f1.Text(), f2.Text());
    BOOST_CHECK_EQUAL(f1.Text(), f8.Text());
    BOOST_CHECK_EQUAL(f1.Text(), f64.Text());

    // the same objects in the same order for every ray: the trees are the same, not just as large
    BSPTree::Mailbox mailbox(set.size());
    Generator g(4242);
    for (int n = 0; n < 400; n++)
    {
        BasicRay ray(Vector3d(g.Range(-80, 80), g.Range(-80, 80), g.Range(-80, 80)), RandomDirection(g));
        std::vector<unsigned int> v1 = Traverse(one, mailbox, ray, 5000.0);
        BOOST_CHECK_MESSAGE(v1 == Traverse(two, mailbox, ray, 5000.0), "ray " << n << ": two threads give another order of objects");
        BOOST_CHECK_MESSAGE(v1 == Traverse(eight, mailbox, ray, 5000.0), "ray " << n << ": eight threads give another order of objects");
        BOOST_CHECK_MESSAGE(v1 == Traverse(many, mailbox, ray, 5000.0), "ray " << n << ": 64 threads give another order of objects");
    }
}

BOOST_AUTO_TEST_CASE( RandomRaysMissNoObject )
{
    Boxes set;
    MakeBoxes(set, 2000, 1);
    BSPTree tree;
    TreeFigures f;
    BuildTree(tree, set, 1, f);
    BSPTree::Mailbox mailbox(set.size());
    Generator g(2);
    unsigned int required = 0;
    for (int n = 0; n < 3000; n++)
    {
        // most rays start among the objects, some far outside the box around all of them
        double reach = (n % 5 == 0) ? 900.0 : 80.0;
        BasicRay ray(Vector3d(g.Range(-reach, reach), g.Range(-reach, reach), g.Range(-reach, reach)), RandomDirection(g));
        required += CheckRay(tree, mailbox, set, ray, "random ray");
    }
    BOOST_CHECK_MESSAGE(required > 1000, "the test is too weak: only " << required << " boxes had to be found");
}

// Flat objects have no thickness for a padding to be lost in ... which is how those at a
// coordinate of 256 and more used to drop out of the tree.
BOOST_AUTO_TEST_CASE( FlatObjectsAreFoundAtAnyDistanceFromTheOrigin )
{
    Boxes set;
    MakeBoxes(set, 2000, 3);
    BSPTree tree;
    TreeFigures f;
    BuildTree(tree, set, 1, f);
    BSPTree::Mailbox mailbox(set.size());
    unsigned int flat = 0, far = 0;
    for (unsigned int i = 0; i < set.size(); i++)
    {
        int axis = set.flatAxis[i];
        if (axis < 0)
            continue;
        flat++;
        Vector3d centre = (Vector3d(set.boxes[i].pmin) + Vector3d(set.boxes[i].pmax)) * 0.5;
        if (std::fabs(centre[axis]) >= 256.0)
            far++;
        for (int side = -1; side <= 1; side += 2)
        {
            Vector3d origin = centre, direction(0.0, 0.0, 0.0);
            origin[axis] -= side * 10.0;
            direction[axis] = side;
            std::vector<unsigned int> visited = Traverse(tree, mailbox, BasicRay(origin, direction), 5000.0);
            BOOST_CHECK_MESSAGE(std::find(visited.begin(), visited.end(), i) != visited.end(),
                                "flat box " << i << " at " << centre[axis] << " on axis " << axis << " was not handed over to a ray straight through its middle");
        }
    }
    BOOST_CHECK_MESSAGE((flat >= 100) && (far >= 50), "the test is too weak: " << flat << " flat boxes, " << far << " of them far out");
}

// A floor of flat objects, all in one plane, with other objects in front of it and behind it: the
// tree is divided at that plane. From a coordinate of 256 upwards, where single precision cannot hold
// the small padding of the bounds, all of the floor used to be lost.
BOOST_AUTO_TEST_CASE( AFloorOfFlatObjectsIsFoundAtAnyHeight )
{
    const double heights[] = { 0.0, 1.0, 255.0, 256.0, 300.0, -300.0, 5000.0, -1.0e6 };
    for (size_t h = 0; h < sizeof(heights) / sizeof(heights[0]); h++)
    {
        for (int axis = 0; axis < 3; axis++)
        {
            const double height = heights[h];
            const int u = (axis + 1) % 3, v = (axis + 2) % 3;
            Generator g(10 + axis);
            Boxes set;
            for (int i = -20; i < 20; i++)
            {
                for (int j = -15; j < 15; j++)
                {
                    Vector3d low, high;
                    low[axis] = high[axis] = height;
                    low[u] = i;
                    high[u] = i + 1;
                    low[v] = j;
                    high[v] = j + 1;
                    set.Add(low, high, axis);
                }
            }
            for (int i = 0; i < 400; i++)
            {
                Vector3d centre, half(0.2, 0.2, 0.2);
                centre[axis] = height + g.Range(-20, 20);
                centre[u] = g.Range(-20, 20);
                centre[v] = g.Range(-15, 15);
                set.Add(centre - half, centre + half);
            }
            BSPTree tree;
            TreeFigures f;
            BuildTree(tree, set, 1, f);
            BSPTree::Mailbox mailbox(set.size());
            unsigned int required = 0;
            for (int n = 0; n < 200; n++)
            {
                // from either side, straight at the floor or at a slant
                const double side = (n % 2 == 0) ? 1.0 : -1.0;
                Vector3d origin, direction;
                origin[axis] = height - side * 100.0;
                origin[u] = g.Range(-9, 9);
                origin[v] = g.Range(-4, 4);
                direction[axis] = side;
                direction[u] = (n % 4 < 2) ? 0.0 : g.Range(-0.1, 0.1);
                direction[v] = (n % 4 < 2) ? 0.0 : g.Range(-0.1, 0.1);
                required += CheckRay(tree, mailbox, set, BasicRay(origin, direction / direction.length()), "ray at a floor");
            }
            BOOST_CHECK_MESSAGE(required >= 150, "the test is too weak: only " << required << " boxes had to be found");
        }
    }
}

// Rays that start on, or within a rounding step of, a face of a box, and run along that face or
// straight away from it. Split planes lie on (padded) faces, so these are the rays for which a
// distance to a plane comes out as zero, as the entry point of a part of the tree, or (zero
// times infinity) as no number at all.
BOOST_AUTO_TEST_CASE( RaysOnAndBesideFacesMissNoObject )
{
    Boxes set;
    MakeBoxes(set, 1500, 5);
    BSPTree tree;
    TreeFigures f;
    BuildTree(tree, set, 1, f);
    BSPTree::Mailbox mailbox(set.size());
    Generator g(6);
    const float inf = std::numeric_limits<float>::infinity();
    unsigned int required = 0;
    for (int n = 0; n < 1500; n++)
    {
        unsigned int i = g.Index(set.size());
        int axis = int(g.Index(3));
        float face = (g.Next() < 0.5) ? set.boxes[i].pmin[axis] : set.boxes[i].pmax[axis];
        // the face itself, its neighbours in single precision, and the places a padding of 0.00001 puts it
        const float planes[] = {
            face, nextafterf(face, inf), nextafterf(face, -inf),
            face + 0.00001f, face - 0.00001f,
            nextafterf(face + 0.00001f, inf), nextafterf(face - 0.00001f, -inf)
        };
        Vector3d origin(g.Range(-70, 70), g.Range(-70, 70), g.Range(-70, 70));
        origin[axis] = planes[g.Index(sizeof(planes) / sizeof(planes[0]))];

        // along the face: no movement on this axis at all
        Vector3d along = RandomDirection(g);
        along[axis] = 0.0;
        if (along.length() > 0.01)
            required += CheckRay(tree, mailbox, set, BasicRay(origin, along / along.length()), "ray in a face plane");

        // along one axis only, in the face plane
        Vector3d single(0.0, 0.0, 0.0);
        single[(axis + 1 + g.Index(2)) % 3] = (g.Next() < 0.5) ? -1.0 : 1.0;
        required += CheckRay(tree, mailbox, set, BasicRay(origin, single), "axis-parallel ray in a face plane");

        // nearly along the face
        Vector3d nearly = RandomDirection(g);
        nearly[axis] = ((g.Next() < 0.5) ? -1.0 : 1.0) * std::pow(10.0, g.Range(-14, -6));
        required += CheckRay(tree, mailbox, set, BasicRay(origin, nearly / nearly.length()), "ray nearly in a face plane");

        // straight away from the face
        Vector3d away(0.0, 0.0, 0.0);
        away[axis] = (g.Next() < 0.5) ? -1.0 : 1.0;
        required += CheckRay(tree, mailbox, set, BasicRay(origin, away), "ray straight off a face plane");
    }
    BOOST_CHECK_MESSAGE(required > 1000, "the test is too weak: only " << required << " boxes had to be found");
}

// Rays that start on the faces, edges and corners of the box around all objects, and just outside it.
BOOST_AUTO_TEST_CASE( RaysFromTheEdgeOfTheBoxAroundAllObjectsMissNoObject )
{
    Boxes set;
    MakeBoxes(set, 1500, 8);
    BSPTree tree;
    TreeFigures f;
    BuildTree(tree, set, 1, f);
    BSPTree::Mailbox mailbox(set.size());
    Vector3d low(set.boxes[0].pmin), high(set.boxes[0].pmax);
    for (unsigned int i = 1; i < set.size(); i++)
        for (int k = 0; k < 3; k++)
        {
            low[k] = std::min(low[k], double(set.boxes[i].pmin[k]));
            high[k] = std::max(high[k], double(set.boxes[i].pmax[k]));
        }
    Generator g(9);
    unsigned int required = 0;
    for (int n = 0; n < 1500; n++)
    {
        Vector3d origin, target(g.Range(-60, 60), g.Range(-60, 60), g.Range(-60, 60));
        for (int k = 0; k < 3; k++)
        {
            switch (g.Index(4))
            {
                case 0:  origin[k] = low[k]; break;
                case 1:  origin[k] = high[k]; break;
                case 2:  origin[k] = (g.Next() < 0.5) ? low[k] - 1.0e-5 : high[k] + 1.0e-5; break;
                default: origin[k] = g.Range(low[k], high[k]); break;
            }
        }
        Vector3d direction = target - origin;
        if (direction.length() < 1.0)
            continue;
        required += CheckRay(tree, mailbox, set, BasicRay(origin, direction / direction.length()), "ray from the edge of the box around all objects");
    }
    BOOST_CHECK_MESSAGE(required > 500, "the test is too weak: only " << required << " boxes had to be found");
}

BOOST_AUTO_TEST_SUITE_END()
