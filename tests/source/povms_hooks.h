//******************************************************************************
///
/// @file tests/source/povms_hooks.h
///
/// What a test can set in the stand-ins for the platform hooks of the POVMS message system.
///
/// The message queues in `povms_hooks.cpp` belong to a program with a single thread, which plays
/// both the thread that asks and the one that answers. What the other thread does while the first
/// one waits, and how much time goes by, is up to the test. So a test of a long wait takes no time.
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

#ifndef POVRAY_TESTS_POVMS_HOOKS_H
#define POVRAY_TESTS_POVMS_HOOKS_H

#include <functional>

namespace pov_tests
{

/// The clock that POVMS measures its waiting times by, in seconds. Only the tests move it.
extern long long gPovmsClock;

/// Called each time a context looks for a message in its queue, before the look: does what other
/// threads do in that time, and moves the clock. It is not called again for a queue that is looked
/// into during the call. Where none is set, each look at an empty queue takes a second.
extern std::function<void()> gPovmsMeanwhile;

}
// end of namespace pov_tests

#endif // POVRAY_TESTS_POVMS_HOOKS_H
