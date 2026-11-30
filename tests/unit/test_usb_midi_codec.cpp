#include <cstdio>
#include <cstring>
#include <vector>

#include "esphome/components/midi/midi_message.h"
#include "esphome/components/midi/midi_parser.h"
#include "usb_midi_codec.h"

using namespace esphome::midi;
using namespace esphome::midi_usb;

namespace {

int g_tests = 0;
int g_failed_checks = 0;
int g_failed_tests = 0;

struct TestCase {
  const char *name;
  void (*fn)();
};

std::vector<TestCase> &registry() {
  static std::vector<TestCase> cases;
  return cases;
}

struct Registrar {
  Registrar(const char *name, void (*fn)()) { registry().push_back({name, fn}); }
};

#define TEST(name)                                      \
  static void test_##name();                            \
  static Registrar reg_##name(#name, &test_##name);     \
  static void test_##name()

#define CHECK(cond)                                                                      \
  do {                                                                                   \
    if (!(cond)) {                                                                       \
      std::fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
      g_failed_checks++;                                                                 \
    }                                                                                    \
  } while (0)

#define CHECK_EQ(a, b)                                                                             \
  do {                                                                                             \
    const auto _va = (a);                                                                          \
    const auto _vb = (b);                                                                          \
    if (_va != _vb) {                                                                              \
      std::fprintf(stderr, "  FAIL %s:%d: %s == %s (%lld != %lld)\n", __FILE__, __LINE__, #a, #b,  \
                   static_cast<long long>(_va), static_cast<long long>(_vb));                      \
      g_failed_checks++;                                                                           \
    }                                                                                              \
  } while (0)

bool pkt_eq(const uint8_t a[4], uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3) {
  return a[0] == b0 && a[1] == b1 && a[2] == b2 && a[3] == b3;
}

struct RecordedMsg {
  MidiMessage msg;
  std::vector<uint8_t> sysex;
};

struct Recorder : public MidiParserListener {
  void on_midi_message(const MidiMessage &m) override {
    RecordedMsg r;
    r.msg = m;
    if (m.is_sysex()) {
      r.sysex.assign(m.sysex_data, m.sysex_data + m.sysex_length);
      r.msg.sysex_data = nullptr;
    }
    got.push_back(std::move(r));
  }
  std::vector<RecordedMsg> got;
};

}  // namespace

TEST(cin_lengths_all_16) {
  CHECK_EQ(usb_midi_cin_length(0x0), 0);
  CHECK_EQ(usb_midi_cin_length(0x1), 0);
  CHECK_EQ(usb_midi_cin_length(0x2), 2);
  CHECK_EQ(usb_midi_cin_length(0x3), 3);
  CHECK_EQ(usb_midi_cin_length(0x4), 3);
  CHECK_EQ(usb_midi_cin_length(0x5), 1);
  CHECK_EQ(usb_midi_cin_length(0x6), 2);
  CHECK_EQ(usb_midi_cin_length(0x7), 3);
  CHECK_EQ(usb_midi_cin_length(0x8), 3);
  CHECK_EQ(usb_midi_cin_length(0x9), 3);
  CHECK_EQ(usb_midi_cin_length(0xA), 3);
  CHECK_EQ(usb_midi_cin_length(0xB), 3);
  CHECK_EQ(usb_midi_cin_length(0xC), 2);
  CHECK_EQ(usb_midi_cin_length(0xD), 2);
  CHECK_EQ(usb_midi_cin_length(0xE), 3);
  CHECK_EQ(usb_midi_cin_length(0xF), 1);
  CHECK_EQ(usb_midi_cin_length(0x10), 0);
  CHECK_EQ(usb_midi_cin_length(0xFF), 0);
}

