#pragma once

// USB-MIDI 1.0 4-byte Event Packet codec and pre-allocated TX packet ring buffer.
// Standard headers + midi_message.h only: builds and unit-tests on the host without ESPHome or TinyUSB.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>

#include "esphome/components/midi/midi_message.h"

namespace esphome::midi_usb {

static constexpr uint8_t USB_MIDI_MAX_CABLES = 16;
static constexpr size_t USB_MIDI_PACKET_SIZE = 4;

/// USB-MIDI 1.0 Table 4-1 Code Index Numbers (low nibble of event packet byte 0).
enum class UsbMidiCin : uint8_t {
  Misc = 0x0,                  // Reserved
  CableEvent = 0x1,            // Reserved
  SysCom2Byte = 0x2,           // 2-byte System Common (MTC Quarter Frame, Song Select)
  SysCom3Byte = 0x3,           // 3-byte System Common (Song Position Pointer)
  SysExStartOrContinue = 0x4,  // SysEx starts or continues (3 bytes)
  SysExEnd1OrSysCom1 = 0x5,    // 1-byte System Common (Tune Request) or SysEx ends with 1 byte
  SysExEnd2 = 0x6,             // SysEx ends with 2 bytes
  SysExEnd3 = 0x7,             // SysEx ends with 3 bytes
  NoteOff = 0x8,               // 3 bytes
  NoteOn = 0x9,                // 3 bytes
  PolyKeyPress = 0xA,          // 3 bytes
  ControlChange = 0xB,         // 3 bytes
  ProgramChange = 0xC,         // 2 bytes
  ChannelPressure = 0xD,       // 2 bytes
  PitchBend = 0xE,             // 3 bytes
  SingleByte = 0xF,            // 1 byte (System Real-Time or single raw byte)
};

/// Number of valid MIDI bytes carried in a USB-MIDI 1.0 event packet with Code Index Number `cin` (0..15).
/// Returns 0 for reserved CINs (0x0, 0x1) and any value > 0xF.
constexpr uint8_t usb_midi_cin_length(uint8_t cin) {
  switch (static_cast<UsbMidiCin>(cin)) {
    case UsbMidiCin::SysExEnd1OrSysCom1:
    case UsbMidiCin::SingleByte:
      return 1;
    case UsbMidiCin::SysCom2Byte:
    case UsbMidiCin::SysExEnd2:
    case UsbMidiCin::ProgramChange:
    case UsbMidiCin::ChannelPressure:
      return 2;
    case UsbMidiCin::SysCom3Byte:
    case UsbMidiCin::SysExStartOrContinue:
    case UsbMidiCin::SysExEnd3:
    case UsbMidiCin::NoteOff:
    case UsbMidiCin::NoteOn:
    case UsbMidiCin::PolyKeyPress:
    case UsbMidiCin::ControlChange:
    case UsbMidiCin::PitchBend:
      return 3;
    default:
      return 0;
  }
}

/// Decode one 4-byte USB-MIDI 1.0 event packet into its cable number (0..15) and 0..3 MIDI bytes.
/// Returns 0 for reserved CINs (0x0, 0x1); `cable` is still populated.
inline uint8_t usb_midi_decode_packet(const uint8_t packet[USB_MIDI_PACKET_SIZE], uint8_t &cable, uint8_t out[3]) {
  cable = static_cast<uint8_t>((packet[0] >> 4) & 0x0F);
  const uint8_t len = usb_midi_cin_length(packet[0] & 0x0F);
  for (uint8_t i = 0; i < len; i++) {
    out[i] = packet[1 + i];
  }
  return len;
}

/// Number of 4-byte USB-MIDI 1.0 packets required to encode `msg`. Returns 0 if `msg` is invalid.
size_t usb_midi_packet_count(const midi::MidiMessage &msg);

/// Encode a single non-SysEx `MidiMessage` into one 4-byte USB-MIDI packet. Returns true on success.
bool usb_midi_encode_short(const midi::MidiMessage &msg, uint8_t cable, uint8_t out[USB_MIDI_PACKET_SIZE]);

/// Encode `msg` (short or SysEx) for virtual `cable` (0..15), invoking `emit(const uint8_t packet[4])`
/// once per generated packet. Returns the number of packets emitted (0 if `msg` or `cable` is invalid).
template<typename EmitFn>
size_t usb_midi_encode_each(const midi::MidiMessage &msg, uint8_t cable, EmitFn &&emit) {
  if (cable >= USB_MIDI_MAX_CABLES)
    return 0;
  const size_t total = usb_midi_packet_count(msg);
  if (total == 0)
    return 0;

  uint8_t pkt[USB_MIDI_PACKET_SIZE];
  if (!msg.is_sysex()) {
    if (!usb_midi_encode_short(msg, cable, pkt))
      return 0;
    emit(pkt);
    return 1;
  }

  const uint8_t cn_prefix = static_cast<uint8_t>(cable << 4);
  const uint8_t *data = msg.sysex_data;
  const size_t length = msg.sysex_length;
  size_t emitted = 0;
  size_t i = 0;
  while (length - i > 3) {
    pkt[0] = static_cast<uint8_t>(cn_prefix | static_cast<uint8_t>(UsbMidiCin::SysExStartOrContinue));
    pkt[1] = data[i];
    pkt[2] = data[i + 1];
    pkt[3] = data[i + 2];
    emit(pkt);
    i += 3;
    emitted++;
  }

  const size_t rem = length - i;
  if (rem == 1) {
    pkt[0] = static_cast<uint8_t>(cn_prefix | static_cast<uint8_t>(UsbMidiCin::SysExEnd1OrSysCom1));
    pkt[1] = data[i];
    pkt[2] = 0;
    pkt[3] = 0;
  } else if (rem == 2) {
    pkt[0] = static_cast<uint8_t>(cn_prefix | static_cast<uint8_t>(UsbMidiCin::SysExEnd2));
    pkt[1] = data[i];
    pkt[2] = data[i + 1];
    pkt[3] = 0;
  } else {
    pkt[0] = static_cast<uint8_t>(cn_prefix | static_cast<uint8_t>(UsbMidiCin::SysExEnd3));
    pkt[1] = data[i];
    pkt[2] = data[i + 1];
    pkt[3] = data[i + 2];
  }
  emit(pkt);
  return emitted + 1;
}

/// Encode `msg` into a caller-supplied array of 4-byte packets. Returns the number of packets written,
/// or 0 if `msg`/`cable` is invalid or `max_packets` is too small.
size_t usb_midi_encode_message(const midi::MidiMessage &msg, uint8_t cable, uint8_t (*out)[USB_MIDI_PACKET_SIZE],
                               size_t max_packets);

/// Fixed-capacity circular buffer of 4-byte USB-MIDI event packets.
///
/// Allocated once via init(); never allocates on push/consume. Main-loop single-threaded use.
class UsbMidiTxRing {
 public:
  UsbMidiTxRing() = default;
  UsbMidiTxRing(const UsbMidiTxRing &) = delete;
  UsbMidiTxRing &operator=(const UsbMidiTxRing &) = delete;

