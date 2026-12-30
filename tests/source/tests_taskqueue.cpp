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

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/types.h"
#include "base/pov_err.h"
#include "backend/support/task.h"
#include "backend/support/taskqueue.h"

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

/// What a test and its @ref SlowToEnd task tell each other. (The queue deletes the task.)
struct Signals
{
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

BOOST_AUTO_TEST_SUITE_END()
