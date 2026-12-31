//******************************************************************************
///
/// @file backend/bounding/boundingtask.cpp
///
/// @todo   What's in here?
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
//------------------------------------------------------------------------------
// SPDX-License-Identifier: AGPL-3.0-or-later
//******************************************************************************

// Unit header file must be the first file included within POV-Ray *.cpp files (pulls in config)
#include "backend/bounding/boundingtask.h"

// Standard C++ header files
#include <deque>
#include <exception>
#include <set>

// Boost header files
#include <boost/bind.hpp>
#if POV_MULTITHREADED
#include <boost/thread.hpp>
#include <boost/thread/condition.hpp>
#endif

// POV-Ray header files (base module)
#include "base/timer.h"

// POV-Ray header files (core module)
#include "core/bounding/bsptree.h"
#include "core/math/matrix.h"
#include "core/scene/object.h"
#include "core/scene/tracethreaddata.h"

// POV-Ray header files (POVMS module)
#include "povms/povmsid.h"

// POV-Ray header files (backend module)
#include "backend/scene/backendscenedata.h"
#include "backend/support/task.h"

// this must be the last file included
#include "base/povdebug.h"

namespace pov
{

// The BSP tree build uses no more than one thread per this many finite objects.
const unsigned int BSP_OBJECTS_PER_THREAD = 2048;

/// The objects of a scene, as the BSP tree is built from them.
///
/// The bounds of an object can be NaN ("not a number"), for example if it was moved by `pow(-1, 0.5)`. NaN has no place in an order, but the
/// tree is built from sorted bounds, and with NaN among them other objects ended up in the wrong place and were missed. The tree therefore never
/// gets to see NaN:
///   - A bound that is NaN counts as no limit on that side. (A box ignores its sides at NaN, so rays do hit it.)
///   - An object of which nothing but NaN is known would be in every leaf of the tree, so it is kept out: it is tested as an infinite object is,
///     or not at all if it is nowhere.
///   - A transformation with NaN leaves an empty bounding box, with its minimum above its maximum. No ray enters it, so this object is nowhere, too.
///
class SceneObjects : public BSPTree::Objects
{
    public:
        vector<ObjectPtr> infinite;
        vector<ObjectPtr> finite;   ///< what the tree is built from
        vector<ObjectPtr> nowhere;  ///< what no ray and no point finds; in the scene's list, they follow the finite objects
        unsigned int numLights;

        SceneObjects(vector<ObjectPtr>& objects, TraceThreadData *thread)
        {
            numLights = 0;
            for(vector<ObjectPtr>::iterator i(objects.begin()); i != objects.end(); i++)
            {
                if(Test_Flag((*i), INFINITE_FLAG))
                {
                    infinite.push_back(*i);
                    if (((*i)->Type & LIGHT_SOURCE_OBJECT) != 0)
                        numLights++;
                }
                else if((*i)->BBox.isEmpty())
                    nowhere.push_back(*i);
                else if(HasLimits(*i))
                    finite.push_back(*i);
                else if((*i)->Inside(Vector3d(0.0, 0.0, 0.0), thread)) // for all points alike
                    infinite.push_back(*i);
                else
                    nowhere.push_back(*i);
            }
        }

        virtual ~SceneObjects()
        {
            // nothing to do
        }

        virtual unsigned int size() const
        {
            return finite.size();
        }

        virtual float GetMin(unsigned int axis, unsigned int i) const
        {
            float limit = finite[i]->BBox.pmin[axis];

            return (POV_ISNAN(limit) ? float(-BOUND_HUGE / 2) : limit);
        }

        virtual float GetMax(unsigned int axis, unsigned int i) const
        {
            float limit = finite[i]->BBox.pmax[axis];

            return (POV_ISNAN(limit) ? float(BOUND_HUGE / 2) : limit);
        }

    private:

