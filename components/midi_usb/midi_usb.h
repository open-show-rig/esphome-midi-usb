#pragma once

#if defined(USE_ESP32_VARIANT_ESP32P4) || defined(USE_ESP32_VARIANT_ESP32S2) || defined(USE_ESP32_VARIANT_ESP32S3) || \
    defined(USE_ESP32_VARIANT_ESP32S31) || defined(USE_ESP32_VARIANT_ESP32H4)

#include <cstddef>
#include <cstdint>

#include "esphome/components/midi/midi_message.h"
#include "esphome/components/midi/midi_port.h"
#include "esphome/components/tinyusb/tinyusb_component.h"
#include "esphome/core/component.h"

#include "tusb.h"
// tusb.h only pulls the MIDI class header in when CFG_TUD_MIDI is set, which static analysis builds may not set.
#include "class/midi/midi_device.h"

#include "usb_midi_codec.h"

namespace esphome::midi_usb {

static constexpr uint8_t USB_MIDI_INTERFACE = 0;
static constexpr uint8_t USB_MIDI_EP_OUT = 0x01;
static constexpr uint8_t USB_MIDI_EP_IN = 0x81;
static constexpr uint8_t USB_MIDI_EP_SIZE = 64;
static constexpr uint16_t DEFAULT_MAX_PACKETS_PER_LOOP = 64;

class MidiUsbController;

/// One virtual USB-MIDI 1.0 cable (0-15) exposed over ESPHome's TinyUSB device stack.
class MidiUsbPort : public Component, public midi::MidiPort {
 public:
  void setup() override;
  void dump_config() override;

  void set_controller(MidiUsbController *controller) { this->controller_ = controller; }
  void set_cable(uint8_t cable) { this->cable_ = cable; }
  uint8_t get_cable() const { return this->cable_; }

  uint32_t get_tx_dropped_disconnected() const { return this->tx_dropped_disconnected_; }
  uint32_t get_tx_dropped_full() const { return this->tx_dropped_full_; }

 protected:
  friend class MidiUsbController;

  void send_message_(const midi::MidiMessage &msg) override;
  void handle_usb_rx_(const uint8_t *data, size_t length);
  void on_usb_connect_();
  void on_usb_disconnect_();
  void note_tx_dropped_disconnected_() {
    this->tx_dropped_disconnected_++;
    this->stats_.tx_dropped++;
  }
  void note_tx_dropped_full_() {
    this->tx_dropped_full_++;
    this->stats_.tx_dropped++;
  }

  MidiUsbController *controller_{nullptr};
  uint32_t tx_dropped_disconnected_{0};
  uint32_t tx_dropped_full_{0};
  uint8_t cable_{0};
};

/// Shared owner of the single TinyUSB MIDI interface (itf = 0), demultiplexing up to 16 virtual cables
/// and draining RX/TX on the ESPHome main loop.
class MidiUsbController final : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;

  void register_port(MidiUsbPort *port);
  void set_num_cables(uint8_t num_cables) { this->num_cables_ = num_cables; }
  void set_max_packets_per_loop(uint16_t max_packets) { this->max_packets_per_loop_ = max_packets; }
  void set_tx_buffer_packets(uint16_t capacity_packets) { this->tx_buffer_packets_ = capacity_packets; }

  bool is_usb_connected() const;
  /// Enqueue `msg` onto `cable`. Returns false on disconnect or full TX ring.
  bool send_message(MidiUsbPort *port, const midi::MidiMessage &msg);

  /// Called from TinyUSB's tud_midi_rx_cb() in the TinyUSB task; ISR/thread-safe wakeup only.
  static void on_rx_callback(uint8_t itf);

 protected:
  void update_connection_state_();
  void drain_rx_();
  void flush_tx_();

  static MidiUsbController *instance_;

  MidiUsbPort *ports_[USB_MIDI_MAX_CABLES]{};
  UsbMidiTxRing tx_ring_;
  uint32_t rx_reserved_cin_{0};
  uint32_t rx_unknown_cable_{0};
  uint32_t last_tx_full_warn_ms_{0};
  uint16_t max_packets_per_loop_{DEFAULT_MAX_PACKETS_PER_LOOP};
  uint16_t tx_buffer_packets_{0};
  uint8_t num_cables_{1};
  bool connected_{false};
};

}  // namespace esphome::midi_usb

#endif  // USE_ESP32_VARIANT_ESP32P4 || USE_ESP32_VARIANT_ESP32S2 || USE_ESP32_VARIANT_ESP32S3 ||
        // USE_ESP32_VARIANT_ESP32S31 || USE_ESP32_VARIANT_ESP32H4
