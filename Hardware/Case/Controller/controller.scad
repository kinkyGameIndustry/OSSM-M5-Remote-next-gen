// OSSM M5 Remote: controller-style grips, magnetic back plate, a dock for 30x30
// aluminium extrusion, and finger-friendly knobs.
//
// Fits the existing case: the flat bottoms (Bottom.stl, Bottom-Magnets.stl,
// Bottom_Adafruit_Lipo.stl) and the TOP-*-Keycap-Standoff top plates stay as they are.
// See README.md in this folder.
//
// Export one part at a time, e.g.:
//   openscad -D 'part="back_plate"' -o back_plate.stl controller.scad
// Parts: back_plate, grip_right_upper, grip_right_lower, grip_left_upper,
//        grip_left_lower, dock_3030, knob, assembly, dock_scene
//
// Coordinates match the original case files: millimetres, the tub's bottom face at
// z = -20.5, knobs towards -y, the M5 screen towards +y.

include <outline.scad>

part = "assembly";

/* [Magnets] */
// Disc magnets, e.g. 10 x 3 mm N52. 4 in the back plate, 4 in the dock.
magnet_d = 10;
magnet_h = 3;
// Extra room around the magnet (diameter) for glue
magnet_clearance = 0.3;

/* [Back plate] */
back_plate_t = 5;

/* [Dock] */
// Bolt size for the extrusion's T-nuts: 6 for M6 (slot 8, common on 3030), 5 for M5
dock_bolt = 6;
// "y": the extrusion runs from the knobs to the screen (e.g. a vertical post,
// remote hanging screen up); "x": it runs left to right
dock_profile_axis = "y";
dock_t = 8;
// Height of the ledge that catches the remote's front edge (0 = none)
dock_lip = 7;

/* [Knob] */
knob_d = 23;          // max ~24: the knobs sit close to each other and the key
knob_h = 13;
shaft_d = 6.0;        // Bourns PEC12R: 6 mm D-shaft
shaft_flat = 4.5;     // across the flat
shaft_depth = 12;     // how far the shaft goes into the knob
shaft_clearance = 0.15;
knob_ribs = 20;

$fn = 64;

TUB_BOTTOM = -20.5;
Z0 = TUB_BOTTOM - back_plate_t;  // bottom face of the back plate

// The 6 screws through the tub's bottom: 4 into the PCB/top plate, 2 for the M5
CASE_SCREWS = [[-35, -12.7], [35, -12.7], [-14, -45], [14, -45], [-22, 22], [22, 22]];
MAGNETS = [[-22, -28], [22, -28], [-14, 10], [14, 10]];

M3_CLEAR = 3.4;
M3_HEAD = 6.5;
M3_INSERT = 4.0;      // hole for M3 heat-set inserts (e.g. ruthex M3x5.7)
M3_INSERT_DEPTH = 6.5;

module outline2d() { polygon(OUTLINE); }

// ---------------------------------------------------------------- back plate
// Goes under the tub. Holds the magnets, carries the grips. The tub's 6 bottom
// screws go through it (5 mm longer screws). Print bottom face down.
module back_plate() {
  difference() {
    union() {
      // A small step at the bottom edge, so the seam with the tub looks intended
      translate([0, 0, Z0]) linear_extrude(0.8) offset(delta = -0.8) outline2d();
      translate([0, 0, Z0 + 0.8]) linear_extrude(back_plate_t - 0.8) outline2d();
      // Wings under the grips
      for (m = [0, 1]) mirror([m, 0, 0]) translate([0, 0, Z0]) linear_extrude(back_plate_t) grip_wing2d();
      // Pins into the tub's screw counterbores, for alignment
      for (p = CASE_SCREWS) translate([p[0], p[1], TUB_BOTTOM - 0.01]) cylinder(d = 6.0, h = 1.8);
    }
    for (p = CASE_SCREWS) {
      translate([p[0], p[1], Z0 - 1]) cylinder(d = M3_CLEAR, h = 20);
      translate([p[0], p[1], Z0 - 1]) cylinder(d = M3_HEAD, h = 1 + 3);
    }
    for (p = MAGNETS)
      translate([p[0], p[1], Z0 - 1]) cylinder(d = magnet_d + magnet_clearance, h = 1 + magnet_h + 0.2);
    for (s = [-1, 1], p = GRIP_SCREWS) {
      translate([s * p[0], p[1], Z0 - 1]) cylinder(d = M3_CLEAR, h = 20);
      translate([s * p[0], p[1], Z0 - 1]) cylinder(d = M3_HEAD, h = 1 + 3);
    }
  }
}

