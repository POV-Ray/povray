//******************************************************************************
///
/// @file tests/source/tests_changing.cpp
///
/// Tests for arrays, dictionaries, macros and their parameters that change while a statement uses them.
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
#include <vector>

// configbase.h must always be the first POV file included; tests.h must follow suite.
#include "base/configbase.h"
#include "tests.h"
#include "parsing.h"

// this must be the last file included
#include "base/povdebug.h"

using namespace pov_tests;

namespace
{

const char *const kError = nullptr;

struct SceneCase
{
    const char *name;
    const char *expected;   ///< what the scene prints with `#debug`, or `kError` if it has to end with an error, whichever it is
    const char *text;
    Files files;
};

/// Every scene has to come to an end by itself, with what it is to print or with an error, and not by a crash.
void CheckScenes(const std::vector<SceneCase>& scenes)
{
    for (const SceneCase& scene : scenes)
        BOOST_TEST_CONTEXT(scene.name << ":\n" << scene.text)
        {
            const std::string result = Debug(scene.text, scene.files);
            if (scene.expected == kError)
                BOOST_CHECK_MESSAGE(result.compare(0, 6, "error:") == 0, "expected an error, got \"" << result << "\"");
            else
                BOOST_CHECK_EQUAL(result, scene.expected);
        }
}

}

// changes.txt, the entries about arrays, dictionaries, macros and their parameters, among them the one for GitHub issue #266: "undefining or
// replacing an array, a dictionary, a macro or what a macro parameter refers to, in the middle of a statement or a macro that uses it, no
// longer leads to crashes or senseless error messages. A macro that undefines or redefines itself runs to its end. Where a value is needed
// that is gone, there is now an error which says so".

