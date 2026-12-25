//******************************************************************************
///
/// @file platform/windows/syspovtimer.h
///
/// Windows-specific declaration of the @ref pov_base::Delay() function and
/// @ref pov_base::Timer class.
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

#ifndef POVRAY_WINDOWS_SYSPOVTIMER_H
#define POVRAY_WINDOWS_SYSPOVTIMER_H

#include "base/configbase.h"

#include <chrono>

namespace pov_base
{

void Delay(unsigned int msec);

#if !POV_USE_DEFAULT_PRECISE_DELAY

/// A wait that is exact to a fraction of a millisecond and that another thread can end.
///
/// A timed wait on a condition ends only at a step of the Windows clock, and those are 15.6 ms
/// apart unless a program has asked for finer ones; boost's lets Windows be up to 32 ms late on
/// top of that, to save power. Both are too coarse to hold the frames of a real-time render to
/// an even rate. This class waits on a high-resolution timer instead, which leaves the system
/// clock alone. Windows has such timers from Windows 10 version 1803 on; on an older system
/// @ref IsAvailable() returns `false`, and callers wait on their condition as before.
///
/// One thread at a time waits. @ref Wake() may be called from any thread. Neither function throws.
///
class PreciseDelay
{
    public:

        PreciseDelay();
        ~PreciseDelay();

        /// Whether this system has a high-resolution timer, and @ref Wait() is therefore of use.
        bool IsAvailable() const;

        /// Waits for the given time, or until @ref Wake() is called, whichever comes first.
        ///
        /// Returns at once if no time is given, if @ref Wake() has been called since the last wait
        /// began, or if the system has no high-resolution timer. A caller therefore looks at its
        /// own clock and state afterwards, and waits again if need be.
        ///
        void Wait(std::chrono::nanoseconds time);

        /// Ends the wait in progress or, if there is none, the next one at once; that wait only.
        void Wake();

    private:

        void*   mTimer; ///< The high-resolution timer, or `nullptr` if the system has none.
        void*   mWake;  ///< The event that ends a wait before its time.

        PreciseDelay(const PreciseDelay&) = delete;
        PreciseDelay& operator=(const PreciseDelay&) = delete;
};

#endif // !POV_USE_DEFAULT_PRECISE_DELAY

class Timer
{
    public:
        Timer();
        ~Timer();

        POV_LONG ElapsedRealTime() const;
        POV_LONG ElapsedThreadCPUTime() const;
        POV_LONG ElapsedProcessCPUTime() const;

        void Reset();

        bool HasValidThreadCPUTime() const;
        bool HasValidProcessCPUTime() const;

    private:

        POV_ULONG   mWallTimeStart;
        POV_ULONG   mThreadTimeStart;
        POV_ULONG   mProcessTimeStart;
        void*       mThreadHandle;
        bool        mCPUTimeSupported   : 1;

        POV_ULONG GetWallTime () const;
        POV_ULONG GetThreadTime () const;
        POV_ULONG GetProcessTime () const;
};

}

#endif // POVRAY_WINDOWS_SYSPOVTIMER_H
