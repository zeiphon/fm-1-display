// ═══════════════════════════════════════════════════════════
// fm1mirror - the FM-1's screen on the panel
//
// Glue between three things that each run on their own:
//
//   the USB task (core 0)   packets in, hellos out, frames rendered into
//                           a triple buffer (mirror/pipeline.h does the work)
//   the frame loop (core 1) composeFrame hands the newest finished frame to
//                           the blit; loop stands the pattern down while the
//                           screen is up and puts it back after
//   the knobs (core 1)      turns and clicks, passed to the USB task as
//                           counts it takes at its next pass
//
// Frames cross between the cores through three buffers and one atomic
// index: the USB task owns one (it draws there), the frame loop owns one
// (the blit reads it), and they trade through the third. Neither waits for
// the other and neither sees a half-drawn frame.
//
// License: MIT
// ═══════════════════════════════════════════════════════════
#pragma once

#include "fm1mirror_config.h"
#include "../pf_feature.h"

#if PF_FM1MIRROR_ENABLED

#include <Arduino.h>
#include <Preferences.h>
#include <esp_heap_caps.h>

#include <atomic>

#include "../../pattern_registry.h"  // findPatternByName: the blank pattern
#include "../../src/core_shared.h"   // PF_SHARED_LONG_PRESS_MS
#include "../pf_feature.h"
#include "core_fm1mirror_usb.h"

// bigscreen.h's code goes into this one translation unit; this panel only
// views, so the device half stays out.
#define BS_NO_DEVICE
#define BIGSCREEN_IMPLEMENTATION
#include "mirror/pipeline.h"

