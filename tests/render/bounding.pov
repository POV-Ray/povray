// Every kind of shape, on its own, turned, and as part of CSG.
// Bounding is only there to save time, so it must not change the picture.

//options: +W880 +H160
//test: trees
//render: -MB
//render: +MB1 +BM1
//render: +MB1 +BM2
//test: boxes
//render: Declare=Loose=1
//render: Declare=Loose=0
//test: boxes-along-x
//render: Declare=View=1 Declare=Loose=1
//render: Declare=View=1 Declare=Loose=0
//test: boxes-along-y
//render: Declare=View=2 Declare=Loose=1
//render: Declare=View=2 Declare=Loose=0
//test: boxes-along-z
//render: Declare=View=3 Declare=Loose=1
//render: Declare=View=3 Declare=Loose=0
//test: boxes-inverted-in-union
//render: +H40 Declare=Part=1 Declare=Loose=1
//render: +H40 Declare=Part=1 Declare=Loose=0
//known: a union takes the finite bounding boxes of its inverted members as they are
//test: boxes-disc-in-csg
//render: +H40 Declare=Part=2 Declare=Loose=1
//render: +H40 Declare=Part=2 Declare=Loose=0
//known: a disc has an infinite inside, but its bounding box holds only the disc

#version 3.8;
#declare Columns = 22;
#ifndef (Part) #declare Part = 0; #end
#declare Rows = (Part ? 1 : 4);
#include "grid.inc"

#declare Square = mesh {
    triangle { <-0.8, 0, -0.8>, <0.8, 0, -0.8>, <0.8, 0, 0.8> }
    triangle { <-0.8, 0, -0.8>, <0.8, 0, 0.8>, <-0.8, 0, 0.8> }
}

#declare Shapes = array[22] {
    sphere { 0, 0.9 },
    box { <-0.6, -0.7, -0.5>, <0.6, 0.7, 0.5> },
    cylinder { -0.7 * y, 0.7 * y, 0.5 },
    cone { -0.7 * y, 0.7, 0.7 * y, 0.2 },
    torus { 0.7, 0.2 },
    superellipsoid { <0.3, 1.5> scale 0.8 },
    blob { threshold 0.5 sphere { -0.3 * x, 0.8, 1 } cylinder { 0, 0.5 * y, 0.6, 1 } },
    lathe { cubic_spline 5, <0.2, -0.9>, <0.6, -0.7>, <0.3, 0>, <0.7, 0.6>, <0.2, 0.9> },
    sor { 5, <0.2, -0.9>, <0.6, -0.7>, <0.3, 0>, <0.6, 0.6>, <0.2, 0.9> },
    prism { linear_spline -0.5, 0.5, 4, <-0.7, -0.7>, <0.7, -0.5>, <0, 0.8>, <-0.7, -0.7> },
    prism { conic_sweep linear_spline 0.2, 1, 4, <-0.7, -0.7>, <0.7, -0.5>, <0, 0.8>, <-0.7, -0.7> translate -0.6 * y },
    sphere_sweep { cubic_spline 5, <-1, -1, 0>, 0.2, <-0.6, -0.5, 0>, 0.3, <0, 0.5, 0.3>, 0.2, <0.6, -0.4, 0>, 0.3, <1, 0, 0>, 0.2 tolerance 0.001 },
    isosurface { function { x*x + y*y*2 + z*z - 0.5 } contained_by { box { -0.9, 0.9 } } max_gradient 5 },
    julia_fractal { <-0.083, 0, -0.83, -0.025> quaternion sqr max_iteration 8 precision 50 scale 0.7 },
    lemon { -0.8 * y, 0.1, 0.8 * y, 0.2, 1.2 },
    ovus { 0.6, 0.3 translate -0.3 * y },
    text { internal 1 "R" 0.4, 0 scale 1.4 translate <-0.5, -0.5, -0.2> },
    bicubic_patch { type 1 flatness 0 u_steps 4 v_steps 4
        <-0.9, 0, -0.9>, <-0.3, 0.8, -0.9>, <0.3, -0.8, -0.9>, <0.9, 0, -0.9>,
        <-0.9, 0.5, -0.3>, <-0.3, 0, -0.3>, <0.3, 0, -0.3>, <0.9, 0.5, -0.3>,
        <-0.9, -0.5, 0.3>, <-0.3, 0, 0.3>, <0.3, 0.9, 0.3>, <0.9, 0, 0.3>,
        <-0.9, 0, 0.9>, <-0.3, 0.5, 0.9>, <0.3, 0, 0.9>, <0.9, 0, 0.9> },
    height_field { function 24, 24 { 0.5 + 0.4 * sin(x * 9) * cos(y * 7) } translate -0.5 scale <1.6, 0.8, 1.6> },
    disc { 0, <0.3, 1, 0.2>, 0.9, 0.3 },
    polygon { 5, <-0.8, -0.8>, <0.8, -0.6>, <0.5, 0.7>, <-0.6, 0.8>, <-0.8, -0.8> },
    object { Square }
}

#switch (Part)
#case (0)
    // On its own.
    #for (I, 0, Columns - 1)
        Cell(object { Shapes[I] })
    #end
    // Turned, stretched and moved.
    #for (I, 0, Columns - 1)
        Cell(object { Shapes[I] scale <0.9, 0.6, 1.1> rotate <25, 40, 65> translate <0.1, 0.2, -0.1> })
    #end
    // Cut by a sphere. The disc is in part 2.
    #for (I, 0, Columns - 1)
        Cell(intersection { object { Shapes[(I = 19 ? 0 : I)] } sphere { 0.3, 0.8 } })
    #end
    // Cut out of a box.
    #for (I, 0, Columns - 1)
        Cell(difference { box { -0.7, 0.7 } object { Shapes[I] rotate <20, 0, 10> translate -0.3 * z } })
    #end
#break
#case (1)
    // Inverted, inside a union that is itself cut.
    #for (I, 0, Columns - 1)
        Cell(intersection { union { object { Shapes[I] inverse } cylinder { -x, x, 0.3 } } box { -0.8, 0.8 } })
    #end
#break
#case (2)
    // A sphere cut by a disc, at different angles.
    #for (I, 0, Columns - 1)
        Cell(intersection { sphere { 0, 0.9 } disc { 0, y, 1.2 rotate I * 180 / Columns * z } })
    #end
#end
