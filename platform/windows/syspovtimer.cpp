//******************************************************************************
///
/// @file platform/windows/syspovtimer.cpp
///
/// Windows-specific implementation of the @ref pov_base::Delay() function and
/// @ref pov_base::Timer class.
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

#include "syspovtimer.h"

#include <sys/timeb.h>
#include <sys/types.h>
#include <windows.h>

#include "base/povassert.h"
#include "base/types.h"

#include "osversioninfo.h"

// this must be the last file included
#include "base/povdebug.h"

namespace pov_base
{

//******************************************************************************

#if POV_USE_PLATFORM_DELAY

// NOTE: Although we're currently not using this implementation, we may want to
// keep it around in case we find the default implementation wanting on Windows
// systems in general or some flavours in particular.
void Delay(unsigned int msec)
{
    Sleep (msec);
}

#endif // POV_USE_PLATFORM_DELAY

//******************************************************************************

#if !POV_USE_DEFAULT_TIMER

Timer::Timer () :
    // TODO - sources on the internet indicate that GetThreadTimes() and GetProcessTimes() have been
    //        around as early as NT 3.1. Is there a reason we're only making use of it in NT 4.0 and
    //        later Windows versions?
    mThreadHandle (nullptr),
    mCPUTimeSupported (WindowsVersionDetector().IsNTVersion (4,0))
{
    if (mCPUTimeSupported)
    {
        if (!DuplicateHandle (GetCurrentProcess (), GetCurrentThread (), GetCurrentProcess (),
                              &mThreadHandle, 0, TRUE, DUPLICATE_SAME_ACCESS))
        {
            POV_ASSERT (false);
            mThreadHandle = nullptr;
        }
    }
    Reset ();
}

Timer::~Timer ()
{
    if (mThreadHandle != nullptr)
        CloseHandle (mThreadHandle);
}

POV_ULONG Timer::GetWallTime () const
{
    struct timeb tb;
    ftime(&tb);
    return (static_cast<POV_ULONG>(tb.time) * 1000 + tb.millitm);
}

POV_ULONG Timer::GetThreadTime () const
{
    FILETIME    ct;
    FILETIME    et;
    __int64     kt;
    __int64     ut;
    BOOL        success;

    POV_ASSERT (mCPUTimeSupported);

    success = GetThreadTimes (mThreadHandle, &ct, &et,
                              reinterpret_cast<FILETIME *>(&kt),
                              reinterpret_cast<FILETIME *>(&ut));

    POV_ASSERT (success);
    if (!success)
        return 0;

    return ((kt + ut) / 10000);
}

POV_ULONG Timer::GetProcessTime () const
{
    FILETIME    ct;
    FILETIME    et;
    __int64     kt;
    __int64     ut;
    BOOL        success;

    POV_ASSERT (mCPUTimeSupported);

    success = GetProcessTimes (GetCurrentProcess (), &ct, &et,
                               reinterpret_cast<FILETIME *>(&kt),
                               reinterpret_cast<FILETIME *>(&ut));

    POV_ASSERT (success);
    if (!success)
        return 0;

    return ((kt + ut) / 10000);
}

POV_LONG Timer::ElapsedRealTime () const
{
    return GetWallTime () - mWallTimeStart;
}

POV_LONG Timer::ElapsedThreadCPUTime () const
{
    if (mCPUTimeSupported)
        return GetThreadTime () - mThreadTimeStart;
    else
        return GetWallTime () - mWallTimeStart;
}

POV_LONG Timer::ElapsedProcessCPUTime () const
{
    if (mCPUTimeSupported)
        return GetProcessTime () - mProcessTimeStart;
    else
        return GetWallTime () - mWallTimeStart;
}

void Timer::Reset ()
{
    mWallTimeStart = GetWallTime ();
    if (mCPUTimeSupported)
    {
        mThreadTimeStart = GetThreadTime ();
        mProcessTimeStart = GetProcessTime ();
    }
}

bool Timer::HasValidThreadCPUTime () const
{
    return mCPUTimeSupported;
}

bool Timer::HasValidProcessCPUTime () const
{
    return mCPUTimeSupported;
}

#endif // POV_USE_DEFAULT_TIMER

//******************************************************************************

#if !POV_USE_DEFAULT_PRECISE_DELAY

PreciseDelay::PreciseDelay () :
    mTimer (nullptr),
    mWake (nullptr)
{
    // CreateWaitableTimerEx() came with Windows Vista and its high-resolution flag with Windows 10
    // version 1803, and the headers this is built with need know neither. So the function is
    // looked up by name and the flag is given as a number. A system that has the function but
    // not the flag fails the call, and there is then no timer, as on one without the function.
    typedef HANDLE (WINAPI *CreateTimerFunction) (LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, DWORD);
    const DWORD highResolution = 0x00000002; // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
    HMODULE kernel = GetModuleHandleW (L"kernel32.dll");
    CreateTimerFunction create = nullptr;

    if (kernel != nullptr)
        create = reinterpret_cast<CreateTimerFunction>(GetProcAddress (kernel, "CreateWaitableTimerExW"));
    if (create != nullptr)
        mTimer = create (nullptr, nullptr, highResolution, TIMER_ALL_ACCESS);

    if (mTimer != nullptr)
    {
        // an event that resets itself once it has ended a wait: a call of Wake() ends one wait only
        mWake = CreateEventW (nullptr, FALSE, FALSE, nullptr);
        if (mWake == nullptr)
        {
            CloseHandle (mTimer);
            mTimer = nullptr;
        }
    }
}

PreciseDelay::~PreciseDelay ()
{
    if (mTimer != nullptr)
        CloseHandle (mTimer);
    if (mWake != nullptr)
        CloseHandle (mWake);
}

bool PreciseDelay::IsAvailable () const
{
    return (mTimer != nullptr);
}

void PreciseDelay::Wait (std::chrono::nanoseconds time)
{
    if ((mTimer == nullptr) || (time <= std::chrono::nanoseconds::zero ()))
        return;

    // a due time below zero counts from now, in units of 100 ns
    LARGE_INTEGER due;
    due.QuadPart = time.count () / 100;
    if (due.QuadPart < 1)
        due.QuadPart = 1;
    due.QuadPart = -due.QuadPart;

    // The wait has a time limit of its own, so that a timer that should never fire cannot hang
    // the caller. Such a limit goes by the steps of the system clock and can end up to one step
    // early, so it is set well beyond the timer's time.
    long long limit = time.count () / 1000000 + 100;
    if (limit > 0x7FFFFFFF)
        limit = 0x7FFFFFFF;

    if (SetWaitableTimer (mTimer, &due, 0, nullptr, nullptr, FALSE))
    {
        HANDLE handles[2] = { mWake, mTimer };

        // woken before the time is over: the timer is not waited for any longer
        if (WaitForMultipleObjects (2, handles, FALSE, static_cast<DWORD>(limit)) == WAIT_OBJECT_0)
            CancelWaitableTimer (mTimer);
    }
    else
        // cannot happen with a valid timer; the wait is then as coarse as any other timed wait
        WaitForSingleObject (mWake, static_cast<DWORD>(limit - 100));
}

void PreciseDelay::Wake ()
{
    if (mWake != nullptr)
        SetEvent (mWake);
}

#endif // !POV_USE_DEFAULT_PRECISE_DELAY

//******************************************************************************

}
// end of namespace pov_base
