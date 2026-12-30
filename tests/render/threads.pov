// The number of threads and the size of the blocks are only there to save time,
// so they must not change the picture. Nor must interrupting and resuming it.
// Blocks of 64 leave eight threads with less than a block each.

//options: +W160 +H120 -J
//test: no-antialiasing
//render: +WT1 -A
//render: +WT8 -A
//render: +WT8 -A +BS64
//render: +WT8 -A +BS7
//render: +WT64 -A +BS64
//render: +WT64 -A +BS32
//test: antialiasing-1
//render: +WT1 +A0.1 +AM1 +BS64
//render: +WT8 +A0.1 +AM1 +BS64
//test: antialiasing-2
//render: +WT1 +A0.1 +AM2 +BS64
//render: +WT8 +A0.1 +AM2 +BS64
//test: resume
//render: +WT2 -A +W640 +H480 +BS16
//resume: +WT2 -A +W640 +H480 +BS16

#version 3.8;
global_settings { assumed_gamma 1 max_trace_level 8 }
camera { location <0, 2.5, -7> look_at <0, 0.8, 0> angle 45 }
light_source { <5, 8, -6> 1 area_light 2 * x, 2 * z, 4, 4 }
plane { y, 0 pigment { checker rgb 0.9, rgb <0.2, 0.3, 0.6> } finish { reflection 0.2 } }
sphere { <-1.3, 1, 0>, 1 pigment { rgbf <0.9, 1, 0.9, 0.9> } finish { specular 0.6 reflection { 0.1, 1 fresnel } } interior { ior 1.5 } }
torus { 0.8, 0.3 rotate -60 * x translate <1.3, 1, 0> pigment { marble turbulence 1 } finish { phong 0.5 reflection 0.3 } }