  /// Allocate storage for `capacity_packets` 4-byte packets.
  void init(size_t capacity_packets);

  size_t capacity() const { return this->capacity_; }
  size_t size() const { return this->count_; }
  size_t free_slots() const { return this->capacity_ - this->count_; }
  bool empty() const { return this->count_ == 0; }

  /// Push one 4-byte packet. Returns false if the ring is full.
  bool push(const uint8_t packet[USB_MIDI_PACKET_SIZE]);

  /// Atomically encode and push all packets for `msg` on `cable` (0..15).
  /// Returns false without modifying the ring if `msg`/`cable` is invalid or does not fit.
  bool push_message(const midi::MidiMessage &msg, uint8_t cable);

  /// Return the largest contiguous run of readable packets starting at the head, setting `ptr` to its first byte.
  size_t peek_contiguous(const uint8_t *&ptr) const;

  /// Remove `n_packets` packets from the head after they have been handed to TinyUSB.
  void consume(size_t n_packets);

  /// Discard all queued packets (e.g. on USB disconnect/suspend).
  void clear();

 protected:
  std::unique_ptr<uint8_t[]> storage_;
  size_t capacity_{0};
  size_t head_{0};
  size_t tail_{0};
  size_t count_{0};
};

}  // namespace esphome::midi_usb
