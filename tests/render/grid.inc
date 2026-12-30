// A grid of small test objects, all seen from the same direction: an oblique one, or with
// Declare=View=1, 2 or 3 almost along the x, y or z axis. The oblique view shows most of each
// object, but the edges of a bounding box that is too small show best along the axes.
// Set Columns and Rows, then place objects of about unit radius with Cell().
//
// With Declare=Loose=1 each object is put in a union with specks too far away and too
// small to see. A union checks only its own bounding box, not those of its members, so
// this shows what the object looks like when its own bounding box is never used.

global_settings { assumed_gamma 1 }

#ifndef (View) #declare View = 0; #end
#declare Views = array[4] { <-7, -6, 9>, <1, -0.002, 0.003>, <0.002, -1, 0.003>, <0.002, -0.003, 1> }
#declare Back = vnormalize(Views[View]);
#declare Right = vnormalize(vcross(y, Back));
#declare Up = vcross(Back, Right);

camera {
    orthographic
    location -Back * 100
    direction Back
    right Right * Columns * 3
    up Up * Rows * 3
}
light_source { <200, 300, -300> 1 parallel point_at 0 }
background { rgb <0, 0, 0.4> }

#ifndef (Loose) #declare Loose = 0; #end

#declare Count = 0;
#macro Cell(Thing)
    #local Column = mod(Count, Columns);
    #local Row = int(Count / Columns);
    // Without the specks it is still a union, so that both are traced by the same code.
    union {
        object { Thing }
        #if (Loose)
            sphere { -50, 1e-6 }
            sphere { 50, 1e-6 }
        #end
        split_union off
        translate Right * 3 * (Column - (Columns - 1) / 2) - Up * 3 * (Row - (Rows - 1) / 2)
        pigment { rgb <1, 0.6, 0.2> }
        finish { ambient 0.3 emission 0 }
    }
    #declare Count = Count + 1;
#end
