// ═══════════════════════════════════════════════════════════
// Patternflow fm1-mirror (unofficial) - what this edition calls itself
//
// Included from config.h before any default. Nothing in here is a core
// file; the build script removes it again afterwards.
//
// License: MIT
// ═══════════════════════════════════════════════════════════
#pragma once

#define PF_VARIANT          "fm1-mirror"
#define PF_VARIANT_VERSION  "v0.1.0"

// The show feature's Black, hidden from the knob browser: what the panel
// runs underneath while the FM-1's screen is up, so no pattern draws frames
// nobody sees.
#define PF_FEATURE_PRESET_INCLUDE "show/preset_black.h"
#define PF_FEATURE_PRESETS PATTERN_ENTRY_HIDDEN(Black),