        /// Whether anything but NaN is known about where an object is.
        static bool HasLimits(const ObjectBase *object)
        {
            for(unsigned int axis = 0; axis < 3; axis++)
            {
                if(!POV_ISNAN(object->BBox.pmin[axis]) || !POV_ISNAN(object->BBox.pmax[axis]))
                    return true;
            }

            return false;
        }
};

class BSPProgress : public BSPTree::Progress
{
    public:
        BSPProgress(RenderBackend::SceneId sid, POVMSAddress addr, Task& task) :
            mTask(task),
            sceneId(sid),
            frontendAddress(addr),
            lastProgressTime(0)
        {
        }

        virtual void operator()(unsigned int nodes) const
        {
            if((timer.ElapsedRealTime() - lastProgressTime) > 1000) // update progress at most every second
            {
                POVMS_Object obj(kPOVObjectClass_BoundingProgress);
                obj.SetLong(kPOVAttrib_RealTime, timer.ElapsedRealTime());
                obj.SetLong(kPOVAttrib_CurrentNodeCount, nodes);
                RenderBackend::SendSceneOutput(sceneId, frontendAddress, kPOVMsgIdent_Progress, obj);

                mTask.Cooperate();

                lastProgressTime = timer.ElapsedRealTime();
            }
        }
    private:
        Task& mTask;
        RenderBackend::SceneId sceneId;
        POVMSAddress frontendAddress;
        Timer timer;
        mutable POV_LONG lastProgressTime;

        BSPProgress();
};

/// Runs the jobs of the BSP tree build in the calling thread, one after the other.
class BSPSerialBuild : public BSPTree::Executor
{
    public:
        BSPSerialBuild() : nodes(0), aborted(false) { }

        virtual unsigned int Threads() const { return 1; }

        virtual void Spawn(BSPTree::Job *job)
        {
            if(aborted == false)
                spawned.push_back(job);
        }

        virtual void RunAll(unsigned int thread, BSPTree::Job **jobs, unsigned int count)
        {
            for(unsigned int i = 0; (i < count) && (aborted == false); i++)
                Execute(jobs[i], thread);
        }

        virtual void WaitAll(const BSPTree::Progress& progress)
        {
            while(spawned.empty() == false)
            {
                BSPTree::Job *job = spawned.back();

                spawned.pop_back();
                Execute(job, 0);
                if(aborted == false)
                    progress(nodes);
            }

            if(exception)
            {
                std::exception_ptr e(exception);

                exception = nullptr;
                std::rethrow_exception(e);
            }
        }

        virtual bool Aborted() const { return aborted; }

        virtual void AddNodes(unsigned int count) { nodes += count; }

    private:
        vector<BSPTree::Job *> spawned;
        unsigned int nodes;
        bool aborted;
        std::exception_ptr exception;

        void Execute(BSPTree::Job *job, unsigned int thread)
        {
            try
            {
                job->Run(thread);
            }
            catch(...)
            {
                if(!exception)
                    exception = std::current_exception();
                aborted = true;
                spawned.clear();
            }
        }
};

/// Runs the jobs of the BSP tree build on a pool of threads, the calling thread (thread 0) included.
///
/// Jobs handed to RunAll are urgent: a thread waiting for them is in the middle of a job. Every
/// thread looking for work takes urgent jobs first, then spawned jobs (newest first, which keeps
/// the build depth first and its memory small). A thread waiting in RunAll runs only urgent jobs,
/// as the job it is in the middle of may be using that thread's scratch memory.
///
/// A job that throws aborts the build: the first exception is kept, the queued jobs are dropped,
/// and WaitAll rethrows it once no job is running. So does an exception from the progress call on
/// thread 0 (that is how a stop request arrives).
class BoundingTask::BSPBuildPool : public BSPTree::Executor
{
    public:
        BSPBuildPool(BoundingTask& t, unsigned int threads);
        virtual ~BSPBuildPool();

        virtual unsigned int Threads() const { return threadCount; }
        virtual void Spawn(BSPTree::Job *job);
        virtual void RunAll(unsigned int thread, BSPTree::Job **jobs, unsigned int count);
        virtual void WaitAll(const BSPTree::Progress& progress);
        virtual bool Aborted() const;
        virtual void AddNodes(unsigned int count);

    private:
        struct Group
        {
            unsigned int remaining;
        };

        struct UrgentJob
        {
            BSPTree::Job *job;
            Group *group;
        };