namespace PatternflowFm1Mirror {

using fm1m::Pipeline;
using fm1m::Show;

// ── state ───────────────────────────────────────────────────────────────

inline bool started = false;   // the USB host is running
inline bool skipped = false;   // K1 was held at power-on
inline bool runtimeOn = true;  // the NETWORK screen's toggle
inline const char* why = "";   // what stopped it, for /api/status

// USB task only
inline Pipeline pipe;
inline uint16_t* screen = nullptr;
inline uint8_t back = 0;              // the buffer the USB task draws into
inline bool cropDirty = false;
inline uint32_t cropMovedAt = 0;

// shared
inline uint8_t* bufs[3] = {};
inline std::atomic<uint8_t> middle{1};  // the buffer between them; bit 7: a new frame is in it
inline std::atomic<uint8_t> showing{(uint8_t)Show::Nothing};
inline std::atomic<int> panDetents{0}, zoomDetents{0};
inline std::atomic<bool> wantNextView{false}, wantResetView{false};
inline std::atomic<uint32_t> framesOut{0};
inline char product[32] = {};

// frame loop only
inline uint8_t front = 2;     // the buffer the blit reads
inline bool haveFront = false;
inline bool chromeUp = false;
inline uint32_t pressedAt[4] = {};
inline bool wasHeld[4] = {};
inline int blackIdx = -2;     // -2 not looked up, -1 not in this build
inline int restoreIdx = -1;
inline int wantIdx = -1;
inline bool blanked = false;
inline bool wantSwitch = false;

inline void log(const char* msg) {
#if PF_FM1MIRROR_LOG_UART
  Serial0.print("[FM1] ");
  Serial0.println(msg);
#else
  (void)msg;
#endif
}

// ── crops kept per firmware ──────────────────────────────────────────────

inline fm1m::Crop loadCrop(const char* name) {
  fm1m::Crop c;
  char key[9];
  fm1m::cropKey(name, key);
  Preferences p;
  if (p.begin("fm1mirror", true)) {
    uint8_t b[5];
    if (p.getBytes(key, b, sizeof b) == sizeof b && b[0] < fm1m::VIEW_COUNT) {
      c.view = b[0];
      c.dy = (int16_t)(b[1] | b[2] << 8);
      c.dh = (int16_t)(b[3] | b[4] << 8);
    }
    p.end();
  }
  return c;
}

inline void saveCrop(const char* name, const fm1m::Crop& c) {
  char key[9];
  fm1m::cropKey(name, key);
  const uint8_t b[5] = {c.view, (uint8_t)c.dy, (uint8_t)(c.dy >> 8), (uint8_t)c.dh, (uint8_t)(c.dh >> 8)};
  Preferences p;
  if (p.begin("fm1mirror", false)) {
    p.putBytes(key, b, sizeof b);
    p.end();
  }
}

// ── the USB task's side ──────────────────────────────────────────────────

inline void onOpened(const char* name) {
  strncpy(product, name, sizeof product - 1);
  pipe.attach(name, loadCrop(name), millis());
}

inline void onClosed() {
  if (cropDirty) saveCrop(product, pipe.crop());
  cropDirty = false;
  pipe.detach();
  showing.store((uint8_t)Show::Nothing);
}

inline void onPackets(const uint8_t* data, size_t n) { pipe.onPackets(data, n, millis()); }

inline void onTick() {
  const uint32_t now = millis();

  uint8_t pk[16];
  const size_t n = pipe.hello(now, pk, sizeof pk);
  if (n) PatternflowFm1MirrorUsb::send(pk, n);

  // knobs, as counted on the frame loop since the last pass
  bool moved = false;
  if (const int d = panDetents.exchange(0)) moved |= pipe.pan(d);
  if (const int d = zoomDetents.exchange(0)) moved |= pipe.zoom(d);
  if (wantNextView.exchange(false)) pipe.nextView(), moved = true;
  if (wantResetView.exchange(false)) pipe.resetView(), moved = true;
  if (moved) {
    cropDirty = true;
    cropMovedAt = now;
  }
  if (cropDirty && now - cropMovedAt >= PF_FM1MIRROR_SAVE_MS) {
    saveCrop(product, pipe.crop());
    cropDirty = false;
  }

  if (pipe.render(now, bufs[back])) {
    back = middle.exchange((uint8_t)(back | 0x80)) & 0x7F;
    framesOut.fetch_add(1);
  }
  showing.store((uint8_t)pipe.show(now));
}

// ── the frame loop's side ────────────────────────────────────────────────

inline bool active() { return started && runtimeOn && (Show)showing.load() != Show::Nothing; }

inline const uint8_t* compose(const uint8_t* canvas, int w, int h) {
  (void)canvas;  // the FM-1's screen replaces the frame
  if (!active() || chromeUp) return nullptr;
  if (w != Pipeline::OUT_W || h != Pipeline::OUT_H) return nullptr;
  if (middle.load() & 0x80) {
    front = middle.exchange(front) & 0x7F;
    haveFront = true;
  }
  return haveFront ? bufs[front] : nullptr;
}

// Stand the pattern down while the screen is up (it would draw a frame
// every frame that compose throws away), and put it back afterwards unless
// somebody chose another meanwhile. The switches are claimed, so neither is
// written to NVS: a panel that reboots mid-mirror comes back on the
// person's own pattern.
inline void updateBlanking(int currentIdx) {
  if (blackIdx == -2) blackIdx = findPatternByName("Black");
  if (blackIdx < 0) return;
  const bool live = active() && (Show)showing.load() == Show::Screen;
  if (live && !blanked) {
    blanked = true;
    if (currentIdx == blackIdx) return;
    restoreIdx = currentIdx;
    wantIdx = blackIdx;
    wantSwitch = true;
  } else if (!live && blanked) {
    blanked = false;
    if (restoreIdx >= 0 && currentIdx == blackIdx) {
      wantIdx = restoreIdx;
      wantSwitch = true;
    }
    restoreIdx = -1;
  }
}

inline void noteFrame(const PFFeatureFrame& f) {
  chromeUp = f.chromeVisible;
  updateBlanking(f.patternIndex);
}

inline bool claims() { return blanked || wantSwitch; }

inline bool consumePatternRequest(int* idx) {
  if (!wantSwitch) return false;
  wantSwitch = false;
  *idx = wantIdx;
  return true;
}

// A click is a press let go before the core's long press: the long press
// itself (network screen, knob map) still belongs to the core.
inline bool clicked(const InputFrame& in, int k) {
  if (in.btnPressed[k]) pressedAt[k] = in.now;
  const bool click = wasHeld[k] && !in.btnHeld[k] && in.now - pressedAt[k] < PF_SHARED_LONG_PRESS_MS;
  wasHeld[k] = in.btnHeld[k];
  return click;
}

inline void watchKnobs(const InputFrame& in) {
  const bool screenUp = active() && !chromeUp && (Show)showing.load() == Show::Screen;
#if PF_FM1MIRROR_PAN_KNOB >= 1 && PF_FM1MIRROR_PAN_KNOB <= 4
  if (clicked(in, PF_FM1MIRROR_PAN_KNOB - 1) && screenUp) wantNextView.store(true);
  if (screenUp && in.knobDeltas[PF_FM1MIRROR_PAN_KNOB - 1]) panDetents.fetch_add(in.knobDeltas[PF_FM1MIRROR_PAN_KNOB - 1]);
#endif
#if PF_FM1MIRROR_ZOOM_KNOB >= 1 && PF_FM1MIRROR_ZOOM_KNOB <= 4
  if (clicked(in, PF_FM1MIRROR_ZOOM_KNOB - 1) && screenUp) wantResetView.store(true);
  // clockwise is closer
  if (screenUp && in.knobDeltas[PF_FM1MIRROR_ZOOM_KNOB - 1]) zoomDetents.fetch_add(-in.knobDeltas[PF_FM1MIRROR_ZOOM_KNOB - 1]);
#endif
}

// ── boot ─────────────────────────────────────────────────────────────────

inline void loadSettings() {
  Preferences p;
  if (p.begin("fm1mirror", true)) {
    runtimeOn = p.getBool("on", true);
    p.end();
  }
}

inline void setRuntimeEnabled(bool on) {
  runtimeOn = on;
  Preferences p;
  if (p.begin("fm1mirror", false)) {
    p.putBool("on", on);
    p.end();
  }
}

inline void begin() {
#if PF_FM1MIRROR_LOG_UART
  Serial0.begin(115200);
#endif
  loadSettings();
  pinMode(PF_FM1MIRROR_SKIP_PIN, INPUT_PULLUP);
  delay(2);
  if (digitalRead(PF_FM1MIRROR_SKIP_PIN) == LOW) {
    skipped = true;
    why = "K1 held at power-on: USB stays serial";
    log(why);
    return;
  }
  screen = (uint16_t*)heap_caps_malloc(fm1m::SCREEN_W * fm1m::SCREEN_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  for (auto& b : bufs) b = (uint8_t*)heap_caps_malloc(Pipeline::OUT_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!screen || !bufs[0] || !bufs[1] || !bufs[2]) {
    why = "out of memory (PSRAM)";
    log(why);
    return;
  }
  pipe.begin(screen);
  // the USB serial log ends here; never wait on it
  Serial.setTxTimeoutMs(0);
  Serial.println("[FM1] the USB port is now a USB host: the log continues on UART0");
  delay(20);
  PatternflowFm1MirrorUsb::Handlers h = {};
  h.opened = onOpened;
  h.closed = onClosed;
  h.packets = onPackets;
  h.tick = onTick;
  h.log = log;
  if (!PatternflowFm1MirrorUsb::begin(h, PF_FM1MIRROR_CORE)) {
    why = PatternflowFm1MirrorUsb::lastError;
    return;
  }
  started = true;
  log("USB host up, waiting for an FM-1");
}

// ── /api/status ──────────────────────────────────────────────────────────

inline void jsonText(String& json, const char* s) {
  json += '"';
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') json += '\\';
    if ((uint8_t)*s >= 0x20) json += *s;
  }
  json += '"';
}

inline void appendStatus(String& json) {
  using namespace PatternflowFm1MirrorUsb;
  json += ",\"fm1Mirror\":{\"usb\":";
  jsonText(json, started ? "host" : skipped ? "serial" : "off");
  if (!started) {
    json += ",\"why\":";
    jsonText(json, why);
    json += "}";
    return;
  }
  const fm1m::Rect r = pipe.crop().rect();
  json += ",\"device\":";
  jsonText(json, deviceOpen() ? product : "");
  json += ",\"proto\":";
  jsonText(json, fm1m::protoName(pipe.proto()));
  json += ",\"view\":";
  jsonText(json, pipe.crop().base().name);
  json += ",\"crop\":[" + String(r.x) + "," + String(r.y) + "," + String(r.w) + "," + String(r.h) + "]";
  json += ",\"frames\":" + String(framesOut.load());
  json += ",\"sysex\":" + String(pipe.stats().messages);
  json += ",\"sysexBytes\":" + String(pipe.stats().bytes);
  json += ",\"usbIn\":" + String(inBytes);
  json += ",\"devices\":" + String(devicesSeen);
  json += ",\"errors\":" + String(errors);
  json += ",\"lastError\":";
  jsonText(json, lastError);
  json += "}";
}

}  // namespace PatternflowFm1Mirror

#else  // PF_FM1MIRROR_ENABLED

namespace PatternflowFm1Mirror {
inline void begin() {}
inline void noteFrame(const PFFeatureFrame&) {}
inline void watchKnobs(const InputFrame&) {}
inline const uint8_t* compose(const uint8_t*, int, int) { return nullptr; }
inline bool claims() { return false; }
inline bool consumePatternRequest(int*) { return false; }
inline void appendStatus(String&) {}
inline bool runtimeOn = false;
inline void setRuntimeEnabled(bool) {}
}  // namespace PatternflowFm1Mirror

#endif