TEST(decode_packets_and_cables) {
  uint8_t cable = 99;
  uint8_t out[3] = {};

  const uint8_t p_note[4] = {0x39, 0x92, 60, 100};  // cable 3, NoteOn
  CHECK_EQ(usb_midi_decode_packet(p_note, cable, out), 3);
  CHECK_EQ(cable, 3);
  CHECK(out[0] == 0x92 && out[1] == 60 && out[2] == 100);

  const uint8_t p_pc[4] = {0xFC, 0xC5, 42, 0x00};  // cable 15, ProgramChange
  CHECK_EQ(usb_midi_decode_packet(p_pc, cable, out), 2);
  CHECK_EQ(cable, 15);
  CHECK(out[0] == 0xC5 && out[1] == 42);

  const uint8_t p_rt[4] = {0x0F, 0xF8, 0x00, 0x00};  // cable 0, Clock
  CHECK_EQ(usb_midi_decode_packet(p_rt, cable, out), 1);
  CHECK_EQ(cable, 0);
  CHECK_EQ(out[0], 0xF8);

  const uint8_t p_misc[4] = {0x50, 0x11, 0x22, 0x33};  // cable 5, reserved CIN 0
  CHECK_EQ(usb_midi_decode_packet(p_misc, cable, out), 0);
  CHECK_EQ(cable, 5);

  const uint8_t p_cable_ev[4] = {0x71, 0x11, 0x22, 0x33};  // cable 7, reserved CIN 1
  CHECK_EQ(usb_midi_decode_packet(p_cable_ev, cable, out), 0);
  CHECK_EQ(cable, 7);
}

TEST(encode_all_short_messages) {
  uint8_t pkt[4] = {0xAA, 0xAA, 0xAA, 0xAA};

  CHECK(usb_midi_encode_short(MidiMessage::note_off(1, 60, 64), 0, pkt));
  CHECK(pkt_eq(pkt, 0x08, 0x80, 60, 64));

  CHECK(usb_midi_encode_short(MidiMessage::note_on(16, 72, 127), 1, pkt));
  CHECK(pkt_eq(pkt, 0x19, 0x9F, 72, 127));

  CHECK(usb_midi_encode_short(MidiMessage::poly_pressure(2, 60, 50), 2, pkt));
  CHECK(pkt_eq(pkt, 0x2A, 0xA1, 60, 50));

  CHECK(usb_midi_encode_short(MidiMessage::control_change(3, 7, 100), 3, pkt));
  CHECK(pkt_eq(pkt, 0x3B, 0xB2, 7, 100));

  CHECK(usb_midi_encode_short(MidiMessage::program_change(4, 12), 4, pkt));
  CHECK(pkt_eq(pkt, 0x4C, 0xC3, 12, 0x00));

  CHECK(usb_midi_encode_short(MidiMessage::channel_pressure(5, 88), 5, pkt));
  CHECK(pkt_eq(pkt, 0x5D, 0xD4, 88, 0x00));

  CHECK(usb_midi_encode_short(MidiMessage::pitch_bend(6, 0), 6, pkt));
  CHECK(pkt_eq(pkt, 0x6E, 0xE5, 0x00, 0x40));

  CHECK(usb_midi_encode_short(MidiMessage::time_code_quarter_frame(0x35), 7, pkt));
  CHECK(pkt_eq(pkt, 0x72, 0xF1, 0x35, 0x00));

  CHECK(usb_midi_encode_short(MidiMessage::song_position(300), 8, pkt));
  CHECK(pkt_eq(pkt, 0x83, 0xF2, 300 & 0x7F, 300 >> 7));

  CHECK(usb_midi_encode_short(MidiMessage::song_select(9), 9, pkt));
  CHECK(pkt_eq(pkt, 0x92, 0xF3, 9, 0x00));

  CHECK(usb_midi_encode_short(MidiMessage::tune_request(), 10, pkt));
  CHECK(pkt_eq(pkt, 0xA5, 0xF6, 0x00, 0x00));

  const MidiType rts[] = {MidiType::Clock, MidiType::Start, MidiType::Continue,
                          MidiType::Stop, MidiType::ActiveSensing, MidiType::SystemReset};
  for (MidiType rt : rts) {
    CHECK(usb_midi_encode_short(MidiMessage::realtime(rt), 15, pkt));
    CHECK(pkt_eq(pkt, 0xFF, midi_status_byte(rt), 0x00, 0x00));
  }
}

