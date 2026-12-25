//******************************************************************************
///
/// @file base/timer.h
///
/// @todo   What's in here?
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

#ifndef POVRAY_BASE_TIMER_H
#define POVRAY_BASE_TIMER_H

// Module config header file must be the first file included within POV-Ray unit header files
#include "base/configbase.h"

// C++ variants of C standard header files
//  (none at the moment)

// C++ standard header files
#include <chrono>

// NOTE:
// Another file is included at the end of this file.

// POV-Ray header files (base module)
//  (none at the moment)

namespace pov_base
{

//##############################################################################
///
/// @defgroup PovBaseTimer Time Handling
/// @ingroup PovBase
///
/// @{

/// Wait for the specified time.
///
/// This function puts the current thread into idle mode for the specified time,
/// give or take.
///
/// The default implementation is based on `std::this_thread::sleep_for`, which
/// should be good enough on most platforms. However, platforms can still
/// provide their own implementations, by setting @ref POV_USE_PLATFORM_DELAY to
/// non-zero and providing their own definition.
///
/// @note
///     For low values (e.g. below 10 ms, but depending on implementation and
///     platform) this function may effectively be a no-op.
///
/// @param[in]  msec    Time to wait in milliseconds (0..999).
///
void Delay(unsigned int msec);

/// Default Millisecond-precision wall clock timer.
///
/// This class provides facilities to measure the elapsed wall clock time
/// since the object was created or last reset.
///
/// @note
///     This class should not be used directly. Instead, it is intended as a
///     building block for implementations of the @ref Timer class.
///
/// @impl
///     The current implementation is based on `std::chrono::steady_clock`.
///
class DefaultRealTimer final
{
public:

    /// Create and start a new timer.
    DefaultRealTimer();

    /// Report elapsed wall-clock time.
    ///
    /// This method reports the actual time in milliseconds that has elapsed
    /// since the timer's creation or last call to @ref Reset().
    ///
    /// @return     Elapsed real time in milliseconds.
    ///
    POV_LONG ElapsedTime() const;

    /// Reset the timer.
    void Reset();

private:

    /// Point in time of construction or last reset.
    std::chrono::steady_clock::time_point mRealTimeStart;
};

#if POV_USE_DEFAULT_TIMER

/// Millisecond-precision timer.
///
/// This class provides facilities to measure the elapsed wall clock time, CPU
/// time used by the current process, and CPU time used by the current thread,
/// since the object was created or last reset.
///
/// It is intended that platforms provide their own implementations, by setting
/// @ref POV_USE_DEFAULT_TIMER to non-zero, providing their own declaration in
/// `syspovtimer.h`, and providing their own definition.
///
/// @note
///     The default implementation is provided only as a last-ditch resort for platforms that
///     cannot provide a better implementation. It can neither guarantee millisecond precision, nor
///     does it support measurement of CPU time.
///
/// @impl
///     Note that to measure per-process CPU time we're not resorting to `clock()` as a default
///     implementation, as depending on the platform it may incorrectly report elapsed wall-clock
///     time (sources on the internet report this for Solaris, and it is a well-documented fact for
///     Windows), and/or may be limited to timespans in the order of an hour (any system with a
///     32-bit `clock_t` and a standard `CLOCKS_PER_SEC` of 1,000,000).
///
class Timer final
{
    public:

        /// Create and start a new timer.
        ///
        Timer() = default;

        /// Destroy the timer.
        ///
        ~Timer() = default;

        /// Report elapsed wall-clock time.
        ///
        /// This method reports the actual time in milliseconds that has elapsed since the timer's
        /// creation or last call to @ref Reset().
        ///
        /// @return     Elapsed real time in milliseconds.
        ///
        inline POV_LONG ElapsedRealTime() const { return mRealTimer.ElapsedTime(); }

        /// Report CPU time consumed by current process.
        ///
        /// This method reports the CPU time in milliseconds that the current process has consumed
        /// since the timer's creation or last call to @ref Reset().
        ///
        /// @note
        ///     Timer implementations that do not support per-process measurement of CPU time
        ///     consumption should fall back to reporting wall-clock time.
        ///
        /// @return     Elapsed CPU time in milliseconds.
        ///
        inline POV_LONG ElapsedProcessCPUTime() const { return mRealTimer.ElapsedTime(); }

