// ═══════════════════════════════════════════════════════════
// fm1mirror - USB-MIDI 1.0 event packets to SysEx and back
//
// The FM-1 sends its screen as SysEx over its USB-MIDI bulk endpoint. On
// the wire a SysEx is cut into 4-byte event packets: CIN 4 carries three
// bytes that start or continue it, CIN 5, 6 and 7 end it with one, two or
// three bytes. Notes, clock and other messages arrive as their own packets,
// so they never land inside a SysEx here. A realtime byte (CIN F) may come
// between two packets of a SysEx and is skipped.
//
// Plain C++, no Arduino: the host tests build it as it is.
//
// License: MIT
// ═══════════════════════════════════════════════════════════
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace fm1m {

// Collects SysEx messages from event packets. A message longer than CAP is
// dropped whole (counted in overflows) and the next F0 starts afresh.
template <size_t CAP>
class SysexAssembler {
 public:
  // One 4-byte event packet. True when data()/size() now hold a whole
  // message, F0 .. F7 included; it stays there until the next feed().
  bool feed(const uint8_t* p) {
    const uint8_t cin = p[0] & 0x0F;
    switch (cin) {
      case 0x4:  // SysEx starts or continues: three bytes
        return take(p + 1, 3);
      case 0x5:  // one byte: a SysEx ending with F7, or a 1-byte system common
        if (p[1] == 0xF7) return take(p + 1, 1);
        if (p[1] < 0xF8) abort();
        return false;
      case 0x6:  // SysEx ends with two bytes
        return take(p + 1, 2);
      case 0x7:  // SysEx ends with three bytes
        return take(p + 1, 3);
      default:   // channel messages, realtime, reserved: not part of a SysEx
        return false;
    }
  }

  // Every packet in a USB transfer (n a multiple of 4; a trailing partial
  // packet is ignored). Calls onMessage(data, size) for each whole SysEx.
  template <typename F>
  void feedAll(const uint8_t* buf, size_t n, F&& onMessage) {
    for (size_t i = 0; i + 4 <= n; i += 4) {
      if (buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 0 && buf[i + 3] == 0) continue;  // padding
      if (feed(buf + i)) onMessage(buf_, len_);
    }
  }

  const uint8_t* data() const { return buf_; }
  size_t size() const { return len_; }
  void reset() { inside_ = false; len_ = 0; dropping_ = false; }

  uint32_t messages = 0;   // whole messages delivered
  uint32_t overflows = 0;  // messages longer than CAP, dropped
  uint32_t aborted = 0;    // messages cut short by a new F0 or a status byte

 private:
  bool take(const uint8_t* b, size_t n) {
    bool done = false;
    for (size_t i = 0; i < n; i++) {
      const uint8_t c = b[i];
      if (c == 0xF0) {
        if (inside_ && !dropping_) aborted++;
        inside_ = true;
        dropping_ = false;
        len_ = 0;
        put(c);
        continue;
      }
      if (!inside_) continue;  // a continuation of a message we never saw start
      if (c == 0xF7) {
        put(c);
        inside_ = false;
        if (dropping_) {
          dropping_ = false;
          len_ = 0;
        } else {
          messages++;
          done = true;
        }
        break;  // anything after F7 in this packet is padding
      }
      if (c & 0x80) {  // a status byte inside a SysEx: it is broken
        abort();
        continue;
      }
      put(c);
    }
    return done;
  }

  void put(uint8_t c) {
    if (dropping_) return;
    if (len_ >= CAP) {
      overflows++;
      dropping_ = true;
      len_ = 0;
      return;
    }
    buf_[len_++] = c;
  }

  void abort() {
    if (inside_ && !dropping_) aborted++;
    inside_ = false;
    dropping_ = false;
    len_ = 0;
  }

  uint8_t buf_[CAP];
  size_t len_ = 0;
  bool inside_ = false;
  bool dropping_ = false;
};

// One SysEx (F0 .. F7) as event packets on `cable`. Returns the bytes
// written to out (a multiple of 4), or 0 if out is too small.
inline size_t sysexToPackets(const uint8_t* m, size_t n, uint8_t* out, size_t cap, uint8_t cable = 0) {
  size_t o = 0;
  const uint8_t cn = (uint8_t)(cable << 4);
  for (size_t i = 0; i < n;) {
    const size_t left = n - i;
    if (o + 4 > cap) return 0;
    if (left > 3) {
      out[o] = cn | 0x4;
      out[o + 1] = m[i];
      out[o + 2] = m[i + 1];
      out[o + 3] = m[i + 2];
      i += 3;
    } else {
      out[o] = (uint8_t)(cn | (0x4 + left));  // 5, 6, 7: ends with 1, 2, 3 bytes
      out[o + 1] = m[i];
      out[o + 2] = left > 1 ? m[i + 1] : 0;
      out[o + 3] = left > 2 ? m[i + 2] : 0;
      i += left;
    }
    o += 4;
  }
  return o;
}

}  // namespace fm1m
