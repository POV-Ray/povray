//******************************************************************************
///
/// @file core/bounding/bsptree.h
///
/// @todo   What's in here?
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

#ifndef POVRAY_CORE_BSPTREE_H
#define POVRAY_CORE_BSPTREE_H

// Module config header file must be the first file included within POV-Ray unit header files
#include "core/configcore.h"

#include <vector>
#include <list>
#include <cstdio>

#include "core/bounding/boundingbox.h"

namespace pov
{

//##############################################################################
///
/// @defgroup PovCoreSupportBSPTree Binary Space Partition Tree
/// @ingroup PovCore
///
/// @{

class BSPTree
{
    public:

        class Mailbox
        {
                friend class BSPTree;
            public:
                /// A new mailbox is empty: all bits zero, no word listed as touched.
                inline Mailbox(unsigned int range) : objects((range >> 5) + 1), dirty((range >> 5) + 1), dirtyCount(0), count(0) { }

                /// Empty the mailbox by zeroing only the words that were touched since the last clear, so that the
                /// cost is at most the number of objects inserted since then, and does not grow with the scene.
                inline void clear()
                {
                    for(unsigned int k = 0; k < dirtyCount; k++)
                        objects[dirty[k]] = 0;
                    dirtyCount = 0;
                    count = 0;
                }

                inline unsigned int size() const { return count; }

                inline bool insert(unsigned int i)
                {
                    unsigned int& word = objects[i >> 5];
                    unsigned int bit = 1u << (i & 31);

                    if((word & bit) == 0)
                    {
                        // A word is listed only when it goes from zero to non-zero, so each word is listed at most
                        // once between two clears and dirty can never need more entries than objects has words.
                        if(word == 0)
                            dirty[dirtyCount++] = i >> 5;
                        word |= bit;
                        count++;
                        return true;
                    }
                    return false;
                }
            private:
                /// bit marking object (by index) in mailbox
                vector<unsigned int> objects;
                /// indices of the words of objects that are not zero, in the order they were first touched; as many
                /// entries as objects has words, so it is never resized (a copy of a mailbox copies all three members
                /// below and so keeps this invariant)
                vector<unsigned int> dirty;
                /// number of valid entries in dirty
                unsigned int dirtyCount;
                /// number of objects in mailbox
                unsigned int count;

                /// unavailable
                Mailbox();
        };

        class Objects
        {
            public:
                Objects() { }
                virtual ~Objects() { }

                virtual unsigned int size() const = 0;
                virtual float GetMin(unsigned int axis, unsigned int) const = 0;
                virtual float GetMax(unsigned int axis, unsigned int) const = 0;
        };

        class Intersect
        {
            public:
                Intersect() { }
                virtual ~Intersect() { }

                virtual bool operator()(unsigned int index, double& maxdist) = 0;
                virtual bool operator()() const = 0;
        };

        class Inside
        {
            public:
                Inside() { }
                virtual ~Inside() { }

                virtual bool operator()(unsigned int index) = 0;
                virtual bool operator()() const = 0;
        };

        class Progress
        {
            public:
                Progress() { }
                virtual ~Progress() { }

                virtual void operator()(unsigned int nodes) const = 0;
        };

        /// A piece of work of the tree build, handed to an @ref Executor.
        class Job
        {
            public:
                Job() { }
                virtual ~Job() { }

                /// Do the work. thread is 0 .. Executor::Threads() - 1, and no other thread running
                /// a job at the same time has the same number, so a job may use scratch memory kept
                /// per thread.
                virtual void Run(unsigned int thread) = 0;
        };

        /// What runs the jobs of the tree build (one thread or many).
        ///
        /// The tree does not depend on the executor: the build is divided into the same jobs,
        /// whatever the number of threads, and each job does the same work wherever it runs.
        /// Threads, and anything that synchronises them, live in the executor.
        class Executor
        {
            public:
                Executor() { }
                virtual ~Executor() { }

                /// Number of threads that run jobs, the one calling @ref build() included (at least 1).
                virtual unsigned int Threads() const = 0;
                /// Hand over a job to be run once, by any thread, before @ref WaitAll() returns.
                /// The job may spawn more jobs.
                virtual void Spawn(Job *job) = 0;
                /// Run these jobs, each once, and return when all of them have run. The calling
                /// thread (thread number thread) takes part; it may be running a job itself.
                virtual void RunAll(unsigned int thread, Job **jobs, unsigned int count) = 0;
                /// Thread 0 only: run spawned jobs too, and return when none is left or running.
                /// Calls progress from time to time. Rethrows the first exception a job threw.
                virtual void WaitAll(const Progress& progress) = 0;
                /// True once a job has thrown, or the build is being stopped: jobs should then return soon.
                virtual bool Aborted() const = 0;
                /// Add to the number of nodes built so far (shown as progress).
                virtual void AddNodes(unsigned int count) = 0;
        };

        BSPTree(unsigned int md = 0, float oic = 0.0f, float bac = 0.0f, float cac = 0.0f, float mc = 0.0f);
        virtual ~BSPTree();

        /// Test the ray against the objects in the tree. Only the part of the ray from mindist to maxdist is followed;
        /// mindist should be the least depth at which a hit can be accepted (@ref MIN_ISECT_DEPTH, or 0 for
        /// subsurface rays), and must not be negative.
        bool operator()(const BasicRay& ray, Intersect& isect, Mailbox& mailbox, double maxdist, double mindist = 0.0);
        bool operator()(const Vector3d& origin, Inside& inside, Mailbox& mailbox, bool earlyExit = false);

