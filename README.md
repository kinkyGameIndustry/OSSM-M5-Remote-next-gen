# Project OSSM M5 REMOTE
## Overview of the OSSM-M5-Remote

A Remote Control Platform for all ESP Controlled Sex Toys,with a focus on the [OSSM](https://github.com/KinkyMakers/OSSM-hardware) and related toys.

![Final Addon](image/remote.png?raw=true "Remote" )

Intially developed for the OSSM Project: 
https://github.com/KinkyMakers/OSSM-hardware

To help with development and design join the KinkyMakers Discord: https://discord.gg/MmpT9xE . Be sure to say hello in the #m5-remote channel. 

## !!! It does not Work with the Official OSSM Firmware !!!
This Branch is needed: https://github.com/ortlof/OSSM-Stroke

The Cable remote is obsolete with this firmware. If you want to go back you need to flash the OSSM orginal firmware back.

You can Easy flash the OSSM Mainboard with this [Online Flasher](https://openlust.org/lust-remote/lustremote-firmware/).


## Supported in this version of the M5 remote:
| OSSM Machine | https://github.com/KinkyMakers/OSSM-hardware |

## Not Supported sex toys in this version

| EJECT | https://github.com/ortlof/EJECT-cum-tube-project | [A Work in Progress]



## With ossm-rs: all patterns, home WiFi, live viewer (optional)

With an OSSM running [ossm-rs](https://github.com/kinkyGameIndustry/ossm/tree/feat/websocket-telemetry)
(see its [`docs/websocket-telemetry.md`](https://github.com/kinkyGameIndustry/ossm/blob/feat/websocket-telemetry/docs/websocket-telemetry.md)),
the remote talks to it over Bluetooth in the background, next to the usual ESP-NOW control:

- **All patterns**: the remote reads the OSSM's pattern list, so every pattern of the firmware
  can be chosen. With other firmware it keeps its own list.
- **Direct or home WiFi**: directly (ESP-NOW on channel 1, as always) or via your home WiFi.
  With home WiFi the remote sends the network to the OSSM, so the OSSM joins it and its live
  viewer becomes available. The remote joins too, so ESP-NOW follows the router's channel; it
  still controls the OSSM over ESP-NOW.
- **Live viewer by QR code**: the QR code opens the viewer on your phone, with the OSSM's access
  key (the connection is encrypted) and the code that lets the phone control the OSSM too.
- **WiFi setup from your phone**, without compiling.

The screens below are rendered from the remote's UI code (`tools/render-ui/render.sh`).

### Home Screen

| | |
|---|---|
| <img src="image/wifi/01-home.png" width="320"> | Top left: green **OSSM** when the OSSM answers over ESP-NOW, with the WiFi symbol when the home WiFi is used. Tap it for the viewer QR code. |
| <img src="image/wifi/01b-home-no-ossm.png" width="320"> | Grey **No OSSM** when the OSSM has not been heard for 12 seconds. |
| <img src="image/wifi/01c-patterns.png" width="320"> | Select Pattern shows every pattern of the OSSM. |

### Setting Up The WiFi

| | |
|---|---|
| <img src="image/wifi/02-not-configured.png" width="320"> | **1. Settings → WiFi setup.** Shown while no network is set up. |
| <img src="image/wifi/12-wifi-setup.png" width="320"> | **2. Scan the QR code** to join the remote's setup network (a new password every time). Your phone opens the setup page by itself; else open http://192.168.4.1. Tap the screen to cancel; it also closes after 5 minutes. |
| <img src="image/wifi/14-setup-page.png" width="200"> | **3. Pick your network** (the list shows the networks the remote sees), enter the password and press Save. |
| <img src="image/wifi/13-wifi-saved.png" width="320"> | **4. Saved.** The setup network closes. *Setup* next to the WiFi option changes the network later. |

Instead of steps 1-4 you can also put the network in `src/wifi_secrets.h` (copy
`src/wifi_secrets.example.h`) before flashing; the setup overrides it.

### Choosing Direct Or Home WiFi

The OSSM accepts the WiFi choice during the first 2 minutes after it is switched on, while it
stands still. It needs `OSSM_WEBSOCKET=1` in its `.env` (see the ossm-rs docs).

| | |
|---|---|
| <img src="image/wifi/03-direct.png" width="320"> | **Direct** (unticked). The remote does not use the WiFi, so ESP-NOW is never interrupted. |
| <img src="image/wifi/06-searching.png" width="320"> | **Tick WiFi and press Save.** The remote joins the network and looks for the OSSM over Bluetooth. |
| <img src="image/wifi/07-joining.png" width="320"> | The Bluetooth link is paired and encrypted (LE Secure Connections) before the network name and password are sent. The OSSM joins the network right away. |
| <img src="image/wifi/08-connected.png" width="320"> | **Connected.** Both are on the router's channel. Tap the address for the QR code. Both remember the choice and check it at every start. |
| <img src="image/wifi/11-viewer-qr.png" width="320"> | **Viewer QR code.** Opens the live viewer with control. The link holds the OSSM's access key (the connection is encrypted and refuses phones without it) and the control code. Anyone who scans it can watch, and control the OSSM until it restarts, so only show it to people you trust. |
| <img src="image/wifi/04-checking.png" width="320"> | With home WiFi chosen, the remote joins the network at every start. |
| <img src="image/wifi/05-not-found.png" width="320"> | **Not reachable:** direct only until the next start (the OSSM falls back by itself after 30 seconds). |
| <img src="image/wifi/09-restart.png" width="320"> | **Too late?** After 2 minutes, or while it moves, the OSSM refuses new settings. Restart the OSSM and press Save again. |
| <img src="image/wifi/10-back-direct.png" width="320"> | **Back to direct:** untick WiFi and press Save. Both go back to channel 1. |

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

Staying on the home WiFi uses some more battery.

# Build the OSSM M5 Remote Yourself

### Assembly instructions: [Klick Here !](Assembly.md)

## Bill Of Materials for sourcing Electrical Components

All M5Stack Core2 and CoreS3 are supported Now.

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

## Operation, or how do I use it?

1. Power on the OSSM and let it home.
2. Power on the OSSM M5 Remote.
3. Press the left encoder to select 'Connect'
4. You can verify it is connected by looking in the top left corner, it should say 'connected'.
5. You can now begin use. You'll need to set the speed, depth and stroke to more than 0 and press the middle key to start. Start the speed out slow. 
