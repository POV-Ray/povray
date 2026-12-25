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

#include <iostream>
#include <sstream>
#include <string>

#include <boost/test/unit_test.hpp>

#include "base/povassert.h"

namespace pov_tests
{

/// Renders a value for a known-defect report.
template<typename T>
std::string ShowValue(const T& v)
{
    std::ostringstream s;
    s << std::boolalpha << v;
    return s.str();
}

/// Number of checks so far that failed as their known-defect mark says.
inline int& KnownDefectCount()
{
    static int count = 0;
    return count;
}

/// Concludes a check marked as a known defect; see @ref KNOWN_DEFECT.
/// Returns whether the check passed, i.e. whether the mark is out of date.
inline bool ConcludeKnownDefect(bool passed, const char *reason, const char *file, int line,
                                const char *expression, const std::string& values)
{
    if (!passed)
    {
        ++KnownDefectCount();
        std::cout << file << "(" << line << "): KNOWN: " << expression;
        if (!values.empty())
            std::cout << " [" << values << "]";
        std::cout << "\n     known defect: " << reason << std::endl;
    }
    return passed;
}

}

/// @def KNOWN_DEFECT(reason, predicate)
/// A check whose expected value comes from the documented rule, which the product does not
/// follow yet.
///
/// While the defect exists the check fails as the mark says: it is printed as `KNOWN` with
/// the reason, counted apart, and does not fail the run. Once the check passes the mark is
/// out of date, and that DOES fail the run, with a message saying the mark should be taken
/// out, so that a defect cannot be fixed, or a rule changed, without the mark being removed.
///
/// The mark covers this one check. `reason` says what is wrong, and which rule says otherwise.
///
#define KNOWN_DEFECT(reason, predicate) \
    BOOST_CHECK_MESSAGE(!pov_tests::ConcludeKnownDefect(bool(predicate), (reason), __FILE__, __LINE__, #predicate, ""), \
                        "passes, but is marked as a known defect (take the KNOWN_DEFECT mark out): " << (reason))

/// @def KNOWN_DEFECT_EQUAL(reason, left, right)
/// As @ref KNOWN_DEFECT, for a check that two values are equal; the report shows both.
///
#define KNOWN_DEFECT_EQUAL(reason, left, right) \
    BOOST_CHECK_MESSAGE(!pov_tests::KnownDefectEqual((left), (right), (reason), __FILE__, __LINE__, #left " == " #right), \
                        "passes, but is marked as a known defect (take the KNOWN_DEFECT mark out): " << (reason))

namespace pov_tests
{

/// Concludes an equality check marked as a known defect; see @ref KNOWN_DEFECT_EQUAL.
template<typename A, typename B>
bool KnownDefectEqual(const A& left, const B& right, const char *reason, const char *file, int line, const char *expression)
{
    bool passed = (left == right);
    return ConcludeKnownDefect(passed, reason, file, line, expression,
                               passed ? std::string() : ShowValue(left) + " != " + ShowValue(right));
}

/// Narrow a UCS-2 string to plain characters, to compare it with a literal in a test.
/// Characters outside ASCII become `?`.
/// Takes a string with any character traits: where the standard library has none for the UCS-2 character type,
/// the string type has traits of POV-Ray's own.
template<typename C, typename T, typename A>
std::string Narrow(const std::basic_string<C, T, A>& s)
{
    std::string result;
    result.reserve(s.size());
    for (C c : s)
        result += (c < 0x80) ? char(c) : '?';
    return result;
}

}

#endif // POVRAY_TESTS_H
