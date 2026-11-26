//******************************************************************************
///
/// @file tests/source/tests.h
///
/// Common declarations for POV-Ray unit tests.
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

#ifndef POVRAY_TESTS_H
#define POVRAY_TESTS_H

#include <string>

#include <boost/test/unit_test.hpp>

#include "base/povassert.h"

namespace pov_tests
{

/// Narrow a UCS-2 string to plain characters, to compare it with a literal in a test.
/// Characters outside ASCII become `?`.
template<typename C>
std::string Narrow(const std::basic_string<C>& s)
{
    std::string result;
    result.reserve(s.size());
    for (C c : s)
        result += (c < 0x80) ? char(c) : '?';
    return result;
}

}

#endif // POVRAY_TESTS_H
