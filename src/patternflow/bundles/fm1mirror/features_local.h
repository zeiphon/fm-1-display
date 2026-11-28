// ═══════════════════════════════════════════════════════════
// Patternflow fm1-mirror (unofficial) - which features compile in
//
// The stock device with one feature: an M-VAVE FM-1's screen on the panel
// while one is plugged into the DevKit's USB port. Copied over a checkout
// of the core by tools/build-firmware.sh in the fm-1-display repository.
//
// License: MIT
// ═══════════════════════════════════════════════════════════
#pragma once

#include "fm1mirror/feature_fm1mirror.h"

#define PF_FEATURE_LIST \
    &PFFeatureFm1Mirror::descriptor
