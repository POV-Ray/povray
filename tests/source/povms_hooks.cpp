//******************************************************************************
///
/// @file tests/source/povms_hooks.cpp
///
/// Stand-ins for the platform hooks of the POVMS message system.
///
/// The POVMS library calls a handful of system functions for its message queues and its
/// assertions, which the VFE layer normally supplies (see `vfe/vfeconf.h` and
/// `vfe/vfepovms.cpp`). Linking the VFE library into the test program would pull in the
/// whole render session, back end and all. The queues here are plain lists for a program with
/// a single thread, and the clock is one that the tests set (see `povms_hooks.h`). A POVMS
/// assertion throws an exception that fails the test case in which it happens.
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

#include <deque>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "povms_hooks.h"

#include "povms/povms.h"

// this must be the last file included
#include "base/povdebug.h"

namespace pov_tests
{

long long gPovmsClock = 0;
std::function<void()> gPovmsMeanwhile;

}

namespace vfe
{

class SysQNode
{
public:
    /// The messages, each with its length in bytes. A message belongs to the queue until it is received.
    std::deque<std::pair<void *, int>> messages;
    std::mutex mutex; ///< Protects the messages: the threads of a render send some while the test handles others.

    bool Empty()
    {
        std::lock_guard<std::mutex> lock(mutex);
        return messages.empty();
    }
};

void *vfe_POVMS_Sys_QueueToAddress(SysQNode *queue)                  { return queue; }
SysQNode *vfe_POVMS_Sys_AddressToQueue(void *address)                { return static_cast<SysQNode *>(address); }
SysQNode *vfe_POVMS_Sys_QueueOpen()                                  { return new SysQNode; }
long long vfe_POVMS_Sys_Timer()                                      { return pov_tests::gPovmsClock; }
POVMS_Sys_Thread_Type POVMS_GetCurrentThread()                       { return 0; }

void vfe_POVMS_Sys_QueueClose(SysQNode *queue)
{
    for (auto& message : queue->messages)
        POVMS_Sys_Free(message.first);
    delete queue;
}

int vfe_POVMS_Sys_QueueSend(SysQNode *queue, void *data, int length)
{
    if (queue == nullptr)
        return -1;
    std::lock_guard<std::mutex> lock(queue->mutex);
    queue->messages.emplace_back(data, length);
    return 0;
}

void *vfe_POVMS_Sys_QueueReceive(SysQNode *queue, int *length, bool, bool)
{
    static bool inMeanwhile = false;

    if (!inMeanwhile)
    {
        struct Mark { Mark() { inMeanwhile = true; } ~Mark() { inMeanwhile = false; } } mark;
        if (pov_tests::gPovmsMeanwhile)
            pov_tests::gPovmsMeanwhile();
        else if (queue->Empty())
            ++pov_tests::gPovmsClock;
    }

    std::lock_guard<std::mutex> lock(queue->mutex);
    *length = 0;
    if (queue->messages.empty())
        return nullptr;

    void *data = queue->messages.front().first;
    *length = queue->messages.front().second;
    queue->messages.pop_front();
    return data;
}

void vfeAssert(const char *message, const char *filename, int line)
{
    throw std::logic_error(std::string("POVMS assertion failed: ") + message + " (" + filename + ":" + std::to_string(line) + ")");
}

}
