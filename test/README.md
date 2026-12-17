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
compiler, and for the cross-check Rust (stable) and Node.js.

## What Is Tested

| Part | Remote (`test/host/remote_tests.cpp`) | OSSM (ossm-rs) |
|---|---|---|
| ESP-NOW packet | Layout of `struct_message` (36 bytes, offsets, padding byte 0) in `src/m5_protocol.h` | `ossm-m5-remote/tests/m5_remote.rs` decodes every packet the remote sends and encodes what the machine sends |
| ESP-NOW link | `src/espnow_link.cpp` with a fake radio: searching, pairing, heartbeats, on/off from the acks, packets from other devices, losing the OSSM and finding it again, a remote restart | A whole session through the real mode supervisor, pattern engine and motion controller: settings in mm and mm/s, pattern by index, start, stop, lost heartbeat; invalid packets |
| Bluetooth | `src/ossm_link_codec.cpp`: WiFi settings payload, status texts, viewer address, pattern list parsing | `ble-remote/tests/m5_remote.rs`: the UUIDs the remote looks for, the payloads it writes (parsed and re-encoded by the firmware), the pattern list JSON |
| Pattern list | The remote's own copy (`T_PATTERN_OPTIONS`) is the firmware's list, in its order | Same, from the pattern engine |
| Firmware detection | `src/ossm_firmware.cpp`: ossm-rs by its heartbeat marker (command 30) or its Bluetooth service, else OSSM-Stroke; per mode the pattern list and command (CMD_PATTERN_ENGINE or CMD_PATTERN as in 2.2.0), torque/depth setup, reboot, named fourth value, 2.2.0's speed limit; a Stroke heartbeat on air | The heartbeat carries command 30 (`tests/m5_remote.rs`) |
| Screens per firmware | `tools/render-ui/render.sh` checks which menu items and labels show in each mode and fails otherwise; the OSSM-Stroke menu and torque screens render identical to 2.2.0 | |
| Fourth value | `src/sensation.cpp` against the live viewer's own table (`viewer.js`, every pattern and value) | |

## Files

- `host/remote_tests.cpp`: the remote's tests; also writes what the remote sends
- `host/viewer_sensation.mjs`: what the live viewer shows for the fourth value
- `vectors/`: the bytes each side sends, as last agreed. `run.sh` fails when either side
  changes them; `--update` copies them here and into the ossm-rs checkout
  (`ossm-m5-remote/tests/vectors`, `ble-remote/tests/vectors`)
- `run.sh`: builds and runs everything, the remote with AddressSanitizer and UBSan
