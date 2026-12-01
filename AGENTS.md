# esphome-midi-usb — agent guide

This repo holds the ESPHome external component `midi_usb`: class-compliant USB-MIDI 1.0 device (peripheral)
over ESPHome's `tinyusb` component. The workspace guide one level up (`../AGENTS.md`) is the authority on design;
this file covers what is specific to this repo.

## Dependency on esphome-midi

- `midi_usb` is a transport for the `midi` base component in the sibling repo `../esphome-midi`. It relies on
  the contract described in `../esphome-midi/AGENTS.md` (`MidiPort`, `midi_port_schema`, `register_midi_port`,
  `final_validate_midi_port`).
- Test YAMLs reference both repos with **local relative paths**, assuming the sibling layout:
  ```yaml
  external_components:
    - source: { type: local, path: ../../esphome-midi/components }
    - source: { type: local, path: ../components }
  ```
  CI (or anyone without the sibling checkout) needs git sources for both instead.
- If a change here needs a change in the base, make it in `esphome-midi` with its own commit and re-run the base
  tests (`bash esphome-midi/tests/unit/run.sh` from the workspace root).

## Layout

```text
components/midi_usb/
  __init__.py          schema (MULTI_CONF, cables 0-15, AUTO_LOAD midi+tinyusb), descriptor codegen, sdkconfig
  usb_midi_codec.h/.cpp  pure C++ USB-MIDI 1.0 CIN packet encoder/decoder + UsbMidiTxRing (standard headers + midi_message.h)
  midi_usb.h/.cpp      MidiUsbPort + MidiUsbController (TinyUSB itf=0 demux, TX/RX draining, tud_midi_rx_cb)
tests/
  unit/run.sh          host g++ unit tests (ASan + UBSan) for usb_midi_codec and UsbMidiTxRing
  unit/test_usb_midi_codec.cpp
  common.yaml          shared compile-test config
  esp32-s3-idf.yaml    single-cable ESP32-S3 compile test
  esp32-s2-idf.yaml    ESP32-S2 compile test (logger on UART0)
  esp32-p4-idf.yaml    ESP32-P4 compile test
  esp32-s3-idf-no-midi.yaml      no midi: block (autoload-only)
  esp32-s3-idf-multi-cable.yaml  multi-cable explicit + auto-assigned cables
```

## How it works

- `AUTO_LOAD = ["midi", "tinyusb"]`, `MULTI_CONF = True`, `CONFLICTS_WITH = ["usb_cdc_acm", "tinyusb_keyboard"]`
  (`tinyusb` already conflicts with `usb_host`).
- ESPHome `2026.11.0`'s `tinyusb/__init__.py` checks a hardcoded `_USB_CLASS_COMPONENTS` tuple in
  `FINAL_VALIDATE_SCHEMA`. `midi_usb/__init__.py` appends `"midi_usb"` to `tinyusb._USB_CLASS_COMPONENTS` at
  import time (guarded with `hasattr`) until ESPHome adds a public registration hook.
- Supports 1–16 virtual USB-MIDI cables (`0–15`) on a single TinyUSB MIDI interface (`CONFIG_TINYUSB_MIDI_COUNT=1`).
  Explicit `cable:` numbers are validated for uniqueness; unnumbered ports are assigned to the lowest available
  cable indices in YAML order. Codegen builds the Full-Speed USB-MIDI 1.0 configuration descriptor for
  `max_cable + 1` cables and registers it via `tinyusb.set_full_speed_config(...)`.
- RX: `extern "C" void tud_midi_rx_cb(uint8_t itf)` only wakes the controller's `loop()` via
  `enable_loop_soon_any_context()`. `loop()` drains up to `max_packets_per_loop` packets from TinyUSB's
  mutex-protected RX FIFO via `tud_midi_n_packet_read_n()`, decodes each 4-byte packet via `usb_midi_decode_packet()`,
  and feeds `ports_[cable]->receive_bytes_()`. Because TinyUSB only re-arms Bulk OUT once its 64-byte FIFO is
  drained, USB hardware NAKs provide lossless flow control.
- TX: `esp_tinyusb` hardcodes `CFG_TUD_MIDI_TX_BUFSIZE = 64` (16 packets = max 48 B SysEx). `send_message_()`
  checks `is_connected()`, atomically enqueues all 4-byte packets for the message into a pre-allocated
  `UsbMidiTxRing`, and immediately flushes into TinyUSB; any remaining packets drain in `loop()`.
- Connection state: `tud_midi_mounted() && !tud_suspended()`. On unmount/suspend, the TX ring is cleared and every
  port's RX parser is reset so partial SysEx messages do not leak across sessions.

## Tests

From the workspace root:
- Host unit tests: `bash esphome-midi-usb/tests/unit/run.sh` (ASan + UBSan).
- Compile tests: `esphome compile esphome-midi-usb/tests/<target>.yaml`.
  Targets cover `esp32-s2-idf`, `esp32-s3-idf`, and `esp32-p4-idf` (matching ESPHome `2026.11.0`'s own `tinyusb`
  test matrix). `ESP32-H4` and `ESP32-S31` are accepted in the variant allowlist / `#if` guards to stay 1:1 with
  ESPHome's `tinyusb`, but are not compile-tested yet because ESPHome `2026.11.0` defaults to ESP-IDF 5.5.6
  (H4/S31 need IDF 6.x, and S31 is single-port USB High-Speed while `TinyUSB` currently only wires
  `full_speed_config`); they should work once ESPHome core finishes support.

## Conventions

- Follow `../AGENTS.md` code style. No Arduino, no allocation in `loop()` or `send_message_()`.
- Keep `usb_midi_codec.h/.cpp` free of ESPHome and TinyUSB headers so it compiles and tests with host `g++`.
- Keep `README.md` in sync with the implemented API.
