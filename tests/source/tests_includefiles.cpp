//******************************************************************************
///
/// @file tests/source/tests_includefiles.cpp
///
/// POV-Ray unit tests for macros of the standard include files (`distribution/include`).
///
/// The scenes get the include files from the copies that are built into the program
/// (@ref base/builtinfiles.h), so a test that fails after a change to one of the files may
/// only mean that `source/base/builtinfiles_data.cpp` has not been made again; see
/// `tools/meta-make/readme.md`.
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

#include <memory>
#include <string>
#include <vector>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"
#include "parsing.h"

#include "base/builtinfiles.h"
#include "base/fileinputoutput.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov_tests;

namespace
{

/// The standard include files, as they are built into the program.
const Files& StandardFiles()
{
    static Files files;
    if (files.empty())
    {
        for (size_t i = 0; i < pov_base::kBuiltinFileCount; ++i)
        {
            const pov_base::BuiltinFileEntry& entry = pov_base::kBuiltinFiles[i];
            if (!pov_base::IsBuiltinIncludeFile(entry))
                continue;
            std::unique_ptr<pov_base::IMemStream> stream(pov_base::OpenBuiltinFile(entry));
            std::string text(entry.size, '\0');
            BOOST_REQUIRE(stream->read(&text[0], text.size()));
            files[entry.name] = text;
        }
    }
    return files;
}

/// Adds the standard include files that a text names, and those that they name in turn.
void AddNamed(const std::string& text, Files& files)
{
    for (const Files::value_type& file : StandardFiles())
        if ((files.count(file.first) == 0) && (text.find("\"" + file.first + "\"") != std::string::npos))
        {
            files.insert(file);
            AddNamed(file.second, files);
        }
}

/// What a scene says between `[` and `]`; the include files may say something as well. The error if there is one.
std::string Said(const std::string& statements)
{
    Files files;
    AddNamed(statements, files);
    const std::string all = Debug(statements, files);
    const std::string::size_type begin = all.find('['), end = all.rfind(']');
    if ((all.compare(0, 6, "error:") == 0) || (begin == std::string::npos) || (end == std::string::npos))
        return all;
    return all.substr(begin + 1, end - begin - 1);
}

}