TEST(encode_rejects_invalid) {
  uint8_t pkts[4][4] = {};
  CHECK_EQ(usb_midi_packet_count(MidiMessage{}), 0);
  CHECK_EQ(usb_midi_encode_message(MidiMessage{}, 0, pkts, 4), 0);

  // Undefined statuses
  MidiMessage bad;
  bad.status = 0xF4;
  CHECK_EQ(usb_midi_packet_count(bad), 0);
  bad.status = 0xF9;
  CHECK_EQ(usb_midi_packet_count(bad), 0);

  // Invalid SysEx views
  bad.status = 0xF0;
  bad.sysex_data = nullptr;
  bad.sysex_length = 0;
  CHECK_EQ(usb_midi_packet_count(bad), 0);
  const uint8_t unframed[] = {0x01, 0x02};
  bad.sysex_data = unframed;
  bad.sysex_length = 2;
  CHECK_EQ(usb_midi_packet_count(bad), 0);

  // Cable >= 16 rejected
  CHECK_EQ(usb_midi_encode_message(MidiMessage::note_on(1, 60, 100), 16, pkts, 4), 0);
  CHECK(!usb_midi_encode_short(MidiMessage::note_on(1, 60, 100), 16, pkts[0]));

  // Buffer too small for SysEx
  const uint8_t sx4[] = {0xF0, 0x7D, 0x01, 0xF7};
  CHECK_EQ(usb_midi_packet_count(MidiMessage::sysex(sx4, sizeof(sx4))), 2);
  CHECK_EQ(usb_midi_encode_message(MidiMessage::sysex(sx4, sizeof(sx4)), 0, pkts, 1), 0);
}

TEST(encode_sysex_all_lengths) {
  uint8_t pkts[8][4] = {};

  // 2 bytes: F0 F7 -> 1 packet, CIN 0x6
  const uint8_t sx2[] = {0xF0, 0xF7};
  CHECK_EQ(usb_midi_encode_message(MidiMessage::sysex(sx2, sizeof(sx2)), 0, pkts, 8), 1);
  CHECK(pkt_eq(pkts[0], 0x06, 0xF0, 0xF7, 0x00));

  // 3 bytes: F0 7E F7 -> 1 packet, CIN 0x7
  const uint8_t sx3[] = {0xF0, 0x7E, 0xF7};
  CHECK_EQ(usb_midi_encode_message(MidiMessage::sysex(sx3, sizeof(sx3)), 1, pkts, 8), 1);
  CHECK(pkt_eq(pkts[0], 0x17, 0xF0, 0x7E, 0xF7));

  // 4 bytes: F0 7E 7F F7 -> 2 packets, CIN 0x4 + CIN 0x5
  const uint8_t sx4[] = {0xF0, 0x7E, 0x7F, 0xF7};
  CHECK_EQ(usb_midi_encode_message(MidiMessage::sysex(sx4, sizeof(sx4)), 2, pkts, 8), 2);
  CHECK(pkt_eq(pkts[0], 0x24, 0xF0, 0x7E, 0x7F));
  CHECK(pkt_eq(pkts[1], 0x25, 0xF7, 0x00, 0x00));

  // 5 bytes: F0 7E 7F 06 F7 -> 2 packets, CIN 0x4 + CIN 0x6
  const uint8_t sx5[] = {0xF0, 0x7E, 0x7F, 0x06, 0xF7};
  CHECK_EQ(usb_midi_encode_message(MidiMessage::sysex(sx5, sizeof(sx5)), 3, pkts, 8), 2);
  CHECK(pkt_eq(pkts[0], 0x34, 0xF0, 0x7E, 0x7F));
  CHECK(pkt_eq(pkts[1], 0x36, 0x06, 0xF7, 0x00));

  // 6 bytes: F0 7E 7F 06 01 F7 -> 2 packets, CIN 0x4 + CIN 0x7
  const uint8_t sx6[] = {0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7};
  CHECK_EQ(usb_midi_encode_message(MidiMessage::sysex(sx6, sizeof(sx6)), 15, pkts, 8), 2);
  CHECK(pkt_eq(pkts[0], 0xF4, 0xF0, 0x7E, 0x7F));
  CHECK(pkt_eq(pkts[1], 0xF7, 0x06, 0x01, 0xF7));

  // 7 bytes: F0 01 02 03 04 05 F7 -> 3 packets, CIN 0x4 + 0x4 + 0x5
  const uint8_t sx7[] = {0xF0, 0x01, 0x02, 0x03, 0x04, 0x05, 0xF7};
  CHECK_EQ(usb_midi_encode_message(MidiMessage::sysex(sx7, sizeof(sx7)), 0, pkts, 8), 3);
  CHECK(pkt_eq(pkts[0], 0x04, 0xF0, 0x01, 0x02));
  CHECK(pkt_eq(pkts[1], 0x04, 0x03, 0x04, 0x05));
  CHECK(pkt_eq(pkts[2], 0x05, 0xF7, 0x00, 0x00));
}

