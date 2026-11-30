#if defined(USE_ESP32_VARIANT_ESP32P4) || defined(USE_ESP32_VARIANT_ESP32S2) || defined(USE_ESP32_VARIANT_ESP32S3) || \
    defined(USE_ESP32_VARIANT_ESP32S31) || defined(USE_ESP32_VARIANT_ESP32H4)

#include "midi_usb.h"

#include <algorithm>
#include <cinttypes>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::midi_usb {

static const char *const TAG = "midi.usb";

// 16 USB-MIDI packets = 64 bytes = one Full-Speed USB bulk packet.
static constexpr size_t RX_CHUNK_PACKETS = 16;
static constexpr uint32_t TX_FULL_WARN_INTERVAL_MS = 2000;

MidiUsbController *MidiUsbController::instance_{nullptr};

// ---------------------------------------------------------------- MidiUsbPort

void MidiUsbPort::setup() {
  this->setup_midi_port_();
  if (this->controller_ != nullptr) {
    this->controller_->register_port(this);
  }
}

void MidiUsbPort::send_message_(const midi::MidiMessage &msg) {
  if (!this->tx_enabled_ || this->controller_ == nullptr)
    return;
  this->controller_->send_message(this, msg);
}

void MidiUsbPort::handle_usb_rx_(const uint8_t *data, size_t length) {
  if (!this->rx_enabled_)
    return;
  this->receive_bytes_(data, length);
}

void MidiUsbPort::on_usb_connect_() { this->set_connected_(true); }

void MidiUsbPort::on_usb_disconnect_() {
  // Drop any partial SysEx or running status so it cannot corrupt the next USB session.
  this->rx_parser_.reset();
  this->set_connected_(false);
}

void MidiUsbPort::dump_config() {
  ESP_LOGCONFIG(TAG, "MIDI USB port:");
  this->dump_midi_port_config_(TAG);
  ESP_LOGCONFIG(TAG,
                "  Cable: %u\n"
                "  Connected: %s\n"
                "  USB TX dropped (disconnected/full): %" PRIu32 " / %" PRIu32,
                static_cast<unsigned>(this->cable_), YESNO(this->is_connected()), this->tx_dropped_disconnected_,
                this->tx_dropped_full_);
}

// ---------------------------------------------------------------- MidiUsbController

void MidiUsbController::setup() {
  instance_ = this;
  if (this->tx_buffer_packets_ > 0) {
    this->tx_ring_.init(this->tx_buffer_packets_);
  }
}

void MidiUsbController::register_port(MidiUsbPort *port) {
  if (port == nullptr || port->get_cable() >= USB_MIDI_MAX_CABLES)
    return;
  this->ports_[port->get_cable()] = port;
  if (this->connected_) {
    port->on_usb_connect_();
  }
}

bool MidiUsbController::is_usb_connected() const { return tud_midi_n_mounted(USB_MIDI_INTERFACE) && !tud_suspended(); }

void MidiUsbController::update_connection_state_() {
  const bool now_connected = this->is_usb_connected();
  if (now_connected == this->connected_)
    return;
  this->connected_ = now_connected;
  if (now_connected) {
    ESP_LOGD(TAG, "USB MIDI connected");
    for (MidiUsbPort *port : this->ports_) {
      if (port != nullptr)
        port->on_usb_connect_();
    }
  } else {
    ESP_LOGD(TAG, "USB MIDI disconnected");
    this->tx_ring_.clear();
    for (MidiUsbPort *port : this->ports_) {
      if (port != nullptr)
        port->on_usb_disconnect_();
    }
  }
}