BOOST_AUTO_TEST_SUITE( IncludeFiles )

    // Every file can be included by itself: it includes what it needs of the others.
    BOOST_AUTO_TEST_CASE( EachAlone )
    {
        for (const Files::value_type& file : StandardFiles())
        {
            Files needed;
            AddNamed("\"" + file.first + "\"", needed);
            // (the image size comes from the front end, which these tests don't have)
            const Outcome outcome = Parse(kVersion + "#declare image_width = 160; #declare image_height = 120;\n#include \"" + file.first + "\"\n" + kObject, needed);
            BOOST_CHECK_MESSAGE(outcome.ended && outcome.error.empty(), file.first << ": " << outcome.error);
        }
    }

    // A scene's own names are left alone where it has the one that a file needs.
    BOOST_AUTO_TEST_CASE( OwnNamesAreKept )
    {
        BOOST_CHECK_EQUAL(Said("#declare Plum = rgb .5; #declare Red = 5;\n#include \"stdcam.inc\"\n#debug concat(\"\\n[\", str(Red, 0, 0), \"]\\n\")\n"), "5");
    }

    BOOST_AUTO_TEST_CASE( Histogram )
    {
        // with and without a variable of the scene that has the name of one in the macro
        for (const std::string scene : { "", "#declare N = 4;\n" })
            BOOST_CHECK_EQUAL(Said("#include \"math.inc\"\n" + scene +
                "#declare Values = array[7] { 1, 2, 3, 4, 5, 6, 6 }\n"
                "Histogram(Values, 3)\n"
                "#debug \"\\n[\" #declare I = 0; #while (I < 3) #debug concat(str(HistogramArray[I][1], 0, 0), \" \") #declare I = I + 1; #end #debug \"]\\n\"\n"),
                "2 2 3 ");
    }

    // The mean of the gamma distribution is the product of its two parameters, that of the beta distribution A/(A+B).
    BOOST_AUTO_TEST_CASE( GammaAndBeta )
    {
        struct { std::string macro, mean; } cases[] = { { "Rand_Gamma(0.1, 5, S)", "0.5" }, { "Rand_Gamma(0.4, 2.5, S)", "1.0" }, { "Rand_Gamma(0.7, 2, S)", "1.4" }, { "Rand_Gamma(1, 2, S)", "2.0" },
                                                        { "Rand_Gamma(3, 2, S)", "6.0" }, { "Rand_Beta(0.4, 0.6, S)", "0.4" }, { "Rand_Beta(2, 3, S)", "0.4" } };
        for (const auto& c : cases)
            BOOST_TEST_CONTEXT(c.macro)
                BOOST_CHECK_EQUAL(Said("#include \"rand.inc\"\n#declare S = seed(3); #declare Sum = 0;\n"
                    "#declare I = 0; #while (I < 20000) #declare Sum = Sum + " + c.macro + "; #declare I = I + 1; #end\n"
                    "#debug concat(\"\\n[\", str(Sum/20000, 0, 1), \"]\\n\")\n"), c.mean);
    }

    BOOST_AUTO_TEST_SUITE( Shapes3 )

        // A merge has no surfaces inside: whatever way a ray goes, it enters the prism once.
        BOOST_AUTO_TEST_CASE( ConicPrismIsMerged )
        {
            for (const std::string merge : { "0", "1" })
                BOOST_CHECK_EQUAL(Said("#include \"shapes3.inc\"\n"
                    "#declare Prism = object { Round_Conic_Prism(1.5, .5, 1, 2, .2, " + merge + ") }\n"
                    "#declare Most = 0; #declare Hit = 0; #declare S = seed(1); #declare N = <0, 0, 0>;\n"
                    "#declare I = 0; #while (I < 60)\n"
                    "  #declare P = <rand(S)*1.6 - .8, -3, rand(S)*1.6 - 1.8>; #declare D = vnormalize(<rand(S) - .5, 3, rand(S) - .5>);\n"
                    "  #declare K = 0; #declare P = trace(Prism, P, D, N);\n"
                    "  #while (vlength(N) > 0) #declare K = K + 1; #declare P = trace(Prism, P + D*.0001, D, N); #end\n"
                    "  #declare Most = max(Most, K); #if (K > 0) #declare Hit = Hit + 1; #end\n"
                    "#declare I = I + 1; #end\n"
                    "#debug concat(\"\\n[\", str(Most, 0, 0), \" \", str((Hit > 30 ? 1 : 0), 0, 0), \"]\\n\")\n"),
                    "2 1");
        }

        // "Lower radius set to abs(lower radius)", and so on.
        BOOST_AUTO_TEST_CASE( NegativeRadii )
        {
            for (const std::string macro : { "Round_Conic_Torus(1.5, U, L, .2, 1)", "Round_Conic_Prism(1.5, U, L, 2, .2, 1)" })
            {
                std::string positive;
                for (const std::string radii : { "#declare U = .5; #declare L = 1;", "#declare U = .5; #declare L = -1;", "#declare U = -.5; #declare L = 1;", "#declare U = -.5; #declare L = -1;" })
                {
                    BOOST_TEST_CONTEXT(macro << " " << radii)
                    {
                        const std::string extent = Said("#include \"shapes3.inc\"\n" + radii + " #declare O = object { " + macro + " }\n"
                            "#debug concat(\"\\n[\", vstr(3, min_extent(O), \",\", 0, 2), \" \", vstr(3, max_extent(O), \",\", 0, 2), \"]\\n\")\n");
                        if (positive.empty())
                            positive = extent;
                        BOOST_CHECK_EQUAL(extent, positive);
                        BOOST_CHECK(extent.compare(0, 3, "-1.") == 0);
                    }
                }
            }
        }

        // Which quarters of an object around the y axis are left: +x+z, -x+z, -x-z, +x-z.
        BOOST_AUTO_TEST_CASE( Segments )
        {
            const std::string quarters = "#macro Quarters(O) #debug concat(\"\\n[\", str(inside(O, <.5, .1, .5>), 0, 0), str(inside(O, <-.5, .1, .5>), 0, 0), "
                                         "str(inside(O, <-.5, .1, -.5>), 0, 0), str(inside(O, <.5, .1, -.5>), 0, 0), \"]\\n\") #end\n";
            struct { std::string angle, left; } cases[] = {
                { "0", "0000" }, { "90", "0001" }, { "180", "0011" }, { "270", "0111" }, { "359.9", "1111" }, { "360", "1111" }, { "450", "0001" }, { "720", "1111" }, { "1080", "1111" },
                { "-90", "1000" }, { "-180", "1100" }, { "-360", "1111" }, { "-720", "1111" } };
            for (const auto& c : cases)
            {
                BOOST_TEST_CONTEXT("angle " << c.angle)
                {
                    const std::string head = "#include \"shapes3.inc\"\n" + quarters;
                    BOOST_CHECK_EQUAL(Said(head + "Quarters(object { Segment_of_Object(cylinder { 0, y, 1 }, " + c.angle + ") })\n"), c.left);
                    BOOST_CHECK_EQUAL(Said(head + "Quarters(object { Segment_of_Torus(.7, .2, " + c.angle + ") })\n"), c.left);
                    if (c.angle != "0") // (here, this macro leaves the whole ring)
                        BOOST_CHECK_EQUAL(Said(head + "Quarters(object { Segment_of_CylinderRing(1, .1, 1, " + c.angle + ") })\n"), c.left);
                }
            }
        }

        // Objects that reach further to one side than to the other.
        BOOST_AUTO_TEST_CASE( SegmentsOffCentre )
        {
            struct { std::string object, angle, points, left; } cases[] = {
                { "sphere { 0, 1 scale <3, 1, 1> translate -2*x }", "180", "<-4, 0, .1>, <-4, 0, -.1>, <-2, 0, .1>, <-2, 0, -.1>, <.5, 0, -.1>", "01011" },
                { "sphere { <-3, 0, 0>, 1 }",                       "180", "<-3, 0, .1>, <-3, 0, -.1>, <-3.9, 0, -.1>, <-2.1, 0, -.1>, <3, 0, -.1>", "01110" },
                { "sphere { <3, 0, 0>, 1 }",                        "180", "<3, 0, .1>, <3, 0, -.1>, <3.9, 0, -.1>, <2.1, 0, -.1>, <-3, 0, -.1>", "01110" },
                { "sphere { <0, 0, -3>, 1 }",                       "90",  "<.1, 0, -3>, <-.1, 0, -3>, <.1, 0, -3.9>, <.1, 0, -2.1>, <.1, 0, 3>", "10110" },
                { "sphere { <0, 0, 3>, 1 }",                        "-90", "<.1, 0, 3>, <-.1, 0, 3>, <.1, 0, 3.9>, <.1, 0, 2.1>, <.1, 0, -3>", "10110" } };
            for (const auto& c : cases)
                BOOST_TEST_CONTEXT(c.object)
                    BOOST_CHECK_EQUAL(Said("#include \"shapes3.inc\"\n#declare O = object { Segment_of_Object(" + c.object + ", " + c.angle + ") }\n"
                        "#declare P = array[5] { " + c.points + " }\n"
                        "#debug \"\\n[\" #declare I = 0; #while (I < 5) #debug str(inside(O, P[I]), 0, 0) #declare I = I + 1; #end #debug \"]\\n\"\n"), c.left);
        }

    BOOST_AUTO_TEST_SUITE_END()

    // The macro leaves the scene's variables alone, also where the day in Greenwich is another one.
    BOOST_AUTO_TEST_CASE( SunPosition )
    {
        for (const std::string where : { "6, 0, 150, -33.8, 151.2", "20, 0, -75, 40, -75", "12, 0, 0, 51.5, 0" }) // Sydney in the morning, New York in the evening, London at noon
        {
            BOOST_TEST_CONTEXT(where)
            {
                const std::string said = Said("#include \"sunpos.inc\"\n#declare D = 21;\n"
                    "#declare P1 = SunPos(2026, 3, 21, " + where + ");\n#declare P2 = SunPos(2026, 3, D, " + where + ");\n#declare P3 = SunPos(2026, 3, D, " + where + ");\n"
                    "#debug concat(\"\\n[\", str(D, 0, 0), \" \", str(vlength(P2 - P1) + vlength(P3 - P1), 0, 0), \"]\\n\")\n");
                BOOST_CHECK_EQUAL(said, "21 0");
            }
        }
        // the example in the file
        BOOST_CHECK_EQUAL(Said("#include \"sunpos.inc\"\n#declare P = SunPos(2000, 6, 21, 12, 2, 0, 51.4667, 0.00);\n"
                               "#debug concat(\"\\n[\", str(Al, 0, 2), \" \", str(Az, 0, 2), \"]\\n\")\n"), "61.97 180.08");
    }

BOOST_AUTO_TEST_SUITE_END()