TEST(round_trip_multi_cable_and_interleaved_realtime) {
  // Two independent cables receiving interleaved SysEx, notes, and mid-SysEx realtime clocks.
  uint8_t buf0[512];
  uint8_t buf1[512];
  MidiParser p0, p1;
  Recorder r0, r1;
  p0.set_sysex_buffer(buf0, sizeof(buf0));
  p0.set_listener(&r0);
  p1.set_sysex_buffer(buf1, sizeof(buf1));
  p1.set_listener(&r1);

  std::vector<uint8_t> big_sysex(200);
  big_sysex[0] = 0xF0;
  for (size_t i = 1; i + 1 < big_sysex.size(); i++)
    big_sysex[i] = static_cast<uint8_t>(i & 0x7F);
  big_sysex.back() = 0xF7;

  // Encode big SysEx on cable 0 into packets.
  std::vector<uint8_t> wire_pkts;
  auto emit_vec = [&wire_pkts](const uint8_t pkt[4]) { wire_pkts.insert(wire_pkts.end(), pkt, pkt + 4); };

  // Build interleaved USB packet stream: first 10 packets of cable 0 SysEx, then Clock on cable 0,
  // then a NoteOn on cable 1, then remaining packets of cable 0 SysEx.
  std::vector<uint8_t> sx_pkts;
  usb_midi_encode_each(MidiMessage::sysex(big_sysex.data(), big_sysex.size()), 0,
                       [&sx_pkts](const uint8_t pkt[4]) { sx_pkts.insert(sx_pkts.end(), pkt, pkt + 4); });
  CHECK_EQ(sx_pkts.size(), ((200 + 2) / 3) * 4);

  wire_pkts.insert(wire_pkts.end(), sx_pkts.begin(), sx_pkts.begin() + 40);
  usb_midi_encode_each(MidiMessage::realtime(MidiType::Clock), 0, emit_vec);
  usb_midi_encode_each(MidiMessage::note_on(5, 64, 111), 1, emit_vec);
  wire_pkts.insert(wire_pkts.end(), sx_pkts.begin() + 40, sx_pkts.end());

  // Decode all packets and route by cable.
  for (size_t off = 0; off < wire_pkts.size(); off += 4) {
    uint8_t cable = 0;
    uint8_t bytes[3] = {};
    const uint8_t len = usb_midi_decode_packet(&wire_pkts[off], cable, bytes);
    CHECK(len > 0);
    if (cable == 0)
      p0.feed(bytes, len);
    else if (cable == 1)
      p1.feed(bytes, len);
  }

  // Cable 0: Clock arrived first (mid-SysEx), then complete 200-byte SysEx.
  CHECK_EQ(r0.got.size(), 2);
  if (r0.got.size() == 2) {
    CHECK(r0.got[0].msg.type() == MidiType::Clock);
    CHECK(r0.got[1].msg.is_sysex());
    CHECK(!r0.got[1].msg.sysex_truncated);
    CHECK(r0.got[1].sysex == big_sysex);
  }
  // Cable 1: NoteOn completely undisturbed by cable 0's SysEx.
  CHECK_EQ(r1.got.size(), 1);
  if (r1.got.size() == 1) {
    CHECK(r1.got[0].msg.type() == MidiType::NoteOn);
    CHECK_EQ(r1.got[0].msg.channel(), 5);
    CHECK_EQ(r1.got[0].msg.note(), 64);
    CHECK_EQ(r1.got[0].msg.velocity(), 111);
  }
}

