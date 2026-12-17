# OSSM M5 Remote

A handheld remote for the [OSSM](https://github.com/KinkyMakers/OSSM-hardware) (and related
ESP-controlled toys), built on an M5Stack Core2 or CoreS3 with four knobs (the outer two can be pressed), a key
and a touch screen. It talks to the machine wirelessly over ESP-NOW: no cable, no app.

![The remote](image/remote.png?raw=true "Remote")

This is a fork of [ortlof/OSSM-M5-Remote](https://github.com/ortlof/OSSM-M5-Remote). It adds
features for the Rust firmware [ossm-rs](https://github.com/kinkyGameIndustry/ossm/tree/feat/websocket-telemetry):
every pattern of the machine, home WiFi, a live viewer on your phone and an encrypted link.
Features marked 🆕 are new in this fork; everything else works as before.

> [!WARNING]
> **Not tested yet.** The firmware in this fork has not been tested on a real M5 remote. It
> builds, but pairing, ESP-NOW control, home WiFi and the viewer QR code are unverified.
> The printed controller case is untested as well.

Questions and ideas: the KinkyMakers Discord (https://discord.gg/MmpT9xE), channel #m5-remote.

**Contents**

- [Which OSSM firmware?](#which-ossm-firmware)
- [Quick start](#quick-start)
- [Knobs and buttons](#knobs-and-buttons)
- [Screens](#screens)
- [🆕 Home WiFi and the live viewer](#-home-wifi-and-the-live-viewer)
- [Troubleshooting](#troubleshooting)
- [Flashing the remote](#flashing-the-remote)
- [Building the hardware](#building-the-hardware)

## Which OSSM Firmware?

The remote does **not** work with the official OSSM firmware. The machine needs one of these:

| Firmware on the OSSM | What works |
|---|---|
| [ossm-rs, this fork](https://github.com/kinkyGameIndustry/ossm/tree/feat/websocket-telemetry), built with WiFi (`OSSM_WEBSOCKET=1`) | Everything: control, 🆕 every pattern of the machine, 🆕 home WiFi, 🆕 live viewer by QR code |
| ossm-rs without WiFi | Control (start/stop, speed, depth, stroke, sensation) and patterns. The WiFi option stays off |
| [OSSM-Stroke](https://github.com/ortlof/OSSM-Stroke) by ortlof ([online flasher](https://openlust.org/lust-remote/lustremote-firmware/)) | The original feature set, including torque, the depth setup and EJECT |

🆕 The remote **detects the firmware by itself** and adapts:

- **ossm-rs** marks its ESP-NOW heartbeat with a command the original protocol does not have
  (older ossm-rs builds are recognised by their Bluetooth service). The remote then shows the
  machine's own pattern list, names the fourth knob per pattern like the live viewer, and hides
  *Setup Torque* and *Set Depth Interactively/Fancy*: ossm-rs has no such settings (its
  *Torque* pattern takes the force from the fourth knob).
- **OSSM-Stroke**, or no machine heard yet: everything as in remote version 2.2.0, with its
  8 patterns, *Setup Torque*, the depth setup and a plain *Sensation*.

The remote remembers the firmware it saw last, so the screens do not change at every start.
The EJECT add-on is not supported with ossm-rs. The cable remote is not used with any of these.

## Quick Start

1. Switch on the OSSM.
2. Switch on the remote. The start screen appears.
3. The remote finds the OSSM by itself within a few seconds and opens the Home screen; top left
   turns green **OSSM** as soon as the machine answers. **Connect** (press the left knob, or tap
   it) searches at once.
4. Turn **Speed**, **Depth** and **Stroke** up from 0 (start slow), then press **Start/Stop**
   (the key in the middle). The first start makes the machine find its zero point (homing); then it
   plays the pattern.
5. Press **Start/Stop** again to stop.

That is all you need for direct use. Home WiFi and the live viewer are optional, see
[below](#-home-wifi-and-the-live-viewer).

## Knobs And Buttons

There are three things to press: the **left outer knob**, the **key** in the middle and the
**right outer knob**. They press the left, middle and right choice at the bottom of the screen.
Everything can also be tapped, unless *Touch Disabled* is set.

| Control | On the Home screen | In lists and menus |
|---|---|---|
| Knob 1 | Speed | |
| Knob 2 | Depth: how far in the machine goes | |
| Knob 3 | Stroke: how long each stroke is | |
| Knob 4 | Sensation: what it does depends on the pattern. 🆕 With ossm-rs it is named like in the live viewer, e.g. *Force* in Torque, *Steps* in Deeper, *Pause length* in Stop'n'Go | Scroll |
| Press left knob | *Pullout* (EJECT only) | Left choice on screen |
| Key (middle) | **Start/Stop** | Middle choice on screen |
| Press right knob | Open *Select Pattern* | Right choice on screen |
| Press right knob, hold | The fourth value back to 0 (neutral) | |
| Press right knob twice | Link depth and stroke: turning depth moves the stroke with it, so the shallowest point stays put. Double press again to unlink | |

Turning a knob quickly changes the value in bigger steps. The remote vibrates on every press (can be switched off in Settings).

## Screens

The images are rendered from the remote's own UI code, so they match the device
(`tools/render-ui/render.sh`). The values shown are examples.

### Start

| | |
|---|---|
| <img src="image/wifi/00-start.png" width="320"> | After switching on. **Connect** looks for the OSSM and opens Home. **Settings** opens the settings. **Demo** opens Home without a machine, to try the remote. |

### Home

| | |
|---|---|
| <img src="image/wifi/01-home.png" width="320"> | The main screen: the four settings, the current pattern and Start/Stop. Speed in mm/s and depth and stroke in mm, up to the machine's own limits. 🆕 With ossm-rs the fourth value shows its name and meaning in the current pattern, like the live viewer (here: the knot's position); with OSSM-Stroke it is *Sensation*. 🆕 Top left shows whether the machine is reachable: green **OSSM** when it answers, with the WiFi symbol when the home WiFi is used. Tap it to show the viewer QR code. |
| <img src="image/wifi/01b-home-no-ossm.png" width="320"> | 🆕 Grey **No OSSM** when the machine has not answered for 12 seconds: it is off, out of range or on another WiFi channel. |

### Select Pattern

| | |
|---|---|
| <img src="image/wifi/01c-patterns.png" width="320"> | Scroll with knob 4, choose with the key in the middle. 🆕 With ossm-rs the list comes from the machine itself, so it always shows all of its patterns (16 today) with their own names, and the chosen pattern is exactly the one that plays. Until the remote has talked to the machine over Bluetooth it shows its own copy of the same list. With OSSM-Stroke the remote's list of 8 is shown, as before. |

### Menu

| | |
|---|---|
| <img src="image/wifi/00b-menu.png" width="320"> | Opens *Select Pattern* and *EJECT Settings* (when EJECT is enabled). Hold the right knob on Home to get here. With OSSM-Stroke also the depth setup and *Setup Torque*, and holding the right knob here restarts the OSSM, as before. |

### Setup Torque

| | |
|---|---|
| <img src="image/wifi/00c-torque.png" width="320"> | How hard the machine may push outward and pull inward (knobs 1 and 4). OSSM-Stroke firmware only: not shown with ossm-rs. |

### Settings

| | |
|---|---|
| <img src="image/wifi/03-direct.png" width="320"> | **EJECT**: enable the EJECT add-on. **Vibrate**: vibrate on button presses. **Touch Disabled**: use only the knobs and buttons. **Dark Mode**. 🆕 **WiFi**: direct or home WiFi, see below. **Save** stores the settings and applies them. |

### EJECT Settings

| | |
|---|---|
| <img src="image/wifi/00d-eject.png" width="320"> | Settings for the [EJECT](https://github.com/ortlof/EJECT-cum-tube-project) add-on (work in progress, not supported in this version). |

## 🆕 Home WiFi And The Live Viewer

By default the remote talks **directly** to the OSSM (ESP-NOW on channel 1), without any WiFi.
That always works and needs no setup.

With **home WiFi**, the OSSM and the remote both join your WiFi network. The remote still
controls the machine directly over ESP-NOW (now on your router's channel), and in addition:

- your phone, tablet or computer can open the OSSM's **live viewer**: the machine's movement in
  real time, the expected trajectory of the pattern, its settings and its status (calibration,
  faults), and optionally control;
- your own apps can connect to the machine (see the
  [ossm-rs docs](https://github.com/kinkyGameIndustry/ossm/blob/feat/websocket-telemetry/docs/websocket-telemetry.md)).

The remote sends the WiFi name and password to the OSSM over Bluetooth, so you never have to
type them into the machine. The Bluetooth link is paired and encrypted first.

### Step 1: Set Up The Network On The Remote (Once)

| | |
|---|---|
| <img src="image/wifi/02-not-configured.png" width="320"> | **Settings → WiFi setup.** This button is shown while no network is set up; the WiFi option itself only appears once one is. |
| <img src="image/wifi/12-wifi-setup.png" width="320"> | **Scan the QR code** with your phone. It joins the remote's temporary setup network (a new password every time) and opens the setup page by itself; otherwise open http://192.168.4.1. Tap the screen to cancel; it also closes after 5 minutes. |
| <img src="image/wifi/14-setup-page.png" width="200"> | **Pick your network** from the list (the networks the remote sees), type the password and press **Save**. |
| <img src="image/wifi/13-wifi-saved.png" width="320"> | **Saved.** The setup network closes. *Setup* next to the WiFi option changes the network later. |

Developers can instead put the network in `src/wifi_secrets.h` (copy
`src/wifi_secrets.example.h`) before flashing; the setup page overrides it.

### Step 2: Switch To Home WiFi

The OSSM accepts a new WiFi choice only **during the first 2 minutes after it is switched on**,
and only while it stands still. This way nobody can change it later without access to the
machine.

| | |
|---|---|
| <img src="image/wifi/03-direct.png" width="320"> | **Direct** (WiFi unticked). The remote does not use the WiFi at all. |
| <img src="image/wifi/06-searching.png" width="320"> | Switch the OSSM on, **tick WiFi and press Save**. The remote joins the network and looks for the OSSM over Bluetooth. |
| <img src="image/wifi/07-joining.png" width="320"> | Paired and encrypted, then the network name and password are sent. The OSSM joins the network right away. |
| <img src="image/wifi/08-connected.png" width="320"> | **Connected.** The machine's address is shown. Both remember the choice and use it at every start. |

### Step 3: Open The Live Viewer

| | |
|---|---|
| <img src="image/wifi/11-viewer-qr.png" width="320"> | **Tap the address** in Settings, or **OSSM** top left on the Home screen, and scan the QR code with your phone. |

The QR code is a link with two secrets:

- the OSSM's **access key**: the connection to the machine is encrypted, and phones or apps
  without the key are refused;
- the **control code**: it lets the phone control the machine too, until the OSSM restarts
  (a new code every start).

Anyone who scans it can watch, and control until the next restart, so only show it to people
you trust. The phone remembers the key, so later http://ossm.local/ is enough to watch.

![The live viewer](https://raw.githubusercontent.com/kinkyGameIndustry/ossm/feat/websocket-telemetry/docs/images/websocket-telemetry/8-status.png)

### Every Start, And Going Back To Direct

| | |
|---|---|
| <img src="image/wifi/04-checking.png" width="320"> | With home WiFi chosen, the remote joins the network at every start (up to 15 seconds). |
| <img src="image/wifi/05-not-found.png" width="320"> | **Not reachable** (router off, out of range): the remote works directly until its next start. The OSSM falls back to direct by itself after 30 seconds, so they still find each other. |
| <img src="image/wifi/09-restart.png" width="320"> | **Too late:** the OSSM was switched on more than 2 minutes ago, or is moving. Switch it off and on, then press Save again. |
| <img src="image/wifi/10-back-direct.png" width="320"> | **Back to direct:** untick WiFi and press Save (within 2 minutes after switching the OSSM on). Both go back to channel 1. |

Staying on the home WiFi uses somewhat more battery.

### How It Fits Together

```mermaid
sequenceDiagram
    participant R as M5 remote
    participant O as OSSM
    participant W as Home WiFi router
    participant P as Phone
    Note over O: switched on: WiFi choice accepted for 2 min
    R->>O: ESP-NOW control (channel 1)
    R->>O: Bluetooth: read pattern list
    Note over R: Settings: tick WiFi, Save
    R->>W: join home WiFi
    R->>O: Bluetooth: pair (encrypted), send network + password
    O->>W: join home WiFi
    O-->>R: Bluetooth (encrypted): address + access key + control code
    R->>O: ESP-NOW control (router channel)
    Note over R: tap status: QR code
    P->>O: http://192.168.1.42/#key=…&code=… encrypted live viewer with control
```

ESP-NOW only works when both sides use the same radio channel. A device connected to a WiFi
network must use the router's channel, which is why the remote joins the network as well.

## Troubleshooting

| You see | What to do |
|---|---|
| Grey **No OSSM** | Is the OSSM on? With home WiFi: is the router on? If the OSSM is in home WiFi mode but the remote is not (or the other way round), they use different channels: choose the same mode on both (Step 2). |
| `WiFi not found: direct` | The remote could not join the network at start. Check the router, or set the network up again (*Setup*). |
| `OSSM not found` | Bluetooth did not find the machine within a minute. Is it on and close by? |
| `OSSM (saved):` and an address | The machine did not answer over Bluetooth, which it turns off once it is on the home WiFi. The address and the viewer QR code are the ones it reported last. |
| `Restart OSSM, then Save` | The 2 minute window has passed, or the machine was moving. Switch the OSSM off and on, press Save. |
| `OSSM: pairing failed` | Try Save again. Restart both if it keeps failing. |
| `OSSM firmware has no WiFi` | The OSSM runs firmware without the WiFi feature. Build ossm-rs with `OSSM_WEBSOCKET=1`. |
| `OSSM: no WiFi, direct` | The OSSM could not join the network within 30 seconds and works directly until its next start. |
| The viewer asks for a key | The page was opened without the QR code. Scan the QR code once, or enter the key from the OSSM's log. |
| The wrong pattern plays | Update the OSSM to this ossm-rs fork: older versions mixed up some patterns. |

## Flashing The Remote

Install [PlatformIO](https://platformio.org/) (or the VS Code extension), connect the remote with
USB and run:

```sh
pio run -e m5stack-cores3 -t upload   # CoreS3 (default)
pio run -e m5stack-core2 -t upload    # Core2
```

To regenerate the screen images in this README after changing the UI:
`pio run -e m5stack-cores3 && tools/render-ui/render.sh`.

The link to the OSSM (ESP-NOW packets, Bluetooth service, pattern list, names of the fourth
value) is tested on a computer against the ossm-rs firmware's own code, without hardware:
`test/run.sh`, see [test/README.md](test/README.md).

# Building The Hardware

### Assembly instructions: [Click here!](Assembly.md)

### 🆕 Controller grips, magnetic dock and finger-friendly knobs

Optional printed parts that turn the remote into a gamepad-style controller: grips where your
thumbs rest next to the knobs, a back plate with magnets, a dock for the OSSM's 30x30 aluminium
extrusion, and knobs with a finger dish. They fit the existing case and print without supports.
See [Hardware/Case/Controller](Hardware/Case/Controller/README.md).

<img src="Hardware/Case/Controller/images/controller-iso.png" width="480">

## Bill Of Materials for sourcing Electrical Components

Both the M5Stack Core2 and CoreS3 are supported.

BOM is on Octopart for Easy Sourcing: https://octopart.com/bom-tool/rURYMuwB

PCB Files are located in the /OSSM-M5-Remote/Hardware/PCB folder if you want to make one yourself or use a different manufacturer other than PCBWay.

## Additional parts needed that are not PCB:  

| Quantity | Part | Sourcing EU | Price € |
|----------|------|-------------|---------|
| 1x | M5Stack CoreS3 SE | https://www.digikey.de/de/products/detail/m5stack-technology-co-ltd/K128-SE/23628221?s=N4IgTCBcDaILIFYDKAXAhgYwNYAIDCA9gE4CmSAzDkgKIgC6AvkA | 43 € |
| 2x | M3x25mm Hex Head Cap Bolt | https://www.amazon.de/Edelstahl-Innensechskant-Bolzenset-Eisenrahmen-Mechanischer-Innensechskantschraube-Mutternset/dp/B07PPFT871/ | 12,97 € |
| 4x | M3x20mm Hex Head Cap Bolt | Comes as part of the set mentioned above | " | 
| 4x | Heat Set inserts M3 | https://www.amazon.de/ruthex-Gewindeeinsatz-St%C3%BCck-Gewindebuchsen-Kunststoffteile/dp/B08BCRZZS3 | 8,99 € |
| 1x | 3,7v 2000mAh Lipo Batterie Size 34,5 mm x 10,6 mm x 56 mm | https://www.amazon.de/EEMB-103454-2AhLithium-Schutzplatine-Isolationsbeschichtung/dp/B08214DJLJ/ | 14,89 € |
| 4x | Encoder Knob Bought or 3D Printed | https://de.aliexpress.com/item/1005001394286414.html | 5 € |
| 1x | OSSM M5 Remote PCB | KinyMaker Discord #M5-Remote Channel or https://www.pcbway.com/project/shareproject/M5Stack_Core2_Remote_Plattform_2cb5bac0.html | 15 € |

--------------------------------------------

| Quantity | Part | Sourcing US | Price $ |
|----------|------|-------------|---------|
| 1x | M5Stack CoreS3 SE | https://www.digikey.de/de/products/detail/m5stack-technology-co-ltd/K128-SE/23628221?s=N4IgTCBcDaILIFYDKAXAhgYwNYAIDCA9gE4CmSAzDkgKIgC6AvkA | $47|
| 2x | M3x25mm Hex Head Cap Bolt | https://www.amazon.com/dp/B09NR8X2LV | $17.99 |
| 4x | M3x20mm Hex Head Cap Bolt | Comes as part of the set mentioned above | " | 
| 4x | Heat Set inserts M3 | https://www.amazon.com/ruthex-M3-Threaded-Inserts-RX-M3x5-7/dp/B08BCRZZS3 | $10.99 |
| 1x | 3.7v 2000mAh Lipo Battery Size 34.5 X 56 X 10.6 mm (The wires will need to be reversed in the connector on this one! See Assembly instructions for more info.) | https://www.amazon.com/EEMB-2000mAh-Battery-Rechargeable-Connector/dp/B08214DJLJ/ | $14.99 |
| 4x | Encoder Knob Bought or 3D Printed | https://www.aliexpress.us/item/3256801207971662.html?gatewayAdapt=deu2usa4itemAdapt | $5.00 |
| 1x | M5 Remote PCB | KinyMaker Discord #M5-Remote Channel or https://www.pcbway.com/project/shareproject/M5Stack_Core2_Remote_Plattform_2cb5bac0.html | $30.00 |

## 3D Printed Parts Needed:

| Quantity | Part | Information |
|----------|------|-------------|
| 1x | M5_curved_w6mm+5.stl Thanks to "Hoodlatch" KM Discord | There is a specific version for the wider Adafruit LIPO battery. Print with the base side facing down, 6 walls 20% Infill | 
| 1x | TOP-*-Keycap-Standoff.stl | Top Depends on your Keycap: Cherry or DSA (DSA is wider) | 
| 4x | M5_Remote_Knob_Customizable.scad | If you go for the 3d Printed knobs |

Filament - A good quality PLA works well. While there are no threads it is recommended that your printer is well calibrated.  

## Licence

CC BY-SA 4.0, see [LICENCE.txt](LICENCE.txt). Original remote by [ortlof](https://github.com/ortlof/OSSM-M5-Remote).
