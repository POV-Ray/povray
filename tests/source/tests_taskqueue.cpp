//******************************************************************************
///
/// @file tests/source/tests_taskqueue.cpp
///
/// POV-Ray unit tests for how @ref pov::TaskQueue lets go of the thread that works on it.
///
/// Scenes and views have a control thread that calls @ref pov::TaskQueue::Process() again and again,
/// and that is joined when they are destroyed. The rules are the ones stated in the class: after
/// `Close()` no call of `Process()` waits, whenever it comes; after `Stop()` it waits for something
/// new to do, as before.
///
/// @copyright
/// @parblock
///
/// Persistence of Vision Ray Tracer ('POV-Ray') version 3.8.
/// Copyright 1991-2026 Persistence of Vision Raytracer Pty. Ltd.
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

#include <atomic>
#include <chrono>
#include <thread>

#if defined(__linux__) || defined(__FreeBSD__)
#include <pthread.h>
#endif
#if defined(__FreeBSD__)
#include <pthread_np.h>
#endif

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/types.h"
#include "base/pov_err.h"
#include "backend/support/task.h"
#include "backend/support/taskqueue.h"
#include "core/lighting/photons.h"

// this must be the last file included
#include "base/povdebug.h"

using pov::TaskQueue;

namespace
{

void Sleep(int milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

/// Wait until another thread has set a flag. Ten seconds are far more than it takes on a busy machine.
bool WaitFor(const std::atomic<bool>& flag)
{
    for (int i = 0; (i < 2000) && !flag; ++i)
        Sleep(5);
    return flag;
}

/// What a test and its tasks tell each other. (The queue deletes the tasks.)
struct Signals
{
    std::atomic<bool> started{ false };
    std::atomic<bool> stopping{ false };
    std::atomic<bool> mayEnd{ false };
};

/// A task that runs until it is stopped, and then takes until the test lets it end. As long as it
/// does, the thread that stops the queue holds the queue's lock.
class SlowToEnd : public pov::Task
{
public:
    SlowToEnd(pov_base::ThreadData& data, Signals& s) : Task(&data, [](pov_base::Exception&) {}), signals(s) {}

protected:
    void Run() override
    {
        signals.started = true;
        for (;;)
        {
            Cooperate();
            Sleep(1);
        }
    }

    void Stopped() override
    {
        signals.stopping = true;
        WaitFor(signals.mayEnd);
    }

    void Finish() override {}

private:
    Signals& signals;
};

/// A task that ends when the test lets it, and never looks whether it is to pause.
class DoesNotLook : public pov::Task
{
public:
    DoesNotLook(pov_base::ThreadData& data, Signals& s, bool f = false) : Task(&data, [](pov_base::Exception&) {}), signals(s), fails(f) {}

protected:
    void Run() override
    {
        signals.started = true;
        WaitFor(signals.mayEnd);
        if (fails)
            throw POV_EXCEPTION_STRING("The test wants this task to fail.");
    }

    void Stopped() override {}
    void Finish() override {}

private:
    Signals& signals;
    const bool fails;
};

/// A control thread that calls `Process()` once.
class ControlThread
{
public:
    explicit ControlThread(TaskQueue& q) : queue(q), thread([this]()
    {
        called = true;
        result = queue.Process();
        returned = true;
    })
    {
        WaitFor(called);
        Sleep(50); // enough for it to get into the call, or as far as the lock
    }

    /// A thread that still waits is woken, so that a failed test does not stop the others.
    ~ControlThread()
    {
        while (!returned)
        {
            queue.Notify();
            Sleep(5);
        }
        thread.join();
    }

    bool HasReturned() const { return returned; }
    bool Returns() const { return WaitFor(returned); }
    bool Result() const { return result; }

private:
    TaskQueue& queue;
    std::atomic<bool> called{ false };
    std::atomic<bool> returned{ false };
    std::atomic<bool> result{ false };
    std::thread thread; // the last member: it uses the others
};

/// A control thread like that of a scene or a view, which goes on for as long as the test lasts.
class Worker
{
public:
    explicit Worker(TaskQueue& q) : queue(q), thread([this]()
    {
        while (!over)
        {
            while (queue.Process() && !over) {}
            Sleep(5);
        }
        ended = true;
    }) {}

    ~Worker()
    {
        over = true;
        while (!ended)
        {
            queue.Notify();
            Sleep(5);
        }
        thread.join();
    }

    /// More than enough time to get everything done that is not held up.
    void Work() const { Sleep(200); }

private:
    TaskQueue& queue;
    std::atomic<bool> over{ false };
    std::atomic<bool> ended{ false };
    std::thread thread; // the last member: it uses the others
};

void Nothing(TaskQueue&) {}

}

BOOST_AUTO_TEST_SUITE( TaskQueueClass )

BOOST_AUTO_TEST_CASE( ClosedWhileTheControlThreadWaits )
{
    TaskQueue queue;
    ControlThread control(queue);
    BOOST_CHECK(!control.HasReturned());
    queue.Close();
    BOOST_CHECK(control.Returns());
    BOOST_CHECK(!control.Result());
}

BOOST_AUTO_TEST_CASE( ClosedBeforeTheControlThreadComes )
{
    TaskQueue queue;
    queue.Close();
    ControlThread control(queue);
    BOOST_CHECK(control.Returns());
    BOOST_CHECK(!control.Result());
}

// The control thread stands at the lock while the queue is closed, so the closing wakes nobody.
BOOST_AUTO_TEST_CASE( ClosedWhileTheControlThreadIsHeldAtTheLock )
{
    pov_base::ThreadData data;
    Signals signals;
    TaskQueue queue;

    queue.AppendTask(new SlowToEnd(data, signals));
    queue.AppendFunction(&Nothing); // so that this thread does not wait in the next line
    BOOST_CHECK(queue.Process());

    std::thread closer([&queue]() { queue.Close(); });
    BOOST_CHECK(WaitFor(signals.stopping)); // from here on the lock is held
    {
        ControlThread control(queue);
        BOOST_CHECK(!control.HasReturned());
        signals.mayEnd = true;
        closer.join();
        BOOST_CHECK(control.Returns());
        BOOST_CHECK(!control.Result());
    }
    BOOST_CHECK(queue.IsDone());
}

// A view can be rendered again after a Stop, and its control thread must not spin until then.
BOOST_AUTO_TEST_CASE( StoppedQueueIsUsedAgain )
{
    TaskQueue queue;
    bool ran = false;

    queue.AppendFunction(&Nothing);
    queue.Stop();
    BOOST_CHECK(queue.IsDone());
    {
        ControlThread control(queue);
        BOOST_CHECK(!control.HasReturned());
        queue.AppendFunction([&ran](TaskQueue&) { ran = true; });
        BOOST_CHECK(control.Returns());
        BOOST_CHECK(control.Result());
    }
    queue.AppendFunction(&Nothing);
    BOOST_CHECK(queue.Process());
    BOOST_CHECK(ran);
}

// The rule for a pause: nothing that is queued is started or done until the queue is resumed. The tasks
// that run already are told to pause, too, but one that is nearly done may end without looking.
BOOST_AUTO_TEST_CASE( PausedBeforeTheFirstTask )
{
    pov_base::ThreadData data;
    Signals signals;
    TaskQueue queue;

    signals.mayEnd = true;
    queue.AppendTask(new DoesNotLook(data, signals));
    queue.Pause();
    Worker worker(queue);
    worker.Work();
    BOOST_CHECK(!signals.started);
    BOOST_CHECK(queue.IsPaused());
    BOOST_CHECK(!queue.IsDone());

    queue.Resume();
    BOOST_CHECK(!queue.IsPaused());
    BOOST_CHECK(WaitFor(signals.started));
}

BOOST_AUTO_TEST_CASE( PausedBeforeTheNextTask )
{
    pov_base::ThreadData data;
    Signals first, next;
    std::atomic<bool> called{ false };
    TaskQueue queue;

    next.mayEnd = true;
    queue.AppendTask(new DoesNotLook(data, first));
    queue.AppendSync();
    queue.AppendFunction([&called](TaskQueue&) { called = true; });
    queue.AppendTask(new DoesNotLook(data, next));
    Worker worker(queue);
    BOOST_CHECK(WaitFor(first.started));
    queue.Pause();
    first.mayEnd = true;
    worker.Work();
    BOOST_CHECK(!called);
    BOOST_CHECK(!next.started);
    BOOST_CHECK(queue.IsPaused());

    queue.Resume();
    BOOST_CHECK(WaitFor(next.started));
    BOOST_CHECK(called);
}

BOOST_AUTO_TEST_CASE( StoppedWhilePaused )
{
    pov_base::ThreadData data;
    Signals first, next, later;
    TaskQueue queue;

    first.mayEnd = next.mayEnd = later.mayEnd = true;
    queue.AppendTask(new SlowToEnd(data, first));
    queue.AppendSync();
    queue.AppendTask(new DoesNotLook(data, next));
    Worker worker(queue);
    BOOST_CHECK(WaitFor(first.started));
    queue.Pause();
    worker.Work();
    queue.Stop();
    BOOST_CHECK(first.stopping);
    BOOST_CHECK(queue.IsDone());
    BOOST_CHECK(!queue.IsPaused());

    // a view can be rendered again, and that render has not been paused by anybody
    queue.AppendTask(new DoesNotLook(data, later));
    BOOST_CHECK(WaitFor(later.started));
    BOOST_CHECK(!next.started);
}

BOOST_AUTO_TEST_CASE( ClosedWhilePaused )
{
    pov_base::ThreadData data;
    Signals signals;
    TaskQueue queue;

    signals.mayEnd = true;
    queue.AppendTask(new DoesNotLook(data, signals));
    queue.Pause();
    queue.Close();
    ControlThread control(queue);
    BOOST_CHECK(control.Returns());
    BOOST_CHECK(!control.Result());
    BOOST_CHECK(queue.IsDone());
    BOOST_CHECK(!signals.started);
}

BOOST_AUTO_TEST_CASE( FailedWhilePaused )
{
    pov_base::ThreadData data;
    Signals first, next;
    TaskQueue queue;

    next.mayEnd = true;
    queue.AppendTask(new DoesNotLook(data, first, true));
    queue.AppendSync();
    queue.AppendTask(new DoesNotLook(data, next));
    Worker worker(queue);
    BOOST_CHECK(WaitFor(first.started));
    queue.Pause();
    first.mayEnd = true;
    worker.Work();
    BOOST_CHECK(queue.Failed());
    BOOST_CHECK(queue.IsDone());
    BOOST_CHECK(!queue.IsPaused());
    BOOST_CHECK(!next.started);
}

// Nobody resumes a job that is over, so the pause must not outlive it.
BOOST_AUTO_TEST_CASE( EndedWhilePaused )
{
    pov_base::ThreadData data;
    Signals last;
    std::atomic<int> called{ 0 };
    TaskQueue queue;

    queue.AppendTask(new DoesNotLook(data, last));
    Worker worker(queue);
    BOOST_CHECK(WaitFor(last.started));
    queue.Pause();
    BOOST_CHECK(queue.IsPaused());
    last.mayEnd = true;
    worker.Work();
    BOOST_CHECK(queue.IsDone());
    BOOST_CHECK(!queue.IsPaused());
    queue.AppendFunction([&called](TaskQueue&) { ++called; });
    worker.Work();
    BOOST_CHECK_EQUAL(called, 1);

    // and one that comes too late does not hold up the next job, either
    queue.Pause();
    BOOST_CHECK(!queue.IsPaused());
    queue.AppendFunction([&called](TaskQueue&) { ++called; });
    worker.Work();
    BOOST_CHECK_EQUAL(called, 2);
}

/// Lets a task go on, but not more often than a given number of times.
class ThrowsAfter : public pov::Trace::CooperateFunctor
{
public:
    explicit ThrowsAfter(int limit) : calls(0), mLimit(limit) {}
    void operator()() override { if (++calls > mLimit) throw POV_EXCEPTION_STRING("The test wants to stop here."); }
    int calls;
private:
    const int mLimit;
};

BOOST_AUTO_TEST_CASE( StoppedWhilePhotonsAreSorted )
{
    // A task can be stopped or paused only where it asks for that. Sorting takes seconds if there are many photons, so it has to ask again and again.
    const int count = 200000;
    pov::PhotonMap map;
    unsigned int number = 1;
    for (int i = 0; i < count; ++i)
    {
        pov::Photon *photon = map.AllocatePhoton();
        for (int axis = 0; axis < 3; ++axis)
        {
            number = number * 1103515245u + 12345u;
            photon->Loc[axis] = float((number >> 8) & 0xffff) * float(axis + 1);
        }
    }

    ThrowsAfter stopped(20);
    BOOST_CHECK_THROW(map.buildTree(stopped), pov_base::Exception);
    BOOST_CHECK_EQUAL(stopped.calls, 21);

    ThrowsAfter goesOn(count);
    map.buildTree(goesOn);
    BOOST_CHECK_GT(goesOn.calls, 200);
}

#if defined(POV_THREAD_STACK_SIZE) && (defined(__linux__) || defined(__FreeBSD__))

/// A task that looks how large its stack is.
class LooksAtItsStack : public pov::Task
{
public:
    LooksAtItsStack(pov_base::ThreadData& data, size_t& s) : Task(&data, [](pov_base::Exception&) {}), size(s) {}

protected:
    void Run() override
    {
        pthread_attr_t attributes;
#if defined(__FreeBSD__)
        pthread_attr_init(&attributes);
        pthread_attr_get_np(pthread_self(), &attributes);
#else
        pthread_getattr_np(pthread_self(), &attributes);
#endif
        pthread_attr_getstacksize(&attributes, &size);
        pthread_attr_destroy(&attributes);
    }

    void Stopped() override {}
    void Finish() override {}

private:
    size_t& size;
};

BOOST_AUTO_TEST_CASE( StackIsLargeEnough )
{
    // (On Linux with the usual limits, the stack is large enough by default: run this with `ulimit -s 1024` to see whether we ask for more.)
    pov_base::ThreadData data;
    size_t size = 0;
    LooksAtItsStack task(data, size);
    task.Start([]() {});
    task.Stop();
    BOOST_CHECK_GE(size, size_t(POV_THREAD_STACK_SIZE));
}

#endif

BOOST_AUTO_TEST_SUITE_END()
