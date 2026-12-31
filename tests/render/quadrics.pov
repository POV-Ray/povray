// Every kind of quadric, plain, inverted and with its signs flipped, cut by a sphere
// and by a box. Each must look the same when written as a poly of the same equation.

//options: +W760 +H480
//test: same-as-poly
//render: Declare=Poly=1
//render: Declare=Poly=0
//allow: 40 20
//test: boxes
//render: Declare=Poly=0 Declare=Loose=1
//render: Declare=Poly=0 Declare=Loose=0

#version 3.8;
#declare Columns = 19;
#declare Rows = 12;
#include "grid.inc"

#macro Surface(Squares, Linear, Constant, Inverted, Offset)
    #if (Poly)
        poly { 2, <Squares.x, 0, 0, Linear.x, Squares.y, 0, Linear.y, Squares.z, Linear.z, Constant>
    #else
        quadric { Squares, 0, Linear, Constant
    #end
        #if (Inverted) inverse #end
        translate Offset
    }
#end

#macro Kind(S, L, J, Axis)
    #for (Cut, 0, 1)
        #for (Variant, 0, 2)
            #for (Moved, 0, 1)
                #local Sign = (Variant = 2 ? -1 : 1);
                #local Shift = Moved * <0.2, -0.15, 0.2>;
                #declare Things[Kinds][Cut * 6 + Variant * 2 + Moved] = intersection {
                    Surface(S * Sign, L * Sign, J * Sign, (Variant = 1), Shift)
                    #if (Cut)
                        box { -0.7, 0.7 scale 1.7 - Axis * 0.9 translate Shift }
                    #else
                        sphere { 0, 1.3 }
                    #end
                }
            #end
        #end
    #end
    #declare Kinds = Kinds + 1;
#end

#declare Things = array[Columns][Rows];
#declare Kinds = 0;
#for (I, 0, 2)
    #declare A = (I = 0 ? x : (I = 1 ? y : z));
    #declare O = <1, 1, 1> - A;
    Kind(O, 0*x, -0.25, A)            // cylinder
    Kind(O - A, 0*x, 0, A)            // cone
    Kind(O - A, 0*x, -0.1, A)         // hyperboloid of one sheet
    Kind(O - A, 0*x, -0.4, A)         // the same, wider
    Kind(O, -A, 0, A)               // paraboloid
    Kind(O, A, 0, A)                // paraboloid, other way up
#end
Kind(<1, 0.5, 2>, 0*x, -0.4, 0*x)       // ellipsoid

#for (Row, 0, Rows - 1)
    #for (Column, 0, Columns - 1)
        Cell(Things[Column][Row])
    #end
#end