        void build(const Progress& progress, Executor& executor, const Objects& objects,
                   unsigned int& nodes, unsigned int& splitNodes, unsigned int& objectNodes, unsigned int& emptyNodes,
                   unsigned int& maxObjects, float& averageObjects, unsigned int& maxDepth, float& averageDepth,
                   unsigned int& aborts, float& averageAborts, float& averageAbortObjects, const UCS2String& inputFile);

        void clear();

    private:

        struct Node
        {
            enum NodeType
            {
                Split = 0,
                Object = 1
            };

            // data if type is split node
            enum SplitData
            {
                AxisX = 0,
                AxisY = 1,
                AxisZ = 2,
                NoAxis = 3
            };

            // data if type is object node
            enum ObjectData
            {
                Empty = 0,
                SingleObject = 1,
                DoubleObject = 2,
                ObjectList = 3
            };

            // four bytes
            unsigned type : 1;
            unsigned data : 2;
            unsigned index : 29;

            // four bytes (required)
            union
            {
                float plane;
                unsigned int index2;
            };
        };

        struct Split
        {
            enum Side
            {
                Min = 0,
                Max = 1
            };

            // four bytes
            unsigned se : 1;
            unsigned index : 31;

            // four bytes (required)
            float plane;

            /// NB left uninitialised: the arrays of splits are written by the jobs that fill them.
            inline Split() { }
            inline Split(Side s, unsigned int i, float p) : se(s), index(i), plane(p) { }

            /// Total order: by plane, then object ends before object starts, then by object index.
            ///
            /// At equal planes the ends come first so that the cost function sees the split that
            /// separates an object ending at a plane from one starting at it. As the order is total,
            /// the sorted sequence, and with it the tree, does not depend on the sort algorithm.
            inline bool operator<(const Split& r) const
            {
                if(plane != r.plane)
                    return (plane < r.plane);
                if(se != r.se)
                    return (se > r.se);
                return (index < r.index);
            }
        };

        /// which child nodes an object goes into (per-object flags, only used while building tree)
        enum ChildSides
        {
            InLeft  = 1, ///< object is in the left child
            InRight = 2  ///< object is in the right child
        };

        /// NB the distances are double, the type they are computed in: the traversal compares and stores the very
        /// numbers it computed, and rounding them to float would send a ray past the child it enters.
        struct TraceStack
        {
            unsigned int inode;
            double rentry;
            double rexit;
        };

        /// nodes, object lists and counters of a part of the tree (only used while building tree)
        struct Subtree;
        /// the tree build: its jobs and the functions they share (only used while building tree)
        class Build;
        friend class Build;

        /// array of all nodes
        vector<Node> nodes;
        /// array of all object pointer lists
        vector<unsigned int> lists;
        /// max depth the tree is built with (<= MAX_BSP_TREE_LEVEL)
        unsigned int depthLimit;
        /// lower left corner of the box around all objects, padded outwards as the objects' splits are
        Vector3d bmin;
        /// upper right corner of the box around all objects, padded outwards as the objects' splits are
        Vector3d bmax;
        /// user-defined max depth (<= MAX_BSP_TREE_LEVEL), or 0 to let it follow the number of objects
        const unsigned int maxDepth;
        /// user-defined object intersection cost
        const float objectIsectCost;
        /// user-defined base access cost
        const float baseAccessCost;
        /// user-defined child access cost
        const float childAccessCost;
        /// user-define miss chance
        const float missChance;
        /// last node progress counter
        unsigned int lastProgressNodeCounter;

        void ReadRecursive(const Progress& progress, FILE *infile, Subtree& tree, unsigned int inode, unsigned int level, unsigned int maxIndex);
        char *GetLine(char *str, int len, FILE *infile);
        void ValidateBounds(FILE *infile, const Objects& objects);
};


class BSPIntersectFunctor : public BSPTree::Intersect
{
    public:

        BSPIntersectFunctor(Intersection& bi, const Ray& r, vector<ObjectPtr>& objs, TraceThreadData *t);
        virtual bool operator()(unsigned int index, double& maxdist);
        virtual bool operator()() const;

    private:

        bool found;
        vector<ObjectPtr>& objects;
        Intersection& bestisect;
        const Ray& ray;
        BBoxVector3d origin;
        BBoxVector3d invdir;
        BBoxDirection variant;
        TraceThreadData *traceThreadData;
};

class BSPIntersectCondFunctor : public BSPTree::Intersect
{
    public:

        BSPIntersectCondFunctor(Intersection& bi, const Ray& r, vector<ObjectPtr>& objs, TraceThreadData *t,
                                const RayObjectCondition& prec, const RayObjectCondition& postc);
        virtual bool operator()(unsigned int index, double& maxdist);
        virtual bool operator()() const;

    private:

        bool found;
        vector<ObjectPtr>& objects;
        Intersection& bestisect;
        const Ray& ray;
        BBoxVector3d origin;
        BBoxVector3d invdir;
        BBoxDirection variant;
        TraceThreadData *traceThreadData;
        const RayObjectCondition& precondition;
        const RayObjectCondition& postcondition;
};

class BSPInsideCondFunctor : public BSPTree::Inside
{
    public:

        BSPInsideCondFunctor(Vector3d o, vector<ObjectPtr>& objs, TraceThreadData *t,
                             const PointObjectCondition& prec, const PointObjectCondition& postc);
        virtual bool operator()(unsigned int index);
        virtual bool operator()() const;

    private:

        bool found;
        vector<ObjectPtr>& objects;
        Vector3d origin;
        const PointObjectCondition& precondition;
        const PointObjectCondition& postcondition;
        TraceThreadData *threadData;
};

/// @}
///
//##############################################################################

}

#endif // POVRAY_CORE_BSPTREE_H
