// ═══════════════════════════════════════════════════════════
// feature: fm1mirror - an M-VAVE FM-1's screen on the panel
//
// Plug an FM-1 into the DevKit's native USB port. If its firmware sends its
// screen (Big Screen, version 1 or 2), the panel shows the part of it that
// moves, scaled from 240x240; unplug it and the pattern comes back. Knob 2
// pans, knob 3 zooms, a click on either picks the next view or resets this
// one. The crop is kept per firmware.
//
// It composes rather than overlays, and claims the pattern only while it
// has stood it down, so the switches to Black and back are never saved.
//
// Hooks used: setup, loop, observeFrame, claimsPattern, takePattern,
// runtime toggle, appendStatus, composeFrame.
// Core edits: none.
//
// License: MIT
// ═══════════════════════════════════════════════════════════
#pragma once

#include "../pf_feature.h"
#include "core_fm1mirror.h"

namespace PFFeatureFm1Mirror {

inline void setup() { PatternflowFm1Mirror::begin(); }

inline void loop(const PFFeatureFrame& frame) { PatternflowFm1Mirror::noteFrame(frame); }

// Read-only, as observeFrame asks: while the screen is up the pattern is
// Black, so the turns that reach it as well do nothing there.
inline void observeFrame(const InputFrame& input, const PFFeatureFrame&) { PatternflowFm1Mirror::watchKnobs(input); }

inline bool claimsPattern() { return PatternflowFm1Mirror::claims(); }

inline bool takePattern(int* idx) { return PatternflowFm1Mirror::consumePatternRequest(idx); }

inline bool isRuntimeEnabled() { return PatternflowFm1Mirror::runtimeOn; }
inline void setRuntimeEnabled(bool on) { PatternflowFm1Mirror::setRuntimeEnabled(on); }

inline void appendStatus(String& json) { PatternflowFm1Mirror::appendStatus(json); }

inline const uint8_t* composeFrame(const uint8_t* frame, int w, int h) {
  return PatternflowFm1Mirror::compose(frame, w, h);
}

inline const PFFeature descriptor = {
    "fm1mirror",
    "fm1mirror",  // cap: a host can probe /api/status for it
    setup,
    nullptr,      // onNetwork
    loop,
    observeFrame,
    nullptr,      // fillInput
    nullptr,      // onUserInput
    claimsPattern,
    takePattern,
    nullptr,      // onSleep
    nullptr,      // requestSleep
    "FM1",        // shortName: the NETWORK screen's row
    isRuntimeEnabled,
    setRuntimeEnabled,
    appendStatus,
    nullptr,      // drawOverlay
    nullptr,      // navPath: no console page yet
    nullptr,      // navLabel
    nullptr,      // navDesc
    composeFrame,
};

}  // namespace PFFeatureFm1Mirror
