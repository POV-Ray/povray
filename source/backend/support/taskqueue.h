//******************************************************************************
///
/// @file backend/support/taskqueue.h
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

#ifndef POVRAY_BACKEND_TASKQUEUE_H
#define POVRAY_BACKEND_TASKQUEUE_H

// Module config header file must be the first file included within POV-Ray unit header files
#include "backend/configbackend.h"

// Standard C++ header files
#include <queue>

// Boost header files
#include <boost/function.hpp>
#if POV_MULTITHREADED
#include <boost/thread.hpp>
#include <boost/thread/condition.hpp>
#endif

// POV-Ray header files (POVMS module)
#include "povms/povmscpp.h"

// POV-Ray header files (backend module)

namespace pov_base
{
class ThreadData;
}

namespace pov
{

using namespace pov_base;

class Task;

class TaskQueue
{
        class TaskEntry
        {
            public:
                enum EntryType
                {
                    kTask,
                    kSync,
                    kMessage,
                    kFunction,
                };

                TaskEntry(EntryType et) : entryType(et) { }
                TaskEntry(shared_ptr<Task> rt) : entryType(kTask), task(rt) { }
                TaskEntry(POVMS_Message& m) : entryType(kMessage), msg(m) { }
                TaskEntry(const boost::function1<void, TaskQueue&>& f) : entryType(kFunction), fn(f) { }
                ~TaskEntry() { }

                shared_ptr<Task> GetTask() { return task; }
                POVMS_Message& GetMessage() { return msg; }
                boost::function1<void, TaskQueue&>& GetFunction() { return fn; }

                EntryType GetEntryType() { return entryType; }
            private:
                EntryType entryType;
                shared_ptr<Task> task;
                POVMS_Message msg;
                boost::function1<void, TaskQueue&> fn;
        };
    public:
        TaskQueue();
        ~TaskQueue();

        /// Stop all tasks and drop what is queued. The queue can be used again afterwards.
        void Stop();

        /// Stop the queue for good, before the thread that calls @ref Process() is joined.
        ///
        /// From then on @ref Process() does not wait any more, also if it is called only afterwards. (The
        /// wake-up in @ref Stop() is lost on a thread that does not wait yet, for example because it is
        /// held at the lock.)
        ///
        void Close();

        /// Hold up the queue until @ref Resume() is called.
        ///
        /// The tasks that have been started are told to pause, and what is still queued stays there: no
        /// task is started, no message sent and no function called.
        ///
        /// A pause does not outlive the job it was meant for. When nothing is left to do, for example
        /// after @ref Stop(), it is over, and it does not hold up what is queued from then on.
        ///
        void Pause();
        void Resume();

        bool IsPaused();
        bool IsRunning();
        bool IsDone();
        bool Failed();

        int FailureCode(int defval = kNoError);

        ThreadData *AppendTask(Task *task);
        void AppendSync();
        void AppendMessage(POVMS_Message& msg);
        void AppendFunction(const boost::function1<void, TaskQueue&>& fn);

        bool Process();

        void Notify();
    private:
        /// add to the queue (to be called with the queue mutex locked)
        void Append(const TaskEntry& entry);

        /// queued task list
        std::queue<TaskEntry> queuedTasks;
        /// active task list
        list<TaskEntry> activeTasks;
        /// queue mutex
        boost::recursive_mutex queueMutex;
        /// failed code
        int failed;
        /// whether @ref Close() has been called (protected by the queue mutex)
        bool closed;
        /// whether the queue is held up, see @ref Pause() (protected by the queue mutex)
        bool paused;
        /// wait for data in queue or related operation to be processed
        boost::condition processCondition;
        /// not available
        TaskQueue(const TaskQueue&);

        /// not available
        TaskQueue& operator=(const TaskQueue&);
};

} // end of namespace

#endif // POVRAY_BACKEND_TASKQUEUE_H
