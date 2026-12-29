//******************************************************************************
///
/// @file tests/source/tests_streams.cpp
///
/// Tests for the file names that stand for the standard streams.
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

#include <cstdio>
#include <string>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"

#include "base/fileinputoutput.h"

// this must be the last file included
#include "base/povdebug.h"

namespace
{

/// An output file that shows which stream it writes to.
class Output : public pov_base::OStream
{
    public:

        Output(const std::string& name, unsigned int flags) :
            OStream(pov_base::UCS2String(name.begin(), name.end()), flags)
        {}

        FILE *Stream() const { return f; }
};

}

BOOST_AUTO_TEST_SUITE( StandardStreams )

    BOOST_AUTO_TEST_CASE( OutputNames )
    {
        // changes.txt: "Output to "stderr", such as a picture with `+Ostderr` or text with `#fopen`, went to standard output in versions
        // 3.7.1 and 3.8. It goes to standard error again, as in 3.7.0." The case of the letters does not matter.
        struct { const char *name; FILE *expected; } table[] = {
            { "stdout", stdout }, { "STDOUT", stdout }, { "StdOut", stdout },
            { "stderr", stderr }, { "STDERR", stderr }, { "StdErr", stderr },
            { "stdin", nullptr },   // nothing can be written there
        };
        for (const auto& row : table)
            for (unsigned int flags : { unsigned(pov_base::IOBase::none), unsigned(pov_base::IOBase::append) })
                BOOST_TEST_CONTEXT(row.name << (flags != 0 ? ", to append" : ""))
                {
                    Output output(row.name, flags);
                    BOOST_CHECK(output.Stream() == row.expected);
                    BOOST_CHECK_EQUAL(!output, row.expected == nullptr);
                }
    }

    BOOST_AUTO_TEST_CASE( StreamsStayOpen )
    {
        // The streams belong to the program, so an output file with such a name must not close them.
        for (FILE *stream : { stdout, stderr })
        {
            {
                Output output(stream == stdout ? "stdout" : "stderr", pov_base::IOBase::none);
            }
            BOOST_CHECK_EQUAL(std::fflush(stream), 0);
            BOOST_CHECK_EQUAL(std::ferror(stream), 0);
        }
    }

BOOST_AUTO_TEST_SUITE_END()