void MidiUsbController::drain_rx_() {
  uint8_t pkt_buf[RX_CHUNK_PACKETS * USB_MIDI_PACKET_SIZE];
  size_t budget = this->max_packets_per_loop_;
  while (budget > 0) {
    const size_t want = std::min(budget, RX_CHUNK_PACKETS);
    const uint32_t got = tud_midi_n_packet_read_n(USB_MIDI_INTERFACE, pkt_buf, static_cast<uint32_t>(want));
    if (got == 0)
      break;
    for (uint32_t i = 0; i < got; i++) {
      uint8_t cable = 0;
      uint8_t midi_bytes[3];
      const uint8_t len = usb_midi_decode_packet(pkt_buf + i * USB_MIDI_PACKET_SIZE, cable, midi_bytes);
      if (len == 0) {
        this->rx_reserved_cin_++;
        continue;
      }
      MidiUsbPort *port = (cable < USB_MIDI_MAX_CABLES) ? this->ports_[cable] : nullptr;
      if (port == nullptr) {
        this->rx_unknown_cable_++;
        continue;
      }
      port->handle_usb_rx_(midi_bytes, len);
    }
    budget -= got;
    if (got < want)
      break;
  }
}

void MidiUsbController::flush_tx_() {
  if (!this->connected_ || this->tx_ring_.empty())
    return;
  // At most two passes handle a ring wrap-around cleanly without looping forever when the host isn't reading.
  for (int pass = 0; pass < 2 && !this->tx_ring_.empty(); pass++) {
    const uint8_t *ptr = nullptr;
    const size_t avail = this->tx_ring_.peek_contiguous(ptr);
    if (avail == 0)
      break;
    const uint32_t written = tud_midi_n_packet_write_n(USB_MIDI_INTERFACE, ptr, static_cast<uint32_t>(avail));
    if (written == 0)
      break;
    this->tx_ring_.consume(written);
    if (written < avail)
      break;
  }
}

bool MidiUsbController::send_message(MidiUsbPort *port, const midi::MidiMessage &msg) {
  this->update_connection_state_();
  if (!this->connected_) {
    port->note_tx_dropped_disconnected_();
    return false;
  }
  const uint8_t cable = port->get_cable();
  if (!this->tx_ring_.push_message(msg, cable)) {
    // Try draining any packets TinyUSB can now accept before giving up.
    this->flush_tx_();
    if (!this->tx_ring_.push_message(msg, cable)) {
      port->note_tx_dropped_full_();
      const uint32_t now = millis();
      if (this->last_tx_full_warn_ms_ == 0 || (now - this->last_tx_full_warn_ms_) >= TX_FULL_WARN_INTERVAL_MS) {
        this->last_tx_full_warn_ms_ = now;
        ESP_LOGW(TAG, "USB MIDI TX buffer full (capacity %u packets); message dropped",
                 static_cast<unsigned>(this->tx_ring_.capacity()));
      }
      return false;
    }
  }
  this->flush_tx_();
  return true;
}

void MidiUsbController::loop() {
  this->update_connection_state_();
  if (!this->connected_)
    return;
  this->drain_rx_();
  this->flush_tx_();
}

void MidiUsbController::dump_config() {
  ESP_LOGCONFIG(TAG,
                "MIDI USB Controller:\n"
                "  Virtual cables: %u\n"
                "  Max packets per loop: %u\n"
                "  TX buffer: %u packets\n"
                "  RX skipped (reserved CIN / unknown cable): %" PRIu32 " / %" PRIu32,
                static_cast<unsigned>(this->num_cables_), static_cast<unsigned>(this->max_packets_per_loop_),
                static_cast<unsigned>(this->tx_buffer_packets_), this->rx_reserved_cin_, this->rx_unknown_cable_);
}

void MidiUsbController::on_rx_callback(uint8_t itf) {
  if (itf != USB_MIDI_INTERFACE || instance_ == nullptr)
    return;
  instance_->enable_loop_soon_any_context();
}

}  // namespace esphome::midi_usb

extern "C" {
void tud_midi_rx_cb(uint8_t itf) { esphome::midi_usb::MidiUsbController::on_rx_callback(itf); }
}

#endif  // USE_ESP32_VARIANT_ESP32P4 || USE_ESP32_VARIANT_ESP32S2 || USE_ESP32_VARIANT_ESP32S3 ||
        // USE_ESP32_VARIANT_ESP32S31 || USE_ESP32_VARIANT_ESP32H4
