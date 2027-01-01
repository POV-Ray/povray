//******************************************************************************
///
/// @file tests/source/tests_parser.cpp
///
/// Tests for the parser: scenes that are parsed as in POV-Ray, but not rendered.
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

#include <string>
#include <utility>
#include <vector>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"
#include "parsing.h"

#include <cmath>
#include <sstream>

#include "base/stringutilities.h"

#include "povms/povmscpp.h"
#include "povms/povmsid.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov_tests;

namespace
{

struct Case
{
    std::string statements, expected;
};

void CheckAll(const std::vector<Case>& cases)
{
    for (const Case& c : cases)
        BOOST_TEST_CONTEXT(c.statements)
            BOOST_CHECK_EQUAL(Debug(c.statements), c.expected);
}

/// `#debug` for a number without its fraction, for one with two digits of it, and for a vector.
const std::string kPrint =
    "#macro N(X) #debug concat(str(X, 0, 0), \" \") #end\n"
    "#macro F(X) #debug concat(str(X, 0, 2), \" \") #end\n"
    "#macro S(X) #debug concat(X, \" \") #end\n";

/// Reads values from a data file until it ends, and prints them.
std::string ReadAll(const std::string& data)
{
    return Debug(kPrint + "#fopen D \"data.txt\" read #while (defined(D)) #read (D, V) N(V) #end", { { "data.txt", data } });
}


/// What a scene prints with a file for `Include_Header`, which is read before it, or the error.
std::string WithHeader(const std::string& header, const std::string& scene)
{
    const Outcome outcome = Parse(scene, { { "header.inc", header } }, nullptr, [](POVMS_Object& options)
        { options.SetUCS2String(kPOVAttrib_IncludeHeader, pov_base::ASCIItoUCS2String("header.inc").c_str()); });
    return outcome.error + outcome.debug;
}

}

