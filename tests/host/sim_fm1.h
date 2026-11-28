// A pretend FM-1 for the host tests: a 240x240 screen with a Felucca-like
// layout, animated, sent by a real Big Screen encoder over a USB-MIDI link
// with a byte budget per millisecond.
//
// Encoders:
//   BS2  konsumer/foma bigscreen.h, device side, version 2
//   BS1  the same file answering a version 1 hello
//   SM1  pfkellogg's screen_mirror.c, the version 1 encoder the Big Screen
//        factory builds carry
//   NONE a firmware with no Big Screen: it ignores the hellos
//
// License: MIT
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <deque>
#include <vector>

#include "pipeline.h"

extern "C" {
#include "third_party/screen_mirror/screen_mirror.h"
}

enum class Encoder { BS2, BS1, SM1, NONE };

inline const char* encoderName(Encoder e) {
  switch (e) {
    case Encoder::BS2: return "bigscreen.h v2";
    case Encoder::BS1: return "bigscreen.h v1";
    case Encoder::SM1: return "screen_mirror.c v1";
    default: return "no Big Screen";
  }
}

class SimFM1 {
 public:
  // budget: USB-MIDI packet bytes the FM-1 gets out per ms.
  SimFM1(Encoder enc, double budget) : enc_(enc), budget_(budget) {
    // the FM-1's LCD buffers hold RGB565 byte-swapped; bigscreen.h is told so
    bs_dev_init(&dev_, fb_, 240, 240, 240, 1);
    memset(fb_, 0, sizeof fb_);
    drawStatic();
  }

  // The host sent USB-MIDI packets to the OUT endpoint (the viewer's hellos).
  void hostOut(const uint8_t* p, size_t n, uint32_t now) {
    in_.feedAll(p, n, [&](const uint8_t* m, size_t len) {
      hellos++;
      if (enc_ == Encoder::BS2 || enc_ == Encoder::BS1) {
        // BS1: this firmware only knows version 1, so it never hears 'B' 'S'
        if (enc_ == Encoder::BS1 && len > 2 && m[2] == 'B') return;
        bs_dev_sysex(&dev_, m, (uint32_t)len, now);
      } else if (enc_ == Encoder::SM1) {
        sm_sysex(m, (unsigned)len);
      }
    });
  }

  // Draw frame number t of the animation: the graph panel always, the
  // cards every 8th frame, like a synth whose scope runs while the knobs
  // rest.
  //
  // scene 0, SCOPE: the whole panel redrawn every frame, a worst case.
  // scene 1, PLAYHEAD: a step grid that stays put and a playhead that moves
  // 4 px a frame, so only a few columns change, as on a sequencer page.
  int scene = 0;

  void drawFrame(int t) {
    if (scene == 1) {
      if (t == 0) {
        drawGrid();
        changed(0, 76, 240, 198);
      }
      const int x0 = (4 * (t - 1)) % 240, x1 = (4 * t) % 240;
      if (t > 0) restoreGridColumns(x0, 2);
      rect(x1, 76, 2, 122, rgb(255, 255, 255));
      if (t > 0) changed(x0 < x1 ? x0 : 0, 76, (x1 + 2 > x0 + 2 ? x1 + 2 : 240), 198);
      return;
    }
    drawPanel(t);
    changed(0, 76, 240, 198);
    if (t % 8 == 0) {
      drawCards(t / 8);
      changed(0, 28, 240, 73);
    }
  }

