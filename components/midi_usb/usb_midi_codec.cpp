#include "usb_midi_codec.h"

namespace esphome::midi_usb {

size_t usb_midi_packet_count(const midi::MidiMessage &msg) {
  if (!msg.is_valid())
    return 0;
  if (msg.is_sysex()) {
    if (msg.sysex_data == nullptr || msg.sysex_length < 2 || msg.sysex_data[0] != midi::MIDI_SYSEX_START ||
        msg.sysex_data[msg.sysex_length - 1] != midi::MIDI_SYSEX_END) {
      return 0;
    }
    return (msg.sysex_length + 2) / 3;
  }
  return midi::midi_message_length(msg.status) != 0 ? 1 : 0;
}

bool usb_midi_encode_short(const midi::MidiMessage &msg, uint8_t cable, uint8_t out[USB_MIDI_PACKET_SIZE]) {
  if (cable >= USB_MIDI_MAX_CABLES || !msg.is_valid() || msg.is_sysex())
    return false;

  const uint8_t cn_prefix = static_cast<uint8_t>(cable << 4);
  if (msg.is_channel_message()) {
    const uint8_t cin = static_cast<uint8_t>((msg.status >> 4) & 0x0F);
    const size_t len = midi::midi_message_length(msg.status);
    out[0] = static_cast<uint8_t>(cn_prefix | cin);
    out[1] = msg.status;
    out[2] = msg.data1 & midi::MIDI_DATA_MASK;
    out[3] = len >= 3 ? static_cast<uint8_t>(msg.data2 & midi::MIDI_DATA_MASK) : 0;
    return true;
  }

  switch (msg.type()) {
    case midi::MidiType::TimeCodeQuarterFrame:
    case midi::MidiType::SongSelect:
      out[0] = static_cast<uint8_t>(cn_prefix | static_cast<uint8_t>(UsbMidiCin::SysCom2Byte));
      out[1] = msg.status;
      out[2] = msg.data1 & midi::MIDI_DATA_MASK;
      out[3] = 0;
      return true;
    case midi::MidiType::SongPosition:
      out[0] = static_cast<uint8_t>(cn_prefix | static_cast<uint8_t>(UsbMidiCin::SysCom3Byte));
      out[1] = msg.status;
      out[2] = msg.data1 & midi::MIDI_DATA_MASK;
      out[3] = msg.data2 & midi::MIDI_DATA_MASK;
      return true;
    case midi::MidiType::TuneRequest:
      out[0] = static_cast<uint8_t>(cn_prefix | static_cast<uint8_t>(UsbMidiCin::SysExEnd1OrSysCom1));
      out[1] = msg.status;
      out[2] = 0;
      out[3] = 0;
      return true;
    default:
      break;
  }

  if (msg.is_realtime() && !midi::midi_is_undefined_status(msg.status)) {
    out[0] = static_cast<uint8_t>(cn_prefix | static_cast<uint8_t>(UsbMidiCin::SingleByte));
    out[1] = msg.status;
    out[2] = 0;
    out[3] = 0;
    return true;
  }

  return false;
}

size_t usb_midi_encode_message(const midi::MidiMessage &msg, uint8_t cable, uint8_t (*out)[USB_MIDI_PACKET_SIZE],
                               size_t max_packets) {
  if (out == nullptr || cable >= USB_MIDI_MAX_CABLES)
    return 0;
  const size_t needed = usb_midi_packet_count(msg);
  if (needed == 0 || needed > max_packets)
    return 0;
  size_t index = 0;
  return usb_midi_encode_each(msg, cable, [out, &index](const uint8_t pkt[USB_MIDI_PACKET_SIZE]) {
    std::memcpy(out[index++], pkt, USB_MIDI_PACKET_SIZE);
  });
}

void UsbMidiTxRing::init(size_t capacity_packets) {
  this->head_ = 0;
  this->tail_ = 0;
  this->count_ = 0;
  this->capacity_ = capacity_packets;
  if (capacity_packets > 0) {
    this->storage_ = std::make_unique<uint8_t[]>(capacity_packets * USB_MIDI_PACKET_SIZE);
  } else {
    this->storage_.reset();
  }
}

bool UsbMidiTxRing::push(const uint8_t packet[USB_MIDI_PACKET_SIZE]) {
  if (this->count_ >= this->capacity_ || this->storage_ == nullptr)
    return false;
  std::memcpy(this->storage_.get() + this->tail_ * USB_MIDI_PACKET_SIZE, packet, USB_MIDI_PACKET_SIZE);
  this->tail_ = (this->tail_ + 1) % this->capacity_;
  this->count_++;
  return true;
}

bool UsbMidiTxRing::push_message(const midi::MidiMessage &msg, uint8_t cable) {
  if (cable >= USB_MIDI_MAX_CABLES)
    return false;
  const size_t needed = usb_midi_packet_count(msg);
  if (needed == 0 || needed > this->free_slots())
    return false;
  const size_t written = usb_midi_encode_each(msg, cable, [this](const uint8_t pkt[USB_MIDI_PACKET_SIZE]) {
    this->push(pkt);
  });
  return written == needed;
}

size_t UsbMidiTxRing::peek_contiguous(const uint8_t *&ptr) const {
  if (this->count_ == 0 || this->storage_ == nullptr) {
    ptr = nullptr;
    return 0;
  }
  ptr = this->storage_.get() + this->head_ * USB_MIDI_PACKET_SIZE;
  const size_t until_end = this->capacity_ - this->head_;
  return this->count_ < until_end ? this->count_ : until_end;
}

void UsbMidiTxRing::consume(size_t n_packets) {
  if (n_packets == 0 || this->capacity_ == 0)
    return;
  if (n_packets >= this->count_) {
    this->clear();
    return;
  }
  this->head_ = (this->head_ + n_packets) % this->capacity_;
  this->count_ -= n_packets;
}

void UsbMidiTxRing::clear() {
  this->head_ = 0;
  this->tail_ = 0;
  this->count_ = 0;
}

}  // namespace esphome::midi_usb
