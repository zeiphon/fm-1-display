// ═══════════════════════════════════════════════════════════
// fm1mirror - compile-time defaults
//
// Read only by a composition that carries features/fm1mirror/. Every value
// is #ifndef-guarded; patternflow_secrets.h and the edition's overrides.h
// come first through config.h, so what they define wins.
//
// License: MIT
// ═══════════════════════════════════════════════════════════
#pragma once

#include "../../config.h"

#ifndef PF_FM1MIRROR_ENABLED
#define PF_FM1MIRROR_ENABLED 1
#endif

// The core the USB host's two tasks run on. The frame loop is on core 1;
// core 0 already carries Wi-Fi and the console's server.
#ifndef PF_FM1MIRROR_CORE
#define PF_FM1MIRROR_CORE 0
#endif

// IN transfers kept queued on the FM-1's MIDI endpoint. One is taken back
// to be read while the others wait at the device, so the endpoint is never
// left with nothing to fill.
#ifndef PF_FM1MIRROR_IN_TRANSFERS
#define PF_FM1MIRROR_IN_TRANSFERS 4
#endif

// Knobs that move the crop while the FM-1's screen is up (1-4, 0 for
// none). Turning pans or zooms; a short click goes to the next view or puts
// this one back. K1 (brightness) and K4 (patterns) stay the core's, and a
// long press on any knob still reaches the core.
#ifndef PF_FM1MIRROR_PAN_KNOB
#define PF_FM1MIRROR_PAN_KNOB 2
#endif
#ifndef PF_FM1MIRROR_ZOOM_KNOB
#define PF_FM1MIRROR_ZOOM_KNOB 3
#endif

// Hold this knob's button while powering on and the USB port stays USB
// serial for the whole session: the browser flasher's Wi-Fi setup and the
// log work as on a stock panel, and no FM-1 is looked for.
#ifndef PF_FM1MIRROR_SKIP_PIN
#define PF_FM1MIRROR_SKIP_PIN ENC1_SW
#endif

// Where the mirror logs once the USB port is the host's: 1 on UART0 (the
// DevKit's UART port), 0 nowhere.
#ifndef PF_FM1MIRROR_LOG_UART
#define PF_FM1MIRROR_LOG_UART 1
#endif

// A crop moved with the knobs is written to NVS this long after the last
// turn, so a spin is one write, not fifty.
#ifndef PF_FM1MIRROR_SAVE_MS
#define PF_FM1MIRROR_SAVE_MS 2000
#endif