        /// Report CPU time consumed by current thread.
        ///
        /// This method reports the CPU time in milliseconds that the current thread has consumed
        /// since the timer's creation or last call to @ref Reset().
        ///
        /// @note
        ///     If the timer was created or reset from a different thread, the result is undefined.
        ///
        /// @note
        ///     Timer implementations that do not support per-thread measurement of CPU time
        ///     consumption should fall back to reporting CPU time consumed by the process if
        ///     supported, or elapsed wall-clock time otherwise.
        ///
        /// @return     Elapsed CPU time in milliseconds.
        ///
        inline POV_LONG ElapsedThreadCPUTime() const { return mRealTimer.ElapsedTime(); }

        /// Reset the timer.
        ///
        inline void Reset() { mRealTimer.Reset(); }

        /// Report whether per-process measurement of CPU time is supported.
        ///
        /// This method reports whether the timer does indeed support per-process measurement of CPU
        /// time consumption, or falls back to some other time measurement instead.
        ///
        /// @return     `true` if @ref ElapsedProcessCPUTime() does indeed report per-thread CPU time
        ///             consumption.
        ///
        inline bool HasValidProcessCPUTime() const { return false; }

        /// Report whether per-thread measurement of CPU time is supported.
        ///
        /// This method reports whether the timer does indeed support per-thread measurement of CPU
        /// time consumption, or falls back to some other time measurement instead.
        ///
        /// @return     `true` if @ref ElapsedThreadCPUTime() does indeed report per-thread CPU time
        ///             consumption.
        ///
        inline bool HasValidThreadCPUTime() const { return false; }

    private:

        /// Point in time of construction or last reset.
        DefaultRealTimer mRealTimer;
};

#endif // POV_USE_DEFAULT_TIMER

#if POV_USE_DEFAULT_PRECISE_DELAY

/// A wait that is exact to well under a millisecond and that another thread can end.
///
/// It is for places that hold something back for a few milliseconds and must not be late, on
/// platforms where a timed wait on a condition variable is too coarse for that. The frame barrier
/// of a real-time render holds each frame with it until the frame is due (see
/// `RTRData::HoldFrame()` in the back end): on Windows a wait on a condition ends only on the
/// steps of the system's clock, 15.6 ms apart, which is nearly the whole time from one frame to
/// the next at 60 frames a second.
///
/// @note
///     This is the default implementation, for platforms that have no need of the class or cannot
///     provide it: it reports that it is not available, and whoever uses it then waits by other
///     means.
///
class PreciseDelay final
{
    public:

        /// Whether the object can be used.
        ///
        /// An implementation may find this out only when the object is made, so the answer can
        /// differ from one system to another that run the same program.
        ///
        /// @return     `false` if @ref Wait() and @ref Wake() do nothing, in which case the caller
        ///             is to wait by other means.
        ///
        inline bool IsAvailable() const { return false; }

        /// Wait for the given time, or until @ref Wake() is called, whichever comes first.
        ///
        /// A call of @ref Wake() that no wait was in progress for is remembered, once, and ends
        /// the next wait at once. So a caller that releases a mutex before it waits loses no
        /// wake-up sent by a thread that takes that mutex in between.
        ///
        /// @note
        ///     The function may return early for other reasons as well: the caller is to look at
        ///     its own clock and state afterwards, and to wait again if need be.
        ///
        /// @attention
        ///     Only one thread at a time may wait on an object. Implementations must not throw.
        ///
        /// @param[in]  time    The longest time to wait.
        ///
        inline void Wait(std::chrono::nanoseconds time) {}

        /// End the wait in progress on this object at once, or else the next one.
        ///
        /// May be called from any thread. Implementations must not throw.
        ///
        inline void Wake() {}
};

#endif // POV_USE_DEFAULT_PRECISE_DELAY

/// @}
///
//##############################################################################

}
// end of namespace pov_base

// Need to include this last because it may require definitions from this file.
#if !POV_USE_DEFAULT_TIMER || !POV_USE_DEFAULT_PRECISE_DELAY
#include "syspovtimer.h"
#endif

#endif // POVRAY_BASE_TIMER_H
