// ═══════════════════════════════════════════════════════════
// fm1mirror - which part of the FM-1's screen the panel shows
//
// The panel is 128x64 and the FM-1's screen 240x240, so the panel shows a
// part of it. Three views to start from, and the knobs move from there:
// one pans up and down, one zooms. What the knobs did is kept per firmware,
// under the name the FM-1 gives over USB, because every firmware lays out
// its screen differently.
//
// PANEL is Felucca's graph panel, rows 76-197 (Y_GRAPH 76, H_GRAPH 122 in
// Felucca's firmware/src/ui.c). Most of the hub's firmwares come from
// Felucca and many keep that layout, so it is the default. TOP is the upper
// half. FULL is the whole screen, 64x64 in the middle of the panel.
//
// Plain C++, no Arduino.
//
// License: MIT
// ═══════════════════════════════════════════════════════════
#pragma once

#include <stdint.h>

#include "scale.h"
#include "session.h"

namespace fm1m {

struct View {
  const char* name;
  Rect rect;
  Fit fit;
};

constexpr View VIEWS[] = {
    {"PANEL", {0, 76, 240, 122}, Fit::Fill},
    {"TOP", {0, 0, 240, 120}, Fit::Fill},
    {"FULL", {0, 0, 240, 240}, Fit::Keep},
};
constexpr uint8_t VIEW_COUNT = sizeof(VIEWS) / sizeof(VIEWS[0]);

// A view as the knobs left it. Small enough to keep in NVS as it is.
struct Crop {
  static constexpr int PAN_STEP = 2;   // screen pixels a detent
  static constexpr int ZOOM_STEP = 4;  // screen pixels of height a detent
  static constexpr int MIN_H = 16;

  uint8_t view = 0;
  int16_t dy = 0;  // pan: down is positive
  int16_t dh = 0;  // zoom: height added to the view's, negative is closer

  const View& base() const { return VIEWS[view < VIEW_COUNT ? view : 0]; }

  // The view's rectangle, zoomed about its centre and panned, in the
  // view's own shape, kept inside the screen.
  Rect rect() const {
    const Rect b = base().rect;
    const int maxH = b.w >= b.h ? (int)((int32_t)SCREEN_W * b.h / b.w) : SCREEN_H;
    int h = b.h + dh;
    if (h > maxH) h = maxH;
    if (h < MIN_H) h = MIN_H;
    int w = (int)(((int32_t)h * b.w + b.h / 2) / b.h);
    if (w > SCREEN_W) w = SCREEN_W;
    if (w < 1) w = 1;
    int x = b.x + (b.w - w) / 2;
    int y = b.y + (b.h - h) / 2 + dy;
    if (x < 0) x = 0;
    if (x > SCREEN_W - w) x = SCREEN_W - w;
    if (y < 0) y = 0;
    if (y > SCREEN_H - h) y = SCREEN_H - h;
    return {(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h};
  }

  // Each returns true if the rectangle moved.
  bool pan(int detents) {
    if (!detents) return false;
    const Rect before = rect();
    dy = (int16_t)(dy + detents * PAN_STEP);
    // keep dy where the rectangle can still move back at once
    const Rect after = rect();
    const Rect b = base().rect;
    dy = (int16_t)(after.y - (b.y + (b.h - after.h) / 2));
    return after.y != before.y;
  }

  bool zoom(int detents) {
    if (!detents) return false;
    const Rect before = rect();
    dh = (int16_t)(dh + detents * ZOOM_STEP);
    const Rect after = rect();
    dh = (int16_t)(after.h - base().rect.h);
    dy = (int16_t)(after.y - (base().rect.y + (base().rect.h - after.h) / 2));
    return after.h != before.h || after.y != before.y;
  }

  void nextView() {
    view = (uint8_t)((view + 1) % VIEW_COUNT);
    dy = dh = 0;
  }

  void reset() { dy = dh = 0; }
};

// The key a firmware's crop is kept under: a hash of its USB product name,
// as 8 hex digits (NVS keys are at most 15 characters).
inline void cropKey(const char* name, char out[9]) {
  uint32_t h = 2166136261u;
  for (const char* p = name ? name : ""; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
  static const char DIGITS[] = "0123456789abcdef";  // (not HEX: Arduino defines that)
  for (int i = 7; i >= 0; i--, h >>= 4) out[i] = DIGITS[h & 15];
  out[8] = 0;
}

}  // namespace fm1m
