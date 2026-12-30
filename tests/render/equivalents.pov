// Pairs of descriptions of the same object, which must look alike.

//options: +W640 +H240
//test: same-object
//render: Declare=Other=0
//render: Declare=Other=1
//allow: 60 20

#version 3.8;
#declare Columns = 8;
#declare Rows = 3;
#include "grid.inc"

#macro Same(A, B)
    #if (Other) Cell(B) #else Cell(A) #end
#end

#declare Ball = sphere { <0.3, 0.2, -0.3>, 0.7 };
#declare Block = box { -0.7, 0.7 };
#declare Ring = torus { 0.7, 0.3 };

// Shapes
Same(sphere { 0, 0.9 }, quadric { 1, 0, 0, -0.81 })
Same(sphere { 0, 0.9 }, superellipsoid { <1, 1> scale 0.9 })
Same(sphere { 0, 0.9 }, isosurface { function { sqrt(x*x + y*y + z*z) - 0.9 } contained_by { box { -1, 1 } } max_gradient 1.1 accuracy 0.0001 })
Same(sphere { 0, 0.9 }, blob { threshold 0.25 sphere { 0, 0.9 * sqrt(2), 1 } })
Same(Block, intersection { plane { x, 0.7 } plane { -x, 0.7 } plane { y, 0.7 } plane { -y, 0.7 } plane { z, 0.7 } plane { -z, 0.7 } })
Same(Block, prism { linear_spline -0.7, 0.7, 5, <-0.7, -0.7>, <0.7, -0.7>, <0.7, 0.7>, <-0.7, 0.7>, <-0.7, -0.7> })
Same(cylinder { -0.7 * y, 0.7 * y, 0.6 }, lathe { linear_spline 4, <0, -0.7>, <0.6, -0.7>, <0.6, 0.7>, <0, 0.7> })
Same(cone { -0.7 * y, 0.8, 0.7 * y, 0.2 }, lathe { linear_spline 4, <0, -0.7>, <0.8, -0.7>, <0.2, 0.7>, <0, 0.7> })
Same(cylinder { -0.7 * y, 0.7 * y, 0.6 }, intersection { quadric { <1, 0, 1>, 0, 0, -0.36 } plane { y, 0.7 } plane { -y, 0.7 } })
Same(Ring, polynomial { 4,
    xyz(4,0,0): 1, xyz(0,4,0): 1, xyz(0,0,4): 1,
    xyz(2,2,0): 2, xyz(2,0,2): 2, xyz(0,2,2): 2,
    xyz(2,0,0): 2 * (0.4 - 0.98), xyz(0,2,0): 2 * 0.4, xyz(0,0,2): 2 * (0.4 - 0.98), xyz(0,0,0): 0.16 sturm })
Same(union { sphere { -0.5 * x, 0.4 } sphere { 0.5 * x, 0.4 } cylinder { -0.5 * x, 0.5 * x, 0.4 } },
    sphere_sweep { linear_spline 2, -0.5 * x, 0.4, 0.5 * x, 0.4 })
Same(disc { 0, y, 0.9 }, plane { y, 0 clipped_by { cylinder { -y, y, 0.9 } } })
Same(polygon { 4, <-0.8, -0.8>, <0.8, -0.6>, <0, 0.9>, <-0.8, -0.8> }, triangle { <-0.8, -0.8, 0>, <0.8, -0.6, 0>, <0, 0.9, 0> })

// CSG
Same(difference { object { Block } object { Ball } }, intersection { object { Block } object { Ball inverse } })
Same(union { object { Block } object { Ring } }, merge { object { Block } object { Ring } })
Same(difference { object { Block } object { Ball } object { Ring } }, difference { object { Block } union { object { Ball } object { Ring } } })
Same(intersection { object { Block } object { Ring } }, difference { object { Ring } object { Block inverse } })
Same(intersection { object { Block } union { object { Ball } object { Ring } } },
    union { intersection { object { Block } object { Ball } } intersection { object { Block } object { Ring } } })
Same(object { Ball }, object { Ball bounded_by { box { -1, 1.1 } } })

// Transformations
Same(sphere { <0.3, 0, 0>, 0.6 }, sphere { 0, 1 scale 0.6 translate 0.3 * x })
Same(object { Block rotate 90 * y rotate 30 * x }, object { Block rotate 30 * x })
Same(union { object { Block } object { Ring } rotate <20, 30, 40> }, union { object { Block rotate <20, 30, 40> } object { Ring rotate <20, 30, 40> } })
Same(object { Ring rotate 30 * z translate 0.2 * y },
    object { Ring matrix <cos(pi/6), sin(pi/6), 0, -sin(pi/6), cos(pi/6), 0, 0, 0, 1, 0, 0.2, 0> })
Same(object { Ring scale <1, 2, 1> rotate 50 * x }, object { Ring rotate 10 * x rotate -10 * x scale <1, 2, 1> rotate 50 * x })
