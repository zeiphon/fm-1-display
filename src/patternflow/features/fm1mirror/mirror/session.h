// ═══════════════════════════════════════════════════════════
// fm1mirror - one FM-1, from plug-in to unplug
//
// Speaks Big Screen through bigscreen.h's viewer: it asks for version 2,
// falls back to version 1 when no INFO comes back, and writes what arrives
// into a 240x240 RGB565 copy of the FM-1's screen. This file adds what the
// viewer leaves to its caller: when a frame is whole enough to show, and
// what has been seen so far.
//
// Version 2 says when a frame is complete (SYNC). Version 1 never does, so
// a frame counts as done when rows stop arriving for QUIET_MS, or when a
// row above the last one starts the next pass down the screen. Either way
// nothing waits longer than MAX_WAIT_MS.
//
// Plain C++, no Arduino. Include bigscreen.h with BIGSCREEN_IMPLEMENTATION
// defined in exactly one place (core_fm1mirror.h on the device, the test
// file on the host).
//
// License: MIT
// ═══════════════════════════════════════════════════════════
#pragma once

#include <stddef.h>
#include <stdint.h>

// The viewer asks for version 2 three times before it tries version 1.
// bigscreen.h waits 500 ms between those; 250 ms brings a version 1
// firmware up in about a second instead of two.
#ifndef BS_PROBE_MS
#define BS_PROBE_MS 250u
#endif
#include "bigscreen.h"

namespace fm1m {

constexpr int SCREEN_W = 240;
constexpr int SCREEN_H = 240;

enum class Proto : uint8_t {
  None = 0,    // no device
  Probing,     // a device is there, nothing drawn yet
  BigScreen1,  // F0 7D 'F' 'S': pfkellogg's screen_mirror and the factory builds
  BigScreen2,  // F0 7D 'B' 'S': bigscreen.h
};

inline const char* protoName(Proto p) {
  switch (p) {
    case Proto::Probing: return "probing";
    case Proto::BigScreen1: return "bigscreen1";
    case Proto::BigScreen2: return "bigscreen2";
    default: return "none";
  }
}

struct SessionStats {
  uint32_t messages = 0;  // SysEx messages seen
  uint32_t bytes = 0;     // their bytes, F0 .. F7
  uint32_t notMine = 0;   // SysEx that was not Big Screen
  uint32_t draws = 0;     // rectangles or rows drawn
  uint32_t syncs = 0;     // version 2 SYNCs
  uint32_t frames = 0;    // frames handed on by frameDue()
};

class Session {
 public:
  static constexpr uint32_t QUIET_MS = 12;
  static constexpr uint32_t MAX_WAIT_MS = 60;

  // screen: SCREEN_W * SCREEN_H pixels, RGB565 as numbers (not byte-swapped).
  void begin(uint16_t* screen) {
    screen_ = screen;
    bs_view_init(&view_, screen_, SCREEN_W, SCREEN_H);
    clear();
  }

  // A MIDI device was opened. Start asking it for its screen.
  void attach(uint32_t now) {
    bs_view_reset(&view_);
    clear();
    attached_ = true;
    attachedAt_ = now;
    stats = SessionStats();
  }

  void detach() {
    attached_ = false;
    bs_view_reset(&view_);
  }

  // The hello due now (a whole SysEx into out), or 0. Call it every few ms.
  size_t hello(uint32_t now, uint8_t out[BS_HELLO_MAX]) {
    if (!attached_) return 0;
    return bs_view_hello(&view_, now, out);
  }

  // A whole SysEx from the device, F0 .. F7.
  void onSysex(const uint8_t* m, size_t n, uint32_t now) {
    stats.messages++;
    stats.bytes += (uint32_t)n;
    if (!attached_) return;
    // A version 1 row above the previous one is the next pass down the
    // screen: what came before it is a frame.
    if (n >= 9 && m[0] == 0xF0 && m[1] == 0x7D && m[2] == 'F' && m[3] == 'S' && m[4] == 1) {
      const int y = m[5] | (m[6] << 7);
      if (dirty_ && y < lastRow_) wrapped_ = true;
      lastRow_ = y;
    }
    bs_rect r;
    switch (bs_view_sysex(&view_, m, (uint32_t)n, &r)) {
      case BS_NOT_MINE:
        stats.notMine++;
        break;
      case BS_DRAW:
        stats.draws++;
        if (!dirty_) firstDirtyAt_ = now;
        dirty_ = true;
        lastDrawAt_ = now;
        lastPixelsAt_ = now;
        seen_ = true;
        break;
      case BS_FRAME:
        stats.syncs++;
        synced_ = true;
        break;
      default:
        break;
    }
  }

  // True once each time a frame should go to the panel.
  bool frameDue(uint32_t now) {
    if (!dirty_) {
      synced_ = false;
      return false;
    }
    const bool due = synced_ || wrapped_ ||
                     (view_.ver != 2 && now - lastDrawAt_ >= QUIET_MS) ||
                     now - firstDirtyAt_ >= MAX_WAIT_MS;
    if (!due) return false;
    dirty_ = synced_ = wrapped_ = false;
    stats.frames++;
    return true;
  }

  Proto proto() const {
    if (!attached_) return Proto::None;
    if (!seen_) return Proto::Probing;
    return view_.ver == 2 ? Proto::BigScreen2 : Proto::BigScreen1;
  }

  bool attached() const { return attached_; }
  bool seenPixels() const { return seen_; }
  uint32_t attachedAt() const { return attachedAt_; }
  uint32_t lastPixelsAt() const { return lastPixelsAt_; }
  const uint16_t* screen() const { return screen_; }

  SessionStats stats;

 private:
  void clear() {
    if (screen_) {
      for (int i = 0; i < SCREEN_W * SCREEN_H; i++) screen_[i] = 0;
    }
    seen_ = dirty_ = synced_ = wrapped_ = false;
    lastRow_ = 0;
  }

  bs_view view_ = {};
  uint16_t* screen_ = nullptr;
  bool attached_ = false;
  bool seen_ = false;
  bool dirty_ = false;
  bool synced_ = false;
  bool wrapped_ = false;
  int lastRow_ = 0;
  uint32_t attachedAt_ = 0;
  uint32_t firstDirtyAt_ = 0;
  uint32_t lastDrawAt_ = 0;
  uint32_t lastPixelsAt_ = 0;
};

}  // namespace fm1m
