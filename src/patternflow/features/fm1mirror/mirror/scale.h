// ═══════════════════════════════════════════════════════════
// fm1mirror - a part of the FM-1's screen onto the 128x64 panel
//
// Area-averaged: each panel pixel is the mean of the screen pixels it
// covers, counted by how much of each it covers. The FM-1 draws 1-pixel
// lines and anti-aliased text, and the panel's scale is about 0.53, so
// skipping pixels (nearest neighbour) would drop every other line. Here a
// line keeps half its brightness instead of vanishing.
//
// The tables are built once per crop change; a frame is then about nine
// taps a pixel for the 240x122 graph panel, well under a millisecond.
//
// Plain C++, no Arduino.
//
// License: MIT
// ═══════════════════════════════════════════════════════════
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace fm1m {

struct Rect {
  int16_t x, y, w, h;
};

enum class Fit : uint8_t {
  Fill,  // stretch the crop over the whole output
  Keep,  // keep its shape, centred, black around it
};

class Scaler {
 public:
  static constexpr int MAX_OUT = 128;  // the longest output side
  static constexpr int MAX_TAPS = 8;   // source pixels per output pixel, per axis

  // src: the part of a sw x sh screen to show. dw x dh: the output.
  // Returns false (and keeps the old setup) for a crop it cannot do.
  bool configure(Rect src, int sw, int sh, int dw, int dh, Fit fit) {
    if (dw <= 0 || dh <= 0 || dw > MAX_OUT || dh > MAX_OUT) return false;
    if (src.w <= 0 || src.h <= 0 || src.x < 0 || src.y < 0 || src.x + src.w > sw || src.y + src.h > sh) return false;
    int ow = dw, oh = dh;
    if (fit == Fit::Keep) {
      // the largest output of the crop's shape that fits in dw x dh
      if ((int32_t)src.w * dh > (int32_t)src.h * dw) {
        oh = (int)(((int32_t)src.h * dw + src.w / 2) / src.w);
        if (oh < 1) oh = 1;
      } else {
        ow = (int)(((int32_t)src.w * dh + src.h / 2) / src.h);
        if (ow < 1) ow = 1;
      }
    }
    // More than MAX_TAPS - 1 source pixels per output pixel would need longer
    // tables. Under that, an output pixel touches at most MAX_TAPS of them,
    // so build() below cannot fail and the tables are built in place (they
    // are 2.5 KB each: too big to stage on a task's stack).
    if (src.w > ow * (MAX_TAPS - 1) || src.h > oh * (MAX_TAPS - 1)) return false;
    ax_.build(src.x, src.w, ow);
    ay_.build(src.y, src.h, oh);
    dw_ = dw;
    dh_ = dh;
    ox_ = (dw - ow) / 2;
    oy_ = (dh - oh) / 2;
    ow_ = ow;
    oh_ = oh;
    stride_ = sw;
    ready_ = true;
    return true;
  }

  // screen: RGB565 as numbers, stride = sw. out: dw * dh * 3 bytes, RGB888.
  void run(const uint16_t* screen, uint8_t* out) const {
    if (!ready_) return;
    for (int i = 0; i < dw_ * dh_ * 3; i++) out[i] = 0;
    for (int j = 0; j < oh_; j++) {
      const Taps& ty = ay_.taps[j];
      uint8_t* row = out + ((size_t)(oy_ + j) * dw_ + ox_) * 3;
      for (int i = 0; i < ow_; i++) {
        const Taps& tx = ax_.taps[i];
        uint32_t r = 0, g = 0, b = 0;
        for (int v = 0; v < ty.n; v++) {
          const uint16_t* line = screen + (size_t)(ty.first + v) * stride_ + tx.first;
          uint32_t rr = 0, gg = 0, bb = 0;
          for (int u = 0; u < tx.n; u++) {
            const uint32_t c = line[u], w = tx.w[u];
            rr += w * R8(c);
            gg += w * G8(c);
            bb += w * B8(c);
          }
          const uint32_t wy = ty.w[v];
          r += (rr >> 8) * wy;
          g += (gg >> 8) * wy;
          b += (bb >> 8) * wy;
        }
        row[i * 3 + 0] = (uint8_t)((r + 128) >> 8);
        row[i * 3 + 1] = (uint8_t)((g + 128) >> 8);
        row[i * 3 + 2] = (uint8_t)((b + 128) >> 8);
      }
    }
  }

  bool ready() const { return ready_; }

  static uint32_t R8(uint32_t c) { const uint32_t r = c >> 11 & 31; return r << 3 | r >> 2; }
  static uint32_t G8(uint32_t c) { const uint32_t g = c >> 5 & 63; return g << 2 | g >> 4; }
  static uint32_t B8(uint32_t c) { const uint32_t b = c & 31; return b << 3 | b >> 2; }

 private:
  // One output pixel's source pixels along an axis, weights summing to 256.
  struct Taps {
    int16_t first;
    uint8_t n;
    uint16_t w[MAX_TAPS];
  };

  struct Axis {
    Taps taps[MAX_OUT];
    // Output pixel k covers [start + k * len / out, start + (k + 1) * len / out)
    // of the source, in 1/256ths of a pixel.
    void build(int start, int len, int out) {
      for (int k = 0; k < out; k++) {
        const int32_t a = (int32_t)start * 256 + (int32_t)k * len * 256 / out;
        const int32_t z = (int32_t)start * 256 + (int32_t)(k + 1) * len * 256 / out;
        const int first = a >> 8, last = (z - 1) >> 8;
        int n = last - first + 1;
        if (n > MAX_TAPS) n = MAX_TAPS;  // (configure() rules this out)
        Taps& t = taps[k];
        t.first = (int16_t)first;
        t.n = (uint8_t)n;
        const int32_t span = z - a;
        uint32_t sum = 0;
        for (int i = 0; i < n; i++) {
          const int32_t lo = (first + i) * 256 > a ? (first + i) * 256 : a;
          const int32_t hi = (first + i + 1) * 256 < z ? (first + i + 1) * 256 : z;
          t.w[i] = (uint16_t)((hi - lo) * 256 / span);
          sum += t.w[i];
        }
        t.w[n - 1] = (uint16_t)(t.w[n - 1] + (256 - sum));  // rounding goes to the last tap
      }
    }
  };

  Axis ax_ = {}, ay_ = {};
  int dw_ = 0, dh_ = 0, ox_ = 0, oy_ = 0, ow_ = 0, oh_ = 0, stride_ = 0;
  bool ready_ = false;
};

}  // namespace fm1m