  // One millisecond: encode what fits and hand the host the USB transfers
  // it reads (64-byte packets of event packets) through take(buf, n).
  template <typename F>
  void tick(uint32_t now, F&& take) {
    if (enc_ == Encoder::SM1) {
      if (sm_take_full_request()) smQueueRows(0, 240);
      smFlushPending();
      sm_poll(now, &SimFM1::smSend);
    } else if (enc_ != Encoder::NONE) {
      const uint8_t* m;
      uint32_t n;
      while (txq_.size() < 1024 && (n = bs_dev_next(&dev_, now, &m))) push(m, n);
    }
    credit_ += budget_;
    if (credit_ > 4 * 64) credit_ = 4 * 64;
    while (credit_ >= 4 && !txq_.empty()) {
      uint8_t buf[64];
      size_t k = 0;
      while (k < 64 && credit_ >= 4 && !txq_.empty()) {
        // a clock tick now and then, between any two packets
        if (clockEvery && ++packetNo % clockEvery == 0 && k + 8 <= 64) {
          buf[k++] = 0x0F, buf[k++] = 0xF8, buf[k++] = 0, buf[k++] = 0;
        }
        for (int i = 0; i < 4; i++) {
          buf[k++] = txq_.front();
          txq_.pop_front();
        }
        credit_ -= 4;
      }
      sent += k;
      take(buf, k);
    }
  }

  // A hash of rows y0..y1 of a screen held as numbers.
  static uint32_t bandHash(const uint16_t* s, int y0, int y1) {
    uint32_t h = 2166136261u;
    for (int i = y0 * 240; i < y1 * 240; i++) h = (h ^ s[i]) * 16777619u;
    return h;
  }

  // Hash of the graph panel as the FM-1 has it now.
  uint32_t panelHash() const {
    static uint16_t n[240 * 240];
    screenNumbers(n);
    return bandHash(n, 76, 198);
  }

  // The screen as numbers (not byte-swapped), for comparing with the viewer.
  void screenNumbers(uint16_t* out) const {
    for (int i = 0; i < 240 * 240; i++) out[i] = (uint16_t)(fb_[i] >> 8 | fb_[i] << 8);
  }

  bool idle() const { return txq_.empty() && smPending_.empty(); }

  uint32_t hellos = 0;
  uint64_t sent = 0;
  int clockEvery = 0;  // a 0xF8 clock packet every n packets (0: none)

 private:
  static inline SimFM1* self_ = nullptr;

  void changed(int x0, int y0, int x1, int y1) {
    if (enc_ == Encoder::BS2 || enc_ == Encoder::BS1) bs_dev_changed(&dev_, x0, y0, x1, y1);
    if (enc_ == Encoder::SM1 && sm_on()) smQueueRows(y0, y1);
  }

  void push(const uint8_t* m, size_t n) {
    uint8_t p[2048];
    const size_t k = fm1m::sysexToPackets(m, n, p, sizeof p);
    for (size_t i = 0; i < k; i++) txq_.push_back(p[i]);
  }

  // screen_mirror.c takes rows as numbers; a full buffer means "later"
  void smQueueRows(int y0, int y1) {
    for (int y = y0; y < y1; y++) smPending_.push_back(y);
  }
  void smFlushPending() {
    uint16_t row[240];
    while (!smPending_.empty()) {
      const int y = smPending_.front();
      for (int x = 0; x < 240; x++) {
        const uint16_t c = fb_[y * 240 + x];
        row[x] = (uint16_t)(c >> 8 | c << 8);
      }
      if (!sm_rows(row, 0, (unsigned)y, 240, 1)) break;
      smPending_.pop_front();
    }
  }
  static int smSend(const uint8_t* m, unsigned n) {
    if (self_->txq_.size() > 1024) return -2;
    self_->push(m, n);
    return 0;
  }

  void set(int x, int y, uint16_t c) {
    if (x >= 0 && x < 240 && y >= 0 && y < 240) fb_[y * 240 + x] = (uint16_t)(c >> 8 | c << 8);
  }
  static uint16_t rgb(int r, int g, int b) {
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
  }
  void rect(int x0, int y0, int w, int h, uint16_t c) {
    for (int y = y0; y < y0 + h; y++)
      for (int x = x0; x < x0 + w; x++) set(x, y, c);
  }