TEST(tx_ring_wrap_and_atomic_push) {
  UsbMidiTxRing ring;
  ring.init(5);
  CHECK_EQ(ring.capacity(), 5);
  CHECK_EQ(ring.size(), 0);
  CHECK_EQ(ring.free_slots(), 5);
  CHECK(ring.empty());

  // Push 3 short messages (slots 0, 1, 2).
  CHECK(ring.push_message(MidiMessage::note_on(1, 60, 100), 0));
  CHECK(ring.push_message(MidiMessage::note_on(1, 62, 100), 0));
  CHECK(ring.push_message(MidiMessage::note_on(1, 64, 100), 0));
  CHECK_EQ(ring.size(), 3);
  CHECK_EQ(ring.free_slots(), 2);

  // A 3-packet SysEx (7 bytes) does not fit in 2 free slots: MUST fail atomically with 0 packets added.
  const uint8_t sx7[] = {0xF0, 1, 2, 3, 4, 5, 0xF7};
  CHECK(!ring.push_message(MidiMessage::sysex(sx7, sizeof(sx7)), 1));
  CHECK_EQ(ring.size(), 3);
  CHECK_EQ(ring.free_slots(), 2);

  // Consume 2 packets (head moves to 2), leaving 4 free slots.
  const uint8_t *ptr = nullptr;
  CHECK_EQ(ring.peek_contiguous(ptr), 3);
  CHECK(pkt_eq(ptr, 0x09, 0x90, 60, 100));
  CHECK(pkt_eq(ptr + 4, 0x09, 0x90, 62, 100));
  ring.consume(2);
  CHECK_EQ(ring.size(), 1);
  CHECK_EQ(ring.free_slots(), 4);

  // Now the 3-packet SysEx wraps across the end of the 5-slot ring (slots 3, 4, 0)!
  CHECK(ring.push_message(MidiMessage::sysex(sx7, sizeof(sx7)), 1));
  CHECK_EQ(ring.size(), 4);

  // First contiguous run: slots 2, 3, 4 (3 packets: NoteOn 64 + SysEx pkt 0 + SysEx pkt 1).
  CHECK_EQ(ring.peek_contiguous(ptr), 3);
  CHECK(pkt_eq(ptr, 0x09, 0x90, 64, 100));
  CHECK(pkt_eq(ptr + 4, 0x14, 0xF0, 1, 2));
  CHECK(pkt_eq(ptr + 8, 0x14, 3, 4, 5));
  ring.consume(3);

  // Second contiguous run: slot 0 (1 packet: SysEx end pkt 2).
  CHECK_EQ(ring.peek_contiguous(ptr), 1);
  CHECK(pkt_eq(ptr, 0x15, 0xF7, 0, 0));
  ring.consume(1);
  CHECK(ring.empty());
  CHECK_EQ(ring.peek_contiguous(ptr), 0);
  CHECK(ptr == nullptr);

  // Push and clear on disconnect.
  CHECK(ring.push_message(MidiMessage::realtime(MidiType::Start), 0));
  CHECK(!ring.empty());
  ring.clear();
  CHECK(ring.empty());
  CHECK_EQ(ring.free_slots(), 5);
}

int main() {
  for (const auto &tc : registry()) {
    const int before = g_failed_checks;
    tc.fn();
    g_tests++;
    if (g_failed_checks == before) {
      std::printf("ok   %s\n", tc.name);
    } else {
      std::printf("FAIL %s\n", tc.name);
      g_failed_tests++;
    }
  }
  std::printf("\n%d tests, %d failed, %d failed checks\n", g_tests, g_failed_tests, g_failed_checks);
  return g_failed_tests == 0 ? 0 : 1;
}
