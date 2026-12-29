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
> **Partly tested.** The CoreS3 firmware runs on a real remote, and the link to the OSSM is tested
> against the ossm-rs firmware's own code. Torque, streaming, pulling out and updating the OSSM from
> the remote are only tested against simulated machines so far, and the Core2 build and the printed
> controller case are untested. [What the machine says](#-what-the-machine-says),
> [adding WiFi in one go](#step-1-add-your-wifi) and [connecting OST without a key](#-connecting-ost-and-the-ossm)
> work on a real CoreS3 and OSSM. New in 2.7.6: a new remote [helps you set up](#-the-first-start), and the OSSM can have [a name of its own](#-a-name-for-the-ossm).
> Try new things with nobody on the machine first.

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
  machine's own pattern list, names the fourth knob per pattern like the live viewer, and uses its
  own [screens](#screens), with Torque and streaming.
- **OSSM-Stroke**, or no machine heard yet: everything as in remote version 2.2.0, with its
  own screens, 8 patterns, *Setup Torque*, the depth setup and a plain *Sensation*.

The remote remembers the firmware it saw last, so the screens do not change at every start.
The EJECT add-on is not supported with ossm-rs. The cable remote is not used with any of these.

## Quick Start

### 🆕 The First Start

A new remote asks what it needs to know. Nothing moves meanwhile, STOP always works, and **Later** (the middle key) skips it.

| | |
|---|---|
| <img src="image/wifi/92-start-search.png" width="320"> | 1. Switch on the OSSM. The remote finds it by itself. |
| <img src="image/wifi/93-start-name.png" width="320"> | 2. Keep its name, or [give it another one](#-a-name-for-the-ossm). With OSSM firmware before 2.5.0-test.24 this is skipped. |
| <img src="image/wifi/94-start-use.png" width="320"> | 3. How will you use it? **Just this remote** needs nothing else and is the easiest. **Also my phone** [adds your WiFi](#step-1-add-your-wifi) and shows the QR code of the live viewer. **Also streaming, OST** adds your WiFi and brings you to [Connect OST](#-connecting-ost-and-the-ossm). |
| <img src="image/wifi/98-start-ready.png" width="320"> | 4. Ready: what the controls do. |

When the WiFi does not work, choose **Use directly**: the remote works without it. After a power cut the remote goes on
where it was. **Settings → Set up again** asks everything once more; what you have stays until you choose something else.
A remote that was in use already does not ask anything after an update.

### Every Time

1. Switch on the OSSM.
2. Switch on the remote. The start screen appears.
3. Wait for the OSSM to answer. On **Control**, if the middle key says **Connect**, press it
   to open **Connections** and choose **Reconnect**. Connecting by itself never starts motion.
4. Turn **Speed**, **Depth** and **Stroke** up from 0 (start slow), then press **Start**
   (the key in the middle). The first start makes the machine find its zero point (homing); then it
   plays the pattern.
5. Press the same key, now a red **STOP**, to stop. 🆕 Use Menu to [pull out](#pulling-out).

That is all you need for direct use. Home WiFi and the live viewer are optional, see
[below](#-home-wifi-and-the-live-viewer).

## Knobs And Buttons

There are three things to press: the **left outer knob**, the **key** in the middle and the
**right outer knob**. They press the left, middle and right choice at the bottom of the screen.
Everything can also be tapped, unless the touch screen is switched off in Settings, and lists can
be scrolled with a finger. With ossm-rs they always do the same thing:

| Control | On Control | In the menu and lists |
|---|---|---|
| Knob 1 | Speed | |
| Knob 2 | Depth: how far in the machine goes | |
| Knob 3 | Stroke: how long each stroke is | |
| Knob 4 | What it does depends on the pattern and is named like in the live viewer, e.g. *Steps* in Deeper | Scroll, or change the value |
| Press left knob | Menu | Back, or cancel |
| Key (middle) | **Start**, and a red **STOP** while something moves the machine | **STOP** as well, else back to Control |
| Double-click physical STOP while running | Pull out after confirmed standstill (device link and WiFi required) | Stop again |
| Hold the key | 🆕 [Motor off](#motor-off) | The same |
| Press right knob | Patterns, or [what you choose](#settings) | OK |
| Hold right knob, turn knob 1 | 🆕 The speed changes 2x or 3x as fast (choose in Settings; also for the speed on Comfort limits). **2x** or **3x** shows next to the speed while you hold it | |
| Hold left knob, turn knob 4 | 🆕 The **Force** of [Torque](#torque), in steps of 1%, on every screen. Holding shows it | The same |
| Press right knob, hold | The fourth value back to neutral, when you let go | What the chosen setting does |
| Press right knob twice | Link depth and stroke: turning depth moves the stroke with it, so the shallowest point stays put. Double press again to unlink | Straight back to Control |

A short press opens Menu or Patterns. Once Torque or the speed multiplier appears, releasing the knob cannot open a menu. Holding the physical left knob never triggers EJECT.

Turning a knob quickly changes the value in bigger steps. A Core2 vibrates on every press, and a
tap on the screen gives a short sound (both can be changed in Settings). With OSSM-Stroke the buttons and screens are those of version 2.2.0:
Start/Stop in the middle, *Select Pattern* on the right knob and the menu by holding it.

### 🆕 What The Machine Says

With an ossm-rs that supports it, the remote no longer
guesses what the machine does: the machine tells it, over the same direct link. No setup, and no
home WiFi needed.

| | |
|---|---|
| <img src="image/wifi/60-machine-ready.png" width="320"> | In the place of **OSSM**: *Ready*, *Calibrating*, *Active*, *Paused*, *Fault* with the reason, or *Unknown* when the machine was not heard for 3 seconds. The colour is still that of the connection. |
| <img src="image/wifi/60c-machine-active-viewer.png" width="320"> | Who operates it, when that is not this remote. |
| <img src="image/wifi/60h-machine-unknown.png" width="320"> | Without a recent answer there are no values, the knobs change nothing, and the key is always STOP. |
| <img src="image/wifi/60i-machine-stop-not-confirmed.png" width="320"> | STOP is repeated until the machine confirms that it stands still. If that takes more than 2 seconds the remote warns. |

- When it connects, the remote **takes over** the machine's pattern, speed, depth and stroke. It
  never sends its own old ones, and follows what is changed elsewhere.
- The key says **Start** or **STOP**, whichever it does. After a failed homing it says **Start**,
  which homes again.
- Your own [highest speed and depth](#-settings-on-a-computer) limit what you set on the remote. Did another app
  set more? Then Start first brings it down to them.

With an older ossm-rs, and with OSSM-Stroke, everything works as before.

### 🆕 One Of You Operates

With OSSM firmware 2.5.0-test.22 or newer, only one of the remote, OST, the live viewer and other apps operates the
machine. Everyone else watches, and everyone can stop it.

| | |
|---|---|
| <img src="image/wifi/60g-notice.png" width="320"> | Someone else operates: the knobs change nothing, and the screen says who does. STOP always works. |
| <img src="image/wifi/60h-take-over.png" width="320"> | **Start** asks whether to take over. The machine pauses first, and the other one is told. Nothing starts: press **Start** once more for that. |

When whoever operates loses the connection, the machine pauses. Someone who only watched can come and go.

### 🆕 A Name For The OSSM

With OSSM firmware 2.5.0-test.24 or newer: **Settings → Connections → More → Rename OSSM**, or in
[Web settings](#-settings-on-a-computer), in the live viewer and in OST.

<img src="image/wifi/90b-name-typed.png" width="320">

Type on the screen, or turn the right knob to a key and press it. At most 20 characters, without accents. An empty name
brings the usual one back. The OSSM keeps the name, so the remote, the viewer and OST show the same one, and others on
your WiFi can see it. Where you choose an OSSM the four characters stay next to it, such as *Bedroom • 42AB*. The address
`ossm.local` stays the same.

### 🆕 Swiping And Touch Off

A bar on the right shows your position in lists that extend beyond the screen. It moves as you swipe or turn the right knob.

**Swipe up** to go back to Control from any screen. In a list that scrolls, such as Settings, start at
the keys at the bottom, left or right of START/STOP.

Swipe down from the top edge on Control or Streaming for **Quick settings**, and up to close it. In
**Settings → Swipe down** you can let it open another screen instead, or turn it off.

| | |
|---|---|
| <img src="image/wifi/39-quick.png" width="320"> | **Quick settings** has six tiles. Tap to use one or hold it to replace it, even when it is grey. You can also turn the right knob to select a tile and hold the knob to edit it. |
| <img src="image/wifi/39b-quick-choice.png" width="320"> | Scroll to choose a setting or a link. The check marks the current choice. Back cancels. Choices depend on the hardware and whether Streaming is enabled. |
| <img src="image/wifi/39c-quick-custom.png" width="320"> | Here WiFi replaces Streaming limits. The remote saves the layout automatically. |
| <img src="image/wifi/41-swipe.png" width="320"> | What a swipe down does |
| <img src="image/wifi/40-home-no-touch.png" width="320"> | With **Touch screen** off the keys at the bottom are smaller. Above them is what turning each of the four knobs does, in them what pressing the left knob, the key and the right knob does. The two middle knobs cannot be pressed. |

### 🆕 Pulling Out

On Control, press the physical STOP key twice quickly while running. The first press stops immediately. The display offers Pull out for 400 ms after release. The second requests Pull out only after confirmed standstill. A third press cancels a pending request. Repeated touchscreen STOP never requests movement.

Alternatively, once stopped, select **Menu → Pull out** and confirm with the right knob or touchscreen. The
machine moves all the way out at 100 mm/s and stays there. Speed, depth and stroke are
kept: **the next Start goes in again with them**. Until then the OSSM itself stays at depth 0. STOP also stops this. Just after a STOP the key never starts
the machine.

This needs ossm-rs 2.4 or later on the home WiFi and its [key on the remote](#-connecting-ost-and-the-ossm).
It is not possible while another app controls the machine, or after stopping a show in OST: that
switches the motor off, so pull the machine back by hand.

### 🆕 Motor Off

Hold the key until the countdown ends to request motor shutdown. **Off request** only means a request was made. Check the **Motor off** status on the machine before handling it. A plain STOP only pauses: the motor then keeps holding the rod.
STOP itself works as soon as the key goes down, so holding it does not delay stopping. The top line
shows **Motor off**, and speed, depth and stroke go to 0: turn them up again after the next Start. Letting go of a
held key never starts the machine.

<img src="image/wifi/48-home-hold.png" width="320">

This needs the home WiFi and the OSSM's [key on the remote](#-connecting-ost-and-the-ossm), and also works
while another app is in control. Without them the machine only pauses, and the remote says so.

## Screens

The images are rendered from the remote's own UI code, so they match the device
(`tools/render-ui/render.sh`). The values shown are examples. These are the screens with ossm-rs.

### Control

| | |
|---|---|
| <img src="image/wifi/boot-2500.png" width="320"> | 🆕 While switching on, with a short tune. Any press skips it. **Settings → Start-up sound** turns the tune off and on. |
| <img src="image/wifi/61-power-off-3.png" width="320"> | 🆕 **Switching off**: hold the power button on the side for 6 seconds. The ring counts down; let go and the remote stays on. A running machine is stopped first. An older Core2 (with an AXP192) also takes 6 seconds, but without the countdown: it cannot tell when its button is let go. |
| <img src="image/ux-2.7.6/01-home.png" width="320"> | The main screen: pattern, speed (mm/s), the pattern's own value, and depth and stroke (mm) as the part of the rail that is used. Tap the pattern to choose another. |
| <img src="image/wifi/01f-home-teasing.png" width="320"> | Teasing Pounding and Half'n'Half show which direction is faster. Longer values use smaller text to stay above the slider. |
| <img src="image/wifi/01b-home-charging.png" width="320"> | While charging the battery is green with a ⚡ and keeps filling up. Otherwise it is green too, orange below 30% and red below 15%. |
| <img src="image/wifi/56-no-battery.png" width="320"> | A red battery with a cross: the M5 is not on the remote's PCB, which has the battery. |
| <img src="image/wifi/57-no-pcb.png" width="320"> | Without the PCB the remote tells after switching on that it is meant to be used with it. |
| <img src="image/ux-2.7.6/01g-home-pull-out.png" width="320"> | The first physical STOP press shows Pull out while the second click is available. |
| <img src="image/ux-2.7.6/01i-confirm-pull-out.png" width="320"> | **Menu → Pull out** asks before moving. |
| <img src="image/ux-2.7.6/01b-home-no-ossm.png" width="320"> | The top bar, from left to right: the network, **OSSM**, **OST**, the force of Torque and the battery. The WiFi symbol is your home WiFi, with more arcs for a better signal; the Bluetooth symbol is the direct connection without a network (technically ESP-NOW). Each has the colour of its own connection. Green: connected. Yellow: connecting. Red: not connected; for the OSSM because it is off, out of range or on another WiFi channel. **OST** is hidden when streaming is off in Settings or OST was never connected, and grey until you open Streaming. An orange eye: OST or another app is in control (the remote and its STOP still work). When the motor is off or the OSSM has an error, that is shown instead of **Torque %**. The other screens show the network, OSSM and OST next to the battery; Settings and its screens only the battery. |

### Menu

| | |
|---|---|
| <img src="image/ux-2.7.6/00b-menu.png" width="320"> | Press the left knob on Control. Every tile shows its current value. |
| <img src="image/wifi/01c-patterns.png" width="320"> | **Patterns**: the list comes from the machine itself. Until the remote has talked to it over Bluetooth, its own copy of the same list is shown. The six newest patterns (Random, Echo, Black Hole, Teleport, Pinball and Heartbeat) are marked *Experimental* and need OSSM firmware that has them. |
| <img src="image/wifi/01i-pattern-preview.png" width="320"> | Hold a pattern for 1.2 seconds or pause for 1.2 seconds after turning the right knob. The dot follows a five-second example recorded at 75% depth, 55% stroke, 45% speed and neutral sensation. Previewing sends no command. Swipe left for the next preview or right for the previous one, or turn the right knob. Browsing wraps around. Press Back to return to the list or Select (right knob) to choose the displayed pattern. Patterns without a recording still work with a short tap. |

### 🆕 Torque

| | |
|---|---|
| <img src="image/wifi/20-torque.png" width="320"> | Torque lets the machine give way when it meets resistance. It works with every pattern and can be changed while it runs. **Resistance** is one of the live viewer's profiles: Soft, Balanced, Firm or Persistent. |
| <img src="image/wifi/52-force.png" width="320"> | 🆕 Hold the left knob and turn the right one: the force, on every screen. |
| <img src="image/wifi/45b-home-resistance.png" width="320"> | 🆕 With Torque on, Control shows how much the rod is held back: green, orange, then red. At 100% Torque reacts. With OSSM 2.5 and newer it is the same number as in the live viewer. |
| <img src="image/wifi/45c-home-giving-way.png" width="320"> | And what it does about it: **Giving way**, **Holding back**, **Retry 2 of 3**, and **Shorter stroke** when it turns earlier from then on. The Torque screen shows the same bar. |
| <img src="image/wifi/21-torque-force.png" width="320"> | **Force**: 1–100%. Turn knob 4 or tap − and +; it is sent when you press OK. |

The bar is not a measured force: the machine compares where the rod is with where it should be.

Needs ossm-rs 2.4 or later on the home WiFi, and its [key](#-connecting-ost-and-the-ossm) once. While another
app controls the OSSM, such as OST during a show, Torque can only be changed there.

### 🆕 Streaming (OST)

| | |
|---|---|
| <img src="image/wifi/22-streaming.png" width="320"> | The basic controls of [OSSM Streaming Tools](https://github.com/kinkyGameIndustry/ossmstreamingtools): start, pause and skip, the OBS scene, votes, the wheel and the queue. OST only shows what is set up there. |
| <img src="image/wifi/23-streaming-start.png" width="320"> | Everything that makes the machine move asks first. |
| <img src="image/ux-2.7.6/38-limits.png" width="320"> | 🆕 **Comfort limits**: change them during the show: the right knob chooses one, the left knob changes it. Needs an OST that has **May change the comfort limits** for the remote, under Settings → Phone & TV. |
| <img src="image/wifi/24-scenes.png" width="320"> | Choosing the OBS scene. |

During a show the middle key is **STOP** on every screen: it stops the machine directly and the show in OST.

Streaming is an [add-on](#-add-ons). While it is off there is no tile, and the remote does not connect to OST.

### 🆕 When A Limit Stops You

A limit can come from the remote's own [highest speed and depth](#-settings-on-a-computer), from the safety limits of
the OSSM, or from the force of Torque. Turning a knob further than a limit allows says why it stops:

| | |
|---|---|
| <img src="image/wifi/62-limit-notice.png" width="320"> | The first time: which limit it is. |
| <img src="image/wifi/62c-limit-ossm.png" width="320"> | When you try again within 10 seconds: **Keep** the limit, or raise it by 10%. The higher limit is saved. The machine does not go faster until you turn the knob again. |
| <img src="image/wifi/62d-limit-moving.png" width="320"> | A safety limit of the OSSM can only be raised while the machine stands still. |

After **Keep** the remote does not ask again for 30 seconds. Lowering a limit again: the remote's own under
**Web settings**, those of the OSSM in the live viewer under **Settings → Safety limits**.

### Settings

| | |
|---|---|
| <img src="image/ux-2.7.6/26-settings.png" width="320"> | The heading follows the selected group. Look for Connections, Controls, Screen & sound or System. Every change is saved right away. **Vibrate** is only shown on a remote with a vibration motor: a Core2 has one, a CoreS3 does not. |
| <img src="image/wifi/35-touch-sound.png" width="320"> | 🆕 **Sounds**: the sound of a tap on the screen, how loud, and a sound when the battery is full. That one needs the remote to be switched on while it charges; the battery then also shows **Full**. |
| <img src="image/wifi/36-shortcut.png" width="320"> | 🆕 **Right knob opens**: where pressing the right knob on Control goes. Press it twice, or Back, to return to Control. |
| <img src="image/wifi/33-settings-help.png" width="320"> | 🆕 Hold your finger still on a setting for 1.2 seconds to read what it does. Scrolling cancels the hold. You can also hold the right knob. This also works in Torque and WiFi. |
| <img src="image/ux-2.7.6/26b-settings-end.png" width="320"> | The rest of the settings, with **Add-ons** and **Set up again**. |
| <img src="image/wifi/27-charge.png" width="320"> | 🆕 **Charge current**. Do not choose more than the battery is rated for: too much can damage it or cause a fire. With 100 mA a 2000 mAh battery takes about a day. |

### 🆕 Add-ons

**Settings → Add-ons** has what not everybody uses. Both are off on a new remote.

| | |
|---|---|
| <img src="image/wifi/82-addons.png" width="320"> | Select an add-on to read what it does, then choose Enable, Disable or Cancel. **OSSM Streaming Tools** (OST, unreleased) adds the Streaming screen and **Connect OST**. A remote that was linked to OST before keeps it on. **EJECT** is for OSSM-Stroke; with ossm-rs, holding the touchscreen Menu button on Control sets depth and stroke to 0 when it is on. |

### 🆕 Settings On A Computer

**Settings → Web settings** shows an address and a code. Open the address in a browser on a
computer (or scan the code with a phone) on the same WiFi; nothing has to be installed.

<img src="image/wifi/pc-settings.png" width="640">

| | |
|---|---|
| <img src="image/ux-2.7.6/49-web.png" width="320"> | The page stays on after you close this, until 30 minutes without use, five wrong codes or a restart. |
| <img src="image/wifi/50-theme-control.png" width="320"> | **Look**: a theme or your own colours, live on the remote. STOP stays red and Start green. |

- **Start-up**: your own sound (any audio file your browser can read, cut to at most 8 seconds), the line
  under the logo, and the animation and sound on or off.
- **Settings**: the name of the OSSM, all settings of the remote, and some that are only here: how long to hold the key for
  motor off, and a highest speed and depth for the knobs of
  this remote. Those limits do not count for other apps or OST.
- **Updates**: of the remote and the OSSM, from GitHub or from a `-ota.bin` file.
- **More**: connect OST or the OSSM, and save or restore the settings as a file.

The page is in English or Dutch. It uses plain HTTP on your own network, so only open it on a WiFi you
trust. It never shows the WiFi password or the OSSM's key and code.

## 🆕 Connecting OST And The OSSM

With OSSM firmware 2.5.0-test.20 or newer you do not copy a key. The remote gets the OSSM's key when it
[sets up the WiFi](#-home-wifi-and-the-live-viewer), and lets apps in from here:

| | |
|---|---|
| <img src="image/wifi/76-add-open.png" width="320"> | 1. **Settings → Add-ons**: turn **OSSM Streaming Tools** on and choose **Connections → Apps → Connect OST**, with the machine standing still. In [OSSM Streaming Tools](https://github.com/kinkyGameIndustry/ossmstreamingtools) choose **Add OSSM** and pick yours. |
| <img src="image/wifi/77-ask-pair.png" width="320"> | 2. Both screens show the same code. **Allow** only if they are the same. You type it nowhere. After 60 seconds the request expires. |
| <img src="image/wifi/81-ask-control.png" width="320"> | 3. OST may now watch. When it asks for control you allow that here too. Nothing moves until you press START in OST, and STOP on the remote keeps working. |
| <img src="image/ux-2.7.6/71-apps.png" width="320"> | The apps that were let in, at most eight. Press one to forget it: it is out at once. |
| <img src="image/wifi/73-new-key.png" width="320"> | **New access key** ends everything that still uses the old one: viewer links, QR codes and typed-in keys. The apps in the list stay. Other remotes set up the WiFi again. |

### Streaming On The Remote, And Older OSSM Firmware

The Streaming screen and the comfort limits on the remote need a link from OST once. With older OSSM firmware, Torque
needs one from the OSSM as well. Both the remote and the computer must be on your home WiFi.

1. On the remote: **Connections → Apps → Use OST from here**, or with older OSSM firmware **Settings → Connections → More → Connect with a link**.
2. Open the address on its screen in a browser and enter its code.
3. Paste a link and press **Connect**:
   - **OST**: in its settings, under *Phone or tablet*, allow phones and tablets on your network,
     choose *Show QR code* and then *Copy link*;
   - **OSSM** (Torque, pulling out, updating the OSSM): the viewer link
     `http://ossm.local/#key=...&code=...`, or only `key=...&code=...` with the access key and the control code.

<img src="image/wifi/28-connect.png" width="320">

The keys stay on the remote. The connection to the OSSM is encrypted; the one to this page and to OST is not,
so use them on your own network. The remote takes one of the OSSM's three app connections.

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

### Step 1: Add Your WiFi

🆕 Once, for the remote and the OSSM together. Switch both on and leave the machine stopped.

| | |
|---|---|
| <img src="image/wifi/02-not-configured.png" width="320"> | **Menu → Connections → Add WiFi.** |
| <img src="image/wifi/12-wifi-setup.png" width="320"> | **Scan the QR code** with your phone. It joins the remote's temporary setup network and opens the setup page by itself. If it does not: open http://192.168.4.1. Tap the screen to cancel; it also closes after 5 minutes. |
| <img src="image/wifi/14-setup-page.png" width="200"> | **Choose your network** (2.4 GHz), type its password and press **Connect**. The setup network closes, and your phone goes back to its own WiFi. |
| <img src="image/ux-2.7.6/13a-progress-test.png" width="320"> | From here the remote does the rest and shows what it does. First it tries the network itself. |
| <img src="image/wifi/13b-progress-prepare.png" width="320"> | It asks the OSSM to get ready. An OSSM that is on another network restarts for this. |
| <img src="image/wifi/13c-progress-send.png" width="320"> | The network goes to the OSSM over Bluetooth, paired and encrypted. |
| <img src="image/wifi/13f-progress-done.png" width="320"> | **Connected**: the OSSM answered on the new network. |

There is no second Save and no time limit after switching on. The network you had stays in
use until the new one works for both. After a wrong password, a router that is off or a power cut
halfway, they go back to it, or work directly.

| | |
|---|---|
| <img src="image/wifi/13g-progress-password.png" width="320"> | It says what went wrong. **Try again** goes on from there, **Other WiFi** takes another network, **Use directly** works without WiFi. |
| <img src="image/wifi/13h-progress-restart.png" width="320"> | Only when the OSSM is on a network and this remote does not have its key: switch the OSSM off and on. That shows that the machine is yours. |

**Improv via BLE** does the same without the setup network: select **OSSM-M5-Remote** in an
[Improv Wi-Fi](https://www.improv-wifi.com/ble/) client that supports encrypted BLE writes, accept
pairing and send the network within two minutes. The OSSM follows by itself.

<img src="image/wifi/12b-improv.png" width="320">

Developers can instead put the network in `src/wifi_secrets.h` (copy
`src/wifi_secrets.example.h`) before flashing; the setup page overrides it.

An OSSM with older firmware takes a network only over Bluetooth, during the first 2 minutes after it
is switched on or while it is not on a WiFi. Update the OSSM first if you can.

### Step 2: Change Or Repair A Connection

**Menu → Connections**, or **Settings → Connections**. What can break a connection works only while the
machine stands still. **Cancel** keeps what you had.

| | |
|---|---|
| <img src="image/ux-2.7.6/08-connected.png" width="320"> | The line at the top is what the OSSM confirmed. **Change WiFi** is always here, also while you work without it. |
| <img src="image/wifi/08d-more.png" width="320"> | **More** has the rest. You only need it when something is wrong. Hold a line to read what it does. |
| <img src="image/wifi/14-status.png" width="320"> | **Connection status**: the channel, the addresses and the last error, with **Try again**. |
| <img src="image/wifi/14d-pair.png" width="320"> | **More → Choose OSSM** looks on every channel. The remote changes over only when the one you choose answers. The four characters come from the OSSM's address, so they never change. |

| Choose | What it does |
|---|---|
| **Change WiFi** | Step 1 again, for another network or password. |
| **Use home WiFi** | Only while you work without it: both go back to the network they know. |
| **More → Work without WiFi** | Both leave the WiFi. They keep the network. |
| **More → Reconnect** | Looks for the OSSM on every channel. Nothing else changes. Also on the first screen while the OSSM is not connected. |
| **More → Rename OSSM** | Gives the OSSM [a name](#-a-name-for-the-ossm). Also while the machine moves. |
| **More → Forget OSSM** | The remote forgets which OSSM is its own, and its key. The WiFi stays. |
| **More → Erase WiFi** | Both forget the network. The pairing stays. |

### Step 3: Open The Live Viewer

Viewer appears only while the OSSM answers on home WiFi and the remote has received
authenticated data from its live connection. The QR code uses the IP address of that
connection. If the connection drops, the QR code closes and a saved Viewer shortcut
shows **Offline** until the OSSM reconnects.

| | |
|---|---|
| <img src="image/wifi/11-viewer-qr.png" width="320"> | **Menu → Viewer**, or tap the top line of Control, and scan the QR code with your phone. |

The QR code is a link with two secrets:

- the OSSM's **access key**: the connection to the machine is encrypted, and phones or apps
  without the key are refused;
- the **control code**: it lets the phone control the machine too, until the OSSM restarts
  (a new code every start).

Anyone who scans it can watch, and control until the next restart, so only show it to people
you trust. The phone remembers the key, so later http://ossm.local/ is enough to watch.

![The live viewer](https://raw.githubusercontent.com/kinkyGameIndustry/ossm/feat/websocket-telemetry/docs/images/websocket-telemetry/8-status.png)

### Every Start

The remote looks for its OSSM on every channel and joins it there. So the order in which you switch on the
OSSM, the remote and the router does not matter, and a router that chooses another channel is followed.

| | |
|---|---|
| <img src="image/wifi/03-direct.png" width="320"> | **Direct**, without WiFi. |
| <img src="image/wifi/05-no-access-point.png" width="320"> | **Too far from the access point the OSSM uses**, for example in a mesh. The remote stays with the OSSM: control works, but Streaming, Torque and the viewer need you closer to it. |

When the router is off, the OSSM falls back to direct after 30 seconds and tries the WiFi again later. The
remote follows it both ways.

Staying on the home WiFi uses somewhat more battery.

### How It Fits Together

```mermaid
sequenceDiagram
    participant R as M5 remote
    participant O as OSSM
    participant W as Home WiFi router
    participant P as Phone
    R->>O: ESP-NOW control (channel 1)
    Note over R: Add WiFi: network and password from the phone
    R->>W: try the network
    R->>O: ESP-NOW: get ready for setup (only at standstill)
    R->>O: Bluetooth: pair (encrypted), send network + password
    O->>W: join home WiFi
    O-->>R: Bluetooth (encrypted): address + access key + control code
    R->>W: join on the same access point channel
    O-->>R: ESP-NOW: on the network (router channel)
    Note over R,O: only now both keep the network
    Note over R: Viewer: QR code
    P->>O: http://192.168.1.42/#key=…&code=… encrypted live viewer with control
```

ESP-NOW only works when both sides use the same radio channel. A device connected to a WiFi
network must use its access point's channel, which is why the remote follows the OSSM's channel.

## Troubleshooting

| You see | What to do |
|---|---|
| **Stop not confirmed** | 🆕 The remote sent STOP but did not hear that the machine stands still. If it keeps moving, switch off its power. |
| STOP turns into **Start** by itself | 🆕 The OSSM stopped on its own, for example because Torque met too much resistance. Look why first: Start goes on with the same speed, depth and stroke. With an older ossm-rs this needs the OSSM's [key on the remote](#-connecting-ost-and-the-ossm). |
| Red **Error: restart OSSM**, or **Fault** with a reason | 🆕 The OSSM switched its motor off after an error and refuses to start. Press the key to read what it is, check the motor, and switch the OSSM off and on. |
| Red **OSSM Not connected** | Is the OSSM on and near? Then **Menu → Connections → Reconnect**. Another OSSM than before: **More → Choose OSSM**. |
| **Wrong password** or **Network not found** | The remote could not join. Nothing was changed. The network must have 2.4 GHz. |
| **OSSM not on WiFi** | The remote could join the network, the OSSM could not. Is the WiFi good enough where the machine stands? |
| **Machine not ready** | Connections change only while the machine stands still. Stop it and try again. |
| **Bluetooth failed** | Hold the remote closer to the OSSM and try again. Restart both if it keeps failing. |
| **The OSSM has a new key** | It was erased or replaced. Choose **More → Choose OSSM** first. |
| **Not confirmed yet** | The OSSM got the network but is not heard on it yet. The remote keeps looking. Check the router. |
| **OSSM needs an update** | Older firmware takes another network only while it is not on one. Update it, or switch the router off for a minute. |
| *WiFi too weak here* | See [Every Start](#every-start). |
| *on the WiFi, no live view* | Control works. A guest network or *client isolation* on the router can block the live view. |
| The viewer asks for a key | The page was opened without the QR code. Scan the QR code once, or enter the key from the OSSM's log. |
| OST cannot find the OSSM | Type the address from **Connections → Apps**, or from **Connection status**, in OST. A guest network can keep them apart. |
| **The key is needed first** | This remote does not know the OSSM's key. Choose **Set up**: that sets up the WiFi again and gets the key. |
| The wrong pattern plays | Update the OSSM to this ossm-rs fork: older versions mixed up some patterns. |

## 🆕 Updating Over WiFi

From version 2.4.0 on. The remote must use your home WiFi (see above), and the OSSM must be
stopped. Older versions need USB once more, see [Flashing The Remote](#flashing-the-remote).

| | |
|---|---|
| <img src="image/wifi/15-update.png" width="320"> | **Settings → Updates → Remote.** *Check for update* looks for a newer release on GitHub. The remote only looks when you ask. |
| <img src="image/wifi/16-update-available.png" width="320"> | **Install** downloads and installs it. |
| <img src="image/wifi/17-update-installing.png" width="320"> | Keep the remote on. It restarts by itself, with all settings kept. |

**Your own file:** open the address on the screen in a browser on the same WiFi, enter the code
and choose a file ending in `-ota.bin` for your model (or `.pio/build/<board>/firmware.bin` of
your own build). The page only works while the update screen is open, with a new code every time.
The connection is not encrypted, so use it on your own network.

- Files for another model, the full images for USB and damaged files are refused.
- New firmware that crashes in its first 20 seconds is undone: the remote goes back to the
  previous version. Switching the remote off within those 20 seconds does the same.
- Making a release: `release_build.py` also writes the `-ota.bin` files. Upload them with those
  names, under a tag like `V2.4.0`; the remote finds them by name.

### 🆕 Updating The OSSM From The Remote

Without a computer or phone. Needs ossm-rs 2.4 or later on the home WiFi and its [key](#-connecting-ost-and-the-ossm).

| | |
|---|---|
| <img src="image/wifi/29-ossm-update.png" width="320"> | **Settings → Updates → OSSM → Check for update** looks for a newer [release](https://github.com/kinkyGameIndustry/ossm-next-gen/releases) for the machine's board. |
| <img src="image/wifi/32-ossm-update-installing.png" width="320"> | 🆕 The step and how far it is. The top line of Control shows it too. |
| <img src="image/wifi/31-ossm-update-confirm.png" width="320"> | Stop the machine first. The motor switches off and the OSSM restarts by itself. Its settings, WiFi and key are kept. |

The remote checks the download against the release's SHA-256, and the OSSM checks it again. An OSSM that does
not start properly with the new firmware goes back to the old one. Unreleased test versions still need a computer.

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