  void drawStatic() {
    rect(0, 0, 240, 240, rgb(10, 10, 14));
    // header: a name and a tempo, as blocks of "text"
    rect(0, 0, 240, 24, rgb(28, 28, 36));
    for (int i = 0; i < 9; i++) rect(8 + i * 8, 8, 6, 9, rgb(230, 230, 230));
    for (int i = 0; i < 3; i++) rect(196 + i * 8, 8, 6, 9, rgb(255, 160, 40));
    // footer: four labels
    for (int c = 0; c < 4; c++)
      for (int i = 0; i < 4; i++) rect(10 + c * 58 + i * 7, 214, 5, 8, rgb(160, 160, 170));
    drawCards(0);
    drawPanel(0);
  }

  void drawCards(int k) {
    for (int c = 0; c < 4; c++) {
      const int x = 3 + 59 * c;
      rect(x, 28, 57, 44, rgb(24, 24, 30));
      const int v = (int)(20 + 18 * sin(0.7 * c + 0.3 * k));
      rect(x + 6, 56, 45, 6, rgb(50, 50, 60));
      rect(x + 6, 56, v + 7, 6, rgb(255, 120 + 30 * c, 40));
      for (int i = 0; i < 4; i++) rect(x + 6 + i * 7, 34, 5, 8, rgb(200, 200, 210));
    }
  }

  // A 16-step grid with some steps on, in the graph panel
  uint16_t gridAt(int x, int y) const {
    const int step = x / 15, lane = (y - 76) / 30;
    const bool edge = x % 15 == 0 || (y - 76) % 30 == 0;
    const bool on = ((step * 7 + lane * 3) % 5) == 0;
    if (edge) return rgb(40, 44, 60);
    return on ? rgb(255, 140, 40) : rgb(20, 22, 30);
  }
  void drawGrid() {
    for (int y = 76; y < 198; y++)
      for (int x = 0; x < 240; x++) set(x, y, gridAt(x, y));
  }
  void restoreGridColumns(int x, int w) {
    for (int y = 76; y < 198; y++)
      for (int i = x; i < x + w && i < 240; i++) set(i, y, gridAt(i, y));
  }

  // The graph panel: a grid and an anti-aliased scope trace
  void drawPanel(int t) {
    const uint16_t bg = rgb(16, 18, 26);
    rect(0, 76, 240, 122, bg);
    for (int x = 0; x < 240; x += 30) rect(x, 76, 1, 122, rgb(36, 40, 54));
    for (int y = 76; y < 198; y += 30) rect(0, y, 240, 1, rgb(36, 40, 54));
    for (int x = 0; x < 240; x++) {
      const double ph = 0.11 * t;
      const double yc = 137 + 44 * sin(x / 13.0 + ph) * cos(x / 57.0 - ph * 0.4);
      for (int y = (int)yc - 3; y <= (int)yc + 3; y++) {
        const double d = fabs(y - yc);
        const double a = d < 1.0 ? 1.0 : d < 2.5 ? (2.5 - d) / 1.5 : 0.0;
        if (a <= 0 || y < 76 || y >= 198) continue;
        set(x, y, rgb((int)(16 + a * (60 - 16)), (int)(18 + a * (255 - 18)), (int)(26 + a * (190 - 26))));
      }
    }
  }

  Encoder enc_;
  double budget_;
  double credit_ = 0;
  uint32_t packetNo = 0;
  bs_dev dev_;
  uint16_t fb_[240 * 240];
  std::deque<uint8_t> txq_;
  std::deque<int> smPending_;
  fm1m::SysexAssembler<64> in_;

  friend struct SimScope;
};

// screen_mirror.c is one instance with file-scope state; so is its send
// callback. A test that uses SM1 makes one SimScope for its SimFM1.
struct SimScope {
  explicit SimScope(SimFM1& s) { SimFM1::self_ = &s; }
  ~SimScope() { SimFM1::self_ = nullptr; }
};