// ---------------------------------------------------------------- grips
// Gamepad-style: each grip hugs the side of the body up to the top plate, so the
// thumbs rest next to the knobs, and slopes back and down towards your hands.
//
// The grip is the hull of spheres whose centres lie on one plane, sloping down
// at grip_slope towards you. It is split along that plane into an upper and a
// lower half: each half prints lying on the cut, with no overhang steeper than
// grip_slope (the faces against the body), so without supports.
//
// Two M3 screws per grip go from under the back plate through the lower half
// into heat-set inserts in the upper half, clamping everything together.
grip_slope = 30;
GRIP_ORIGIN = [60, -30, -10];
// [across, along the slope, radius]
GRIP_SPHERES = [
  [-6, 0, 22],    // root, against the body
  [0, 30, 19],    // palm
  [4, 62, 16],    // end
  [-14, 34, 14],  // inner side, towards the fingers
];
GRIP_TOP = 13.5;  // just below the top plate's top face (13.9)
GRIP_SCREWS = [[65, -24], [63, -38]];
// Where the flat underside next to the body ends
GRIP_FLAT_Y = -46;

function grip_point(u, v) =
  GRIP_ORIGIN + [u, -v * cos(grip_slope), -v * sin(grip_slope)];
// Height of the split plane at y
function grip_plane_z(y) = GRIP_ORIGIN[2] + (y - GRIP_ORIGIN[1]) * tan(grip_slope);

// Where the back plate reaches out under each grip (right side)
module grip_wing2d() {
  hull() {
    for (p = GRIP_SCREWS) translate(p) circle(r = 6);
    translate([52, -22]) circle(r = 4);
    translate([50, -40]) circle(r = 4);
  }
}

module grip_solid_right() {
  difference() {
    intersection() {
      hull() for (s = GRIP_SPHERES) translate(grip_point(s[0], s[1])) sphere(r = s[2], $fn = 72);
      translate([-150, -200, -150]) cube([300, 300, 150 + GRIP_TOP]);
    }
    // The body: tub, top plate and back plate
    translate([0, 0, -150]) linear_extrude(300) offset(delta = 0.4) outline2d();
    // The back plate's wing
    translate([0, 0, Z0 - 0.01]) linear_extrude(back_plate_t + 0.01) offset(delta = 0.3) grip_wing2d();
    // Flat underside next to the body, flush with the back plate, then sloping
    // down at 45° towards the grip's end
    // (overlaps the sloped part by 0.5 mm: touching faces would leave a
    // zero-thickness sliver)
    translate([-150, GRIP_FLAT_Y - 0.5, Z0 - 300]) cube([300, 300, 300]);
    intersection() {
      translate([-150, GRIP_FLAT_Y - 300, Z0 - 300]) cube([300, 300, 300]);
      // below z = Z0 + (y - GRIP_FLAT_Y)
      translate([0, GRIP_FLAT_Y, Z0]) rotate([45, 0, 0]) translate([-150, -300, -600]) cube([300, 600, 600]);
    }
    for (p = GRIP_SCREWS) {
      zp = grip_plane_z(p[1]);
      translate([p[0], p[1], TUB_BOTTOM - 1]) cylinder(d = M3_CLEAR, h = zp - TUB_BOTTOM + 1 + 4);
      // Insert, pressed in from the cut face of the upper half
      translate([p[0], p[1], zp]) cylinder(d = M3_INSERT, h = M3_INSERT_DEPTH);
    }
  }
}

module grip_halfspace(upper) {
  translate(GRIP_ORIGIN) rotate([grip_slope, 0, 0])
    translate([-300, -300, upper ? 0 : -300]) cube([600, 600, 300]);
}

module grip_half(upper, left = false) {
  mirror([left ? 1 : 0, 0, 0]) intersection() {
    grip_solid_right();
    grip_halfspace(upper);
  }
}

// Lying on the cut face, ready to print
module grip_half_print(upper, left = false) {
  mirror([left ? 1 : 0, 0, 0])
    rotate([upper ? 0 : 180, 0, 0]) rotate([-grip_slope, 0, 0]) translate(-GRIP_ORIGIN)
      intersection() { grip_solid_right(); grip_halfspace(upper); }
}

module grip_right() { grip_half(true); grip_half(false); }
module grip_left() { grip_half(true, true); grip_half(false, true); }

// ---------------------------------------------------------------- dock
// Bolts to a 30x30 extrusion with T-nuts. Its magnets meet the back plate's;
// the grips straddle it and the ledge catches the front edge. Print pad face down.
DOCK_HALF_W = 29;     // fits between the grips
DOCK_Y = [-50, 21];