BOOST_AUTO_TEST_SUITE( Parser )

    BOOST_AUTO_TEST_CASE( TheseTestsWork )
    {
        BOOST_CHECK_EQUAL(Debug("#debug \"text\\n\""), "text");
        BOOST_CHECK_EQUAL(Debug(""), "");
        CheckError("#error \"told so\"", "told so");
        CheckError("sphere { junk }", "undeclared identifier 'junk'");
        BOOST_CHECK(Parse(kVersion + "#debug \"never ends", {}).ended);
        BOOST_CHECK_EQUAL(Debug("#include \"other.inc\"", { { "other.inc", "#debug \"from there\"" } }), "from there");
        CheckError("#include \"nowhere.inc\"", "");
    }

    BOOST_AUTO_TEST_CASE( BumpScaleOfFewerNormals )
    {
        // changes.txt: "A normal with a list pattern that was given fewer normals than the pattern takes ... crashed the parser when combined with `no_bump_scale`."
        for (const char *normal : { "checker normal { bumps 0.5 }", "hexagon normal { bumps 0.5 } normal { dents 0.5 }", "checker normal { bumps 0.5 } normal { dents 0.5 }" })
            BOOST_CHECK_EQUAL(Debug(std::string("sphere { 0, 1 normal { ") + normal + " no_bump_scale } scale 2 } #debug \"parsed\""), "parsed");
    }

    BOOST_AUTO_TEST_CASE( FopenWithoutMode )
    {
        // changes.txt: "A `#fopen` directive without `read`, `write` or `append`, followed by a directive that uses the file ... is now reported as a
        // missing access mode, at the `#fopen` directive."
        const Files files = { { "data.txt", "1, 2" } };
        for (const char *next : { "#read (D, V)", "#write (D, 1)", "#fclose D" })
            BOOST_TEST_CONTEXT(next)
                CheckError(std::string("#fopen D \"data.txt\" ") + next, "Missing 'read', 'write' or 'append' after the file name of this '#fopen' directive.", files);
        // where there is a mode, it is what the message has always said
        CheckError("#fopen D \"data.txt\" read #read (D, #read (D, V) W)", "Can't nest directives accessing the same file.", files);
    }

    BOOST_AUTO_TEST_CASE( ImageMapAtNoNumber )
    {
        // changes.txt: "An image map without interpolation could crash POV-Ray when it was looked up at a coordinate that was not a number, which a
        // user-defined function feeding a pigment function can produce."
        for (const char *more : { "", "once", "interpolate 2", "interpolate 3", "interpolate 4", "once interpolate 2" })
        {
            const std::string map = kPrint + "#declare Root = function(x) { sqrt(x) } #declare No = Root(-1);\n"
                "#declare Map = function { pigment { image_map { function 4, 3 { pigment { rgb 0.5 } } " + more + " } } }\n#macro At(X, Y) #local C = Map(X, Y, 0); F(C.gray) #end ";
            BOOST_TEST_CONTEXT(more)
                BOOST_CHECK_EQUAL(Debug(map + "At(0.5, 0.5) At(No, 0.5) At(0.5, No) At(No, No)"), "0.50 0.50 0.50 0.50");
        }
    }

    BOOST_AUTO_TEST_CASE( DeclaredText )
    {
        // The front end gives the scene's own name to the scene as text. That is taken as it is, unlike a string in the scene or one of `Declare`.
        const pov_base::UCS2String name = { 'a', '\\', 'n', 0xE9, 0x20AC, '.' };
        const Outcome outcome = Parse(kVersion + kPrint + "N(strlen(input_file_name)) #for (I, 1, strlen(input_file_name)) N(asc(substr(input_file_name, I, 1))) #end\n"
                                      "S(Plain) N(strlen(Plain))" + kObject, Files(), nullptr, [&](POVMS_Object& options)
        {
            POVMS_List declares;
            POVMS_Object text(kPOVMSType_WildCard), literal(kPOVMSType_WildCard);
            text.SetString(kPOVAttrib_Identifier, "input_file_name");
            text.SetUCS2String(kPOVAttrib_Value, name.c_str());
            declares.Append(text);
            literal.SetString(kPOVAttrib_Identifier, "Plain");
            literal.SetString(kPOVAttrib_Value, "a\\\\b");
            declares.Append(literal);
            options.Set(kPOVAttrib_Declare, declares);
        });
        BOOST_CHECK_EQUAL(outcome.error, "");
        BOOST_CHECK_EQUAL(outcome.debug.substr(0, outcome.debug.find('\n')), "6 97 92 110 233 8364 46 a\\b 3 ");

        // A value that the user gives to that name with `Declare` goes first, and is the only one: `#undef` leaves no other.
        for (const bool number : { false, true })
        {
            const Outcome own = Parse(kVersion + "#debug " + (number ? "str(input_file_name, 0, 0)" : "input_file_name") + "\n#undef input_file_name\n"
                                      "#debug concat(\" \", str(defined(input_file_name), 0, 0), \"\\n\")\n" + kObject, Files(), nullptr, [&](POVMS_Object& options)
            {
                POVMS_List declares;
                POVMS_Object users(kPOVMSType_WildCard), text(kPOVMSType_WildCard);
                users.SetString(kPOVAttrib_Identifier, "input_file_name");
                if (number)
                    users.SetFloat(kPOVAttrib_Value, 3.0f);
                else
                    users.SetString(kPOVAttrib_Value, "mine");
                declares.Append(users);
                text.SetString(kPOVAttrib_Identifier, "input_file_name");
                text.SetUCS2String(kPOVAttrib_Value, name.c_str());
                declares.Append(text);
                options.Set(kPOVAttrib_Declare, declares);
            });
            BOOST_CHECK_EQUAL(own.error + own.debug.substr(0, own.debug.find('\n')), number ? "3 0" : "mine 0");
        }
    }

    BOOST_AUTO_TEST_CASE( HeaderFile )
    {
        const std::string header = kVersion + "#debug \"header\\n\"\n", object = "sphere { 0, 1 }\n";
        BOOST_CHECK_EQUAL(WithHeader(header, "#debug \"scene\\n\"" + object), "header\nscene\n");
        // changes.txt: "With an empty scene file and the whole scene in the `Include_Header` file, the header's first word lost characters ... and the parse failed."
        for (const char *scene : { "", " ", "\n", "// nothing" })
            BOOST_CHECK_EQUAL(WithHeader(header + object, scene), "header\n");
    }

    BOOST_AUTO_TEST_CASE( Utf8Signature )
    {
        // changes.txt: "An include file or `Include_Header` file saved as UTF-8 with a signature (byte order mark) could not be read ... The signature is now
        // skipped, as it was already in the scene file; unlike the scene file's, it does not switch the scene's strings to UTF-8."
        const std::string signature = "\xEF\xBB\xBF", object = "sphere { 0, 1 }\n";
        BOOST_CHECK_EQUAL(Debug("#include \"other.inc\"", { { "other.inc", signature + "#debug \"from there\"" } }), "from there");
        BOOST_CHECK_EQUAL(WithHeader(signature + kVersion + "#debug \"header\\n\"\n", signature + "#debug \"scene\\n\"" + object), "header\nscene\n");
        BOOST_CHECK_EQUAL(WithHeader(signature + kVersion + "#debug \"header\\n\"\n" + object, signature), "header\n");

        // a letter of two bytes is one character in a scene of UTF-8, and else two that are not known
        const std::string length = kPrint + "N(strlen(\"\xC3\xA9\"))";
        BOOST_CHECK_EQUAL(Debug(length, Files(), signature + kVersion), "1");
        BOOST_CHECK_EQUAL(Debug("#include \"other.inc\"\n" + length, { { "other.inc", signature } }), "2");
    }

    BOOST_AUTO_TEST_CASE( CameraAngleWithoutEnd )
    {
        // changes.txt: "A camera `angle`, `up`, `right`, `look_at` or `focal_point` is now always used as given. ... e.g. `angle 1/0` (a division by zero gives
        // that value after a warning) ... For a perspective or orthographic camera, such an `angle` now fails with ..."
        for (const char *camera : { "camera { angle 1/0 }", "camera { orthographic angle 1/0 }", "camera { location -5*z angle 180 look_at 0 }" })
            BOOST_TEST_CONTEXT(camera)
                CheckError(camera, "Viewing angle has to be smaller than 180 degrees.");
        BOOST_CHECK_EQUAL(Debug("camera { location -5*z angle 179 look_at 0 } #debug \"parsed\""), "parsed");
    }

    BOOST_AUTO_TEST_CASE( HighestOrderOfPolynomials )
    {
        // changes.txt: "A `poly` or `polynomial` of order 35, the highest order accepted, read past the end of an internal table of binomial coefficients ..."
        // Each of these is a plane where one coordinate is 1 (and another one where it is -1 if the power is even). The ray starts between the two: there, all terms
        // of its equation have the same sign, so that nothing is lost by rounding. From outside, that would be too much for the highest orders.
        const std::string at = kPrint + "#macro At(P, D) N(inside(P, 0*x)) N(inside(P, 1.5*D)) F(vdot(trace(P, 0.2*D, D), D)) #end\n";
        for (const char *order : { "2", "3", "7", "34", "35" })
            for (int axis = 0; axis < 3; ++axis)
                for (const std::string& power : { std::string(order), std::string("2") })
                {
                    const std::string term = (axis == 0) ? power + ",0,0" : (axis == 1) ? "0," + power + ",0" : "0,0," + power;
                    BOOST_TEST_CONTEXT("order " << order << ", term xyz(" << term << ")")
                        BOOST_CHECK_EQUAL(Debug(at + "At(polynomial { " + order + ", xyz(" + term + "): 1, xyz(0,0,0): -1 }, " + "xyz"[axis] + ")"), "1 0 1.00");
                }
    }

    BOOST_AUTO_TEST_CASE( ExponentsOfPolynomials )
    {
        // changes.txt: "An exponent that is negative or greater than the order is now a parse error. One that is not an integer is still rounded down, now with a
        // warning."
        const std::string begin = "polynomial { 3, xyz(", end = "): 1, xyz(0,0,0): -0.5 }";
        for (const char *term : { "-1,1,0", "1,-1,0", "0,1,-1", "-1,-1,-1", "-0.5,1,0", "4,0,0", "0,4,0", "0,0,4", "5,-1,-1", "1e10,0,0", "-1e10,0,0", "4294967295,1,0" })
            BOOST_TEST_CONTEXT(term)
                CheckError(begin + term + end, "Exponent of polynom is out of range");
        CheckError(begin + "2,2,0" + end, ""); // each is in range, but not their sum

        const auto parse = [&](const char *term)
        {
            return Parse(kVersion + kPrint + "#declare P = " + begin + term + end + " N(inside(P, 0.4*x)) N(inside(P, 0.6*x)) N(inside(P, 0.8*x))" + kObject);
        };
        const struct { const char *term, *inside; bool warns; } table[] = {
            { "1,0,0", "1 0 0 ", false }, { "2,0,0", "1 1 0 ", false }, { "3,0,0", "1 1 0 ", false },
            { "1.7,0,0", "1 0 0 ", true }, { "2.5,0,0", "1 1 0 ", true },
        };
        for (const auto& row : table)
            BOOST_TEST_CONTEXT(row.term)
            {
                const Outcome outcome = parse(row.term);
                BOOST_CHECK_EQUAL(outcome.error, "");
                BOOST_CHECK_EQUAL(outcome.debug.substr(0, outcome.debug.find('\n')), row.inside);
                BOOST_CHECK_EQUAL(outcome.warnings.find("rounding down fractional value") != std::string::npos, row.warns);
            }
    }

    BOOST_AUTO_TEST_CASE( PolynomialsLinearAlongTheRay )
    {
        // changes.txt: "A `cubic`, `quartic`, `poly` or `polynomial` could not be seen along a direction in which its equation is linear ..."
        const std::string hit = kPrint + "#macro Hit(P, From, D) #local Normal = <0,0,0>; #local H = trace(P, From, D, Normal); F(H.x) F(H.y) F(H.z) N(vlength(Normal)) #end\n";
        const std::string surface = hit + "#declare Heights = polynomial { 3, xyz(0,0,1): 1, xyz(3,0,0): -0.3, xyz(1,2,0): 0.9 }\n"; // z = 0.3 (x^3 - 3 x y^2)
        BOOST_CHECK_EQUAL(Debug(surface + "Hit(Heights, <1, 1, -10>, z)"), "1.00 1.00 -0.60 1");
        BOOST_CHECK_EQUAL(Debug(surface + "Hit(Heights, <-1, 1, 10>, -z)"), "-1.00 1.00 0.60 1");
        BOOST_CHECK_EQUAL(Debug(surface + "Hit(Heights, <1, 1, 10>, z)"), "0.00 0.00 0.00 0"); // it is behind the start of this one
        BOOST_CHECK_EQUAL(Debug(surface + "Hit(object { Heights rotate 90*x }, <1, 10, 1>, -y)"), "1.00 0.60 1.00 1");
        for (const char *order : { "3", "4", "7", "35" })
            BOOST_TEST_CONTEXT("order " << order)
                BOOST_CHECK_EQUAL(Debug(hit + "Hit(polynomial { " + order + ", xyz(1,0,0): 1, xyz(0,0,0): -1 }, <5, 2, 3>, -x)"), "1.00 2.00 3.00 1");
    }

    BOOST_AUTO_TEST_SUITE( Expressions )

        // The manual, "Float Functions". changes.txt: "`int`, `div` and the bitwise functions now give correct results beyond 2^31. `div` and
        // `mod` warn about a division by zero."

        BOOST_AUTO_TEST_CASE( LargeIntegers )
        {
            struct { const char *expression, *expected; } table[] = {
                // these worked before
                { "int(2.7)", "2" }, { "int(-2.7)", "-2" }, { "div(7, 2)", "3" }, { "div(-7, 2)", "-3" }, { "mod(7, 4)", "3" },
                { "bitwise_and(12, 10)", "8" }, { "bitwise_or(12, 10)", "14" }, { "bitwise_xor(12, 10)", "6" },
                { "bitwise_and(-1, 255)", "255" }, { "bitwise_or(-2, 1)", "-1" }, { "bitwise_xor(-1, 0)", "-1" },
                { "bitwise_and(7.9, 3.9)", "3" }, { "bitwise_and(255, 15, 6)", "6" }, { "bitwise_or(1, 2, 4)", "7" }, { "bitwise_xor(1, 3, 7)", "5" },
                { "bitwise_and(2147483647, 2147483647)", "2147483647" }, { "bitwise_or(-2147483648, 0)", "-2147483648" },
                // these did not
                { "int(3000000000)", "3000000000" }, { "int(-3000000000.7)", "-3000000000" }, { "div(10000000000, 3)", "3333333333" },
                { "bitwise_and(4294967295, 255)", "255" }, { "bitwise_or(2147483648, 1)", "2147483649" }, { "bitwise_xor(4294967296, 1)", "4294967297" },
                { "bitwise_and(1099511627776, 1099511627777)", "1099511627776" }, { "bitwise_or(4294967296, 1, 2)", "4294967299" },
                { "bitwise_xor(9007199254740991, 1)", "9007199254740990" }, { "bitwise_and(-4294967296, 8589934592)", "8589934592" },
            };
            std::string statements = kPrint, expected;
            for (const auto& row : table)
            {
                statements += "#debug concat(\"" + std::string(row.expression) + "=\", str(" + row.expression + ", 0, 0), \"\\n\")\n";
                expected += (expected.empty() ? "" : "\n") + std::string(row.expression) + "=" + row.expected;
            }
            std::string read = Parse(kVersion + statements + kObject).debug;
            while (!read.empty() && (read.back() == '\n'))
                read.pop_back();
            BOOST_CHECK_EQUAL(read, expected);
        }

        BOOST_AUTO_TEST_CASE( LimitsOfBitwiseFunctions )
        {
            // The operands are 64-bit integers. The lowest one, -2^63, has no bit but the highest; the next number below or above is 1,024 or more away.
            CheckAll({
                { kPrint + "N(bitwise_and(-9223372036854775808, 1024)) N(bitwise_or(-9223372036854775808, 0)) N(bitwise_xor(-9223372036854775808, 1024))",
                  "0 -9223372036854775808 -9223372036854774784" },
                // these worked before
                { kPrint + "N(bitwise_and(9223372036854774784, 1024)) N(bitwise_or(-9223372036854774784, 0))", "1024 -9223372036854774784" },
                // what is too large is limited
                { kPrint + "N(bitwise_or(1e30, 0)) N(bitwise_or(-1e30, 0)) N(bitwise_and(-1e30, 1024))", "9223372036854774784 -9223372036854775808 0" },
            });
        }

        BOOST_AUTO_TEST_CASE( InFunctions )
        {
            CheckAll({
                { kPrint + "#declare Fn = function(x) { int(x) } N(Fn(2.7)) N(Fn(-2.7)) N(Fn(3000000000.5)) N(Fn(-3000000000.5))", "2 -2 3000000000 -3000000000" },
                { kPrint + "#declare Fn = function(x, y) { div(x, y) } N(Fn(7, 2)) N(Fn(-7, 2)) N(Fn(10000000000, 3))", "3 -3 3333333333" },
            });
        }

        BOOST_AUTO_TEST_CASE( DivisionByZero )
        {
            for (const char *expression : { "div(1, 0)", "mod(1, 0)", "1/0" })
            {
                const Outcome outcome = Parse(kVersion + "#declare X = " + expression + ";" + kObject);
                BOOST_TEST_CONTEXT(expression)
                {
                    BOOST_CHECK_EQUAL(outcome.error, "");
                    BOOST_CHECK_MESSAGE(outcome.warnings.find("ivide by zero") != std::string::npos, outcome.warnings);
                }
            }
            BOOST_CHECK_EQUAL(Parse(kVersion + "#declare X = div(1, 2) + mod(1, 2);" + kObject).warnings.find("ivide by zero"), std::string::npos);
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Functions )

        BOOST_AUTO_TEST_CASE( Constants )
        {
            // Constants in a function are worked out beforehand. That must not change its value: with parameters in their place it has to be the same.
            const auto compare = [](const std::vector<std::string>& functions)
            {
                std::string statements;
                for (const std::string& function : functions)
                {
                    std::string general;
                    for (char c : function)
                        general += (c == '2') ? 'a' : (c == '3') ? 'b' : (c == '5') ? 'c' : c;
                    statements += "#undef F #undef G #declare F = function(x) { " + function + " } #declare G = function(x, a, b, c) { " + general + " } "
                                  "#if (abs(F(10) - G(10, 2, 3, 5)) > 1e-9) #debug concat(\"" + function + " is \", str(F(10), 0, 4), \", not \", str(G(10, 2, 3, 5), 0, 4), \"; \") #end\n";
                }
                BOOST_CHECK_EQUAL(Debug("#declare F = 0; #declare G = 0;\n" + statements), "");
            };
            BOOST_CHECK_EQUAL(Debug(kPrint + "#declare Fn = function(x) { x - 2*2 + 2 } N(Fn(10))"), "8");
            BOOST_CHECK_EQUAL(Debug(kPrint + "#declare Fn = function { (1+2)/2*2 } N(Fn(0,0,0))"), "3");
            compare({ "x-2*3+5", "x-2*3-5", "x-2/5+3", "(x+x)-2*3-5+2", "-(-(x-2*3+5))", "(2+3)/5*2", "(2+3)/5/2", "(2)/5*3*x", "2*(3*3)/5/2", "abs(x-2*3+5)*3", "pow(x-2*3+5,2)/5*2" });
            // all chains of up to four numbers with + - * /, and of three with the other operators
            std::vector<std::string> chains;
            const std::vector<std::string> numbers = { "x", "2", "3" };
            for (const std::string& a : numbers)
                for (const std::string& b : numbers)
                    for (const std::string& c : numbers)
                    {
                        for (const char *p : { "+", "-", "*", "/" })
                            for (const char *q : { "+", "-", "*", "/" })
                                for (const char *end : { "", "+2", "-2", "*2", "/2" })
                                    chains.push_back(a + p + b + q + c + end);
                        for (const char *p : { "<", "<=", ">", ">=", "=", "!=" })
                            for (const char *q : { "<", "<=", ">", ">=", "=", "!=" })
                                chains.push_back(a + p + b + q + c);
                        for (const char *p : { "&", "|" })
                            for (const char *q : { "&", "|" })
                                chains.push_back(a + p + b + q + c);
                    }
            compare(chains);
        }

        BOOST_AUTO_TEST_CASE( NestedMinusSigns )
        {
            // Each level used to take twice as long as the one inside it: with 24 levels it was 0.2 s, with 60 it would have been hundreds of years.
            for (int depth : { 1, 2, 3, 60, 190 })
                BOOST_TEST_CONTEXT(depth << " levels")
                {
                    std::string minus, end;
                    for (int i = 0; i < depth; ++i)
                    {
                        minus += "-(";
                        end += ")";
                    }
                    const std::string value = (depth % 2 == 0) ? "7" : "-7";
                    BOOST_CHECK_EQUAL(Debug(kPrint + "#declare Fn = function(x) { " + minus + "x" + end + " } N(Fn(7))"), value);
                    BOOST_CHECK_EQUAL(Debug(kPrint + "#declare Fn = function(x) { " + minus + "3 + 4" + end + " } N(Fn(1))"), value);
                }
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Interiors )

        BOOST_AUTO_TEST_CASE( Copies )
        {
            // The manual, "Interior": an interior can be declared, and used wherever one is allowed.
            // What was copied used to be the memory behind a pointer to the interior. So each one stands between two texts here, which make no sense as an interior.
            const std::string start = kPrint + "#declare L = array[60]; #declare Texts = array[60]; #for (I, 0, 59) #declare Texts[I] = \"1234567\"; "
                                      "#declare L[I] = interior { ior 1.5 fade_distance 1 fade_power 2 media { emission 1 } } #end ";
            const std::string use = " sphere { 0, 1 hollow interior { B } } ";
            CheckAll({
                { start + "#for (I, 0, 59) #declare B = L[I]; #end" + use + "N(1)", "1" },
                { start + "#declare B = L[30]; #undef L" + use + use + "N(1)", "1" },
                { start + "#declare M = L; #undef L #for (I, 0, 59) #declare B = M[I];" + use + "#end N(1)", "1" },
                { start + "#declare D = dictionary { .a: L[30] } #declare E = D; #undef D #declare B = E.a;" + use + "N(1)", "1" },
                // these worked before
                { start + "#declare B = interior { L[30] } #undef L" + use + "N(1)", "1" },
                { start + "#macro Ball(I) sphere { 0, 1 hollow interior { I } } #end Ball(L[30]) Ball(L[30]) N(1)", "1" },
            });
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Comparisons )

        BOOST_AUTO_TEST_CASE( DifferentLengths )
        {
            // The manual, "Vector Operators": they work component by component, and a number is taken for a vector of the same number everywhere.
            // (All values are those of v3.7, but for vectors that are too short on the right. v3.7 took what was in memory there, too.)
            struct { const char *expression, *expected; } table[] = {
                // these worked before
                { "(0.6 < V)", "0,0,1,0,0" }, { "(V = V)", "1,1,1,0,0" }, { "(1 = C)", "1,1,1,0,0" }, { "(1 < 2)", "1,0,0,0,0" }, { "(0.6 & V)", "1,1,1,0,0" },
                // these compared all components but the first with what happened to be in memory
                { "(V < 10)", "1,1,1,0,0" }, { "(V < 0.6)", "1,0,0,0,0" }, { "(V <= 0.6)", "1,1,0,0,0" }, { "(V = 0.6)", "0,1,0,0,0" },
                { "(V != 0.6)", "1,0,1,0,0" }, { "(V >= 0.6)", "0,1,1,0,0" }, { "(V > 0.6)", "0,0,1,0,0" }, { "(V & 0.6)", "1,1,1,0,0" }, { "(<0,1,0> | 0)", "0,1,0,0,0" },
                { "(C = 1)", "1,1,1,0,0" }, { "(C != 1)", "0,0,0,1,1" }, { "(C < 1)", "0,0,0,1,1" }, { "(C <= 1)", "1,1,1,1,1" }, { "(C > 1)", "0,0,0,0,0" },
                { "(C >= 1)", "1,1,1,0,0" }, { "(C & 1)", "1,1,1,0,0" }, { "(C | 1)", "1,1,1,1,1" }, { "color C = 1", "1,1,1,0,0" },
                // a shorter vector is filled up with zeros
                { "(<0.6,1> < <0,1,0.6>)", "0,0,1,0,0" }, { "(<0,1,0.6> < <0.6,1>)", "1,0,0,0,0" }, { "(<0,1,0.6> > <0.6,1>)", "0,0,1,0,0" }, { "(<0,1,0.6> & <0.6,1>)", "0,1,0,0,0" },
                { "(<0,1,0.6> = <0,1>)", "1,1,0,0,0" }, { "(C = <1,1,0>)", "1,1,0,1,1" },
            };
            std::string statements = "#declare V = <0.2,0.6,0.9>; #declare C = rgbft <1,1,1,0,0>;\n", expected;
            for (const auto& row : table)
            {
                // (Other values are read in between, so that not always the same is left over in memory.)
                statements += "#declare R = C * 0; #declare Other = <7,-8,9,-10,11> * <2,3,4,5,6> + 1; #declare R = " + std::string(row.expression) + "; #debug concat(\"" + row.expression
                              + ": \", vstr(5, R, \",\", 0, 0), \"\\n\")\n";
                expected += (expected.empty() ? "" : "\n") + std::string(row.expression) + ": " + row.expected;
            }
            std::string read = Parse(kVersion + statements + kObject).debug;
            while (!read.empty() && (read.back() == '\n'))
                read.pop_back();
            BOOST_CHECK_EQUAL(read, expected);
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Splines )

        // The manual, "Splines": an entry is a value and a vector. changes.txt: "A spline entry with fewer components than the entry before it no
        // longer keeps the other components of that entry." As everywhere in the language, a number stands for a vector with that number in every
        // component.

        BOOST_AUTO_TEST_CASE( Components )
        {
            const std::string v = " #macro V(T) F(Sp(T).x) F(Sp(T).y) F(Sp(T).z) #end ";
            CheckAll({
                // these worked before
                { kPrint + "#declare Sp = spline { linear_spline 0, <1,2,3>, 1, <4,5,6> };" + v + "V(0) V(1) V(0.5)", "1.00 2.00 3.00 4.00 5.00 6.00 2.50 3.50 4.50" },
                { kPrint + "#declare Sp = spline { 0, <1,2,3>, 1, <4,5,6> };" + v + "V(-1) V(2)", "1.00 2.00 3.00 4.00 5.00 6.00" },
                { kPrint + "#declare Sp = spline { linear_spline 1, <4,5,6>, 0, <1,2,3> };" + v + "V(0) V(1)", "1.00 2.00 3.00 4.00 5.00 6.00" },
                { kPrint + "#declare Sp = spline { linear_spline 0, <1,2>, 1, <3,4> }; F(Sp(0).u) F(Sp(0).v) F(Sp(1).u) F(Sp(1).v)", "1.00 2.00 3.00 4.00" },
                // these did not
                { kPrint + "#declare Sp = spline { linear_spline 0, <1,2,3>, 1, 0 };" + v + "V(0) V(1)", "1.00 2.00 3.00 0.00 0.00 0.00" },
                { kPrint + "#declare Sp = spline { linear_spline 0, <1,2,3>, 1, 7 };" + v + "V(1)", "7.00 7.00 7.00" },
                { kPrint + "#declare Sp = spline { linear_spline 0, 5, 1, <1,2,3> };" + v + "V(0) V(1)", "5.00 5.00 5.00 1.00 2.00 3.00" },
                { kPrint + "#declare Sp = spline { linear_spline 0, <1,2,3>, 1, <4,5> };" + v + "V(1)", "4.00 5.00 0.00" },
                { kPrint + "#declare Sp = spline { linear_spline 0, <1,2,3,4,5>, 1, <6,7,8> }; F(Sp(0).filter) F(Sp(0).transmit) F(Sp(1).filter) F(Sp(1).transmit) F(Sp(1).z)",
                  "4.00 5.00 0.00 0.00 8.00" },
                { kPrint + "#declare Sp = spline { linear_spline 0, 1, 1, 2, 2, <3,4,5> };" + v + "V(0) V(1) V(2)", "1.00 1.00 1.00 2.00 2.00 2.00 3.00 4.00 5.00" },
            });
        }

        BOOST_AUTO_TEST_CASE( Copies )
        {
            const std::string v = " #macro V(T) F(Sp(T).x) F(Sp(T).y) F(Sp(T).z) #end ";
            CheckAll({
                { kPrint + "#declare A = spline { linear_spline 0, <1,2,3>, 1, 0 }; #declare Sp = spline { A 2, 9 };" + v + "V(0) V(1) V(2)",
                  "1.00 2.00 3.00 0.00 0.00 0.00 9.00 9.00 9.00" },
            });
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Read )

        // The manual, "The #read Directive": values are separated by commas, and are numbers, vectors or strings; when the file is at its end, its
        // identifier becomes undefined.

        BOOST_AUTO_TEST_CASE( Separators )
        {
            struct { const char *name; std::string data; } table[] = {
                // these worked before
                { "commas",                                 "1,2,3,4" },
                { "commas and blanks",                      "1, 2, 3 , 4" },
                { "a comma at the end of each line but the last", "1,\n2,\n3,\n4\n" },
                { "lines that end with CR LF",              "1,\r\n2,\r\n3,\r\n4\r\n" },
                { "commas at the start of each line",       "1\n,2\n,3\n,4" },
                { "tabs",                                   "\t1,\t2,\t3,\t4\t" },
                { "remarks",                                "1, // one\n2, /* two, */ 3, // 5,\n/* 6 */ 4" },
                { "empty lines",                            "\n\n1,\n\n2, 3,\n\n\n4\n\n" },
            };
            for (const auto& row : table)
                BOOST_TEST_CONTEXT(row.name)
                    BOOST_CHECK_EQUAL(ReadAll(row.data), "1 2 3 4");
        }

        BOOST_AUTO_TEST_CASE( CommaAtTheEnd )
        {
            // Pins current behaviour, no documented rule: after a comma another value is expected, so the end of the file is noticed only by the next
            // `#read`, which leaves the variable as it is.
            for (const char *data : { "1,2,3,4,", "1,\n2,\n3,\n4,\n" })
                BOOST_TEST_CONTEXT(data)
                    BOOST_CHECK_EQUAL(ReadAll(data), "1 2 3 4 4");
        }

        BOOST_AUTO_TEST_CASE( OtherThingsInBetween )
        {
            // Pins current behaviour, no documented rule: whatever single word or sign stands behind a value is skipped. Data files with semicolons
            // or units have been read in this way since long ago.
            struct { const char *name; std::string data; } table[] = {
                { "semicolons",                             "1; 2; 3; 4" },
                { "a semicolon at the end of each line",    "1;\n2;\n3;\n4" },
                { "units",                                  "1 cm 2 cm 3 cm 4" },
                { "colons",                                 "1: 2: 3: 4" },
                { "strokes",                                "1 | 2 | 3 | 4" },
                { "a mixture",                              "1; 2, 3 cm 4" },
            };
            for (const auto& row : table)
                BOOST_TEST_CONTEXT(row.name)
                    BOOST_CHECK_EQUAL(ReadAll(row.data), "1 2 3 4");
            // as with a comma, something behind the last value hides the end of the file from the loop
            BOOST_CHECK_EQUAL(ReadAll("1 cm 2 cm 3 cm 4 cm\n"), "1 2 3 4 4");
            // a table with a semicolon behind each row
            BOOST_CHECK_EQUAL(Debug(kPrint + "#fopen D \"data.txt\" read #while (defined(D)) #read (D, A, B) N(A + 10 * B) #end", { { "data.txt", "1,2;\n3,4;\n5,6" } }), "21 43 65");
        }

        BOOST_AUTO_TEST_CASE( DatesRangesAndLabels )
        {
            // Pins current behaviour, no documented rule: because the word behind a value is skipped, whatever it is, dates, ranges, labels and the
            // like are read as the numbers in them. Whoever changes how files without commas are read has to leave these as they are.
            struct { const char *name, *data, *expected; } table[] = {
                { "a date",                                 "2010-08-17", "2010 8 17" },
                { "dates, a comma behind each",             "2010-08-17,\n2011-09-18,\n2012-10-19", "2010 8 17 2011 9 18 2012 10 19" },
                { "a date with blanks in it",               "2010 - 08 - 17", "2010 8 17" },
                { "a date with strokes",                    "17/08/2010", "17 8 2010" },
                { "a time",                                 "12:30:45", "12 30 45" },
                { "ranges",                                 "14-86, 9 - 71, 3-5", "14 86 9 71 3 5" },
                { "a text behind each number but the last", "17 \"name 0\"\n18 \"name 1\"\n19", "17 18 19" },
                { "signs of comparison",                    "22 < 14, 3 > 2", "22 14 3 2" },
                { "percentages",                            "10% 20% 30", "10 20 30" },
                { "factors",                                "3 x 4, 5 * 6", "3 4 5 6" },
                { "numbered lines",                         "1: 10,\n2: 20,\n3: 30", "1 10 2 20 3 30" },
                { "equal signs",                            "1 = 10, 2 = 20", "1 10 2 20" },
                { "a semicolon and a minus",                "1; -2; 3", "1 -2 3" },
                { "words of the scene language",            "1 sphere 2 box 3", "1 2 3" },
            };
            for (const auto& row : table)
                BOOST_TEST_CONTEXT(row.name)
                    BOOST_CHECK_EQUAL(ReadAll(row.data), row.expected);
        }

        BOOST_AUTO_TEST_CASE( NoSeparators )
        {
            // A number behind a blank is the next value, with or without a comma. Without one, every second value used to be lost.
            struct { const char *name; std::string data; } table[] = {
                { "blanks",                                 "1 2 3 4" },
                { "lines",                                  "1\n2\n3\n4\n" },
                { "lines that end with CR LF",              "1\r\n2\r\n3\r\n4" },
                { "tabs",                                   "1\t2\t3\t4" },
                { "both kinds",                             "1 2, 3 4" },
                { "remarks",                                "1 /* one */ 2 // two\n3\n4 // end" },
                { "rows of two, a comma in each",           "1, 2\n3, 4\n" },
                { "rows of two, a comma behind each",       "1 2,\n3 4\n" },
            };
            for (const auto& row : table)
                BOOST_TEST_CONTEXT(row.name)
                    BOOST_CHECK_EQUAL(ReadAll(row.data), "1 2 3 4");
            // a sign with a blank in front of it, and none behind it, belongs to the value that follows
            for (const char *data : { "1 -2 +3 -4", "1\n-2\n+3\n-4\n", "1 -2, +3 -4" })
                BOOST_TEST_CONTEXT(data)
                    BOOST_CHECK_EQUAL(ReadAll(data), "1 -2 3 -4");
            BOOST_CHECK_EQUAL(Debug(kPrint + "#fopen D \"data.txt\" read #while (defined(D)) #read (D, V) F(V) #end", { { "data.txt", "1 .5 -.25 1e1 -2.5E-1" } }), "1.00 0.50 -0.25 10.00 -0.25");
            BOOST_CHECK_EQUAL(Debug(kPrint + "#fopen D \"data.txt\" read #read (D, A, B, C) N(A) S(B) N(C)", { { "data.txt", "1, \"two\" 3" } }), "1 two 3");
            // a directive runs once, and the text of a macro is not mixed up with that of the file
            const std::string start = kPrint + "#macro Five() 5 #end #declare Count = 0; #fopen D \"data.txt\" read #while (defined(D)) #read (D, V) N(V) #end S(\"/\") N(Count)";
            BOOST_CHECK_EQUAL(Debug(start, { { "data.txt", "1 #declare Count = Count + 1; 2 3" } }), "1 2 3 / 1");
            BOOST_CHECK_EQUAL(Debug(start, { { "data.txt", "1, Five() 2 3" } }), "1 5 2 3 / 0");
            BOOST_CHECK_EQUAL(Debug(start, { { "data.txt", "Five() -2 3" } }), "5 -2 3 / 0");
        }

        BOOST_AUTO_TEST_CASE( ManyWithoutCommas )
        {
            // (more than fits into the buffer of the file)
            std::string data, expected;
            long sum = 0;
            for (int i = 1; i <= 30000; ++i)
            {
                const int value = ((i * 7919) % 10007) * ((i % 3 == 0) ? -1 : 1);
                sum += value * long(i % 10);
                data += std::to_string(value) + ((i % 9 == 0) ? "\n" : " ");
            }
            BOOST_CHECK_EQUAL(Debug(kPrint + "#fopen D \"data.txt\" read #declare I = 0; #declare T = 0; #while (defined(D)) #read (D, V) #declare I = I + 1; #declare T = T + V * mod(I, 10); #end N(I) N(T)",
                                    { { "data.txt", data } }), "30000 " + std::to_string(sum));
        }

        BOOST_AUTO_TEST_CASE( Signs )
        {
            // a sign behind a comma belongs to the value that follows it
            for (const char *data : { "1, -2, +3, -4", "1,-2,+3,-4", "1,\n-2,\n+3,\n-4\n" })
                BOOST_TEST_CONTEXT(data)
                    BOOST_CHECK_EQUAL(ReadAll(data), "1 -2 3 -4");
        }

        BOOST_AUTO_TEST_CASE( Many )
        {
            std::string commas;
            long sum = 0;
            for (int i = 1; i <= 1000; ++i)
            {
                const int value = (i * 7919) % 10007;
                sum += value * long(i % 10);
                commas += std::to_string(value) + ((i == 1000) ? "\n" : (i % 9 == 0) ? ",\n" : ", ");
            }
            BOOST_CHECK_EQUAL(Debug(kPrint + "#fopen D \"data.txt\" read #declare I = 0; #declare T = 0; #while (defined(D)) #read (D, V) #declare I = I + 1; #declare T = T + V * mod(I, 10); #end N(I) N(T)",
                                    { { "data.txt", commas } }), "1000 " + std::to_string(sum));
        }

        BOOST_AUTO_TEST_CASE( Kinds )
        {
            const std::string open = kPrint + "#fopen D \"data.txt\" read ";
            struct { const char *name; std::string data, statements, expected; } table[] = {
                // these worked before
                { "several at once",        "1, 2, 3", "#read (D, A, B, C) N(A) N(B) N(C)", "1 2 3" },
                { "strings",                "\"one\", \"two\"", "#read (D, A, B) S(A) S(B)", "one two" },
                { "vectors",                "<1,2,3>, <4,5,6>", "#read (D, A, B) N(A.x) N(A.z) N(B.y)", "1 3 5" },
                { "a mixture",              "1, \"two\", <3,4,5>, 6", "#read (D, A, B, C, E) N(A) S(B) N(C.y) N(E)", "1 two 4 6" },
                { "an identifier that has a value", "7, 8", "#declare A = 1; #read (D, A) N(A) #read (D, A) N(A)", "7 8" },
                { "and gets another type",  "\"seven\", <1,2,3>, 8", "#declare A = 1; #read (D, A) S(A) #read (D, A) N(A.z) #read (D, A) N(A)", "seven 3 8" },
                { "elements of an array",   "7, 8", "#declare A = array[3] { 1, 2, 3 } #read (D, A[0], A[2]) N(A[0]) N(A[1]) N(A[2])", "7 2 8" },
                { "a string for one",       "\"b\"", "#declare A = array[2] { \"x\", \"y\" } #read (D, A[1]) S(A[0]) S(A[1])", "x b" },
                { "a vector for one",       "<4,5,6>", "#declare A = array[2] { <1,1,1>, <2,2,2> } #read (D, A[1]) N(A[0].x) N(A[1].y)", "1 5" },
                { "numbers with a point or an exponent", ".5, 3., 1e1, 2.5E-1, -3e+1", "#read (D, A, B, C, E, G) F(A) F(B) F(C) F(E) F(G)", "0.50 3.00 10.00 0.25 -30.00" },
                { "a statement in between", "1, 2", "#read (D, A) #declare Z = -A + 5; #read (D, B) N(Z) N(B)", "4 2" },
                // these did not (changes.txt: "`#read` can now also read into variables that hold a 2D vector, a 4D vector or a colour, and create
                // elements of dictionaries and arrays.")
                { "2D vectors",             "<1,2>, <3,4>", "#read (D, A) N(A.v) #read (D, A) N(A.u) N(A.v)", "2 3 4" },
                { "4D vectors",             "<1,2,3,4>, <5,6,7,8>", "#read (D, A) N(A.t) #read (D, A) N(A.x) N(A.t)", "4 5 8" },
                { "colours",                "<1,2,3,4,5>, <6,7,8,9,10>", "#read (D, A) N(A.transmit) #read (D, A) N(A.red) N(A.transmit)", "5 6 10" },
                { "new elements of a dictionary", "11, 12, 13", "#declare K = dictionary; #read (D, K.A, K[\"b\"], K.A) N(K.A) N(K[\"b\"])", "13 12" },
                { "new elements of an array", "11, 12", "#declare A = array[2]; #read (D, A[0], A[1]) N(A[0]) N(A[1])", "11 12" },
                { "of one without a size",  "11, 12", "#declare A = array; #read (D, A[0], A[1]) N(A[0]) N(A[1]) N(dimension_size(A, 1))", "11 12 2" },
                { "of a mixed one",         "11, \"s\"", "#declare A = array mixed[2]; #read (D, A[0], A[1]) N(A[0]) S(A[1])", "11 s" },
            };
            for (const auto& row : table)
                BOOST_TEST_CONTEXT(row.name)
                    BOOST_CHECK_EQUAL(Debug(open + row.statements, { { "data.txt", row.data } }), row.expected);
        }

        BOOST_AUTO_TEST_CASE( End )
        {
            const std::string open = kPrint + "#fopen D \"data.txt\" read ";
            // the identifier of the file is there as long as there is something to read
            BOOST_CHECK_EQUAL(Debug(open + "N(defined(D)) #read (D, A) N(defined(D)) #read (D, B) N(defined(D))", { { "data.txt", "1, 2" } }), "1 1 0");
            BOOST_CHECK_EQUAL(Debug(open + "N(defined(D)) #read (D, A) N(defined(D)) #read (D, B) N(defined(D))", { { "data.txt", "1\n2\n" } }), "1 1 0");
            BOOST_CHECK_EQUAL(Debug(open + "#read (D, A) #fclose D N(A) N(defined(D))", { { "data.txt", "1, 2" } }), "1 0");
        }

        BOOST_AUTO_TEST_CASE( OtherTypeForAnElement )
        {
            // changes.txt: "Giving one element of an array a value of another type by `#read`, or by `#declare` in a macro that has the element as a
            // parameter, no longer makes the other elements unusable. They keep their values."
            const std::string open = kPrint + "#fopen D \"data.txt\" read ";
            BOOST_CHECK_EQUAL(Debug(open + "#declare A = array[3] { 1, 2, 3 } #read (D, A[0]) N(A[0].y) N(A[1]) N(A[2])", { { "data.txt", "<4,5,6>" } }), "5 2 3");
            BOOST_CHECK_EQUAL(Debug(open + "#declare A = array[2] { \"a\", \"b\" } #read (D, A[1]) S(A[0]) N(A[1])", { { "data.txt", "7" } }), "a 7");
            BOOST_CHECK_EQUAL(Debug(open + "#declare A = array[2] { 0, 0 } #read (D, A[0], A[1]) N(A[0].x) N(A[1].z)", { { "data.txt", "<1,2,3>, <4,5,6>" } }), "1 6");
        }

        BOOST_AUTO_TEST_CASE( Directives )
        {
            // on the release line, a data file can contain directives
            const std::string open = kPrint + "#fopen D \"data.txt\" read ";
            BOOST_CHECK_EQUAL(Debug(open + "#read (D, A) N(A) N(B)", { { "data.txt", "#declare B = 5; 7" } }), "7 5");
            // changes.txt: "A data file whose directives undefine what is being read into no longer causes a crash."
            CheckError(open + "#declare A = array[2] { 10, 20 } #read (D, A[0])", "undefines", { { "data.txt", "#undef A 5\n" } });
            CheckError(open + "#declare A = 10; #read (D, A)", "undefines", { { "data.txt", "#undef A 5\n" } });
            BOOST_CHECK_EQUAL(Debug(open + "#declare A = 1; #read (D, A) N(A)", { { "data.txt", "#declare A = \"text\"; 5\n" } }), "5");
        }

        BOOST_AUTO_TEST_CASE( DirectivesInBetween )
        {
            // The manual does not allow for more than literals, but on the release line a data file has always been read like a scene.
            const std::string start = kPrint + "#macro Five() 5 #end #declare Count = 0; #fopen G \"other.txt\" read #fopen D \"data.txt\" read ";
            const std::string loop = "#while (defined(D)) #read (D, V) N(V) #end S(\"/\") N(Count)";
            struct { const char *name; std::string data, expected; } table[] = {
                { "a macro call, commas",               "Five(), 2, 3", "5 2 3 / 0" },
                { "a macro call in the middle, commas", "1, Five(), 3", "1 5 3 / 0" },
                { "a sign behind a macro call, commas", "Five(), -2, 3", "5 -2 3 / 0" },
                { "a directive, commas",                "1, #declare Count = Count + 1; 2, 3", "1 2 3 / 1" },
                { "a directive first",                  "#declare Count = Count + 1; 1, 2, 3", "1 2 3 / 1" },
                { "`#read` from another file, commas",  "1, #read (G, Count) 2, 3", "1 2 3 / 70" },
            };
            for (const auto& row : table)
                BOOST_TEST_CONTEXT(row.name)
                    BOOST_CHECK_EQUAL(Debug(start + loop, { { "data.txt", row.data }, { "other.txt", "70, 80, 90" } }), row.expected);
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( GlobalSettings )

        BOOST_AUTO_TEST_CASE( MaxTraceLevel )
        {
            // changes.txt: "A very large `max_trace_level`" (the limit of 256 and its warning are older)
            const auto warnings = [](const std::string& scene) { return Parse(scene + kObject).warnings; };
            // in `global_settings`, and by itself as in scenes for v3.1
            for (const std::pair<std::string, std::string>& scene : { std::make_pair(kVersion + "global_settings { max_trace_level ", std::string(" }\n")),
                                                                      std::make_pair(std::string("#version 3.1;\nmax_trace_level "), std::string("\n")) })
            {
                // these worked before
                for (const char *value : { "1", "5", "256", "256.9", "0", "-3", "-2147483648", "-1e10" })
                    BOOST_CHECK_EQUAL(warnings(scene.first + value + scene.second).find("max_trace_level"), std::string::npos);
                BOOST_CHECK(warnings(scene.first + "1000" + scene.second).find("Maximum max_trace_level is 256 but 1000 was specified.") != std::string::npos);
                BOOST_CHECK(warnings(scene.first + "2147483647" + scene.second).find("Maximum max_trace_level is 256 but 2147483647 was specified.") != std::string::npos);
                // these did not: they were taken for 1, without a warning
                for (const char *value : { "2147483648", "4294967297", "1e10", "1e300" })
                    BOOST_CHECK_MESSAGE(warnings(scene.first + value + scene.second).find("Maximum max_trace_level is 256 but ") != std::string::npos, scene.first + value);
            }
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Nesting )

        // changes.txt: "Expressions or directives that are nested more than 1,000 levels deep"

        static std::string Repeat(const std::string& text, int count)
        {
            std::string all;
            for (int i = 0; i < count; ++i)
                all += text;
            return all;
        }

        /// Statements in which something is nested to a given depth, and what they print.
        struct Nested
        {
            const char *what;
            std::string (*statements)(int depth);
            std::string expected;
        };

        static const std::vector<Nested> kNested = {
            { "not",                    [](int n) { return "N(" + Repeat("!", n) + "1)"; },                                                     "1" },
            { "minus",                  [](int n) { return "N(" + Repeat("-", n) + "1)"; },                                                     "1" },
            { "conditions",             [](int n) { return "N((" + Repeat("0 ? 1 : ", n) + "7))"; },                                            "7" },
            { "brackets in a function", [](int n) { return "#declare Fn = function(x) { " + Repeat("(", n) + "x" + Repeat(")", n) + " } N(Fn(7))"; }, "7" },
            { "calls in a function",    [](int n) { return "#declare Fn = function(x) { " + Repeat("abs(", n) + "x" + Repeat(")", n) + " } N(Fn(-7))"; }, "7" },
            { "declarations",           [](int n) { return Repeat("#declare A = ", n) + Repeat("7; ", n) + "N(A)"; },                           "7" },
        };

        BOOST_AUTO_TEST_CASE( Deep )
        {
            for (const Nested& nested : kNested)
                BOOST_TEST_CONTEXT(nested.what)
                {
                    // these worked before
                    for (int depth : { 2, 100, 980 })
                        BOOST_CHECK_EQUAL(Debug(kPrint + nested.statements(depth)), nested.expected);
                    // these did not, or only with a larger stack
                    for (int depth : { 1001, 5000, 200000 })
                        CheckError(kPrint + nested.statements(depth), "Too many nested ");
                }
        }

        BOOST_AUTO_TEST_CASE( MissingValue )
        {
            // The value of a `#declare` is missing in a loop, so that each one is taken for the value of the one before.
            CheckError("#for (I, 1, 100000) #declare A = #end", "Too many nested directives. Is the value of a '#declare' missing?");
            CheckError("#for (I, 1, 100000) ##declare A = I; #end", "Too many nested ");
            CheckError("#for (I, 1, 100000) #debug #end", "Too many nested directives.");
        }

        BOOST_AUTO_TEST_CASE( Braces )
        {
            const auto brackets = [](int n) { return kPrint + "#declare A = " + Repeat("(", n) + "7" + Repeat(")", n) + "; N(A)"; };
            const auto unions = [](int n) { return Repeat("union { ", n) + "sphere { 0, 1 } sphere { 1, 1 } " + Repeat("} ", n); };
            BOOST_CHECK_EQUAL(Debug(brackets(200)), "7");
            BOOST_CHECK_EQUAL(Debug(unions(199)), "");
            for (int depth : { 201, 1000, 100000 })
            {
                CheckError(brackets(depth), "Too many nested braces, parentheses etc.");
                CheckError(unions(depth), "Too many nested braces, parentheses etc.");
            }
        }

        BOOST_AUTO_TEST_CASE( NotNested )
        {
            // what a loop repeats, a macro that calls itself, and things that are built from the one before
            CheckAll({
                { kPrint + "#declare Total = 0; #for (I, 1, 20000) #declare Total = Total + (I - (I - 1)); #end N(Total)", "20000" },
                { kPrint + "#declare Total = 0; #declare I = 0; #while (I < 3000) #if (I < 1500) #declare Total = Total + 1; #else #if (-(-I) > 0) #declare Total = Total + 2; #end #end #declare I = I + 1; #end N(Total)", "4500" },
                { kPrint + "#macro Sum(K) #if (K > 0) K + Sum(K - 1) #else 0 #end #end #for (I, 1, 50) #declare Total = (Sum(80)); #end N(Total)", "3240" },
                { "#declare P = pigment { rgb 1 } #for (I, 1, 2000) #declare P = pigment { gradient x pigment_map { [0 P] [1 rgb 0] } } #end sphere { 0, 1 pigment { P } }", "" },
                { "#declare U = sphere { 0, 1 } #for (I, 1, 2000) #declare U = union { object { U } sphere { I, 1 } } #end object { U }", "" },
            });
            BOOST_CHECK_EQUAL(Debug(kPrint + "#declare Total = 0; " + Repeat("#declare Total = Total + 1;\n", 5000) + "N(Total)"), "5000");
            BOOST_CHECK_EQUAL(Debug(kPrint + "N(0" + Repeat(" + (1)", 5000) + ")"), "5000");
        }

    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Turbulence )

        // changes.txt: "`marble` and `wood` patterns with `turbulence` look as in v3.7 again."

        BOOST_AUTO_TEST_CASE( AsInVersion37 )
        {
            // what v3.7.0 gives at three points
            struct Row { const char *pattern; double values[3]; };
            const Row patterns[] = {
                { "marble turbulence 0.5",                                                          { 0.363576, 0.375790, 0.000047 } },
                { "marble turbulence <0.3,0.6,0.9> octaves 3 lambda 1.7 omega 0.7",                 { 0.654313, 0.601793, 0.381357 } },
                { "marble turbulence 0.5 scale 0.4 rotate 30*y translate <1,2,3>",                  { 0.837744, 0.074756, 0.628477 } },
                { "marble turbulence 0.3 warp { turbulence 0.5 }",                                  { 0.821893, 0.856312, 0.265885 } },
                { "wood turbulence 0.3",                                                            { 0.482914, 0.346232, 0.816717 } },
                { "wood turbulence <0.1,0.4,0.2> octaves 4 lambda 2.5 omega 0.6 scale 0.7",         { 0.103753, 0.406283, 0.812685 } },
                // these never were different
                { "marble",                                                                         { 0.600000, 0.599900, 0.800060 } },
                { "marble octaves 3",                                                               { 0.600000, 0.599900, 0.800060 } },
                { "marble warp { turbulence 0.5 }",                                                 { 0.590695, 0.578230, 0.957726 } },
                { "wood",                                                                           { 0.476845, 0.058157, 0.378380 } },
                { "wood warp { turbulence 0.3 }",                                                   { 0.564588, 0.049000, 0.526399 } },
                { "agate",                                                                          { 0.317194, 0.533615, 0.614597 } },
                { "agate agate_turb 0.7 turbulence 0.5",                                            { 0.850305, 0.789871, 0.069792 } },
                { "spiral1 3 turbulence 0.4",                                                       { 0.088951, 0.608203, 0.248594 } },
                { "spiral2 3 turbulence 0.4",                                                       { 0.634803, 0.691655, 0.353283 } },
                { "bozo turbulence 0.5",                                                            { 0.426713, 0.575813, 0.750629 } },
                { "onion turbulence 0.5",                                                           { 0.823848, 0.145413, 0.246521 } },
            };
            // a pigment can get its turbulence before it gets its pattern
            const std::string declared =
                "#declare Grey = color_map { [0 rgb 0] [1 rgb 1] }\n"
                "#declare Marble = pigment { marble turbulence 0.5 color_map { Grey } }\n"
                "#declare Wood = pigment { wood turbulence 0.3 color_map { Grey } }\n"
                "#declare Bozo = pigment { bozo turbulence 0.5 color_map { Grey } }\n"
                "#declare Plain = pigment { rgb 0.3 turbulence 0.5 }\n";
            const Row pigments[] = {
                { "Marble",                                                                         { 0.363576, 0.375790, 0.000047 } },
                { "Marble marble color_map { Grey }",                                               { 0.363576, 0.375790, 0.000047 } },
                { "Marble turbulence 0.2",                                                          { 0.985431, 0.990376, 0.719937 } },
                { "Bozo marble color_map { Grey }",                                                 { 0.363576, 0.375790, 0.000047 } },
                { "Bozo wood color_map { Grey }",                                                   { 0.024207, 0.817398, 0.044885 } },
                { "Marble wood color_map { Grey }",                                                 { 0.024207, 0.817398, 0.044885 } },
                { "Plain marble color_map { Grey }",                                                { 0.363576, 0.375790, 0.000047 } },
                { "average pigment_map { [1 Marble] [2 Wood] }",                                    { 0.443135, 0.356084, 0.544494 } },
                { "marble turbulence 0.5 pigment_map { [0 Wood] [1 bozo color_map { Grey }] }",     { 0.467783, 0.441922, 0.816711 } },
                { "bozo turbulence 0.5 pigment_map { [0 Marble] [1 gradient y color_map { Grey }] }", { 0.512146, 0.325821, 0.136004 } },
                { "pigment_pattern { Marble } turbulence 0.5 color_map { Grey }",                   { 0.430284, 0.479340, 0.251687 } },
                // a pattern that does not use the turbulence itself must be moved by it, also if it had another type before
                { "Marble bozo color_map { Grey }",                                                 { 0.853426, 0.848373, 0.498742 } },
                { "Wood onion color_map { Grey }",                                                  { 0.325340, 0.299404, 0.483730 } },
                { "Wood agate color_map { Grey }",                                                  { 0.187248, 0.197444, 0.250384 } },
                { "Plain bozo color_map { Grey }",                                                  { 0.426713, 0.575813, 0.750629 } },
            };
            const auto check = [](const std::string& function, const std::string& component, const double (&values)[3])
            {
                std::istringstream text(Debug(function + "#macro Say(P) #debug concat(str(F(P.x, P.y, P.z)" + component + ", 0, 6), \" \") #end\n"
                                              "Say(<0.3, 0.7, -0.4>) Say(<5.3, -2.75, 1.5>) Say(<-3.6, 1.25, 9.5>)"));
                for (double expected : values)
                {
                    double value = -1.0;
                    text >> value;
                    BOOST_CHECK_MESSAGE(std::fabs(value - expected) < 1e-5, value << " instead of " << expected);
                }
            };
            for (const Row& row : patterns)
                BOOST_TEST_CONTEXT(row.pattern)
                    check(std::string("#declare F = function { pattern { ") + row.pattern + " } }\n", "", row.values);
            for (const Row& row : pigments)
                BOOST_TEST_CONTEXT("pigment { " << row.pattern << " }")
                    check(declared + "#declare P = pigment { " + row.pattern + " }\n#declare F = function { pigment { P } }\n", ".red", row.values);
            // ... and from the default texture
            const Row last = { "wood color_map { Grey }", { 0.024207, 0.817398, 0.044885 } };
            check(declared + "#default { pigment { Marble } } #declare P = pigment { " + last.pattern + " }\n#declare F = function { pigment { P } }\n", ".red", last.values);
        }
    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Maps )

        BOOST_AUTO_TEST_CASE( Declared )
        {
            // changes.txt: "A declared `density_map` can be used in a `density_map` statement."
            const std::string maps =
                "#declare Density = density_map { [0 rgb 0] [1 rgb 1] }\n"
                "#declare Pigment = pigment_map { [0 rgb 0] [1 rgb 1] }\n"
                "#declare Normal = normal_map { [0 bumps 1] [1 dents 1] }\n"
                "#declare Slope = slope_map { [0 <0, 1>] [1 <1, 1>] }\n"
                "#declare Texture = texture_map { [0 pigment { rgb 0 }] [1 pigment { rgb 1 }] }\n";
            const std::string density = maps + "sphere { 0, 1 hollow interior { media { density { gradient y density_map { ";
            BOOST_CHECK_EQUAL(Debug(density + "Density } } } } } #debug \"parsed\""), "parsed");
            BOOST_CHECK_EQUAL(Debug(density + "Density } scale 2 } density { spherical density_map { Density } } } } } #debug \"parsed\""), "parsed");

            // each of them in a place of its own, and in those of the others
            const struct { const char *name, *before, *after; } places[] = {
                { "Density", "sphere { 0, 1 hollow interior { media { density { gradient y density_map { ", " } } } } }" },
                { "Pigment", "sphere { 0, 1 pigment { gradient y pigment_map { ",                            " } } }" },
                { "Normal",  "sphere { 0, 1 normal { gradient y normal_map { ",                              " } } }" },
                { "Slope",   "sphere { 0, 1 normal { gradient y slope_map { ",                               " } } }" },
                { "Texture", "sphere { 0, 1 texture { gradient y texture_map { ",                            " } } }" },
            };
            for (const auto& place : places)
                for (const auto& map : places)
                {
                    const std::string object = std::string(place.before) + map.name + place.after;
                    BOOST_TEST_CONTEXT(object)
                        if (place.name == map.name)
                            BOOST_CHECK_EQUAL(Debug(maps + object + " #debug \"parsed\""), "parsed");
                        else
                            CheckError(maps + object, "Wrong identifier type");
                }
        }
    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Meshes )

        // changes.txt: "Negative counts in `mesh2` and `mesh_camera` are now errors."

        /// A mesh of a single triangle, with the number of entries in each of its lists.
        static std::string Mesh2(const char *normals, const char *uvs, const char *textures, const char *faces, const char *uvIndices, const char *normalIndices)
        {
            return "#declare M = mesh2 { vertex_vectors { 3, <0,0,0>, <1,0,0>, <0,1,0> } normal_vectors { " + std::string(normals) + " } uv_vectors { " + uvs +
                   " } texture_list { " + textures + " } face_indices { " + faces + " } uv_indices { " + uvIndices + " } normal_indices { " + normalIndices + " } } object { M }";
        }

        static const char *const kOneNormal = "1, <0,0,1>", *const kOneUv = "1, <0,0>", *const kOneTexture = "1, texture { pigment { rgb 1 } }",
                                *const kOneFace = "1, <0,1,2>", *const kOneIndex = "1, <0,0,0>";

        BOOST_AUTO_TEST_CASE( CountsInMesh2 )
        {
            // these worked before
            for (const std::string& mesh : { Mesh2(kOneNormal, kOneUv, kOneTexture, kOneFace, kOneIndex, kOneIndex), Mesh2(kOneNormal, kOneUv, kOneTexture, "1, <0,1,2>, 0", kOneIndex, kOneIndex),
                                             Mesh2(kOneNormal, kOneUv, "0", kOneFace, kOneIndex, kOneIndex), Mesh2(kOneNormal, "0", kOneTexture, kOneFace, kOneIndex, kOneIndex),
                                             Mesh2("2, <0,0,1>, <0,1,0>", "2, <0,0>, <1,1>", "0", "2, <0,1,2>, <0,2,1>", "2, <0,1,0>, <1,1,1>", "2, <0,1,0>, <1,1,1>"),
                                             Mesh2("2, <0,0,1>, <0,1,0>", kOneUv, "0", "2, <0,1,2>, <0,2,1>", "2, <0,0,0>, <0,0,0>", kOneIndex) })
                BOOST_TEST_CONTEXT(mesh)
                    BOOST_CHECK_EQUAL(Debug(mesh), "");

            for (const char *count : { "-1", "-3", "-2147483647" })
                BOOST_TEST_CONTEXT("count " << count)
                {
                    const std::string one = count, normal = one + ", <0,0,1>", uv = one + ", <0,0>", texture = one + ", texture { pigment { rgb 1 } }", face = one + ", <0,1,2>", index = one + ", <0,0,0>";
                    CheckError(Mesh2(normal.c_str(), kOneUv, kOneTexture, kOneFace, kOneIndex, kOneIndex), "normal vectors in mesh2 may not be negative");
                    CheckError(Mesh2(kOneNormal, uv.c_str(), kOneTexture, kOneFace, kOneIndex, kOneIndex), "uv vectors in mesh2 may not be negative");
                    CheckError(Mesh2(kOneNormal, kOneUv, texture.c_str(), kOneFace, kOneIndex, kOneIndex), "textures in mesh2 may not be negative");
                    CheckError(Mesh2(kOneNormal, kOneUv, kOneTexture, face.c_str(), kOneIndex, kOneIndex), "No triangles");
                    CheckError(Mesh2(kOneNormal, kOneUv, kOneTexture, kOneFace, index.c_str(), kOneIndex), "uv indices must equal number of faces");
                    CheckError(Mesh2(kOneNormal, kOneUv, kOneTexture, kOneFace, kOneIndex, index.c_str()), "normal indices may not be negative");
                }
            // the old errors
            CheckError(Mesh2(kOneNormal, kOneUv, kOneTexture, "0", kOneIndex, kOneIndex), "No triangles");
            CheckError(Mesh2(kOneNormal, kOneUv, kOneTexture, kOneFace, kOneIndex, "2, <0,0,0>, <0,0,0>"), "more than the number of faces");
            CheckError(Mesh2(kOneNormal, kOneUv, kOneTexture, kOneFace, kOneIndex, "1, <0,1,0>"), "out of range");
        }

        BOOST_AUTO_TEST_CASE( CountsInMeshCamera )
        {
            const std::string mesh = Mesh2(kOneNormal, kOneUv, kOneTexture, kOneFace, kOneIndex, kOneIndex);
            const auto camera = [&](const char *numbers) { return mesh + " camera { mesh_camera { " + numbers + " mesh { M } } location <0,0,-1> }"; };
            // these worked before
            for (const char *numbers : { "1 0", "1 1", "3 1", "1 2", "1 3", "1 0 5" })
                BOOST_TEST_CONTEXT(numbers)
                    BOOST_CHECK_EQUAL(Debug(camera(numbers)), "");
            CheckError(camera("0 0"), "Rays per pixel may not be 0");
            CheckError(camera("2 0"), "number of meshes");
            CheckError(camera("2 2"), "must be 1");
            CheckError(camera("1 4"), "Unrecognized distribution method");
            // these did not
            CheckError(camera("-1 0"), "Rays per pixel may not be negative");
            CheckError(camera("-3 1"), "Rays per pixel may not be negative");
            CheckError(camera("1 (-1)"), "Unrecognized distribution method"); // (`1 -1` would be one number)
            CheckError(camera("1 (-4294967295)"), "Unrecognized distribution method");
        }

        BOOST_AUTO_TEST_CASE( LargeNumbersInMeshCamera )
        {
            // changes.txt: "Numbers of 2^32 or more for the rays per pixel or the distribution method of a `mesh_camera` are now errors."
            const std::string mesh = Mesh2(kOneNormal, kOneUv, kOneTexture, kOneFace, kOneIndex, kOneIndex);
            const auto camera = [&](const char *numbers) { return mesh + " camera { mesh_camera { " + numbers + " mesh { M } } location <0,0,-1> }"; };
            // these worked before
            for (const char *numbers : { "1.9 0.9", "1 3.9", "4294967295 1", "4294967295.9 1" })
                BOOST_TEST_CONTEXT(numbers)
                    BOOST_CHECK_EQUAL(Debug(camera(numbers)), "");
            CheckError(camera("0.9 0"), "Rays per pixel may not be 0");
            // these did not
            for (const char *rays : { "4294967296", "4294967297", "1e20", "1e300" })
                BOOST_TEST_CONTEXT(rays)
                    CheckError(camera((std::string(rays) + " 1").c_str()), "Rays per pixel may not be more than 4294967295");
            for (const char *method : { "4294967296", "4294967297", "1e20", "1e300" })
                BOOST_TEST_CONTEXT(method)
                    CheckError(camera((std::string("1 ") + method).c_str()), "Unrecognized distribution method");
        }

        BOOST_AUTO_TEST_CASE( InsideAfterTransformation )
        {
            // changes.txt: "The `inside_vector` of a mesh now goes with the mesh when it is transformed." The first transformation turns the
            // vector z of the scene to <1, 1, 0> in the cube, along the diagonals of two of its faces, and has no rounding.
            const std::string cube =
                "#macro Face(A, B, C, D) triangle { A, B, C } triangle { A, C, D } #end\n"
                "#declare Cube = mesh {\n"
                "  Face(<1,-1,-1>, <1,1,-1>, <-1,1,-1>, <-1,-1,-1>) Face(<1,-1,1>, <1,1,1>, <-1,1,1>, <-1,-1,1>)\n"
                "  Face(<-1,-1,-1>, <-1,1,-1>, <-1,1,1>, <-1,-1,1>) Face(<1,-1,-1>, <1,1,-1>, <1,1,1>, <1,-1,1>)\n"
                "  Face(<-1,-1,-1>, <1,-1,-1>, <1,-1,1>, <-1,-1,1>) Face(<-1,1,-1>, <1,1,-1>, <1,1,1>, <-1,1,1>)\n"
                "  inside_vector 3*z\n"
                "}\n";
            for (const char *transformation : { "matrix <1, 0, 1, -1, 0, 1, 0, 1, 0, 0, 0, 0>", "rotate 90*y", "rotate <10, 20, 30> translate <1, 2, 3>", "scale <5, 1, 0.2>", "scale <-1, 1, 1>",
                                                "scale 1000", "rotate -45*z rotate -90*y scale 0.01", "translate 7" })
                BOOST_TEST_CONTEXT(transformation)
                    BOOST_CHECK_EQUAL(Debug(cube + "#declare T = transform { " + transformation + " } #declare Moved = object { Cube transform { T } }\n"
                                            "#declare F = function { transform { T } } #declare Wrong = 0;\n"
                                            "#for (I, -19, 19) #local Z = I / 10 + 0.05; #local P = F(0.3, 0.3, Z);\n"
                                            "  #local In = (abs(Z) < 1 ? 1 : 0); #local Wrong = Wrong + (inside(Cube, <0.3, 0.3, Z>) != In) + (inside(Moved, P) != In);\n"
                                            "#end #debug str(Wrong, 0, 0)"), "0");
        }

        BOOST_AUTO_TEST_CASE( MeshInsideMesh )
        {
            // changes.txt: "A `mesh` can now be created while another one is being read"
            const std::string first = "triangle { <0,0,0>, <1,0,0>, <0,1,0> uv_vectors <0,0>, <1,0>, <0,1> } ", other = "mesh { triangle { <0,0,5>, <1,0,5>, <0,7,5> uv_vectors <0,0>, <1,1>, <0,1> } } ",
                              last = "smooth_triangle { <0,0,0>, <0,0,-1>, <0,1,0>, <0,0,-1>, <-2,0,0>, <-1,0,-1> uv_vectors <0,0>, <0,1>, <1,1> } triangle { <0,0,0>, <1,0,0>, <0,-3,0> } ";
            // what a mesh looks like from outside: its extent, and where four rays meet it, with the normals there
            const std::string look = "#macro V(X) #debug concat(vstr(3, X, \",\", 0, 2), \" \") #end V(min_extent(M)) V(max_extent(M)) #declare Nrm = <0,0,0>; "
                                     "#for (I, 0, 3) V(trace(M, <0.2 - mod(I, 2) * 0.6, 0.2 - div(I, 2) * 0.5, -9>, z, Nrm)) V(Nrm) #end";
            const std::string plain = Debug("#declare M = mesh { " + first + last + "} " + look);
            BOOST_CHECK_EQUAL(plain.substr(0, 28), "-2.00,-3.00,0.00 1.00,1.00,0");

            const std::string declared = "#declare Other = " + other;
            for (const std::string& mesh : { "mesh { " + declared + first + last + "}", "mesh { " + first + declared + last + "}", "mesh { " + first + last + declared + "}",
                                             "mesh { triangle { <0,0,0>, " + declared + "<1,0,0>, <0,1,0> " + declared + "uv_vectors <0,0>, <1,0>, <0,1> } " + last + "}",
                                             "mesh { " + first + "#declare Other = mesh { triangle { <0,0,5>, <1,0,5>, <0,7,5> } " + declared + "triangle { <0,0,5>, <1,0,5>, <0,-7,5> } } " + last + "}" })
                BOOST_TEST_CONTEXT(mesh)
                    BOOST_CHECK_EQUAL(Debug("#declare M = " + mesh + " " + look), plain);

            // a macro that needs a mesh of its own to work out the triangle it makes
            BOOST_CHECK_EQUAL(Debug("#macro Part(Z) #local Probe = " + other + "#local Size = max_extent(Probe); triangle { <0,0,Z>, <Size.x,0,Z>, <0,Size.y,Z> } #end "
                                    "#declare M = mesh { #for (I, 1, 4) Part(I) #end } #debug concat(vstr(3, min_extent(M), \",\", 0, 0), \" \", vstr(3, max_extent(M), \",\", 0, 0))"),
                              "0,0,1 1,7,4");
            // a mesh in a pigment that is declared where a triangle names its texture
            BOOST_CHECK_EQUAL(Debug("#declare T = texture { pigment { rgb 1 } } #declare M = mesh { triangle { <0,0,0>, <1,0,0>, <0,1,0> texture { #declare P = pigment { object { " + other + "rgb 1, rgb 0 } } T } } " + last + "} object { M }"), "");
            // an error in the inner mesh ends the scene, and the next one is read as ever
            CheckError("#declare M = mesh { " + first + "#declare Other = mesh { triangle { <0,0,5>, <1,0,5>, <0,7,5> } junk } " + last + "}", "No matching }, undeclared identifier");
            CheckError("#declare M = mesh { " + first + declared + "junk }", "No matching }, undeclared identifier");
            CheckError("#declare M = mesh { " + first + "#declare Other = mesh { } }", "No triangles in triangle mesh");
            BOOST_CHECK_EQUAL(Debug("#declare M = mesh { " + first + last + "} " + look), plain);
        }
    BOOST_AUTO_TEST_SUITE_END()

    BOOST_AUTO_TEST_SUITE( Arrays )

        // changes.txt, the entries about arrays, dictionaries, macros and their parameters, among them the one for GitHub issue #266

        BOOST_AUTO_TEST_CASE( Sizes )
        {
            // changes.txt: "Negative array dimensions, and dimensions for more elements than can be counted, are now errors."
            CheckAll({
                // these worked before
                { kPrint + "#declare A = array[2][3]; #declare A[1][2] = 5; N(A[1][2]) N(dimensions(A)) N(dimension_size(A, 1)) N(dimension_size(A, 2))", "5 2 2 3" },
                { kPrint + "#declare A = array[2.7]; N(dimension_size(A, 1))", "2" },
                { kPrint + "#declare A = array[2.99999999999]; N(dimension_size(A, 1))", "3" }, // a rounding error does not cost an element
                { kPrint + "#declare A = array[1][1][1][1][3] { { { { { 1, 2, 3 } } } } } N(A[0][0][0][0][2])", "3" },
                { kPrint + "#declare A = array mixed[2] { 1, <1,2,3> } N(A[1].z)", "3" },
            });
            for (const char *size : { "[0]", "[0.5]", "[-1]", "[2][0]", "[0][2]", "[-1][2]",
                                      // these were accepted, or ended with another error
                                      "[-2]", "[-2][-3]", "[2][-2]", "[-2][-3][4]", "[2147483648]", "[4294967297]", "[2][4294967297]", "[1e300]", "[-1e300]" })
                BOOST_TEST_CONTEXT(size)
                {
                    CheckError("#declare A = array" + std::string(size) + ";", "Invalid dimension size for an array");
                    CheckError("#declare A = array mixed" + std::string(size) + ";", "Invalid dimension size for an array");
                }
            // 2^64 + 4 elements, 2^64 elements, and fewer, but more than there can be addresses for
            for (const char *size : { "[384773][49477][8681][5581][20]", "[65536][65536][65536][65536]", "[2147483647][2147483647]" })
                BOOST_TEST_CONTEXT(size)
                    CheckError("#declare A = array" + std::string(size) + ";", "Too many array elements");
        }

        BOOST_AUTO_TEST_CASE( Subscripts )
        {
            // changes.txt: "An array subscript of 2^31 or more is now reported as out of range, not as negative."
            CheckAll({
                // these worked before
                { kPrint + "#declare A = array[3] { 10, 20, 30 } N(A[1.9]) N(A[1.99999999999]) N(A[-0.00000000001])", "20 30 10" },
                { kPrint + "#declare A = array[2][2] { { 1, 2 }, { 3, 4 } } N(A[1][0]) N(A[0][1])", "3 2" },
            });
            for (const char *subscript : { "-1", "-0.5", "-2147483648", "-1e300" })
                BOOST_TEST_CONTEXT(subscript)
                    for (const char *array : { "array[3]", "array[3][3]", "array" })
                        CheckError("#declare A = " + std::string(array) + "; #declare A[" + subscript + "] = 1;", "Negative subscript");
            CheckError("#declare A = array[3]; #declare A[3] = 1;", "Array subscript out of range");
            CheckError("#declare A = array[3][3]; #declare A[0][3] = 1;", "Array subscript out of range");
            // these were reported as negative, or made an array without a size grow too far
            for (const char *subscript : { "2147483647", "2147483648", "4294967296", "4294967297", "1e300" })
                BOOST_TEST_CONTEXT(subscript)
                    for (const char *array : { "array[3]", "array[3][3]", "array" })
                        CheckError("#declare A = " + std::string(array) + "; #declare A[" + subscript + "] = 1;", "Array subscript out of range");
        }

        BOOST_AUTO_TEST_CASE( Growing )
        {
            CheckAll({
                { kPrint + "#declare P = array; #declare (P[0], P[1], P[2]) = (10, 20, 30); N(P[0]) N(P[1]) N(P[2]) N(dimension_size(P, 1))", "10 20 30 3" },
                { kPrint + "#declare A = array; #declare A[0] = 1; #for (I, 1, 100) #declare A[I] = A[I-1] + 1; #end N(A[0]) N(A[100]) N(dimension_size(A, 1))", "1 101 101" },
                { kPrint + "#declare L = array; #declare L[0] = 1; #macro Add(E) #declare L[dimension_size(L, 1)] = E * 2; #declare E = E + 1; #end #for (I, 1, 40) Add(L[0]) #end N(L[0]) N(L[1]) N(L[40])",
                  "41 2 80" },
            });
        }

        BOOST_AUTO_TEST_CASE( ReplacedWhileInUse )
        {
            CheckAll({
                { kPrint + "#macro M() #declare A = <1,2,3>; 7 #end #declare A = 1; #declare A = M(); N(A)", "7" },
                { kPrint + "#macro M() #declare A = \"text\"; 8 #end #declare A = 1; #declare A = M(); N(A)", "8" },
                { kPrint + "#macro M() #declare A = array[2] { 7, 8 } A[1] #end #declare A = array[2] { 1, 2 } #declare X = M(); N(X)", "8" },
                { kPrint + "#macro M() #declare K = dictionary { .k: 2 } K.k #end #declare K = dictionary { .k: 1 } #declare X = M(); N(X)", "2" },
            });
            CheckError("#declare A = array[2] { 1, 2 } #declare X = A[ #undef A 0];", "");
            CheckError("#macro M() #undef A 5 #end #declare A = array[2] { 1, 2 } #declare A[0] = M();", "");
        }

        BOOST_AUTO_TEST_CASE( OtherTypeForAnElement )
        {
            const std::string set = kPrint + "#macro Set(P, V) #declare P = V; #end ";
            CheckAll({
                // these worked before
                { set + "#declare A = array[2] { 10, 20 } Set(A[0], 11) N(A[0]) N(A[1])", "11 20" },
                { set + "#declare A = array mixed[2] { 1, 2 } Set(A[0], <1,2,3>) Set(A[1], \"text\") N(A[0].z) S(A[1])", "3 text" },
                { set + "#declare X = 5; Set(X, <4,5,6>) N(X.y)", "5" },
                { set + "#declare A = array[2] { 0, 0 } Set(A[0], <1,2,3>) Set(A[1], <4,5,6>) N(A[0].y) N(A[1].y)", "2 5" },
                // this did not
                { set + "#declare A = array[3] { 10, 20, 30 } Set(A[0], <1,2,3>) N(A[0].y) N(A[1]) N(A[2])", "2 20 30" },
            });
            CheckError("#declare A = array[2] { 1, 2 } #declare A[0] = <1,2,3>;", ""); // always was an error
        }

        BOOST_AUTO_TEST_CASE( Macros )
        {
            CheckAll({
                { kPrint + "#macro Once() #undef Once #local R = 0; #for (I, 1, 200) #local R = R + I; #end R #end #declare X = Once(); N(X) N(defined(Once))", "20100 0" },
                { kPrint + "#macro Two() #macro Two() 2 #end 1 #end #declare X = Two(); N(X) #declare X = Two(); N(X)", "1 2" },
                { kPrint + "#macro M(P) #undef X N(P) #end #declare X = 5; M(X) N(defined(X))", "5 0" },
                { kPrint + "#macro M(P) #undef A N(P) #end #declare A = array[2] { 5, 6 } M(A[1]) N(defined(A))", "6 0" },
                { kPrint + "#macro M(P) #undef A[0] #ifdef (P) N(1) #else N(0) #end #declare P = 7; #end #declare A = array[2] { 1, 2 } M(A[0]) N(A[0])", "0 7" },
            });
            CheckError("#macro M(P) #undef A[0] #debug str(P, 0, 0) #end #declare A = array[2] { 1, 2 } M(A[0])", "uninitialized array element");
        }

        BOOST_AUTO_TEST_CASE( WordsReadAhead )
        {
            // in scenes for old versions, a semicolon may be missing; the word behind the value must then not stand for the old one
            CheckAll({
                { "#version 3.1; " + kPrint + "#declare X = 1; #macro M() #declare X = X + 1 X #end #declare Y = M() N(Y)", "2" },
                { "#version 3.1; " + kPrint + "#declare A = array[2] { 1, 2 } #macro M() #declare A[1] = A[1] + 5 A[1] #end #declare Y = M() N(Y)", "7" },
            });
        }

        BOOST_AUTO_TEST_CASE( Dictionaries )
        {
            CheckAll({
                { kPrint + "#declare K = dictionary { .a: 1, .b: \"two\", .c: <3,3,3> } #declare L = K; #declare L.a = 10; N(K.a) S(K.b) N(L.a) N(L.c.x)", "1 two 10 3" },
                { kPrint + "#declare K = dictionary { .a: 1, .b: 2, .c: 3, .d: 4, .e: 5 } #declare L = K; #undef K N(L.a + L.b + L.c + L.d + L.e)", "15" },
            });
        }


        BOOST_AUTO_TEST_CASE( Keys )
        {
            // The manual, "Dictionary Identifiers": keys in square brackets can be arbitrary string expressions.
            const std::string start = kPrint + "#macro K(I) concat(\"k\", str(I, 0, 0)) #end #declare I = 1; #declare D = dictionary { [\"k1\"]: 5, .k2: 6 } ";
            CheckAll({
                // these worked before
                { start + "N(D[\"k1\"]) N(D[K(2)]) N(defined(D[\"k1\"])) N(defined(D[\"k3\"]))", "5 6 1 0" },
                { start + "#declare D[concat(\"k\", \"3\")] = 7; N(D.k3)", "7" },
                // these did not
                { start + "#ifdef (D[concat(\"k\", str(I, 0, 0))]) N(1) #else N(0) #end #ifndef (D[concat(\"k\", \"4\")]) N(1) #else N(0) #end", "1 1" },
                { start + "N(defined(D[K(1)])) N(defined(D[K(4)]))", "1 0" },
                { start + "#declare D[K(2)] = 9; #declare D[K(3)] = 7; N(D.k2) N(D.k3)", "9 7" },
                { start + "#undef D[K(2)] N(defined(D.k2)) N(defined(D.k1))", "0 1" },
                { start + "#declare D.k4 = dictionary { .a: 1 } #declare D[K(4)][concat(\"a\", \"\")] = 2; N(D.k4.a)", "2" },
            });
            BOOST_CHECK_EQUAL(Parse(kVersion + start + "#ifdef (D[concat(\"k\", \"1\")]) #end" + kObject).warnings.find("reserved keyword"), std::string::npos);
            // these ended in a crash
            const std::string unset = start + "#declare Names = array[2]; #declare Names[0] = \"k1\"; #declare Numbers = array[2]; #declare Numbers[0] = 1; ";
            for (const char *key : { "Names[1]", "concat(\"k\", str(Numbers[1], 0, 0))" })
                BOOST_TEST_CONTEXT(key)
                {
                    const std::string element = "D[" + std::string(key) + "]";
                    CheckError(unset + "N(" + element + ")", "Attempt to access uninitialized array element.");
                    CheckError(unset + "#declare " + element + " = 5;", "Attempt to access uninitialized array element.");
                    CheckError(unset + "#undef " + element, "Attempt to access uninitialized array element.");
                    CheckError(unset + "#ifdef (" + element + ") #end", "Attempt to access uninitialized array element.");
                    CheckError(unset + "N(defined(" + element + "))", "Attempt to access uninitialized array element.");
                    CheckError(unset + "#fopen File \"data.txt\" read #read (File, " + element + ")", "Attempt to access uninitialized array element.", { { "data.txt", "1, 2" } });
                }
        }

        BOOST_AUTO_TEST_CASE( TextureAtTheEnd )
        {
            // To see whether a texture has more layers, the parser has to read on behind it.
            const std::string t = "texture { pigment { rgb 1 } } ";
            CheckAll({
                // these worked before
                { kPrint + "#macro M() #local T = " + t + "; #end M() M() N(1)", "1" },
                { kPrint + "#macro M() #local P = pigment { rgb 1 } #end M() M() N(1)", "1" },
                { kPrint + "#macro M() #declare T = " + t + "#end M() M() N(defined(T))", "1" },
                { kPrint + "#macro M() #local T = " + t + t + " #local X = 5; N(X) #end M() M()", "5 5" },
                { kPrint + "#declare T = " + t + "#undef T N(defined(T))", "0" },
                // these were refused: the target of the assignment is gone, but the value was complete before
                { kPrint + "#macro M() #local T = " + t + "#end M() M() N(1)", "1" },
                { kPrint + "#macro M() #local T = " + t + t + "#end M() M() N(1)", "1" },
                { kPrint + "#macro M() #local A = array[2]; #local A[1] = " + t + "#end M() M() N(1)", "1" },
            });
            BOOST_CHECK_EQUAL(Debug(kPrint + "#include \"last.inc\" N(1)", { { "last.inc", "#local T = " + t + "\n" } }), "1");
            // the value is not complete when the target goes
            CheckError("#macro M() #local X = #end M() 5;", "went out of scope");
            CheckError("#macro M() #local T = texture { pigment { rgb 1 } #end M() }", "went out of scope");
            CheckError("#macro M() #local T = #end M() " + t, "went out of scope");
            CheckError("#declare T = " + t + "#declare T = texture { pigment { rgb 1 } #undef T }", "went out of scope");
        }

        BOOST_AUTO_TEST_CASE( LargeMacro )
        {
            // A macro that is too large to be kept in memory is read again from its file. That has to work, too, if the scene was named without
            // its extension, and if there is an include file of the same name.
            const std::string big = "#macro Big() 7 " + std::string(70000, ' ') + "#end\n#macro Small() Big() #end\n";
            const Files files = { { "scene.inc", "#error \"the wrong file\"\n" + std::string(80000, ' ') } };
            for (const char *name : { "scene.pov", "scene" })
                BOOST_TEST_CONTEXT(name)
                {
                    const Outcome outcome = Parse(kVersion + kPrint + big + "#declare A = Small(); N(A)" + kObject, files, nullptr, nullptr, name);
                    BOOST_CHECK_EQUAL(outcome.error, "");
                    BOOST_CHECK_EQUAL(outcome.debug, "7 \n");
                }
        }

        BOOST_AUTO_TEST_CASE( MissingComma )
        {
            // The parser does without a comma between two values, so it has to take the right ones.
            const std::string start = kPrint + "#macro Show(P, Q) N(P) N(Q) #end #macro ShowY(P, Q) N(P.y) N(Q.y) #end #macro Set(P, Q) #declare P = P + 10; #end #declare A = 1; #declare B = 2; ";
            for (const char *comma : { ", ", " " })
                BOOST_TEST_CONTEXT("separated by '" << comma << "'")
                {
                    const std::string c = comma;
                    CheckAll({
                        { start + "Show(1" + c + "2) Show(A" + c + "2) Show(1" + c + "B)", "1 2 1 2 1 2" },
                        { start + "#declare L = array[2] { 5, 6 } Show(L[0]" + c + "L[1])", "5 6" },
                        // without the comma, these took the second value twice
                        { start + "Show(A" + c + "B)", "1 2" },
                        { start + "Set(A" + c + "B) N(A) N(B)", "11 2" },
                        { start + "#declare V = <1,2,3>; #declare W = <4,5,6>; ShowY(V" + c + "W)", "2 5" },
                        { start + "#declare V = <1,2>; #declare W = <4,5>; ShowY(V.u*x + V.v*y" + c + "W)", "2 5" },
                        { start + "#declare V = <1,2>; #declare W = <4,5>; #macro ShowV(P, Q) N(P.v) N(Q.v) #end ShowV(V" + c + "W)", "2 5" },
                        { start + "#declare V = rgb <1,2,3>; #declare W = rgb <4,5,6>; #macro ShowG(P, Q) N(P.green) N(Q.green) #end ShowG(V" + c + "W)", "2 5" },
                        { start + "#declare Fn = function(x) { x + 1 } #declare Gn = function(x) { x + 2 } #macro Call(P, Q) N(P(10)) N(Q(10)) #end Call(Fn" + c + "Gn)", "11 12" },
                        { start + "#declare Fn = function(x) { x + 1 } #declare Gn = function(x) { x + 2 } #declare L = array[2] { Fn" + c + "Gn } N(L[0](10)) N(L[1](10))", "11 12" },
                        { start + "#declare S1 = spline { linear_spline 0, <1,1,1>, 1, <1,1,1> } #declare S2 = spline { linear_spline 0, <2,2,2>, 1, <2,2,2> } "
                                  "#declare L = array[2] { S1" + c + "S2 } N(L[0](0.5).x) N(L[1](0.5).x)", "1 2" },
                    });
                }
        }

        BOOST_AUTO_TEST_CASE( WordReadBeforeTheFirstValue )
        {
            // the same, when the word behind the value stands for something that had no value yet
            const std::string t = "texture { pigment { rgb 1 } } ";
            CheckAll({
                // these worked before
                { kPrint + "#macro M() #local T = " + t + "; T #end sphere { 0, 1 texture { M() } } N(1)", "1" },
                { kPrint + "#macro M() #local P = pigment { rgb 1 } P #end sphere { 0, 1 pigment { M() } } N(1)", "1" },
                { kPrint + "#declare T = " + t + "#macro M() #declare T = " + t + "T #end sphere { 0, 1 texture { M() } } N(1)", "1" },
                // these did not
                { kPrint + "#macro M() #local T = " + t + "T #end sphere { 0, 1 texture { M() } } sphere { 0, 1 texture { M() } } N(1)", "1" },
                { kPrint + "#macro M() #declare T = " + t + "T #end sphere { 0, 1 texture { M() } } N(1)", "1" },
                { kPrint + "#declare D = dictionary {} #macro M() #declare D.T = " + t + "D.T #end sphere { 0, 1 texture { M() } } N(1)", "1" },
                { "#version 3.1; " + kPrint + "#macro M() #local X = 5 X #end #declare Y = M() N(Y)", "5" },
            });
            CheckError("#macro M() #local T = " + t + "Unknown #end sphere { 0, 1 texture { M() } }", "undeclared identifier");
        }

        BOOST_AUTO_TEST_CASE( CopyOfADictionary )
        {
            const std::string print = "N(D.a) N(E.a) N(E2.a)";
            CheckAll({
                { kPrint + "#declare D = dictionary { .a: 1, .b: 2 } #declare E = D; #declare E2 = E; " + print, "1 1 1" },
                // a key that is given twice has the last value, in a copy as well
                { kPrint + "#declare D = dictionary { .a: 1, .a: 2 } #declare E = D; #declare E2 = E; " + print, "2 2 2" },
                { kPrint + "#declare D = dictionary { .a: 1, .a: 2, .a: 3 } #declare E = D; #declare E2 = E; " + print, "3 3 3" },
            });
        }

        BOOST_AUTO_TEST_CASE( LoopOverAParameter )
        {
            // The loop variable can be a parameter of the macro, whatever stands for that in the call.
            const std::string start = kPrint + "#macro Loop(I) #for (I, 0, 2) N(I) #end S(\"/\") #end #declare V = 7; #declare T = \"text\"; ";
            CheckAll({
                // these worked before
                { start + "Loop(7) Loop(V + 0) N(V)", "0 1 2 / 0 1 2 / 7" },
                { kPrint + "#macro Loop(P) #local I = P; #for (I, 0, 2) N(I) #end #end #declare V = 7; Loop(V) N(V)", "0 1 2 7" },
                // these ended with an error after the first round
                { start + "Loop(V)", "0 1 2 /" },
                { start + "Loop(V) Loop(V) #declare V = 5; Loop(V)", "0 1 2 / 0 1 2 / 0 1 2 /" },
                { start + "#macro Outer(P) Loop(P) #end Outer(V)", "0 1 2 /" },
                { start + "Loop(T)", "0 1 2 /" },
                { kPrint + "#macro Loop(I) #for (I, 2, 0, -1) N(I) #end #end #declare V = 7; Loop(V)", "2 1 0" },
                // an element of an array; the others keep their values
                { start + "#declare A = array[3] { 10, 20, 30 } Loop(A[1]) N(A[0]) N(A[2])", "0 1 2 / 10 30" },
                { start + "#declare A = array[3] { \"a\", \"b\", \"c\" } Loop(A[1]) S(A[0]) S(A[2])", "0 1 2 / a c" },
            });
            CheckError(kPrint + "#macro Loop(I) #for (I, 0, 2) N(I) #declare I = \"text\"; #end #end #declare V = 7; Loop(V)", "#for loop variable must remain defined and numerical during loop.");
            CheckError(kPrint + "#macro Loop(I) #for (I, 0, 2) N(I) #undef I #end #end #declare V = 7; Loop(V)", "#for loop variable must remain defined");
        }

        BOOST_AUTO_TEST_CASE( DirectivesInArguments )
        {
            // A directive between the arguments can undefine or replace what an argument in front of it refers to.
            const std::string ball = kPrint + "#declare O = sphere { 0, 1 } #declare M = <0,0,0>; ";
            CheckAll({
                // these worked before
                { ball + "#declare P = trace(O, <0,0,-5>, z, M); N(P.z) N(M.z) N(inside(O, <0,0,0>)) N(inside(O, <0,0,2>))", "-1 -1 1 0" },
                { ball + "#declare P = trace(O, <0,0,-5> #declare X = 5; , z); N(P.z) N(X)", "-1 5" },
                { kPrint + "#declare A = array[2][3]; N(dimension_size(A, 1)) N(dimension_size(A, 2)) N(dimension_size(A, 2 #declare X = 5;)) N(X)", "2 3 3 5" },
                { kPrint + "#for (I, 0, 2 #declare X = 5;) N(I) #end N(X)", "0 1 2 5" },
                { kPrint + "#for (I, 1, I + 2) N(I) #end", "1 2 3" },
                // these read freed memory
                { kPrint + "#declare A = array[2][3]; N(dimension_size(A, #undef A 2))", "3" },
                { ball + "#declare P = trace(O, <0,0,-5> #undef O , z); N(P.z) N(defined(O))", "-1 0" },
                { ball + "#declare P = trace(O, #undef O <0,0,-5>, z, M); N(P.z) N(M.z)", "-1 -1" },
                { ball + "N(inside(O, #undef O <0,0,0>)) N(defined(O))", "1 0" },
                { ball + "#declare L = array[1] { O } #declare P = trace(L[0], <0,0,-5> #undef L , z); N(P.z)", "-1" },
                { ball + "#macro Local() #local B = sphere { 0, 2 } B #end #declare P = trace(Local(), <0,0,-5>, z); N(P.z) N(inside(Local(), <0,0,1.5>))", "-2 1" },
                { kPrint + "#declare A = array[2][3]; N(dimension_size(A, #declare A = array[7]; 2)) N(dimension_size(A, 1))", "3 7" },
            });
            for (const char *change : { "#declare O = box { 0, 1 }", "#declare O = 5;" })
                BOOST_TEST_CONTEXT(change)
                {
                    const std::string c = std::string(" ") + change + " ";
                    CheckError(ball + "#declare P = trace(O, <0,0,-5>" + c + ", z);", "was undefined or replaced");
                    CheckError(ball + "#declare P = trace(O," + c + "<0,0,-5>, z);", "was undefined or replaced");
                    CheckError(ball + "N(inside(O," + c + "<0,0,0>))", "was undefined or replaced");
                }
            CheckError(ball + "#declare L = array[1] { O } #declare P = trace(L[0], <0,0,-5> #undef L[0] , z);", "was undefined or replaced");
            for (const char *change : { "#undef I", "#declare I = \"text\";" })
                for (const char *loop : { "#for (I, 0, 2 %) #end", "#for (I, 0 %, 2) #end", "#for (I, % 0, 2) #end", "#for (I, 0, 2, 1 %) #end" })
                {
                    std::string text = loop;
                    text.replace(text.find('%'), 1, change);
                    BOOST_TEST_CONTEXT(text)
                        BOOST_CHECK(Parse(kVersion + text + kObject).ended);
                }
            CheckError("#for (I, 0, 2 #undef I) #end", "#for loop variable must remain defined");
        }

        BOOST_AUTO_TEST_CASE( ArrayInAList )
        {
            // An array with its values must leave the comma behind it to the list it stands in.
            const std::string start = kPrint + "#macro M(P, optional Q) N(P[1]) N(defined(Q)) #end ";
            CheckAll({
                // these worked before
                { kPrint + "#declare A = array[2] { 5, 6 } N(A[1])", "6" },
                { kPrint + "#declare A = array[2] { 5, 6 }, N(A[1])", "6" },
                { kPrint + "#declare A = array[2] { 5, 6 }; #declare B = array[1] { 7 }; N(A[1]) N(B[0])", "6 7" },
                { kPrint + "#declare A = array[2][2] { { 1, 2 }, { 3, 4 } } N(A[1][0])", "3" },
                { kPrint + "#declare A = array[2][2] { { 1, 2 } { 3, 4 } } N(A[1][0])", "3" },
                { kPrint + "#declare A = array[2][2] { { 1, 2, }, { 3, 4, }, } N(A[1][0])", "3" },
                { kPrint + "#declare A = array[2] { array[2] { 1, 2 }, array[1] { 3 } } N(A[0][1]) N(A[1][0])", "2 3" },
                { kPrint + "#declare D = dictionary { .a: array[2] { 1, 2 }, .b: 3 } N(D.a[1]) N(D.b)", "2 3" },
                { start + "M(array[2] { 5, 6 }, 7)", "6 1" },
                { kPrint + "#declare (Q, A) = (3, array[2] { 1, 2 }); N(A[1]) N(Q)", "2 3" },
                // these were refused
                { kPrint + "#declare (A, Q) = (array[2] { 1, 2 }, 3); N(A[1]) N(Q)", "2 3" },
                { start + "M(array[2] { 5, 6 }, )", "6 0" },
            });
        }
    BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
