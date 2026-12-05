# ESPHome MIDI over USB (`midi_usb`)

An [ESPHome](https://esphome.io) external component that turns a supported ESP32 into a class-compliant
**USB-MIDI 1.0 device (peripheral)** using ESPHome's [`tinyusb`](https://esphome.io/components/tinyusb/)
component. Plug it into a computer, iPad, or USB-MIDI host and it appears as one or more standard MIDI ports
with no drivers required.

It is a transport for the [`midi`](https://github.com/open-show-rig/esphome-midi) base component: every
`midi_usb` port has all the options, triggers, actions, and conditions of a MIDI port, and can route to and from
any other MIDI port (virtual, UART/DIN, BLE, …).

## Features

- Class-compliant USB-MIDI 1.0 device (works with Windows, macOS, Linux, iOS/iPadOS, and standalone USB-MIDI
  hosts without custom drivers).
- **1 to 16 virtual cables (`0–15`)** over a single USB connection (e.g., expose a 2×2 or 4×4 USB-to-DIN bridge).
- Lossless RX backpressure via USB Bulk NAK flow control and immediate main-loop wakeup from TinyUSB.
- Pre-allocated non-blocking TX packet ring buffer so multi-packet SysEx messages (larger than TinyUSB's 64-byte
  MIDI FIFO) transmit cleanly without blocking the main loop or dropping mid-message.
- Live connection tracking (`midi.is_connected`, `on_connect`, `on_disconnect`) with clean RX parser reset and
  TX queue flush on USB unmount or suspend.
- No Arduino MIDI library, no memory allocation while receiving or sending.

## Requirements / Compatibility

- **ESPHome:** Developed and tested against ESPHome 2026.11.0 (and expected to work on newer releases).
- **Hardware-tested:** ESP32-S3 with ESP-IDF — LilyGO T-Embed
- **Compile-tested (no hardware):** ESP32-S2 and ESP32-P4 with ESP-IDF.
- **Supported chips:** ESP32 variants with a USB OTG peripheral supported by ESPHome's `tinyusb` component:
  **ESP32-S2**, **ESP32-S3**, and **ESP32-P4** (ESP-IDF framework). **ESP32-H4** and **ESP32-S31** are also
  included in the component's variant allowlist to match ESPHome's `tinyusb`, but are untested: in ESPHome
  2026.11.0 they require ESP-IDF 6.x (not yet supported by default ESP-IDF 5.5.x) and full `tinyusb` support
  (including High-Speed descriptor support on ESP32-S31) is not yet complete in ESPHome core; `midi_usb` should
  work with them once ESPHome core finishes support. ESP32 variants without USB OTG (original ESP32,
  ESP32-C2/C3/C5/C6/H2) and non-ESP32 platforms (ESP8266, RP2040, LibreTiny, nRF52, host) are not supported by
  ESPHome's `tinyusb` component.
- **Home Assistant:** Not required. Works fully standalone or alongside Home Assistant.

## Installation

Both repositories are needed: this one and the `midi` base.

```yaml
external_components:
  - source: github://open-show-rig/esphome-midi
    components: [midi]
  - source: github://open-show-rig/esphome-midi-usb
    components: [midi_usb]
```

## Minimal configuration

```yaml
esp32:
  board: esp32-s3-devkitc-1
  framework:
    type: esp-idf

tinyusb:
  usb_manufacturer_str: "ESPHome"
  usb_product_str: "ESP MIDI"

midi_usb:
  - id: usb_midi
    on_note_on:
      - then:
          - logger.log:
              format: "Note on: channel %u note %u velocity %u"
              args: [channel, note, velocity]
```

Neither a `midi:` block nor a `tinyusb:` block is required — `midi_usb` auto-loads both. Add `tinyusb:` when you
want to customize the USB product/manufacturer/serial strings, VID/PID, `vbus_monitor_pin`, or `on_mount` /
`on_unmount` automations.

## Configuration variables

- **id** (*Optional*, ID): The port ID, used by actions, conditions, and `thru`.
- **cable** (*Optional*, int, 0–15): Virtual USB-MIDI cable number per the USB-MIDI 1.0 specification. Duplicate
  cable numbers are a validation error. Any `midi_usb` ports without an explicit `cable` are assigned to the lowest
  remaining unused cable numbers in YAML order.
- **max_packets_per_loop** (*Optional*, int, 1–2048): Maximum number of 4-byte USB-MIDI packets drained from the
  USB RX endpoint per main `loop()` pass (when multiple `midi_usb` ports are configured, the largest value applies
  to the shared controller). Default `64`.
- **tx_buffer_packets** (*Optional*, int, 16–4096): Capacity (in 4-byte USB-MIDI packets) of the pre-allocated
  non-blocking TX ring buffer (shared across cables, using the largest required capacity). When omitted,
  automatically sized to at least `max(64, ceil(sysex_max_length / 3) + 16)` so any SysEx up to `sysex_max_length`
  fits atomically.

Plus the options shared by every MIDI port (see the
[`midi` README](https://github.com/open-show-rig/esphome-midi/blob/main/README.md)):

- **direction** (*Optional*, string): `input`, `output`, or `both` (default `both`). Disabling RX or TX skips
  allocating its SysEx buffer (and disables the TX packet ring if all USB ports are input-only).
- **thru** (*Optional*, list of port IDs): Ports every received message is sent out of. Listing this port's own ID
  emits a validation warning (since USB IN and OUT usually connect to the same host) unless `allow_thru_echo: true`
  is set.
- **allow_thru_echo** (*Optional*, boolean): Allow messages originating on this port to be forwarded back out of
  it through an intermediate loopback bus, and suppress the self-thru warning. Default `false`.
- **sysex_max_length** (*Optional*, int, 4–8192): Largest SysEx message kept, including `F0`/`F7`. Default `128`.
- **note_on_velocity_zero_as_note_off** (*Optional*, boolean): Default `true`.

## Triggers, actions and conditions

All triggers (`on_connect`, `on_disconnect`, `on_message`, `on_note_on`, `on_note_off`, `on_control_change`,
`on_program_change`, `on_pitch_bend`, `on_channel_pressure`, `on_poly_pressure`, `on_sysex`, `on_realtime`),
actions (`midi.send`, `midi.send_note_on`, `midi.send_note_off`, `midi.send_control_change`,
`midi.send_program_change`, `midi.send_pitch_bend`, `midi.send_channel_pressure`, `midi.send_poly_pressure`,
`midi.send_sysex`, `midi.send_realtime`, `midi.send_raw`, `midi.inject`), and the `midi.is_connected`
condition from the
[`midi` component](https://github.com/open-show-rig/esphome-midi/blob/main/README.md) work on `midi_usb` ports.
See [`esphome-midi/EXAMPLES.md`](https://github.com/open-show-rig/esphome-midi/blob/main/EXAMPLES.md) for
filtering-thru, remapping, and routing patterns.

`midi.is_connected` (and `on_connect` / `on_disconnect`) tracks `tud_midi_mounted() && !tud_suspended()`:
- On unmount or USB suspend, the TX ring buffer is cleared and each port's RX parser is reset so a partial SysEx
  cannot leak into the next session.
- Messages sent while disconnected are dropped immediately and counted in both `tx_dropped` and the port's
  `USB TX dropped (disconnected/full)` counter in `dump_config()`.

## Examples

### Two-port USB-to-DIN bridge (2 virtual cables)

```yaml
tinyusb:
  usb_manufacturer_str: "ESPHome"
  usb_product_str: "ESP 2x2 MIDI"

uart:
  - id: uart_din_1
    rx_pin: GPIO16
    tx_pin: GPIO17
    baud_rate: 31250
  - id: uart_din_2
    rx_pin: GPIO18
    tx_pin: GPIO19
    baud_rate: 31250

midi_uart:
  - id: din_1
    uart_id: uart_din_1
    thru: [usb_1]
  - id: din_2
    uart_id: uart_din_2
    thru: [usb_2]

midi_usb:
  - id: usb_1
    cable: 0
    thru: [din_1]
  - id: usb_2
    cable: 1
    thru: [din_2]
```

## Hardware & logging notes

- **ESP32-S3 single USB port:** The USB-OTG peripheral (`tinyusb`) shares the D-/D+ pins (GPIO19/20) with the
  built-in USB-Serial-JTAG peripheral. Once `tinyusb` boots, the USB port enumerates as a USB-MIDI device rather
  than a serial console — use Wi-Fi/OTA for logs and flashing, or attach a separate USB-UART adapter on `UART0`
  (`logger: { hardware_uart: UART0 }`). Hold BOOT and press RESET to return to the ROM USB bootloader if needed.
- **ESP32-S2 logging:** ESP32-S2 defaults `logger` to `USB_CDC`, which uses the same USB-OTG peripheral as
  `tinyusb` and is rejected at config validation time. Set `logger: { hardware_uart: UART0 }` (or disable serial
  logging) on ESP32-S2.
- **Cable-pull detection on self-powered boards:** On boards powered independently of the USB host, configure
  `tinyusb: { vbus_monitor_pin: ... }` if available so TinyUSB sees a true VBUS detach; without it, unplugging
  the cable still triggers USB suspend after ~3 ms, which `midi_usb` treats as disconnected.

## Limitations

- **Conflicts with other USB components:**
  - Cannot coexist with `usb_host` (enforced by `tinyusb`; both use the USB-OTG peripheral).
  - Cannot coexist with `usb_cdc_acm` or `tinyusb_keyboard`: `esp_tinyusb` has no built-in default configuration
    descriptor for MIDI and ESPHome's `tinyusb` currently accepts a single full configuration descriptor.
- **Individual cable names:** ESPHome's `TinyUSB` component fixes its USB string descriptor table, so individual
  virtual cables cannot advertise custom `iJack` names yet; hosts label ports from `tinyusb.usb_product_str` plus
  port index.
- **Host port-open detection:** USB-MIDI 1.0 has no protocol signal telling the device whether a DAW has opened
  the port. If the host OS stops polling Bulk IN while mounted, outgoing packets fill the TX ring buffer and
  subsequent sends are dropped cleanly (non-blocking) with a rate-limited warning.

## Support

Part of [open-show-rig](https://github.com/open-show-rig). If this is useful to you, please consider
[sponsoring the maintainer](https://github.com/sponsors/bibach).

## Acknowledgments

- The [ESPHome](https://esphome.io) project and its contributors, including its `tinyusb` component.
- The [TinyUSB](https://github.com/hathach/tinyusb) project and Espressif's `esp_tinyusb` component.

*open-show-rig is an independent community project and is not affiliated with or endorsed by ESPHome
or the Open Home Foundation.*

## License

This project is licensed under the same dual-license arrangement as ESPHome:

- C++ runtime code: GPL-3.0-only
- Python and other files: MIT

See [LICENSE](LICENSE) for details.
