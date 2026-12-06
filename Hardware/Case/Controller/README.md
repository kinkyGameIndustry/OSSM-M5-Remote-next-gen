# Controller Grips, Magnetic Dock And Knobs

Turns the M5 remote into a gamepad-style controller that snaps magnetically onto the OSSM's
30x30 aluminium extrusion, with knobs you can turn with one finger.

![The remote with grips](images/controller-iso.png)

- **Grips** hug the sides of the case up to the top plate, so your thumbs rest right next to the
  knobs, and slope back and down towards your hands like a game controller's.
- **Back plate** under the case holds 4 magnets and carries the grips.
- **Dock** bolts to a 30x30 extrusion with T-nuts. Its magnets meet the back plate's, the grips
  straddle it and a ledge catches the front edge.
- **Knobs**: a finger dish on top turns them like a crank with one finger, ribs around them grip
  well.

Everything here fits the **existing case**: keep printing `Bottom.stl` (or
`Bottom_Adafruit_Lipo.stl` / `Bottom-Magnets.stl`) and a `TOP-*-Keycap-Standoff.stl`. Not
the curved bottom (`m5_curved w6mm+5.stl`): the back plate needs the flat one.

> These parts are designed from the existing case files and the PCB data, and checked by
> software (fit around every screw, no steep overhangs), but **not test-printed yet**. Print one
> grip half and a knob first and check the fit.

| | |
|---|---|
| ![Top](images/controller-top.png) | ![Side](images/controller-side.png) |
| Thumbs on top of the grips, next to the outer knobs | The grips slope down at 30°, towards your hands |

## Parts

All parts print **without supports**: each has a flat side for the bed and no overhang steeper
than 45° (checked for every STL). STL files are in [`stl/`](stl).

| Part | Qty | Print with | Size (mm) |
|---|---|---|---|
| [`back_plate.stl`](stl/back_plate.stl) | 1 | Bottom face down (as exported) | 142 × 79 × 7 |
| [`grip_left_upper.stl`](stl/grip_left_upper.stl), [`grip_left_lower.stl`](stl/grip_left_lower.stl) | 1 each | Cut face down (as exported) | 48 × 99 × 22 |
| [`grip_right_upper.stl`](stl/grip_right_upper.stl), [`grip_right_lower.stl`](stl/grip_right_lower.stl) | 1 each | Cut face down (as exported) | 48 × 99 × 22 |
| [`dock_3030.stl`](stl/dock_3030.stl) | 1 | Back face down (as exported) | 58 × 78 × 15 |
| [`knob.stl`](stl/knob.stl) | 4 | Standing, dish up (as exported) | Ø23 × 13 |

Each grip is split in two along its slope, so both halves lie flat on the cut: no supports, and
the curved surfaces come out smooth. The two screws per grip hold the halves together.

Suggested settings: PLA or PETG, 0.2 mm layers, 4 walls for the grips and knobs (they take the
force), 20–30 % infill.

![All parts](images/exploded.png)

## Hardware

| Qty | Part | For |
|---|---|---|
| 8 | Disc magnet 10 × 3 mm (N52) | 4 in the back plate, 4 in the dock |
| 4 | M3 heat-set insert (as for the top plate, e.g. ruthex M3 × 5.7) | Grip upper halves |
| 2 | M3 × 20 socket head screw | Grips, rear screw |
| 2 | M3 × 12 socket head screw | Grips, front screw |
| 6 | The case's bottom screws, **5 mm longer** (M3 × 20 → M3 × 25, M3 × 25 → M3 × 30) | Back plate + case |
| 2 | M6 × 12 socket head screw + M6 T-nut for slot 8 | Dock on the extrusion (M5: set `dock_bolt = 5`) |

## Assembly

1. **Magnets.** Glue 4 magnets flush into the pockets on the back plate's bottom, and 4 into the
   dock's top. Mind the polarity: stack all 8 into one column first and mark the top face. Then
   glue the remote's 4 with the marked face out, and the dock's 4 with the marked face in. Then
   they attract in any position.
2. **Inserts.** Press a heat-set insert into each of the 2 holes in the cut face of each upper
   grip half.
3. **Back plate.** Take out the case's 6 bottom screws. Put the back plate under the case (its 6
   pins go into the screw holes), and screw it on with the 5 mm longer screws.
4. **Grips.** Put the lower half against the side of the case, on the back plate's wing, and the
   upper half on top of it. Screw both halves to the back plate from below: the long screw at
   the back, the short one at the front.
5. **Knobs.** Push them onto the shafts (6 mm D-shaft). Too tight or too loose: change
   `shaft_clearance` and print again.
6. **Dock.** Bolt it to the extrusion with T-nuts, the ledge towards where the knobs go.

| | |
|---|---|
| ![Dock](images/dock.png) | ![Dock part](images/dock-part.png) |
| On the extrusion | Magnet pockets, bolt holes and the ledge |

![Knob](images/knob.png)

## Changing It

Everything is in [`controller.scad`](controller.scad) (OpenSCAD 2021 or newer), with
parameters at the top:

| Parameter | Default | |
|---|---|---|
| `magnet_d`, `magnet_h` | 10, 3 | Other magnets |
| `dock_bolt` | 6 | 5 for M5 bolts |
| `dock_profile_axis` | `"y"` | `"x"` when the extrusion runs left to right behind the remote |
| `dock_lip` | 7 | Height of the ledge, 0 for none |
| `grip_slope` | 30 | Angle of the grips; at most 40 to stay printable without supports |
| `GRIP_SPHERES` | | The grip shape: spheres along the slope |
| `knob_d`, `knob_h` | 23, 13 | At most ~24 mm: the knobs sit close together |
| `shaft_clearance` | 0.15 | Fit on the shaft |

Export a part:

```sh
openscad -D 'part="grip_right_upper"' -o stl/grip_right_upper.stl controller.scad
```

Parts: `back_plate`, `grip_left_upper`, `grip_left_lower`, `grip_right_upper`,
`grip_right_lower`, `dock_3030`, `knob`. Previews: `assembly`, `exploded`, `dock_scene`,
`print_layout`.