BOOST_AUTO_TEST_SUITE( ChangedWhileInUse )

    BOOST_AUTO_TEST_CASE( Assignments )
    {
        // What is being assigned to is undefined or replaced while its new value is read.
        CheckScenes({
                // these worked before
                { "undefined in subscript", kError,
R"pov(#declare A = array[3] {1,2,3}
#declare X = A[ #undef A 1 ];)pov" },
                { "inner replaced", kError,
R"pov(#declare N = array[2] { array[2] {1,2}, array[2] {3,4} }
#declare N[0][ #declare N[0] = array[2] {8,9} 1 ] = 5;)pov" },
                { "outer undefined in inner subscript", kError,
R"pov(#declare N = array[2] { array[2] {1,2}, array[2] {3,4} }
#declare X = N[0][ #undef N 1 ];)pov" },
                { "dictionary undefined in index", kError,
R"pov(#declare D = dictionary { .a: 1 }
#declare X = D[concat("a" #undef D , "")];)pov" },
                { "type change in value", kError,
R"pov(#declare A = array[3] {1,2,3}
#declare A[0] = #declare A[0] = "s"; 5;)pov" },
                { "mixed type change in value", "5 x",
R"pov(#declare A = array mixed[2] {1,"x"}
#declare A[0] = #declare A[0] = <1,2,3>; 5;
#debug concat(str(A[0],0,0), " ", A[1], " "))pov" },
                { "scalar type change", "5",
R"pov(#declare X = 1;
#declare X = #declare X = "str" 5;
#debug concat(str(X,0,0), " "))pov" },
                { "scalar undefined", kError,
R"pov(#declare X = 1;
#declare X = #undef X 5;)pov" },
                { "tuple same", "2",
R"pov(#declare A = array[3] {1,2,3}
#declare (A[0], A[0]) = (1, 2);
#debug concat(str(A[0],0,0), " "))pov" },
                { "tuple new array", "12",
R"pov(#declare A = array[2];
#declare (A[0], A[1]) = (1, 2);
#debug concat(str(A[0]*10+A[1],0,0), " "))pov" },
                { "tuple dictionary", "3 4",
R"pov(#declare D = dictionary;
#declare (D.kx, D["ky"]) = (3, 4);
#debug concat(str(D.kx,0,0), " ")
#debug concat(str(D.ky,0,0), " "))pov" },
                { "tuple dictionary undefined", kError,
R"pov(#declare D = dictionary;
#declare (D.kx, D["ky"]) = (3, #undef D 4);)pov" },
                { "array style", "1 2",
R"pov(#declare P1 = "a";
#declare {P1, Q1} = array[2] {1,2}
#debug concat(str(P1,0,0), " ")
#debug concat(str(Q1,0,0), " "))pov" },
                { "vector style", "1 2 3",
R"pov(#declare P1 = "a"; #declare Q1 = <1,2,3>;
#declare <P1, Q1, R1> = <1,2,3>;
#debug concat(str(P1,0,0), " ")
#debug concat(str(Q1,0,0), " ")
#debug concat(str(R1,0,0), " "))pov" },
                { "vector style array", "7 8",
R"pov(#declare A = array[3] {1,2,3}
#declare <A[0], A[2]> = <7,8>;
#debug concat(str(A[0],0,0), " ")
#debug concat(str(A[2],0,0), " "))pov" },
                { "self copy", "2",
R"pov(#declare A = array[3] {1,2,3}
#declare A = A;
#debug concat(str(A[1],0,0), " "))pov" },
                { "self into itself", "1 2 1",
R"pov(#declare A = array mixed[2] {1,2}
#declare A[0] = A;
#debug concat(str(A[0][0],0,0), " ")
#debug concat(str(A[1],0,0), " ")
#debug concat(str(A[0][0],0,0), " "))pov" },
                { "element of itself", "3",
R"pov(#declare A = array[2] { array[2] {1,2}, array[2] {3,4} }
#declare A = A[1];
#debug concat(str(A[0],0,0), " "))pov" },
                { "dictionary into itself", "5 5",
R"pov(#declare D = dictionary { .kx: 5 }
#declare D.self = D;
#debug concat(str(D.self.kx,0,0), " ")
#debug concat(str(D.kx,0,0), " "))pov" },
                { "dictionary element replaces dictionary", "7",
R"pov(#declare D = dictionary { .kx: dictionary { .ky: 7 } }
#declare D = D.kx;
#debug concat(str(D.ky,0,0), " "))pov" },
                { "dictionary undefined in value", kError,
R"pov(#declare D = dictionary { .kx: 1 }
#declare D.kx = #undef D 5;)pov" },
                { "dictionary element undefined in value", kError,
R"pov(#declare D = dictionary { .kx: 1 }
#declare D.kx = #undef D.kx 5;)pov" },
                { "dictionary new element undefined dictionary", kError,
R"pov(#declare D = dictionary;
#declare D.kx = #undef D 5;)pov" },
                { "array in dictionary", "9 2",
R"pov(#declare D = dictionary { .a: array[2] {1,2} }
#declare D.a[0] = 9;
#debug concat(str(D.a[0],0,0), " ")
#debug concat(str(D.a[1],0,0), " "))pov" },
                { "dictionary in array", "9 2",
R"pov(#declare A = array[2] { dictionary { .kx: 1 }, dictionary { .kx: 2 } }
#declare A[0].kx = 9;
#debug concat(str(A[0].kx,0,0), " ")
#debug concat(str(A[1].kx,0,0), " "))pov" },
                { "dictionary in array undefined", kError,
R"pov(#declare A = array[2] { dictionary { .kx: 1 }, dictionary { .kx: 2 } }
#declare A[0].kx = #undef A 9;)pov" },
                { "undefined elements", "0 1 3",
R"pov(#declare A = array[3] {1,2,3}
#undef A[0]
#ifdef (A[0]) #debug "1 " #else #debug "0 " #end
#ifdef (A[1]) #debug "1 " #end
#declare A[0] = 3;
#debug concat(str(A[0],0,0), " "))pov" },
                { "error in value", kError,
R"pov(#declare A = array[3] {1,2,3}
#declare A[1] = 5 + Undefined;)pov" },
                { "error after undefined", kError,
R"pov(#declare A = array[3] {1,2,3}
#declare A[1] = #undef A #error "stop")pov" },
                { "global local", "4 6",
R"pov(#declare X = 4;
#macro M() #local X = 6; #declare global.Y = local.X; #end
M()
#debug concat(str(X,0,0), " ")
#debug concat(str(Y,0,0), " "))pov" },
                { "first time inside", "3",
R"pov(#macro M() #declare X = 3; 5 #end
#declare X = M();
#debug concat(str(X,0,0), " "))pov" },
                { "empty dims", "6",
R"pov(#declare A = array[2][3];
#for (I,0,1) #for (J,0,2) #declare A[I][J] = I*3+J+1; #end #end
#debug concat(str(A[1][2],0,0), " "))pov" },
                // these did not
                { "undefined array", kError,
R"pov(#declare A = array[3] {1,2,3}
#declare A[1] = #undef A 5;)pov" },
                { "replace array", kError,
R"pov(#declare A = array[3] {1,2,3}
#declare A[1] = #declare A = array[2] {7,8} 5;)pov" },
                { "replace by macro", kError,
R"pov(#declare A = array[3] {1,2,3}
#macro M() #declare A = array[2] {7,8} 5 #end
#declare A[1] = M();)pov" },
                { "tuple undefined", kError,
R"pov(#declare A = array[3] {1,2,3}
#declare (A[0], Q) = (#undef A 1, 2);)pov" },
                { "tuple new array types", kError,
R"pov(#declare A = array[2];
#declare (A[0], A[1]) = (1, <1,2,3>);)pov" },
                { "vector style undefined", kError,
R"pov(#declare A = array[3] {1,2,3}
#declare <A[0], A[2]> = <7 #undef A ,8>;)pov" },
                { "grow while assigning", "5 3 101",
R"pov(#declare A = array;
#declare A[0] = #declare A[100] = 3; 5;
#debug concat(str(A[0],0,0), " ")
#debug concat(str(A[100],0,0), " ")
#debug concat(str(dimension_size(A,1),0,0), " "))pov" },
                { "grow mixed many", "5 49995000",
R"pov(#declare A = array mixed;
#declare A[0] = #for (I,1,9999) #declare A[I] = I; #end 5;
#declare T = 0;
#for (I,1,9999) #declare T = T + A[I]; #end
#debug concat(str(A[0],0,0), " ")
#debug concat(str(T,0,0), " "))pov" },
                { "array in dictionary undefined", kError,
R"pov(#declare D = dictionary { .a: array[2] {1,2} }
#declare D.a[0] = #undef D 9;)pov" },
        });
    }

    BOOST_AUTO_TEST_CASE( Macros )
    {
        // Macros that undefine or redefine themselves while they run, and parameters whose arguments are undefined or replaced.
        CheckScenes({
                // these worked before
                { "argument retyped", "3",
R"pov(#macro M(P1) #declare Q = "s"; #declare P1 = 3; #end
#declare Q = 7;
M(Q)
#debug concat(str(Q,0,0), " "))pov" },
                { "parameter undefined", "7",
R"pov(#macro M(P1) #undef P1 #end
#declare Q = 7;
M(Q)
#debug concat(str(Q,0,0), " "))pov" },
                { "array argument replaced", "8 7",
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #declare A = array[2] {7,8}; P1[1] #end
#declare X = M(A);
#debug concat(str(X,0,0), " ")
#debug concat(str(A[0],0,0), " "))pov" },
                { "error in arguments", kError,
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1,P2,P3) P1 #end
#declare X = M(A[0], A, Undefined);)pov" },
                { "error in arguments after undefined", kError,
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1,P2) P1 #end
#declare X = M(A[0], #undef A #error "stop");)pov" },
                { "error in body", kError,
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #undef A #undef M #error "stop" #end
#declare X = M(A[0]);)pov" },
                { "ends in value", "3",
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #declare Z = P1 #end
M(A[1]) + 1;
#debug concat(str(Z,0,0), " "))pov" },
                { "local ends in value", "5",
R"pov(#macro M() #local L = 4; #declare Z = L #end
M() + 1;
#debug concat(str(Z,0,0), " "))pov" },
                { "local array ends", "2",
R"pov(#macro M() #local L = array[2] {1,2} #declare Z = L[1] #end
M();
#debug concat(str(Z,0,0), " "))pov" },
                { "local array ends in subscript", kError,
R"pov(#macro M() #local L = array[2] {1,2} #declare Z = L[ #end
M() 1];
#debug concat(str(Z,0,0), " "))pov" },
                { "local dictionary ends in index", kError,
R"pov(#macro M() #local L = dictionary { .a: 3 } #declare Z = L[ #end
M() "a"];
#debug concat(str(Z,0,0), " "))pov" },
                { "return local array", "2",
R"pov(#macro M() #local L = array[2] {1,2}; L #end
#declare Z = M();
#debug concat(str(Z[1],0,0), " "))pov" },
                { "return local dictionary", "5",
R"pov(#macro M() #local L = dictionary { .a: 5 } L #end
#declare Z = M()
#debug concat(str(Z.a,0,0), " "))pov" },
                { "return local dictionary element", "5",
R"pov(#macro M() #local L = dictionary { .a: 5 } L.a #end
#declare Z = M();
#debug concat(str(Z,0,0), " "))pov" },
                { "optional", "0 1 0",
R"pov(#macro M(optional A1, B1) #ifdef (A1) 1 #else 0 #end #end
#debug concat(str(M(,2),0,0), " ")
#debug concat(str(M(1,2),0,0), " ")
#debug concat(str(M(Nope,2),0,0), " "))pov" },
                { "break", "3 7",
R"pov(#macro M(P1) #local I = 0; #while (1) #local I = I + 1; #if (I=3) #undef Q #break #end #end I #end
#declare Q = 7;
#declare X = M(Q);
#debug concat(str(X,0,0), " ")
#declare I = 0;
#while (1) #declare I = I + 1; #if (I=7) #break #end #end
#debug concat(str(I,0,0), " "))pov" },
                { "break leaves call", kError,
R"pov(#macro M(P1) P1 #end
#declare Q = 7;
#while (1) #declare X = M(Q #break ) #end)pov" },
                { "recursive local", "8",
R"pov(#macro G(N) #local L = #if (N>0) G(N-1)*2; #else 1; #end L #end
#declare X = G(3);
#debug concat(str(X,0,0), " "))pov" },
                { "unclosed macro call", kError,
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) P1 #end
#declare X = M(A[0])pov" },
                { "unclosed macro", kError,
R"pov(#macro M() 1)pov" },
                { "if open after undefined", kError,
R"pov(#macro M() 1 #end
#undef M
#if (1))pov" },
                { "undefined parameter list", kError,
R"pov(#macro M( #undef M A1 ) 1 #end)pov" },
                { "plus macro", "6",
R"pov(#macro M() 5 #end
#declare X = 1+M();
#debug concat(str(X,0,0), " "))pov" },
                { "parameter plus macro", "6",
R"pov(#macro M() 5 #end
#macro K(N) N+M() #end
#declare X = K(1);
#debug concat(str(X,0,0), " "))pov" },
                { "local table ends in index", kError,
R"pov(#macro M() #local L1 = 3; #declare Z = local[ #end
M() "L1"];
#debug concat(str(Z,0,0), " "))pov" },
                { "undefined parameter of element", "2",
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #undef P1 #end
M(A[1])
#debug concat(str(A[1],0,0), " "))pov" },
                { "append idiom", "5 14 1",
R"pov(#declare A = array[3] {1,2,3}
#macro App(Arr, V) #local N = dimension_size(Arr,1); #local T = array[N+1]; #for (I,0,N-1) #local T[I] = Arr[I]; #end #local T[N] = V; #declare Arr = T; #end
App(A, 13) App(A, 14)
#debug concat(str(dimension_size(A,1),0,0), " ")
#debug concat(str(A[4],0,0), " ")
#debug concat(str(A[0],0,0), " "))pov" },
                { "append in subscript", kError,
R"pov(#declare A = array[3] {1,2,3}
#macro App(Arr) #declare Arr = array[5]; 4 #end
#declare A[App(A)] = 5;)pov" },
                { "swap", "3 1",
R"pov(#declare A = array[3] {1,2,3}
#macro Swap(P1,P2) #local T = P1; #declare P1 = P2; #declare P2 = T; #end
Swap(A[0],A[2])
#debug concat(str(A[0],0,0), " ")
#debug concat(str(A[2],0,0), " "))pov" },
                { "error deep", kError,
R"pov(#declare A = array[3] {1,2,3}
#macro R(P1,N) #if (N=0) #undef A #undef R #error "stop" #else R(P1,N-1) #end #end
R(A[0],20))pov" },
                { "macro in dictionary argument", kError,
R"pov(#declare D = dictionary { .ka: 1 }
#macro M(P1,P2) P1 #end
#declare X = M(D.ka, #undef D D.ka);)pov" },
                // these did not
                { "self undefined", "5",
R"pov(#macro M() #undef M 5 #end
#declare X = M();
#debug concat(str(X,0,0), " "))pov" },
                { "self redefine", "56",
R"pov(#macro M() #macro M() 6 #end 5 #end
#declare X = M()*10;
#declare X = X + M();
#debug concat(str(X,0,0), " "))pov" },
                { "undefined at depth", "15",
R"pov(#macro R(N) #if (N=0) #undef R #local Q1 = 0; #else #local Q1 = N+R(N-1); #end Q1 #end
#declare X = R(5);
#debug concat(str(X,0,0), " "))pov" },
                { "redefine at depth", "10015",
R"pov(#macro R(N) #if (N=0) #macro R(N) 10000 #end #local Q1 = 0; #else #local Q1 = N+R(N-1); #end Q1 #end
#declare X = R(5);
#declare X = X + R(1);
#debug concat(str(X,0,0), " "))pov" },
                { "argument undefined", "7",
R"pov(#macro M(P1) #undef Q P1 #end
#declare Q = 7;
#declare X = M(Q);
#debug concat(str(X,0,0), " "))pov" },
                { "argument array undefined", "2",
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #undef A P1 #end
#declare X = M(A[1]);
#debug concat(str(X,0,0), " "))pov" },
                { "write after array undefined", "9",
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #undef A #declare P1 = 9; P1 #end
#declare X = M(A[1]);
#debug concat(str(X,0,0), " "))pov" },
                { "nested pass", "9",
R"pov(#declare A = array[3] {1,2,3}
#macro N(P2) #undef A #declare P2 = 9; P2 #end
#macro M(P1) N(P1) #end
#declare X = M(A[1]);
#debug concat(str(X,0,0), " "))pov" },
                { "dictionary element argument", "8 1",
R"pov(#declare D = dictionary { .kx: 1 }
#macro M(P1) #declare P1 = 8; #end
M(D.kx)
#debug concat(str(D.kx,0,0), " ")
#macro N(P1) #undef D P1 #end
#declare D.kx = 1;
#declare X = N(D.kx);
#debug concat(str(X,0,0), " "))pov" },
                { "dictionary element undefined", "5",
R"pov(#declare D = dictionary { .kx: 1 }
#macro N(P1) #undef D.kx #declare P1 = 5; P1 #end
#declare X = N(D.kx);
#debug concat(str(X,0,0), " "))pov" },
                { "inner array argument", "9 4",
R"pov(#declare N1 = array[2] { array[2] {1,2}, array[2] {3,4} }
#macro M(P1) #undef N1 #declare P1[0] = 9; #debug concat(str(P1[0],0,0), " ") P1[1] #end
#declare X = M(N1[1]);
#debug concat(str(X,0,0), " "))pov" },
                { "same argument twice", "7",
R"pov(#macro M(P1,P2) #undef Q P2 #end
#declare Q = 7;
#declare X = M(Q,Q);
#debug concat(str(X,0,0), " "))pov" },
                { "deep", "61",
R"pov(#declare A = array[3] {1,2,3}
#macro R(P1,N) #if (N=0) #undef A #local Q1 = P1; #else #local Q1 = R(P1,N-1)+1; #end Q1 #end
#declare X = R(A[0],60);
#debug concat(str(X,0,0), " "))pov" },
                { "shadow", "5 5",
R"pov(#declare A = array[3] {1,2,3}
#macro M() #local A = array[1] {5} A[0] #end
#declare A[0] = M();
#debug concat(str(A[0],0,0), " ")
#macro N(X) #declare X = 5; X #end
#declare X = 1;
#declare X = N(X);
#debug concat(str(X,0,0), " "))pov" },
                { "parameter is macro array grow", "5 1000",
R"pov(#declare A = array;
#declare A[0] = 1;
#macro M(P1) #for (I,1,1000) #declare A[I] = I; #end #declare P1 = 5; #end
M(A[0])
#debug concat(str(A[0],0,0), " ")
#debug concat(str(A[1000],0,0), " "))pov" },
                { "macro parameter undefined own macro", "3",
R"pov(#macro M(P1) P1 #end
#declare X = M( #undef M 3 );
#debug concat(str(X,0,0), " "))pov" },
                { "macro parameter redefines", "3 40",
R"pov(#macro M(P1) P1 #end
#declare X = M( #macro M(P1) P1*10 #end 3 );
#debug concat(str(X,0,0), " ")
#debug concat(str(M(4),0,0), " "))pov" },
                { "mutual", "21",
R"pov(#macro E1(N) #if (N=0) #undef E1 #undef O1 #local Q1 = 0; #else #local Q1 = N+O1(N-1); #end Q1 #end
#macro O1(N) #if (N=0) #local Q1 = 0; #else #local Q1 = N+E1(N-1); #end Q1 #end
#declare X = E1(6);
#debug concat(str(X,0,0), " "))pov" },
                { "undefined element parameter", "7",
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #undef A[1] #ifdef (P1) #debug "still " #end #declare P1 = 7; #end
M(A[1])
#debug concat(str(A[1],0,0), " "))pov" },
        });
    }

    BOOST_AUTO_TEST_CASE( DirectivesInCalls )
    {
        // changes.txt: "A directive can stand between the name of a macro and its brackets again." Each of these works in v3.7 as well.
        const char *const start = "#macro M() 1 #end #macro N(A) A #end #macro P(A, B) A + 10 * B #end #macro Say(V) #debug concat(str(V, 0, 0), \" \") #end ";
        const struct { const char *expected, *text; } cases[] = {
            { "1",     "#declare X = (M #if (1) () #end ); Say(X)" },
            { "1",     "#declare X = (M #if (0) #else () #end ); Say(X)" },
            { "1",     "#declare X = (M #if (1) () #else (2) #end ); Say(X)" },
            { "1",     "#declare X = (M #ifdef (M) () #end ); Say(X)" },
            { "1",     "#declare X = (M #ifndef (Nothing) () #end ); Say(X)" },
            { "1",     "#declare X = (M #switch (3) #case (3) () #break #end ); Say(X)" },
            { "1",     "#declare X = (M #for (I, 1, 1) () #end ); Say(X)" },
            { "1",     "#declare I = 0; #declare X = (M #while (I < 1) () #declare I = I + 1; #end ); Say(X)" },
            { "1",     "#declare X = (M #if (1) #if (1) () #end #end ); Say(X)" },
            { "1",     "#declare X = (M ( #if (1) ) #end ); Say(X)" },
            { "3",     "#declare X = (N #if (1) (3) #end ); Say(X)" },
            { "3",     "#declare X = (N #if (1) ( #if (1) 3) #end #end ); Say(X)" },
            { "32",    "#declare X = (P #if (1) (2, #if (1) 3) #end #end ); Say(X)" },
            { "21",    "#declare X = (P(M #if (1) (), N #if (1) (2)) #end #end ); Say(X)" },
            { "1",     "#declare X = (N(M #if (1) ()) #end ); Say(X)" },
            { "1 1",   "#macro Q() #declare X = (M #if (1) () #end ); Say(X) #end Q() Q()" },
            { "2",     "#macro Q() M #if (1) () #end + 1 #end #declare X = (Q #if (1) () #end ); Say(X)" },
            { "5",     "#macro Q() #local A = 5; A #end #declare X = (Q #if (1) () #end ); Say(X)" },
            { "1",     "sphere { 0, M #if (1) () #end } Say(1)" },
            // these worked before
            { "1",     "#declare X = M #declare Y = 2; (); Say(X)" },
            { "1",     "#declare X = M #if (1) #end (); Say(X)" },
            { "1",     "#declare X = M #while (0) #end (); Say(X)" },
        };
        for (const auto& c : cases)
            BOOST_TEST_CONTEXT(c.text)
                BOOST_CHECK_EQUAL(Debug(std::string(start) + c.text), c.expected);

        // a bracket or an `#end` that is missing, in the wrong place or too many is an error, and nothing worse
        for (const char *text : {
                 "#declare X = (M #if (1) ( #end );",
                 "#declare X = (M #if (1) () );",
                 "#if (1) #declare X = (M #end () );",
                 "#declare X = (M #if (1) () #end #end );",
                 "#macro Q() N( #end Q() 1)",
                 "#macro Q() N #if (1) ( #end #end Q() 1)",
                 "#macro Q() M #if (1) () #end #declare X = (Q() );",
                 "sphere { 0, M #if (1)",
                 "sphere { 0, M #if (0) () #end }" })
            BOOST_TEST_CONTEXT(text)
                BOOST_CHECK_EQUAL(Debug(std::string(start) + text).compare(0, 6, "error:"), 0);
    }

    BOOST_AUTO_TEST_CASE( WordsReadAhead )
    {
        // To see where a value ends, the parser reads one word more. If that word stands for something that the statement replaces, it must
        // stand for the new value. In scenes for old versions the semicolon in front of it may be missing altogether.
        CheckScenes({
                // these worked before
                { "ahead array top", "",
R"pov(#declare A = array[3] {1,2,3}
#declare A = array[2] {7,8}
sphere { A[1], 1 })pov" },
                { "ahead object", "",
R"pov(#declare A = array[2] { sphere { 0, 1 }, sphere { 1, 2 } }
#declare A = array[1] { box { 0, 1 } }
object { A[0] })pov" },
                { "ahead semicolon", "8",
R"pov(#declare A = array[3] {1,2,3}
#macro M() #declare A = array[2] {7,8}; A[1] #end
#declare X = M();
#debug concat(str(X,0,0), " "))pov" },
                { "ahead whole array", "8",
R"pov(#declare A = array[3] {1,2,3}
#macro M() #declare A = array[2] {7,8} A #end
#declare Z = M()
#debug concat(str(Z[1],0,0), " "))pov" },
                { "ahead macro name", "5",
R"pov(#macro K() 5 #end
#macro M() #declare A = array[2] {7,8} K() #end
#declare X = M();
#debug concat(str(X,0,0), " "))pov" },
                { "macro argument array", "2 3",
R"pov(#macro M(P1,P2) #debug concat(str(P1[1],0,0), " ", str(P2,0,0), " ") #end
M(array[2] {1,2}, 3))pov" },
                { "dictionary with array", "2 3",
R"pov(#declare D = dictionary { .ka: array[2] {1,2}, .kb: 3 }
#debug concat(str(D.ka[1],0,0), " ")
#debug concat(str(D.kb,0,0), " "))pov" },
                { "arrays in array", "2 3",
R"pov(#declare A = array[2] { array[2] {1,2}, array[2] {3,4} }
#debug concat(str(A[0][1],0,0), " ")
#debug concat(str(A[1][0],0,0), " "))pov" },
                { "old version float", "2",
R"pov(#version 3.1;
#declare Q = 1;
#macro M() #declare Q = 2 Q #end
#declare X = M()
#version 3.8;
#debug concat(str(X,0,0), " "))pov" },
                { "old version vector", "5",
R"pov(#version 3.1;
#declare Q = <1,2,3>;
#macro M() #declare Q = <4,5,6> Q #end
#declare X = M()
#version 3.8;
#debug concat(str(X.y,0,0), " "))pov" },
                { "old version element", "7",
R"pov(#version 3.1;
#declare A = array[3] {1,2,3}
#macro M() #declare A[1] = 7 A[1] #end
#declare X = M()
#version 3.8;
#debug concat(str(X,0,0), " "))pov" },
                // these did not
                { "ahead array", "8",
R"pov(#declare A = array[3] {1,2,3}
#macro M() #declare A = array[2] {7,8} A[1] #end
#declare X = M();
#debug concat(str(X,0,0), " "))pov" },
                { "ahead macro object", "",
R"pov(#declare A = array[2] { sphere { 0, 1 }, sphere { 1, 2 } }
#macro M() #declare A = array[1] { box { 0, 1 } } A[0] #end
object { M() })pov" },
                { "ahead string", "four",
R"pov(#declare A = array[2] { "one", "two" }
#macro M() #declare A = array[2] { "three", "four" } A[1] #end
#debug concat(M(), " "))pov" },
                { "ahead new array", "8",
R"pov(#macro M() #local L = array[2] {7,8} L[1] #end
#declare X = M();
#debug concat(str(X,0,0), " "))pov" },
                { "ahead nested", "8",
R"pov(#declare N1 = array[2] { array[2] {1,2}, array[2] {3,4} }
#macro M() #declare N1[0] = array[2] {7,8} N1[0][1] #end
#declare X = M();
#debug concat(str(X,0,0), " "))pov" },
                { "ahead function", "3",
R"pov(#declare A = array[1] { function(x) { x+1 } }
#macro M() #declare A = array[1] { function(x) { x+2 } } A[0](1) #end
#declare X = M();
#debug concat(str(X,0,0), " "))pov" },
                { "old version colour", "5",
R"pov(#version 3.1;
#declare Q = color rgb <1,2,3>
#macro M() #declare Q = color rgb <4,5,6> Q #end
#declare X = M()
#version 3.8;
#debug concat(str(X.green,0,0), " "))pov" },
                { "ahead loop", "1600",
R"pov(#declare A = array[2] {1,2}
#macro M() #declare A = array[2] {7,8} A[1] #end
#declare T = 0;
#for (I,1,200) #declare A = array[2] {1,2}; #declare T = T + M(); #end
#debug concat(str(T,0,0), " "))pov" },
        });
    }

    BOOST_AUTO_TEST_CASE( OtherTypes )
    {
        // changes.txt: "Giving one element of an array a value of another type by `#read`, or by `#declare` in a macro that has the element as a
        // parameter, no longer makes the other elements unusable. They keep their values."
        CheckScenes({
                // these worked before
                { "prefilled by macro", "1 2 3/7 8 9",
R"pov(#declare A = array[3] {0,0,0}
#macro Set(P1,V) #declare P1 = V; #end
Set(A[0],<1,2,3>) Set(A[1],<4,5,6>) Set(A[2],<7,8,9>)
#debug concat(vstr(3,A[0]," ",0,0), "/", vstr(3,A[2]," ",0,0), " "))pov" },
                { "prefilled by declare", kError,
R"pov(#declare A = array[3] {0,0,0}
#declare A[0] = <1,2,3>; #declare A[1] = <4,5,6>; #declare A[2] = <7,8,9>;
#debug concat(vstr(3,A[0]," ",0,0), "/", vstr(3,A[2]," ",0,0), " "))pov" },
                { "prefilled by read", "1 2 3/7 8 9",
R"pov(#declare A = array[3] {0,0,0}
#fopen F "o03.txt" read
#read (F, A[0], A[1], A[2])
#debug concat(vstr(3,A[0]," ",0,0), "/", vstr(3,A[2]," ",0,0), " "))pov", { { "o03.txt", R"pov(<1,2,3>, <4,5,6>, <7,8,9>
)pov" } } },
                { "prefilled string", "3",
R"pov(#declare A = array[2] {"",""}
#macro Set(P1,V) #declare P1 = V; #end
Set(A[0],1) Set(A[1],2)
#debug concat(str(A[0]+A[1],0,0), " "))pov" },
                { "unfilled by macro refused", kError,
R"pov(#declare A = array[2];
#macro Set(P1,V) #declare P1 = V; #end
Set(A[0],1)
#debug concat(str(A[0],0,0), " "))pov" },
                { "whole array by macro", "4 5 6",
R"pov(#declare A = array[3] {0,0,0}
#macro Fill(Arr) #for (I,0,2) #declare Arr[I] = I+4; #end #end
Fill(A)
#debug concat(str(A[0],0,0), " ", str(A[1],0,0), " ", str(A[2],0,0), " "))pov" },
                { "mixed inside value own element", "9",
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #declare P1 = "s"; 9 #end
#declare A[1] = M(A[1]);
#debug concat(str(A[1],0,0), " "))pov" },
                { "direct still refused", kError,
R"pov(#declare A = array[3] {1,2,3}
#declare A[1] = "s";)pov" },
                { "undefined then retyped", "s",
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #undef A[0] #declare P1 = "s"; #end
M(A[0])
#debug concat(A[0], " "))pov" },
                { "loop retype", "sss",
R"pov(#declare A = array[3] {0,0,0}
#macro Set(P1,V) #declare P1 = V; #end
#for (I,0,2) Set(A[I],"s") #end
#debug concat(A[0], A[1], A[2], " "))pov" },
                { "macro returns after undefined", "2",
R"pov(#declare A = array[3] {1,2,3}
#macro M() #local R = A[1]; #undef A R #end
#declare X = M();
#debug concat(str(X,0,0), " "))pov" },
                // these did not
                { "prefilled part only", "0",
R"pov(#declare A = array[3] {0,0,0}
#macro Set(P1,V) #declare P1 = V; #end
Set(A[0],<1,2,3>)
#debug concat(str(A[1],0,0), " "))pov" },
                { "mixed others kept", "1 2 3 0 5",
R"pov(#declare A = array[3] {0,0,0}
#macro Set(P1,V) #declare P1 = V; #end
Set(A[0],<1,2,3>)
#declare A[2] = 5;
#debug concat(vstr(3,A[0]," ",0,0), " ", str(A[1],0,0), " ", str(A[2],0,0), " "))pov" },
                { "two parameters", "s 3",
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1,P2) #declare P1 = "s"; #declare P2 = P2+1; #end
M(A[0],A[1])
#debug concat(A[0], " ", str(A[1],0,0), " "))pov" },
                { "mixed copy and grow", "s 2 7 s",
R"pov(#declare A = array {1,2}
#macro Set(P1,V) #declare P1 = V; #end
Set(A[0],"s")
#declare B1 = A;
#declare B1[5] = 7;
#debug concat(B1[0], " ", str(B1[1],0,0), " ", str(B1[5],0,0), " ", A[0], " "))pov" },
                { "two dims", "s 4",
R"pov(#declare A = array[2][2] {{1,2},{3,4}}
#macro Set(P1,V) #declare P1 = V; #end
Set(A[1][0],"s")
#debug concat(A[1][0], " ", str(A[1][1],0,0), " "))pov" },
                { "undefined element then parameter", kError,
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #undef A[1] #undef P1 #end
M(A[1])
#debug "done ")pov" },
                { "nested array replaced by number", "5 3",
R"pov(#declare N1 = array[2] { array[2] {1,2}, array[2] {3,4} }
#macro Set(P1,V) #declare P1 = V; #end
Set(N1[0],5)
#debug concat(str(N1[0],0,0), " ")
#debug concat(str(N1[1][0],0,0), " "))pov" },
                { "mixed inside value", "s 9",
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #declare P1 = "s"; 9 #end
#declare A[1] = M(A[0]);
#debug concat(A[0], " ", str(A[1],0,0), " "))pov" },
                { "parameter of parameter", "s 2",
R"pov(#declare A = array[3] {1,2,3}
#macro Set(P1,V) #declare P1 = V; #end
#macro K(P2) Set(P2,"s") #end
K(A[0])
#debug concat(A[0], " ", str(A[1],0,0), " "))pov" },
                { "holes kept", "s 0 3",
R"pov(#declare A = array[3]; #declare A[0] = 1; #declare A[2] = 3;
#macro Set(P1,V) #declare P1 = V; #end
Set(A[0],"s")
#debug concat(A[0], " ", #ifdef (A[1]) "1" #else "0" #end , " ", str(A[2],0,0), " "))pov" },
                { "ahead scalar retyped", "7 8",
R"pov(#declare Q = 1;
#macro M() #declare Q = array[2] {7,8} Q[0] #end
#declare X = M();
#debug concat(str(X,0,0), " ")
#debug concat(str(Q[1],0,0), " "))pov" },
                { "parameter ahead", "8",
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1) #declare P1 = array[2] {7,8} P1[1] #end
#declare X = M(A);
#debug concat(str(X,0,0), " "))pov" },
        });
    }

    BOOST_AUTO_TEST_CASE( ElementsInExpressions )
    {
        // An element is used after the array that holds it is gone.
        CheckScenes({
                // these worked before
                { "string element then undefined", "onetwo",
R"pov(#declare A = array[2] { "one", "two" }
#debug concat(A[0], A[1] #undef A , " "))pov" },
                { "object element then undefined", "",
R"pov(#declare A = array[2] { sphere { 0, 1 }, sphere { 1, 2 } }
object { A[0] #undef A })pov" },
                { "while over shrinking", "0",
R"pov(#declare A = array[1] {5}
#while (defined(A)) #undef A #end
#ifdef (A) #debug "1 " #else #debug "0 " #end)pov" },
        });
    }

    BOOST_AUTO_TEST_CASE( FunctionsAndSplines )
    {
        // Functions and splines as elements of arrays and dictionaries, and undefined while they are called.
        CheckScenes({
                // these worked before
                { "function array", "8",
R"pov(#declare G = array[2];
#declare G[0] = function(x) { x+1 }
#declare G[1] = function(x) { G[0](x)*2 }
#debug concat(str(G[1](3),0,0), " "))pov" },
                { "function undefined element in call", "3",
R"pov(#declare G = array[2] { function(x) { x+1 }, function(x) { x } }
#declare Y = G[0]( #undef G[0] 2 );
#debug concat(str(Y,0,0), " "))pov" },
                { "function undefined array in call", "3",
R"pov(#declare G = array[2] { function(x) { x+1 }, function(x) { x } }
#declare Y = G[0]( #undef G 2 );
#debug concat(str(Y,0,0), " "))pov" },
                { "function undefined in call", "3",
R"pov(#declare G = function(x) { x+1 }
#declare Y = G( #undef G 2 );
#debug concat(str(Y,0,0), " "))pov" },
                { "function undefined in body", kError,
R"pov(#declare G = function(x) { #undef G x })pov" },
                { "redeclare function", kError,
R"pov(#declare G = function(x) { x }
#declare G = function(x) { x })pov" },
                { "function error in body", kError,
R"pov(#declare G = function(x) { x + Undefined })pov" },
                { "function in dictionary", "6 7",
R"pov(#declare D = dictionary { .f: function(x) { x*2 } }
#declare D.g = function(x) { x+4 }
#debug concat(str(D.f(3),0,0), " ")
#debug concat(str(D.g(3),0,0), " "))pov" },
                { "function local", "9",
R"pov(#macro M(A1) #local G = function(x) { x*A1 }  G(3) #end
#declare Y = M(3);
#debug concat(str(Y,0,0), " "))pov" },
                { "function parameter", "12",
R"pov(#declare G = function(x) { x*4 }
#macro M(K) #undef G K(3) #end
#declare Y = M(G);
#debug concat(str(Y,0,0), " "))pov" },
                { "spline array", "15",
R"pov(#declare L = array[2] { spline { 0, 10, 1, 20 }, spline { 0, 1, 1, 2 } }
#declare Y = L[0](0.5).x;
#debug concat(str(Y,0,0), " "))pov" },
                { "spline undefined array in call", "15",
R"pov(#declare L = array[2] { spline { 0, 10, 1, 20 }, spline { 0, 1, 1, 2 } }
#declare Y = L[0]( #undef L 0.5).x;
#debug concat(str(Y,0,0), " "))pov" },
                { "function new over float", kError,
R"pov(#declare G = 1;
#declare G = function(x) { x+1 }
#debug concat(str(G(1),0,0), " "))pov" },
                // these did not
                { "spline parameter", "15",
R"pov(#declare L = spline { 0, 10, 1, 20 }
#macro M(K) #undef L K(0.5).x #end
#declare Y = M(L);
#debug concat(str(Y,0,0), " "))pov" },
        });
    }

    BOOST_AUTO_TEST_CASE( Copies )
    {
        // A copy of an array or dictionary has nothing to do with the original any more.
        CheckScenes({
                // these worked before
                { "dictionary copy", "5 6",
R"pov(#declare D = dictionary { .kx: 5 }
#declare E1 = D;
#declare D.kx = 6;
#debug concat(str(E1.kx,0,0), " ")
#debug concat(str(D.kx,0,0), " "))pov" },
                { "dictionary copy undefined", "5",
R"pov(#declare D = dictionary { .kx: 5 }
#declare E1 = D;
#undef D
#debug concat(str(E1.kx,0,0), " "))pov" },
                { "dictionary copy many", "4950",
R"pov(#declare D = dictionary;
#for (I,0,99) #declare D[str(I,0,0)] = I; #end
#declare E1 = D;
#undef D
#declare T = 0;
#for (I,0,99) #declare T = T + E1[str(I,0,0)]; #end
#debug concat(str(T,0,0), " "))pov" },
                { "array of dicts copy", "1 9",
R"pov(#declare A = array[2] { dictionary { .kx: 1 }, dictionary { .kx: 2 } }
#declare B1 = A;
#declare A[0].kx = 9;
#debug concat(str(B1[0].kx,0,0), " ")
#debug concat(str(A[0].kx,0,0), " "))pov" },
                { "dictionary by value", "5 5",
R"pov(#declare D = dictionary { .kx: 5 }
#macro M(P1) #local L = P1; #declare L.kx = 7; P1.kx #end
#declare X = M(D);
#debug concat(str(X,0,0), " ")
#debug concat(str(D.kx,0,0), " "))pov" },
                { "grown copy", "1 5 9 8",
R"pov(#declare A = array mixed;
#for (I,0,9) #declare A[I] = I; #end
#declare B1 = A;
#for (I,10,40) #declare B1[I] = I; #end
#declare B1[5] = 9; #declare B1[8] = 8;
#debug concat(str(B1[1],0,0), " ")
#debug concat(str(A[5],0,0), " ")
#debug concat(str(B1[5],0,0), " ")
#debug concat(str(B1[8],0,0), " "))pov" },
                { "resizable init", "3 7 40",
R"pov(#declare A = array { 5, 6, 7 }
#debug concat(str(dimension_size(A,1),0,0), " ")
#declare A[39] = 1;
#debug concat(str(A[2],0,0), " ")
#debug concat(str(dimension_size(A,1),0,0), " "))pov" },
                { "resizable empty", "0 1",
R"pov(#declare A = array {}
#debug concat(str(dimension_size(A,1),0,0), " ")
#declare A[0] = 1;
#debug concat(str(A[0],0,0), " "))pov" },
                { "mixed empty", "2 x",
R"pov(#declare A = array mixed {}
#declare A[1] = "x"; #declare A[0] = 2;
#debug concat(str(A[0],0,0), " ", A[1], " "))pov" },
        });
    }

    BOOST_AUTO_TEST_CASE( IncludeFiles )
    {
        // The same with include files, which end in the middle of a statement, or which are read again by the macro they define.
        CheckScenes({
                // these worked before
                { "include ends with array", "2",
R"pov(#include "x09.inc"
#debug concat(str(A[1],0,0), " "))pov", { { "x09.inc", R"pov(#declare A = array[2] {1,2})pov" } } },
                { "local array ends", "2",
R"pov(#include "i01.inc"
;
#debug concat(str(Z,0,0), " "))pov", { { "i01.inc", R"pov(#local L = array[2] {1,2}
#declare Z = L[1])pov" } } },
                { "reincludes itself", "5 5",
R"pov(#include "i03.inc"
#declare X = K();
#debug concat(str(X,0,0), " ")
#debug concat(str(K(),0,0), " "))pov", { { "i03.inc", R"pov(#macro K() #include "i03.inc" 5 #end
)pov" } } },
                { "cached undefined then error", kError,
R"pov(#include "i04.inc"
#declare X = K(); #declare Y = Undefined;)pov", { { "i04.inc", R"pov(#macro K() #undef K 5 #end
)pov" } } },
                { "error in include in argument", kError,
R"pov(#declare A = array[3] {1,2,3}
#macro M(P1,P2) P1 #end
#declare X = M(A[0], #include "i06.inc" );)pov", { { "i06.inc", R"pov(#undef A
#error "stop"
)pov" } } },
                { "include in subscript", "3",
R"pov(#declare A = array[3] {1,2,3}
#declare X = A[ #include "i07.inc" ];
#debug concat(str(X,0,0), " "))pov", { { "i07.inc", R"pov(2)pov" } } },
                // these did not
                { "cached undefined", "5 6",
R"pov(#include "i05.inc"
#declare X = K();
#debug concat(str(X,0,0), " ")
#macro K() 6 #end
#debug concat(str(K(),0,0), " "))pov", { { "i05.inc", R"pov(#macro K() #undef K 5 #end
)pov" } } },
                { "include undefined in value", kError,
R"pov(#declare A = array[3] {1,2,3}
#declare A[0] = #include "i08.inc" 5;)pov", { { "i08.inc", R"pov(#undef A
)pov" } } },
        });
    }

    BOOST_AUTO_TEST_CASE( ReadIntoElements )
    {
        // `#read` puts a value into an element, also through a macro parameter, and a data file can contain directives that change it.
        // changes.txt: "A data file whose directives undefine what is being read into no longer causes a crash."
        CheckScenes({
                // these worked before
                { "an element of an array", "1 9 3",
R"pov(#declare A = array[3] {1,2,3}
#fopen F "data.txt" read
#read (F, A[1])
#debug concat(str(A[0],0,0), " ")
#debug concat(str(A[1],0,0), " ")
#debug concat(str(A[2],0,0), " "))pov", { { "data.txt", R"pov(9)pov" } } },
                { "all elements in a loop", "7 8 9",
R"pov(#declare A = array[3] {1,2,3}
#fopen F "data.txt" read
#for (I, 0, 2) #read (F, A[I]) #end
#debug concat(str(A[0],0,0), " ")
#debug concat(str(A[1],0,0), " ")
#debug concat(str(A[2],0,0), " "))pov", { { "data.txt", R"pov(7, 8, 9)pov" } } },
                { "the same element again and again", "1 9 3",
R"pov(#declare A = array[3] {1,2,3}
#fopen F "data.txt" read
#while (defined(F)) #read (F, A[1]) #end
#debug concat(str(A[0],0,0), " ")
#debug concat(str(A[1],0,0), " ")
#debug concat(str(A[2],0,0), " "))pov", { { "data.txt", R"pov(7, 8, 9)pov" } } },
                { "an array in a dictionary", "1 9",
R"pov(#declare D = dictionary { .a: array[2] {1,2} }
#fopen F "data.txt" read
#read (F, D.a[1])
#debug concat(str(D.a[0],0,0), " ")
#debug concat(str(D.a[1],0,0), " "))pov", { { "data.txt", R"pov(9)pov" } } },
                { "a dictionary in an array", "9 2",
R"pov(#declare A = array[2] { dictionary { .k: 1 }, dictionary { .k: 2 } }
#fopen F "data.txt" read
#read (F, A[0].k)
#debug concat(str(A[0].k,0,0), " ")
#debug concat(str(A[1].k,0,0), " "))pov", { { "data.txt", R"pov(9)pov" } } },
                { "an array in an array", "1 9 4",
R"pov(#declare A = array[2] { array[2] {1,2}, array[2] {3,4} }
#fopen F "data.txt" read
#read (F, A[0][1])
#debug concat(str(A[0][0],0,0), " ")
#debug concat(str(A[0][1],0,0), " ")
#debug concat(str(A[1][1],0,0), " "))pov", { { "data.txt", R"pov(9)pov" } } },
                { "strings and vectors", "s 5",
R"pov(#declare A = array[2] {"a","b"} #declare B = array[1] { <1,1,1> }
#fopen F "data.txt" read
#read (F, A[0], B[0])
#debug concat(A[0], " ")
#debug concat(str(B[0].y,0,0), " "))pov", { { "data.txt", R"pov("s", <4,5,6>)pov" } } },
                { "elements through a macro parameter", "1 8 9",
R"pov(#declare A = array[3] {1,2,3}
#macro Get(P1) #read (F, P1) #end
#fopen F "data.txt" read
Get(A[1]) Get(A[2])
#debug concat(str(A[0],0,0), " ")
#debug concat(str(A[1],0,0), " ")
#debug concat(str(A[2],0,0), " "))pov", { { "data.txt", R"pov(8, 9)pov" } } },
                { "a variable through a macro parameter", "8",
R"pov(#macro Get(P1) #read (F, P1) #end
#declare X = 1;
#fopen F "data.txt" read
Get(X)
#debug concat(str(X,0,0), " "))pov", { { "data.txt", R"pov(8)pov" } } },
                { "an element of an array that is not there", kError,
R"pov(#fopen F "data.txt" read
#read (F, A[0]))pov", { { "data.txt", R"pov(9)pov" } } },
                { "an element beyond the end", kError,
R"pov(#declare A = array[3] {1,2,3}
#fopen F "data.txt" read
#read (F, A[3]))pov", { { "data.txt", R"pov(9)pov" } } },
                { "the data file undefines something else", "9 2 3",
R"pov(#declare A = array[3] {1,2,3}
#declare B = 1;
#fopen F "data.txt" read
#read (F, A[0])
#debug concat(str(A[0],0,0), " ")
#debug concat(str(A[1],0,0), " ")
#debug concat(str(A[2],0,0), " "))pov", { { "data.txt", R"pov(#undef B 9)pov" } } },
                { "the data file sets the element first", "9 2 3",
R"pov(#declare A = array[3] {1,2,3}
#fopen F "data.txt" read
#read (F, A[0])
#debug concat(str(A[0],0,0), " ")
#debug concat(str(A[1],0,0), " ")
#debug concat(str(A[2],0,0), " "))pov", { { "data.txt", R"pov(#declare A[0] = 7; 9)pov" } } },
                { "the data file gives the variable another type first", "9",
R"pov(#declare X = 1;
#fopen F "data.txt" read
#read (F, X)
#debug concat(str(X,0,0), " "))pov", { { "data.txt", R"pov(#declare X = "s"; 9)pov" } } },
                // these did not
                { "through a parameter whose array is gone", "8",
R"pov(#declare A = array[3] {1,2,3}
#macro Get(P1) #undef A #read (F, P1) #debug concat(str(P1,0,0), " ") #end
#fopen F "data.txt" read
Get(A[1]))pov", { { "data.txt", R"pov(8)pov" } } },
                { "through a parameter whose array has been replaced", "8 5",
R"pov(#declare A = array[3] {1,2,3}
#macro Get(P1) #declare A = array[1] {5}; #read (F, P1) #debug concat(str(P1,0,0), " ") #end
#fopen F "data.txt" read
Get(A[1])
#debug concat(str(A[0],0,0), " "))pov", { { "data.txt", R"pov(8)pov" } } },
                { "other types for some elements", "5 s 3",
R"pov(#declare A = array[3] {1,2,3}
#fopen F "data.txt" read
#read (F, A[0], A[1])
#debug concat(str(A[0].y,0,0), " ")
#debug concat(A[1], " ")
#debug concat(str(A[2],0,0), " "))pov", { { "data.txt", R"pov(<4,5,6>, "s")pov" } } },
                { "another type through a parameter", "1 5 3",
R"pov(#declare A = array[3] {1,2,3}
#macro Get(P1) #read (F, P1) #end
#fopen F "data.txt" read
Get(A[1])
#debug concat(str(A[0],0,0), " ")
#debug concat(str(A[1].y,0,0), " ")
#debug concat(str(A[2],0,0), " "))pov", { { "data.txt", R"pov(<4,5,6>)pov" } } },
                { "the data file undefines the array", kError,
R"pov(#declare A = array[3] {1,2,3}
#fopen F "data.txt" read
#read (F, A[0]))pov", { { "data.txt", R"pov(#undef A 9)pov" } } },
                { "the data file undefines the array after a value", kError,
R"pov(#declare A = array[3] {1,2,3}
#fopen F "data.txt" read
#read (F, A[0])
#read (F, A[1]))pov", { { "data.txt", R"pov(9, #undef A 8)pov" } } },
                { "the data file replaces the array", kError,
R"pov(#declare A = array[3] {1,2,3}
#fopen F "data.txt" read
#read (F, A[0]))pov", { { "data.txt", R"pov(#declare A = array[2] {7,8} 9)pov" } } },
                { "the data file undefines the dictionary", kError,
R"pov(#declare D = dictionary { .k: 1 }
#fopen F "data.txt" read
#read (F, D.k))pov", { { "data.txt", R"pov(#undef D 9)pov" } } },
                { "the data file undefines the element of a dictionary", kError,
R"pov(#declare D = dictionary { .k: 1 }
#fopen F "data.txt" read
#read (F, D.k))pov", { { "data.txt", R"pov(#undef D.k 9)pov" } } },
                { "the data file undefines the variable", kError,
R"pov(#declare X = 1;
#fopen F "data.txt" read
#read (F, X))pov", { { "data.txt", R"pov(#undef X 9)pov" } } },
        });
    }

    BOOST_AUTO_TEST_CASE( EndOfTheScene )
    {
        // The scene ends right behind something that has just been undefined.
        struct { const char *name, *expected, *text; } table[] = {
            { "end after undefined", kError,
R"pov(#declare Q = 1;
#declare X = 2 #undef Q)pov" },
            { "end after undefined array", kError,
R"pov(#declare A = array[3] {1,2,3}
#declare X = 2 #undef A)pov" },
            { "end after undefined string", kError,
R"pov(#declare Q = "s";
#declare X = <1,2,3> #undef Q)pov" },
            { "end after undefined ok", "",
R"pov(sphere { 0, 1 }
#declare Q = 1;
#undef Q)pov" },
            { "end after undefined dictionary", kError,
R"pov(#declare D = dictionary { .ka: 1 }
#declare X = D.ka #undef D)pov" },
            { "end old version", "",
R"pov(#version 3.1;
sphere { 0, 1 }
#declare Q = 1;
#declare X = 2 #undef Q)pov" },
            { "end old version array", "",
R"pov(#version 3.1;
sphere { 0, 1 }
#declare A = array[3] {1,2,3}
#declare X = A[0] #undef A)pov" },
            { "end of array at end", "",
R"pov(sphere { 0, 1 }
#declare A = array[2] {1,2})pov" },
        };
        for (const auto& row : table)
            BOOST_TEST_CONTEXT(row.name)
            {
                const Outcome outcome = Parse((std::string(row.text).compare(0, 8, "#version") == 0 ? "" : kVersion) + row.text);
                BOOST_CHECK(outcome.ended);
                BOOST_CHECK_MESSAGE(outcome.error.empty() == (row.expected != kError), "error: " << outcome.error);
            }
    }

BOOST_AUTO_TEST_SUITE_END()
