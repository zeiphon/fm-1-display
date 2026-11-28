// ═══════════════════════════════════════════════════════════
// fm1mirror - USB packets in, a 128x64 frame out
//
// Everything between the USB endpoint and the panel that does not depend
// on the ESP32: SysEx reassembly, the Big Screen session, the crop and the
// status card. The device glue (core_fm1mirror.h) feeds it from the USB
// task and hands its frames to composeFrame; the host tests feed it from a
// simulated FM-1.
//
// What the panel shows, from plug-in:
//   1. A card: the FM-1's name and "LOOKING FOR BIG SCREEN", while the
//      viewer asks (about a second for version 1, at once for version 2).
//   2. The FM-1's screen, as soon as any of it arrives.
//   3. If nothing has arrived after NO_SCREEN_MS, a card saying so for
//      CARD_MS, then the patterns again. It keeps asking all the while, so
//      a firmware that starts sending later still comes up.
//
// Plain C++, no Arduino.
//
// License: MIT
// ═══════════════════════════════════════════════════════════
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "scale.h"
#include "session.h"
#include "text.h"
#include "usbmidi.h"
#include "views.h"

namespace fm1m {

enum class Show : uint8_t {
  Nothing,  // the patterns: no FM-1, or one that sends no screen
  Card,     // a status card
  Screen,   // the FM-1's screen
};

class Pipeline {
 public:
  static constexpr int OUT_W = 128;
  static constexpr int OUT_H = 64;
  static constexpr size_t OUT_BYTES = (size_t)OUT_W * OUT_H * 3;
  static constexpr uint32_t NO_SCREEN_MS = 5000;
  static constexpr uint32_t CARD_MS = 5000;
  static constexpr size_t SYSEX_CAP = 1024;

  // screen: SCREEN_W * SCREEN_H pixels for the copy of the FM-1's screen.
  void begin(uint16_t* screen) {
    session_.begin(screen);
    applyCrop();
  }

  // A MIDI device was opened. name: its USB product string (may be empty).
  void attach(const char* name, const Crop& crop, uint32_t now) {
    strncpy(name_, name ? name : "", sizeof name_ - 1);
    name_[sizeof name_ - 1] = 0;
    asm_.reset();
    session_.attach(now);
    crop_ = crop;
    applyCrop();
    redraw_ = true;
  }

  void detach() {
    session_.detach();
    asm_.reset();
    name_[0] = 0;
    redraw_ = true;
  }

  // One USB transfer from the device's MIDI IN endpoint.
  void onPackets(const uint8_t* buf, size_t n, uint32_t now) {
    asm_.feedAll(buf, n, [&](const uint8_t* m, size_t len) { session_.onSysex(m, len, now); });
  }

  // The hello due now, as USB-MIDI event packets ready for the OUT
  // endpoint, or 0. pkts needs 12 bytes.
  size_t hello(uint32_t now, uint8_t* pkts, size_t cap) {
    uint8_t m[BS_HELLO_MAX];
    const size_t n = session_.hello(now, m);
    return n ? sysexToPackets(m, n, pkts, cap) : 0;
  }

  // What composeFrame should show now.
  Show show(uint32_t now) const {
    if (!session_.attached()) return Show::Nothing;
    if (session_.seenPixels()) return Show::Screen;
    const uint32_t t = now - session_.attachedAt();
    return t < NO_SCREEN_MS + CARD_MS ? Show::Card : Show::Nothing;
  }

  // Draws into out (OUT_BYTES, RGB888) what is due: a frame of the FM-1's
  // screen when one is complete or the crop moved, or the card when its
  // text changed. True if out was written.
  bool render(uint32_t now, uint8_t* out) {
    const Show s = show(now);
    const bool frame = session_.frameDue(now);
    const bool cardNow = s == Show::Card && (session_.attachedAt() + NO_SCREEN_MS <= now);
    if (s != shown_ || cardNow != cardLate_) redraw_ = true;
    shown_ = s;
    cardLate_ = cardNow;
    if (s == Show::Screen) {
      if (!frame && !redraw_) return false;
      redraw_ = false;
      scaler_.run(session_.screen(), out);
      return true;
    }
    if (s == Show::Card) {
      if (!redraw_) return false;
      redraw_ = false;
      drawCard(out, cardLate_);
      return true;
    }
    redraw_ = false;
    return false;
  }

  // The knobs, while the screen is up. True if the crop moved (save it).
  bool pan(int detents) { return crop_.pan(detents) && applyCrop(); }
  bool zoom(int detents) { return crop_.zoom(detents) && applyCrop(); }
  void nextView() { crop_.nextView(); applyCrop(); }
  void resetView() { crop_.reset(); applyCrop(); }

  const Crop& crop() const { return crop_; }
  const char* name() const { return name_; }
  Proto proto() const { return session_.proto(); }
  const SessionStats& stats() const { return session_.stats; }
  const SysexAssembler<SYSEX_CAP>& assembler() const { return asm_; }
  const Session& session() const { return session_; }

 private:
  bool applyCrop() {
    const View& v = crop_.base();
    const bool ok = scaler_.configure(crop_.rect(), SCREEN_W, SCREEN_H, OUT_W, OUT_H, v.fit);
    redraw_ = true;
    return ok;
  }

  void drawCard(uint8_t* out, bool late) const {
    memset(out, 0, OUT_BYTES);
    // a thin frame, so the card reads as the device talking, not a pattern
    for (int x = 0; x < OUT_W; x++) {
      px(out, x, 0, 40, 40, 40);
      px(out, x, OUT_H - 1, 40, 40, 40);
    }
    for (int y = 0; y < OUT_H; y++) {
      px(out, 0, y, 40, 40, 40);
      px(out, OUT_W - 1, y, 40, 40, 40);
    }
    drawCentered(out, OUT_W, OUT_H, 8, "FM-1", 255, 255, 255);
    drawCentered(out, OUT_W, OUT_H, 22, name_[0] ? name_ : "USB MIDI", 255, 170, 40);
    if (late) {
      drawCentered(out, OUT_W, OUT_H, 40, "NO BIG SCREEN", 255, 80, 60);
      drawCentered(out, OUT_W, OUT_H, 50, "IN THIS FIRMWARE", 160, 160, 160);
    } else {
      drawCentered(out, OUT_W, OUT_H, 40, "LOOKING FOR", 160, 160, 160);
      drawCentered(out, OUT_W, OUT_H, 50, "BIG SCREEN", 160, 160, 160);
    }
  }

  static void px(uint8_t* out, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    uint8_t* p = out + ((size_t)y * OUT_W + x) * 3;
    p[0] = r;
    p[1] = g;
    p[2] = b;
  }

  SysexAssembler<SYSEX_CAP> asm_;
  Session session_;
  Scaler scaler_;
  Crop crop_;
  char name_[32] = {};
  Show shown_ = Show::Nothing;
  bool cardLate_ = false;
  bool redraw_ = true;
};

}  // namespace fm1m
