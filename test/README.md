# Host Tests

The remote's link to the OSSM, tested on a computer against the ossm-rs firmware's own code.
No M5Stack, no OSSM and no radio involved: what is tested here is what both sides make of
the same bytes. Radio timing, pairing and range can only be checked on the hardware.

```sh
test/run.sh                          # the remote's tests (OSSM side from test/vectors)
OSSM_RS=<ossm-rs checkout> test/run.sh
                                     # also the firmware's tests on the remote's bytes
test/run.sh --update                 # after a protocol change: save the new vectors
```

`OSSM_RS` defaults to `../ossm-new` next to this repository when it is there. Needs a C++17
compiler, ArduinoJson from one PlatformIO build, and for the cross-check Rust (stable) and Node.js.

## What Is Tested

| Part | Remote (`test/host/remote_tests.cpp`) | OSSM (ossm-rs) |
|---|---|---|
| ESP-NOW packet | Layout of `struct_message` (36 bytes, offsets, padding byte 0) in `src/m5_protocol.h` | `ossm-m5-remote/tests/m5_remote.rs` decodes every packet the remote sends and encodes what the machine sends |
| ESP-NOW link | `src/espnow_link.cpp` with a fake radio: searching, pairing, heartbeats, on/off from the acks, packets from other devices, losing the OSSM and finding it again, a remote restart | A whole session through the real mode supervisor, pattern engine and motion controller: settings in mm and mm/s, pattern by index, start, stop, lost heartbeat; invalid packets |
| Device link | `test/host/device_link_tests.cpp`: every byte and field of the example frames of ossm-rs's `docs/device-link.md` (`src/device_link.cpp`); against a small machine that follows that page: hello, sessions, a restart of either side, lost, double and overtaken statuses, Stop until it is confirmed, no knob values after a reconnect, following the viewer without sending anything back and the user's own limits and pulling out (`src/machine_settings.cpp`), when a limit explains itself or asks (`src/limit_tries.h`), what the screen and the Start/Stop button say (`src/machine_view.cpp`). `thread_test.cpp`: the link used from three threads, with ThreadSanitizer | `ossm-m5-remote`'s own tests, on the same frames |
| Adding WiFi, changing the connection | `test/host/wifi_tests.cpp`: `src/wifi_flow.cpp` against a simulated OSSM, router and remote: one pass, a wrong password, the router off, power lost at every step on either side, cancelling, moving, older firmware, another OSSM; and that the old network stays until the new one is confirmed | `ossm-m5-remote/tests/wifi_setup.rs`, `ble-remote`'s own tests: the commands and their proof, the trial of a new network, what is stored when power fails |
| The first start and the name | `test/host/start_tests.cpp`: `src/onboarding.cpp`, every way through it, Later, going back, a power cut at every step, an OSSM that has no names or goes away; `src/ossm_name.cpp`: sending the name until the OSSM has it, and what is said when it does not take it | `ossm-m5-remote`'s own tests, on the same frames |
| Bluetooth | `src/ossm_link_codec.cpp`: WiFi settings payload, status texts, viewer address, pattern list parsing | `ble-remote/tests/m5_remote.rs`: the UUIDs the remote looks for, the payloads it writes (parsed and re-encoded by the firmware), the pattern list JSON |
| Pattern list | The remote's own copy (`T_PATTERN_OPTIONS`) is the firmware's list, in its order | Same, from the pattern engine |
| Firmware detection | `src/ossm_firmware.cpp`: ossm-rs by its heartbeat marker (command 30) or its Bluetooth service, else OSSM-Stroke; per mode the pattern list and command (CMD_PATTERN_ENGINE or CMD_PATTERN as in 2.2.0), torque/depth setup, reboot, named fourth value, 2.2.0's speed limit; a Stroke heartbeat on air | The heartbeat carries command 30 (`tests/m5_remote.rs`) |
| Screens per firmware | `tools/render-ui/render.sh` works through every screen with the knobs and keys and checks what it asks `main.cpp` to do; motion only after a confirmation, STOP from every screen | |
| The power button | `src/power_hold.h`: 6 seconds, let go in time, pressed again, a slow loop | |
| Updates | `src/update_image.cpp`: only an app image of the same model is accepted, version comparison, GitHub release address | |
| Updating the OSSM | `src/update_image.cpp`: newer version, the file's SHA-256 in `SHA256SUMS.txt`, only an app image of the same board | |
| Streaming | `src/ost_state.cpp`: reading what OST sends, when Start is possible (as OST's `start-control.js`), the pasted links | |
| Torque | `src/torque_profiles.h` against the live viewer's profiles | |
| Pulling out | | `pull_out.rs`, in a copy of the checkout: every pattern, stopped at many moments, never moves inward and gets all the way out |
| Fourth value | `src/sensation.cpp` against the live viewer's own table (`viewer.js`, every pattern and value) | |

## Files

- `host/remote_tests.cpp`: the remote's tests; also writes what the remote sends
- `host/wifi_tests.cpp`: adding WiFi and changing the connection
- `host/device_link_tests.cpp`, `host/thread_test.cpp`: the device link
- `host/start_tests.cpp`: the first start and the name of the OSSM
- `host/viewer_sensation.mjs`: what the live viewer shows for the fourth value
- `vectors/`: the bytes each side sends, as last agreed. `run.sh` fails when either side
  changes them; `--update` copies them here and into the ossm-rs checkout
  (`ossm-m5-remote/tests/vectors`, `ble-remote/tests/vectors`). `device_link_frames.txt` is a copy
  of ossm-rs's `docs/device-link/frames.txt`: change it there first
- `run.sh`: builds and runs everything, the remote with AddressSanitizer and UBSan