        BoundingTask& task;
        unsigned int threadCount;
        vector<boost::thread *> workers;
        mutable boost::mutex mutex;
        /// workers and thread 0 wait here for jobs (and thread 0 for the end of the build)
        boost::condition workCondition;
        /// threads in RunAll wait here for their jobs to finish
        boost::condition groupCondition;
        std::deque<UrgentJob> urgent;
        vector<BSPTree::Job *> spawned;
        /// number of spawned jobs being run
        unsigned int running;
        unsigned int nodes;
        bool aborted;
        bool shutdown;
        std::exception_ptr exception;

        void WorkerThread(unsigned int thread);
        void Execute(BSPTree::Job *job, unsigned int thread);
        void Finished(Group *group);
        void Abort();

        BSPBuildPool();
        BSPBuildPool(const BSPBuildPool&);
        BSPBuildPool& operator=(const BSPBuildPool&);
};

BoundingTask::BSPBuildPool::BSPBuildPool(BoundingTask& t, unsigned int threads) :
    task(t),
    threadCount(threads),
    running(0),
    nodes(0),
    aborted(false),
    shutdown(false)
{
    // the threads are created and set up as task threads are; the calling thread is thread 0
    try
    {
        for(unsigned int i = 1; i < threadCount; i++)
            workers.push_back(Task::NewBoostThread(boost::bind(&BSPBuildPool::WorkerThread, this, i), POV_THREAD_STACK_SIZE));
    }
    catch(...)
    {
        {
            boost::mutex::scoped_lock lock(mutex);
            shutdown = true;
            workCondition.notify_all();
        }
        for(vector<boost::thread *>::iterator i(workers.begin()); i != workers.end(); i++)
        {
            (*i)->join();
            delete *i;
        }
        throw;
    }
}

BoundingTask::BSPBuildPool::~BSPBuildPool()
{
    {
        boost::mutex::scoped_lock lock(mutex);
        shutdown = true;
        urgent.clear();
        spawned.clear();
        workCondition.notify_all();
    }
    for(vector<boost::thread *>::iterator i(workers.begin()); i != workers.end(); i++)
    {
        (*i)->join();
        delete *i;
    }
}

void BoundingTask::BSPBuildPool::WorkerThread(unsigned int thread)
{
    pov_base::Timer timer;

    task.Initialize();

    boost::mutex::scoped_lock lock(mutex);

    while(shutdown == false)
    {
        if(urgent.empty() == false)
        {
            UrgentJob u = urgent.front();

            urgent.pop_front();
            lock.unlock();
            Execute(u.job, thread);
            lock.lock();
            Finished(u.group);
        }
        else if(spawned.empty() == false)
        {
            BSPTree::Job *job = spawned.back();

            spawned.pop_back();
            running++;
            lock.unlock();
            Execute(job, thread);
            lock.lock();
            running--;
            if((running == 0) && spawned.empty())
                workCondition.notify_all(); // the build is done: wake thread 0
        }
        else
            workCondition.wait(lock);
    }

    if(timer.HasValidThreadCPUTime())
        task.poolCPUTime += timer.ElapsedThreadCPUTime();

    lock.unlock();

    task.Cleanup();
}

void BoundingTask::BSPBuildPool::Spawn(BSPTree::Job *job)
{
    boost::mutex::scoped_lock lock(mutex);

    if(aborted == false)
    {
        spawned.push_back(job);
        workCondition.notify_one();
    }
}

void BoundingTask::BSPBuildPool::RunAll(unsigned int thread, BSPTree::Job **jobs, unsigned int count)
{
    if(count == 0)
        return;

    Group group;

    group.remaining = count;

    {
        boost::mutex::scoped_lock lock(mutex);

        if(aborted == true)
            return;
        try
        {
            for(unsigned int i = 1; i < count; i++)
            {
                UrgentJob u = { jobs[i], &group };

                urgent.push_back(u);
                workCondition.notify_one();
            }
        }
        catch(...)
        {
            // Out of memory while queueing. The lock has been held throughout, so no thread has taken
            // any of this group's jobs yet: aborting drops them from the queue with all the others,
            // and nothing is left that refers to the group or to the caller's jobs. None of them has
            // run; the caller finds the build aborted, as when it was aborted before this call.
            if(!exception)
                exception = std::current_exception();
            Abort();
            return;
        }
    }

    Execute(jobs[0], thread);

    boost::mutex::scoped_lock lock(mutex);

    Finished(&group);

    // help with urgent jobs (of any group) until all of this group's have run
    while(group.remaining > 0)
    {
        if(urgent.empty() == false)
        {
            UrgentJob u = urgent.front();

            urgent.pop_front();
            lock.unlock();
            Execute(u.job, thread);
            lock.lock();
            Finished(u.group);
        }
        else
            groupCondition.wait(lock);
    }
}

void BoundingTask::BSPBuildPool::WaitAll(const BSPTree::Progress& progress)
{
    boost::mutex::scoped_lock lock(mutex);

    try
    {
        for(;;)
        {
            if(urgent.empty() == false)
            {
                UrgentJob u = urgent.front();

                urgent.pop_front();
                lock.unlock();
                Execute(u.job, 0);
                lock.lock();
                Finished(u.group);
            }
            else if(spawned.empty() == false)
            {
                BSPTree::Job *job = spawned.back();

                spawned.pop_back();
                running++;
                lock.unlock();
                Execute(job, 0);
                lock.lock();
                running--;
            }
            else if(running == 0)
                break;
            else
                workCondition.timed_wait(lock, boost::posix_time::milliseconds(100));

            if(aborted == false)
            {
                unsigned int n = nodes;

                // NB the progress call is where a stop request throws
                lock.unlock();
                progress(n);
                lock.lock();
            }
        }
    }
    catch(...)
    {
        if(lock.owns_lock() == false)
            lock.lock();
        if(!exception)
            exception = std::current_exception();
        Abort();
        while(running > 0)
            workCondition.timed_wait(lock, boost::posix_time::milliseconds(100));
    }

    if(exception)
    {
        std::exception_ptr e(exception);

        exception = nullptr;
        lock.unlock();
        std::rethrow_exception(e);
    }
}

// Asked by the jobs between two steps, so this is also where they wait during a pause.
bool BoundingTask::BSPBuildPool::Aborted() const
{
    task.Cooperate();

    boost::mutex::scoped_lock lock(mutex);

    return aborted;
}

void BoundingTask::BSPBuildPool::AddNodes(unsigned int count)
{
    boost::mutex::scoped_lock lock(mutex);

    nodes += count;
}

// Run a job; what it throws aborts the build, and so does a request to stop.
void BoundingTask::BSPBuildPool::Execute(BSPTree::Job *job, unsigned int thread)
{
    try
    {
        task.Cooperate(); // waits during a pause
        job->Run(thread);
    }
    catch(...)
    {
        boost::mutex::scoped_lock lock(mutex);

        if(!exception)
            exception = std::current_exception();
        Abort();
    }
}

// With the lock held: count a job of a group as done.
void BoundingTask::BSPBuildPool::Finished(Group *group)
{
    group->remaining--;
    if(group->remaining == 0)
        groupCondition.notify_all();
}

// With the lock held: drop all queued jobs.
void BoundingTask::BSPBuildPool::Abort()
{
    aborted = true;
    spawned.clear();
    while(urgent.empty() == false)
    {
        Finished(urgent.front().group);
        urgent.pop_front();
    }
    workCondition.notify_all();
}

static void BuildBSPTree(BackendSceneData& sd, const BSPTree::Progress& progress, BSPTree::Executor& executor, const BSPTree::Objects& objects)
{
    sd.tree->build(progress, executor, objects,
                   sd.nodes, sd.splitNodes, sd.objectNodes, sd.emptyNodes,
                   sd.maxObjects, sd.averageObjects, sd.maxDepth, sd.averageDepth,
                   sd.aborts, sd.averageAborts, sd.averageAbortObjects, sd.inputFile);
}

BoundingTask::BoundingTask(shared_ptr<BackendSceneData> sd, unsigned int bt, unsigned int threads, size_t seed) :
    SceneTask(new TraceThreadData(dynamic_pointer_cast<SceneData>(sd), seed), boost::bind(&BoundingTask::SendFatalError, this, _1), "Bounding", sd),
    sceneData(sd),
    boundingThreshold(bt),
    buildThreads(threads),
    usedThreads(1),
    poolCPUTime(0)
{
}

BoundingTask::~BoundingTask()
{
}

void BoundingTask::AppendObject(ObjectPtr p)
{
    sceneData->objects.push_back(p);
}

void BoundingTask::Run()
{
    if((sceneData->objects.size() < boundingThreshold) || (sceneData->boundingMethod == 0))
    {
        SceneObjects objects(sceneData->objects, GetSceneDataPtr());
        sceneData->boundingMethod = 0;
        sceneData->numberOfFiniteObjects = objects.finite.size() + objects.nowhere.size();
        sceneData->numberOfInfiniteObjects = objects.infinite.size() - objects.numLights;
        return;
    }

    switch(sceneData->boundingMethod)
    {
        case 2:
        {
            // new BSP tree code
            SceneObjects objects(sceneData->objects, GetSceneDataPtr());
            BSPProgress progress(sceneData->sceneId, sceneData->frontendAddress, *this);

            sceneData->objects.clear();
            sceneData->objects.insert(sceneData->objects.end(), objects.finite.begin(), objects.finite.end());
            sceneData->objects.insert(sceneData->objects.end(), objects.nowhere.begin(), objects.nowhere.end());
            sceneData->objects.insert(sceneData->objects.end(), objects.infinite.begin(), objects.infinite.end());
            sceneData->numberOfFiniteObjects = objects.finite.size() + objects.nowhere.size();
            sceneData->numberOfInfiniteObjects = objects.infinite.size() - objects.numLights;
            sceneData->tree = new BSPTree(sceneData->bspMaxDepth, sceneData->bspObjectIsectCost, sceneData->bspBaseAccessCost, sceneData->bspChildAccessCost, sceneData->bspMissChance);

            // The tree is built by as many threads as render, but a thread costs time to start, so
            // a small scene gets fewer. The tree is the same whatever the number of threads.
            unsigned int threads = min(buildThreads, max(1u, (unsigned int)(objects.finite.size() / BSP_OBJECTS_PER_THREAD)));

            if(threads > 1)
            {
                usedThreads = threads;
                BSPBuildPool pool(*this, threads); // its threads end before it goes out of scope
                BuildBSPTree(*sceneData, progress, pool, objects);
            }
            else
            {
                BSPSerialBuild serial;
                BuildBSPTree(*sceneData, progress, serial, objects);
            }
            break;
        }
        case 1:
        {
            // old bounding box code
            unsigned int numberOfLightSources;

            Build_Bounding_Slabs(&(sceneData->boundingSlabs), sceneData->objects, sceneData->numberOfFiniteObjects,
                                 sceneData->numberOfInfiniteObjects, numberOfLightSources);
            break;
        }
    }
}

void BoundingTask::Stopped()
{
}

void BoundingTask::Finish()
{
    GetSceneDataPtr()->timeType = TraceThreadData::kBoundingTime;
    GetSceneDataPtr()->realTime = ConsumedRealTime();
    GetSceneDataPtr()->cpuTime = ConsumedCPUTime();
    if(GetSceneDataPtr()->cpuTime >= 0) // otherwise it isn't known
        GetSceneDataPtr()->cpuTime += poolCPUTime;
    GetSceneDataPtr()->threads = usedThreads;
}

void BoundingTask::SendFatalError(Exception& e)
{
    // if the front-end has been told about this exception already, we don't tell it again
    if (e.frontendnotified(true))
        return;

    POVMS_Message msg(kPOVObjectClass_ControlData, kPOVMsgClass_SceneOutput, kPOVMsgIdent_Error);

    msg.SetString(kPOVAttrib_EnglishText, e.what());
    msg.SetInt(kPOVAttrib_Error, 0);
    msg.SetInt(kPOVAttrib_SceneId, sceneData->sceneId);
    msg.SetSourceAddress(sceneData->backendAddress);
    msg.SetDestinationAddress(sceneData->frontendAddress);

    POVMS_SendMessage(msg);
}

} // end of namespace
