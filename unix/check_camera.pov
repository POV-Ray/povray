// This work is licensed under the Creative Commons Attribution-ShareAlike 3.0 Unported License.
// To view a copy of this license, visit http://creativecommons.org/licenses/by-sa/3.0/ or send a
// letter to Creative Commons, 444 Castro Street, Suite 900, Mountain View, California, 94041, USA.

// Persistence Of Vision Raytracer test scene for 'make check' (see unix/prebuild.sh).
// The camera is given nothing but location and look_at, so that every other camera
// setting takes its default. The sphere must appear in the picture: 'make check'
// renders the scene once as it is and once with Background_Only declared, and fails
// if either render fails or the two pictures are the same.

#version 3.8;

global_settings { assumed_gamma 1.0 }

background { rgb <0, 0, 0.2> }

camera {
  location <0, 0, -5>
  look_at  <0, 0, 0>
}

#ifndef (Background_Only)
  sphere { <0, 0, 0>, 1.5 pigment { rgb 1 } finish { emission 1 diffuse 0 } }
#end