module dock_3030() {
  bolt_clear = dock_bolt + 0.5;
  bolt_head = dock_bolt == 6 ? 11 : 9.5;
  bolts = dock_profile_axis == "y" ? [[0, -22], [0, 10]] : [[-16, -5], [16, -5]];
  top = Z0;  // pad face against the back plate
  difference() {
    union() {
      translate([0, 0, top - dock_t]) linear_extrude(dock_t)
        offset(r = 6) offset(delta = -6)
          translate([-DOCK_HALF_W, DOCK_Y[0]]) square([2 * DOCK_HALF_W, DOCK_Y[1] - DOCK_Y[0]]);
      // Ledge in front of the remote's front edge (y = -52)
      if (dock_lip > 0)
        hull() {
          translate([-18, -57, top - dock_t]) cube([36, 4.2, dock_t + dock_lip - 1]);
          translate([-17, -56.5, top + dock_lip - 1]) cube([34, 3.2, 1]);
        }
      // Bridge from the pad to the ledge
      translate([-18, -57, top - dock_t]) cube([36, 8, dock_t]);
    }
    for (p = MAGNETS)
      translate([p[0], p[1], top - magnet_h - 0.2]) cylinder(d = magnet_d + magnet_clearance, h = magnet_h + 1);
    for (p = bolts) {
      translate([p[0], p[1], top - dock_t - 1]) cylinder(d = bolt_clear, h = dock_t + 2);
      // Bolt heads sink into the pad face, 4 mm of material under them
      translate([p[0], p[1], top - dock_t + 4]) cylinder(d = bolt_head, h = dock_t);
    }
  }
}

// ---------------------------------------------------------------- knob
// One finger turns it like a crank: a dish off-centre on top (also the pointer),
// rounded ribs around it. Print standing, top up.
module knob() {
  difference() {
    union() {
      cylinder(d = knob_d, h = knob_h - 2);
      translate([0, 0, knob_h - 2]) cylinder(d1 = knob_d, d2 = knob_d - 3, h = 2);
    }
    // Ribs
    for (i = [0 : knob_ribs - 1]) rotate([0, 0, i * 360 / knob_ribs])
      translate([knob_d / 2 + 0.55, 0, 1.5]) cylinder(d = 2.6, h = knob_h, $fn = 24);
    // Finger dish, off-centre: it also shows the knob's position
    translate([knob_d / 2 - 7.5, 0, knob_h + 5.2]) sphere(r = 7, $fn = 96);
    // D-shaft
    translate([0, 0, -1]) intersection() {
      cylinder(d = shaft_d + 2 * shaft_clearance, h = shaft_depth + 1);
      translate([-(shaft_d / 2 + shaft_clearance), -5, 0])
        cube([shaft_flat + 2 * shaft_clearance, 10, shaft_depth + 1]);
    }
    // Slight lead-in for the shaft
    translate([0, 0, -0.01]) cylinder(d1 = shaft_d + 1.2, d2 = shaft_d, h = 0.8);
  }
}

// ---------------------------------------------------------------- assembly
KNOBS = [[-45, -20], [45, -20], [-25, -40], [25, -40]];

module assembly() {
  color("SlateGray", 0.9) import("../Bottom.stl");
  // The top plate is modelled 15.7 mm higher than where it sits on the tub
  color("DimGray") translate([0, 0, -15.7]) import("../TOP-Cherry-Keycap-Standoff.stl");
  color("Gainsboro") back_plate();
  color("MediumOrchid") { grip_right(); grip_left(); }
  color("Silver") for (k = KNOBS) translate([k[0], k[1], 15]) knob();
  // M5 Core (54 x 54 mm) for scale
  color("White", 0.6) translate([-27, -28, 2.5]) cube([54, 54, 16]);
}

module dock_scene() {
  assembly();
  color("Orange") dock_3030();
  // 30x30 extrusion
  color("LightSteelBlue") translate([-15, -90, Z0 - dock_t - 30]) cube([30, 160, 30]);
}

module exploded() {
  color("SlateGray", 0.9) import("../Bottom.stl");
  color("DimGray") translate([0, 0, 25]) import("../TOP-Cherry-Keycap-Standoff.stl");
  color("Silver") for (k = KNOBS) translate([k[0], k[1], 70]) knob();
  color("Gainsboro") translate([0, 0, -25]) back_plate();
  for (m = [0, 1]) mirror([m, 0, 0]) translate([35, 0, 0]) {
    color("MediumOrchid") translate([0, 0, 12]) grip_half(true);
    color("Orchid") translate([0, 0, -12]) grip_half(false);
  }
  color("Orange") translate([0, 0, -60]) dock_3030();
}

module print_layout() {
  translate([0, 45, 0]) back_plate_print();
  translate([-95, -55, 0]) grip_half_print(true, true);
  translate([-40, -55, 0]) grip_half_print(false, true);
  translate([40, -55, 0]) grip_half_print(false);
  translate([95, -55, 0]) grip_half_print(true);
  translate([0, -150, 0]) dock_print();
  for (i = [0 : 3]) translate([-52 + i * 35, -215, 0]) knob();
}
module back_plate_print() translate([0, 0, -Z0]) back_plate();
module dock_print() translate([0, 0, -(Z0 - dock_t)]) dock_3030();

if (part == "back_plate") back_plate();
else if (part == "grip_right_upper") grip_half_print(true);
else if (part == "grip_right_lower") grip_half_print(false);
else if (part == "grip_left_upper") grip_half_print(true, true);
else if (part == "grip_left_lower") grip_half_print(false, true);
else if (part == "dock_3030") dock_3030();
else if (part == "knob") knob();
else if (part == "dock_scene") dock_scene();
else if (part == "exploded") exploded();
else if (part == "print_layout") print_layout();
else if (part == "assembly") assembly();
