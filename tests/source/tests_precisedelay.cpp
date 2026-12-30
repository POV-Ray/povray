//******************************************************************************
///
/// @file tests/source/tests_precisedelay.cpp
///
/// POV-Ray unit tests for @ref pov_base::PreciseDelay (`base/timer.h`): the wait that holds
/// the frames of a real-time render to an even rate where a timed wait on a condition is too
/// coarse for it, and that another thread can end.
///
/// The expectations are what is stated with the class in `base/timer.h` and, for how exact
/// the Windows version is, with the class in `platform/windows/syspovtimer.h`.
///
/// A platform that supplies the class is held to what makes it worth having: a wait that
/// nobody wakes lasts the time asked for and not noticeably longer; a call of `Wake()` ends
/// the wait in progress; one that comes before a wait ends that wait at once; and it ends one
/// wait only. (A caller must not rely on the first of these, and looks at its own clock after
/// every wait. But a wait that came back early as a habit would turn that caller's loop into
/// a busy one, so the tests ask for it.) The default, which waits for nothing, has to say that
/// it is of no use.
///
/// The times allowed are wide, so that a busy machine does not fail the tests. Where a time
/// has to be close, the middle one of many waits is taken, which a few disturbed waits do
/// not move.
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
#include <chrono>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// configbase.h must always be the first POV file included within base *.cpp files
// (and as that's what we're testing, we should consider ourselves part of it);
// tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/timer.h"

// this must be the last file included
#include "base/povdebug.h"

using pov_base::PreciseDelay;

namespace
{

/// The time a call of `Wait()` takes, in milliseconds.
double WaitTime(PreciseDelay& delay, std::chrono::nanoseconds time)
{
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    delay.Wait(time);
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

#if !POV_USE_DEFAULT_PRECISE_DELAY

/// Whether the tests of a platform's own class can be run: they are left out, with a note in
/// the log, where the platform says that this system cannot wait exactly.
bool CanBeTested(const PreciseDelay& delay)
{
    if (delay.IsAvailable())
        return true;
    BOOST_TEST_MESSAGE("PreciseDelay is not available on this system: not tested");
    return false;
}

#ifdef _WIN32

/// The build number of the Windows the tests run on, whatever version the program is told it
/// runs on (`GetVersionEx()` goes by the program's manifest); zero if it cannot be found out.
unsigned long WindowsBuildNumber()
{
    typedef LONG (WINAPI *VersionFunction)(OSVERSIONINFOW*);
    HMODULE library = GetModuleHandleW(L"ntdll.dll");
    VersionFunction function = (library != nullptr) ?
        reinterpret_cast<VersionFunction>(GetProcAddress(library, "RtlGetVersion")) : nullptr;
    OSVERSIONINFOW info = { sizeof(info) };

    if ((function == nullptr) || (function(&info) != 0) || (info.dwMajorVersion < 10))
        return 0;
    return info.dwBuildNumber;
}

#endif // _WIN32

#endif // !POV_USE_DEFAULT_PRECISE_DELAY

}

BOOST_AUTO_TEST_SUITE( PreciseDelayClass )

#if POV_USE_DEFAULT_PRECISE_DELAY

    // The default is for platforms whose timed wait on a condition is exact enough as it is.
    // It has to say that it is of no use, and to come back at once if it is called all the same.
    BOOST_AUTO_TEST_CASE( DefaultIsOfNoUse )
    {
        PreciseDelay delay;

        BOOST_CHECK(!delay.IsAvailable());
        delay.Wake();
        BOOST_CHECK_LT(WaitTime(delay, std::chrono::seconds(2)), 1000.0);
    }

#else // POV_USE_DEFAULT_PRECISE_DELAY

#ifdef _WIN32

    // Windows can wait exactly from Windows 10 version 1803 (build 17134) on. A class that
    // said "not available" there would pass every test below by leaving it out.
    BOOST_AUTO_TEST_CASE( AvailableWhereWindowsCanDoIt )
    {
        PreciseDelay delay;
        unsigned long build = WindowsBuildNumber();

        BOOST_TEST_MESSAGE("Windows build " << build << ", PreciseDelay available: " << delay.IsAvailable());
        BOOST_CHECK_MESSAGE(delay.IsAvailable() || (build < 17134),
                            "PreciseDelay is not available on Windows build " << build);
    }

#endif // _WIN32

    BOOST_AUTO_TEST_CASE( WaitLastsTheTimeAskedFor )
    {
        PreciseDelay delay;
        if (!CanBeTested(delay))
            return;

        // 5 ms is less than a third of the 15.6 ms between two steps of the Windows clock, at
        // which an ordinary timed wait ends: the middle one of such waits would be about three
        // times too long. Once in a while Windows lets even exact waits end late for a moment
        // (seen once in some hundred runs), so waits that take too long are tried again for some
        // seconds. Ordinary waits take too long every time.
        std::vector<double> times;
        const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        do
        {
            if (!times.empty())
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            times.clear();
            for (int i = 0; i < 21; i++)
                times.push_back(WaitTime(delay, std::chrono::milliseconds(5)));
            std::sort(times.begin(), times.end());
            BOOST_TEST_MESSAGE("21 waits of 5 ms: shortest " << times.front() << " ms, middle " << times[10]
                               << " ms, longest " << times.back() << " ms");
            BOOST_CHECK_GE(times.front(), 4.5);
        }
        while ((times[10] >= 10.0) && (std::chrono::steady_clock::now() < end));
        BOOST_CHECK_LT(times[10], 10.0);

        double longer = WaitTime(delay, std::chrono::milliseconds(50));
        BOOST_CHECK_GE(longer, 49.5);
        BOOST_CHECK_LT(longer, 1000.0);
    }

    BOOST_AUTO_TEST_CASE( NoTimeIsNoWait )
    {
        PreciseDelay delay;
        if (!CanBeTested(delay))
            return;

        BOOST_CHECK_LT(WaitTime(delay, std::chrono::nanoseconds(0)), 100.0);
        BOOST_CHECK_LT(WaitTime(delay, std::chrono::seconds(-1)), 100.0);
    }

    BOOST_AUTO_TEST_CASE( WakeBeforeAWaitEndsThatWaitOnly )
    {
        PreciseDelay delay;
        if (!CanBeTested(delay))
            return;

        // nothing is lost between a caller's last look at its own state and the start of its wait
        delay.Wake();
        BOOST_CHECK_LT(WaitTime(delay, std::chrono::seconds(5)), 1000.0);

        // and the wait after that one runs its time again
        double next = WaitTime(delay, std::chrono::milliseconds(100));
        BOOST_CHECK_GE(next, 99.5);
        BOOST_CHECK_LT(next, 2000.0);
    }

    BOOST_AUTO_TEST_CASE( WakeEndsTheWaitInProgress )
    {
        PreciseDelay delay;
        if (!CanBeTested(delay))
            return;

        std::thread waker([&delay]()
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            delay.Wake();
        });
        double time = WaitTime(delay, std::chrono::seconds(5));
        waker.join();

        BOOST_CHECK_GE(time, 50.0);     // it did wait until it was woken
        BOOST_CHECK_LT(time, 2500.0);   // and did not run its five seconds
    }

#endif // POV_USE_DEFAULT_PRECISE_DELAY

BOOST_AUTO_TEST_SUITE_END()
