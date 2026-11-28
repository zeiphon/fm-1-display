# FM-1 → HUB75 display mirror: plan

Status: plan, 2026-11-28. Nothing is built yet.

This plan builds on the brief
[FM-1 → HUB75 Display Mirror: Brief for a Coding Agent](https://claude.ai/code/artifact/72d7addf-b7a9-4694-81f3-f9f81d2edb1e).
The hardware facts, safety rules, S3 pin and power notes and acceptance criteria in the brief still stand.
A survey of the firmware ecosystem (section 2) changed three things:

1. **We reuse an existing mirror protocol instead of inventing one.** Two already exist. About 20 firmwares speak one
   of them today, and an ESP32-S3 that understands both works with those firmwares unchanged.
2. **The ESP32-S3 crops and scales, not the FM-1.** The S3 keeps a full 240×240 copy of the screen, so the region to
   show is an S3 setting. Changing it needs no firmware rebuild.
3. **The visualisation is not always the top 120 rows.** Felucca's graph panel is rows 76–197, or 136–197 in LARGE
   mode. Regions are per firmware and can change while it runs.

## 1. Decisions

| Topic | Decision |
| --- | --- |
| Wire protocol | **fm1-base mirror** (`charlesvestal/fm1-base` `device/mirror.c`, MPL-2.0). It is the most compact of the two existing protocols and already has a web viewer for testing. The S3 also decodes **FM-1 Mirror** (`pfkellogg/fm1-mirror`, MIT), so firmwares that carry that one also work. The brief's `F0 7D 46 4D` protocol is dropped. |
| Where scaling happens | On the ESP32-S3: crop to a region, scale to 128×64. A device-side region filter and 2×2 downscale are optional protocol extensions, added only if measurements show they are needed (section 2.3). |
| Firmwares to support first | Felucca, then Melodee and SLOOP (all Felucca lineage), then fm1-base apps such as OFFWORLD, which only need `mirror = true` turned on. |
| Hook delivery | A source patch that adds one module plus a few small anchored insertions, behind `FM1_MIRROR` (off: identical to upstream). |
| Customiser trigger | A GitHub issue form in this repo, plus a static page that pre-fills it. A GitHub Actions workflow builds the firmware and replies on the issue. No tokens anywhere. |
| Customiser build recipe | The ecosystem's standard: JieLi Linux toolchain + three AC79 SDK files + Python/Pillow + the repo's own build command. Taken from the repo's `zvenson/fm1-build` workflow when it has one. |

## 2. What the survey found

The survey covered every firmware in [The Firmware Hub](https://thefirmwarehub.com)'s catalogue (341 entries,
340 repositories) plus M-VAVE's FM1 Open. Each repository was classified by its file layout and the contents of its
`lcd.c`, `usb.c`, `main.c` and `fm1.toml`. Per-firmware results:
[`research/firmware-survey.csv`](../research/firmware-survey.csv).

### 2.1 Firmware bases

| Base | Repos | Installs (hub) | Examples | Build | Screen hook |
| --- | --- | --- | --- | --- | --- |
| **Felucca lineage**: Felucca's platform, often as SLOOP carries it | 193 | ~102,000 | SLOOP, JIANT, Skiff, Felucca, Melodee, X0X, Hortator, CoralFlower | `./build.sh` → `tools/build.py`, JieLi clang, unity build | `static lcd_blit()` / `lcd_fill()` in `firmware/src/lcd.c` (identical in 220 of 221 copies) |
| **Dinghy** (`zvenson/dinghy`): a Felucca-lineage starter kit from the hub's author | 18 | ~2,100 | GRiMM, LOOPHEADS; OberVave is its parent | same | same, plus an `LCD_MIRROR` hook for FM-1 Mirror |
| **fm1-base** (`charlesvestal/fm1-base`, MPL-2.0) on `felucca-bsp` | 90 | ~20,000 | AMB, Mutable Dreams, Loom, Polly, OFFWORLD, COSMOS | `fm1.toml` + `base/tools/build.py` | mirror built in: `mirror = true` |
| Felucca-like, other build | 5 | ~2,300 | fm1-sid, mono2k | varies | same `lcd.c` |
| Other / own platform | ~33 | ~1,400 | BEETLE, ETCH, Bubba Machine | varies | case by case |
| FM1 Open (`m-vave/fm1_open`, official) | 2 | small | | Windows `build.bat`, closed sound engine | `app/screen.c` |
| Not open source | n/a | n/a | SHRUB, Baud Girl FM-1+VA, Groove OS | n/a | can't be patched: passive SPI sniffing only (brief, "Later") |

Not in the hub's catalogue: Fune (hugelton's new CMake codebase). SHRUB has no public source; only its handbook
(`slowphase/shrub-gently`) is public.

So **two bases cover about 95% of installs**. The Felucca lineage alone is about 80%, and its hook points are
almost uniform:

- `lcd.c`: the standard `lcd_blit` / `lcd_fill` signatures in 220 of 221 copies.
- `usb.c`: `sysex_byte()` and `ota_wire_send()` in 203 copies. Only 12 have the low-priority mirror ring.
- The main loop: `ota_service();` in 111 of 136 `firmware/src/main.c` files. The rest need other anchors.

### 2.2 Existing mirror protocols

| | fm1-base mirror | FM-1 Mirror | Brief's proposal |
| --- | --- | --- | --- |
| Author, licence | Charles Vestal, MPL-2.0 | Patrick F. Kellogg, MIT | none (never built) |
| Framing | `F0 pack7(00 59 cmd len24 body ~sum) F7` (the update framing) | `F0 7D 46 53 …` | `F0 7D 46 4D …` |
| Content | Changed rectangles and fills of the full 240×240 screen, RGB565 | Changed rows of the full screen, RGB565 | 120×60 RGB332, downscaled on the FM-1 |
| Coding | Runs with a 64-colour cache, 1–3 bytes per run; only changed 30-px segments | 4 bytes per run, ≤ 70-byte messages | byte RLE |
| Start / stop | Request cmd `0x50` (1 = on, 2 = refresh); off after 6 s without one | Hello every 1 s; off after 3 s without one | HELLO / 3 s |
| Extras | Panel remote control, input reports, events mode | none | none |
| Firmwares with it on | 14 (fm1-base apps) | 6 (OberVave, Dinghy forks) | 0 |
| Viewer | `fm1-base/web/mirror` (shows fps and kB/s), `tools/fm1_mirror.py` | FM-1 Mirror desktop app | none |
| Transmit path | Its own low-priority ring (`felucca-bsp` `mr_q`): sent after notes and other SysEx, never interleaved | Shares the normal SysEx queue | n/a |

Manufacturer ID `7D` is shared: Felucca's editor uses `7D 46 4C` and FM-1 Mirror uses `7D 46 53`. The fm1-base
request travels in the update framing. Felucca-lineage firmwares answer only `0x11` there outside an update and
discard everything else, so an unpatched firmware safely ignores the S3's requests. The patcher should still check
each firmware for its own `0x5x` commands in that framing.

### 2.3 Frame rate

Short answer: **about 20 fps for typical visualisations looks reachable with fm1-base's protocol, but it needs to
be measured first** (M1). Dense, panel-style screens on Felucca's current USB transmit path would run at only 7–10 fps.

The **ceiling** depends on the USB transmit path:

- Felucca-lineage `usb.c` sends from the 2 kHz USB poll, at most one 64-byte packet each time. That is
  **128 KB/s of USB-MIDI packets**, shared with notes and other SysEx.
- Newer `felucca-bsp` (late Nov 2026, used by fm1-base) adds `usb_mirror_pump()`: the main loop drains the mirror
  ring at the host's pace for up to 4 ms per frame. Full-speed bulk allows about 1.2 MB/s. The real figure with an
  ESP32-S3 host is unmeasured; the 400 KB/s below is an **assumption**.

The **cost per frame** comes from [`research/mirror_cost.py`](../research/mirror_cost.py), which re-implements each
encoder. These are bytes on the wire for rows 76–197 (Felucca's panel). Every row is treated as changed, so they
are upper bounds:

| Screen | fm1-base | fm1-base, 2×2 on device | FM-1 Mirror | fps fm1-base @128 KB/s | @400 KB/s (assumed) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Scope, 2 px line | 2.5 KB | 1.3 KB | 6.5 KB | 51 | 160 |
| Scope, anti-aliased | 6.8 KB | 2.4 KB | 14.5 KB | 19 | 59 |
| Spectrum, 24 flat bars | 12.6 KB | 9.6 KB | 21.6 KB | 10 | 32 |
| fm1-base template, playing | 7.6 KB | 3.8 KB | 20.0 KB | 17 | 52 |
| Melodee LFO page | 6.9 KB | 3.1 KB | 15.3 KB | 18 | 58 |
| Melodee stage (dense) | 18.7 KB | 7.6 KB | 32.4 KB | 7 | 21 |
| COSMOS sky | 1.4 KB | 0.8 KB | 4.8 KB | 91 | 285 |
| Random noise (absolute worst) | 136 KB | 35 KB | 182 KB | 0.9 | 2.9 |

What this means:

- fm1-base's coding is 1.7–3.4× smaller than FM-1 Mirror's on every sample, so it is the one we inject.
- Real traffic will be lower than the table: unchanged 30-px segments are skipped. The FM-1's own redraw rate also
  caps the frame rate.
- A **region filter** is a small upstreamable extension: the S3 asks for rows y0..y1 only, and the device skips
  blits outside them. It removes the cost of the rest of the UI. A **device-side 2×2 downscale** saves a further
  2–2.5×, but it is much more work, because blits arrive in strips that don't align to row pairs. We add it only if
  M1 shows it is needed.
- Measure first: fm1-base's web viewer shows fps and kB/s live. Running it against a firmware that already has the
  mirror gives real numbers with no code written (M1).

## 3. Architecture

```
 FM-1 firmware                                         ESP32-S3 (USB host)                       HUB75 128x64
 ─────────────                                         ──────────────────                       ────────────
 lcd_blit / lcd_fill ──► mirror encoder ──► mirror ring ──USB-MIDI──► MIDI class driver
   (unchanged LCD path)   (fm1-base codec)  (lowest       EP1 IN       │
                                             priority)                 ├─► fm1-base decoder ─┐
 ota_service() ◄── request 0x50 (1/s) ◄──────────────────USB-MIDI──────┤                     ├─► 240x240 shadow
 sysex_byte    ◄── FM-1 Mirror hello (1/s)             EP1 OUT         └─► FM-1 Mirror decoder┘   (RGB565, 113 KB)
                                                                                                    │
                                                         region profile (y0,h,x0,w; per firmware) ─► crop + scale
                                                                                                    │
                                                                               HUB75 back buffer ◄──┘ ─► flip
```

- **Probing.** When the FM-1 attaches, the S3 sends both requests: fm1-base `0x50 on` and the FM-1 Mirror hello.
  Whichever protocol answers wins, and its keepalive repeats every 1 s. If neither answers, the S3 shows
  "no mirror in this firmware".
- **Shadow screen.** The S3 applies every rectangle, fill or row to a 240×240 RGB565 buffer: 113 KB, in SRAM or
  PSRAM. A sequence gap triggers a refresh request (fm1-base op 2, or FM-1 Mirror hello `01`).
- **Region profiles.** Regions are stored on the S3 and keyed by firmware where we can identify it: the USB product
  string and bcdDevice, or the fm1-base hello. Otherwise a button cycles through profiles. Felucca's default is rows
  76–197, which is 240×122, scaled to 128×64, or 120×61 with a border as in the brief.
- **Auto-region (later).** The S3 tracks which rows update most often. The visualisation is the band that changes
  every frame, so this can pick the region automatically, including Felucca's LARGE-mode switch.
- **Shared library.** The decoders are portable C with a Python reference, as the brief asked. The transport sits
  behind an interface, so BLE or Wi-Fi can come later. fm1-base already has `plat_ble_stream` for a mirrored screen
  over BLE.

## 4. Work packages

### WP0 Bring-up and safety (from the brief)

Confirm the recovery path before any custom flash: the M-VAVE updater, the hub's "back to stock", and `WL80UBOOT`
with FM-1 Transporter. Confirm the S3 board supplies 5 V on VBUS. Never flash from the S3.

### WP1 Measure with existing firmwares (no code)

Flash a firmware that already has a mirror, and watch it on a computer:

- fm1-base mirror: for example Mutable Dreams, Loom or Polly, viewed in `fm1-base/web/mirror`. Note fps and kB/s on
  the visualisation screens.
- FM-1 Mirror: OberVave with the FM-1 Mirror app.
- Capture the raw SysEx (python-rtmidi) as test fixtures for WP2 and WP3.

**Decision gate:** if visualisations reach about 20 fps, skip the device-side downscale. Otherwise plan the region
filter first, then the downscale.

### WP2 Protocol library (desktop)

`protocol/`: a C decoder for fm1-base frames (pack7, checksum, rect and fill coding) and for FM-1 Mirror rows, plus
a Python reference. The golden vectors come from the real encoders: fm1-base's `tests/mirror_test.c` harness and
`screen_mirror.c`'s test, compiled on the host, plus the WP1 captures. Tests cover round trips, fuzzing and
truncated or corrupt frames.

### WP3 ESP32-S3 receiver

Add the receiver to the existing S3 project, keeping its HUB75 code (see the brief for framework, pins and power).

- **USB host:** claim the MIDI streaming interface by class, keep two or more IN transfers queued, send keepalives on
  OUT, and show a "disconnected" screen on detach.
- **Decode and render:** decode into the shadow screen; crop, scale and draw into the back buffer; flip once per
  complete update.
- **Configuration:** region profiles, set by a button or a small Wi-Fi page on the S3.
- **Test mode:** replay WP1 captures over UART0, so the S3 can be tested without an FM-1.
- **M5:** S3 end to end with an unmodified mirror-enabled firmware. This proves the whole display path before any
  firmware work.

### WP4 The hook for the Felucca lineage

`hook/felucca/`:

- **Module:** `fm1_mirror.c` / `.h`, a port of the screen part of fm1-base `mirror.c`. It keeps hello, request,
  rect, fill and the segment hashes, and drops remote control, input reports, test sessions and events mode.
  Licence: MPL-2.0 for the ported file (compatible with GPL-3.0 firmwares; keep its header), MIT for our glue.
- **Insertions,** all inside `#if FM1_MIRROR`:
  1. `lcd.c`: `if (mirror_on) mirror_blit(...)` at the top of `lcd_blit`, and `mirror_fill(...)` in `lcd_fill`
     after clipping. Both functions only read the pixels while the DMA runs.
  2. The unity file (the `.c` that `#include "lcd.c"`): include the module after `usb.c` and before `main.c`.
  3. `usb.c` `ep1_tx()`: before `if (!n) return;`, add the mirror ring drain. It runs only when the SysEx and note
     rings are empty, sends whole frames, and is reset on bus reset and disconnect. This mirrors `felucca-bsp`'s
     `FELUCCA_MIRROR` code. Copies that already have that ring (12) use `mr_q` directly.
  4. The main loop: `ota_service();` becomes `mirror_ota(ota_service());`. The update code has already decoded the
     request at that point. The same line also runs `mirror_step(now)` (timeout, pump). Main loops without that
     anchor need another one.
  5. Optional: `usb_mirror_pump()` from the main loop, ported from new `felucca-bsp`, for more than 128 KB/s.
- **Checks:** the patched firmware must work with the unmodified fm1-base web viewer, which proves it conforms to the
  protocol. With `FM1_MIRROR=0` the build must be byte-identical to upstream. Report the RAM cost from the map:
  about 14 KB (7.5 KB segment hashes, 4 KB ring, about 2 KB of buffers). Several of these firmwares are tight on
  RAM; SLOOP has a `RAM.md`.
- **Order:** Felucca 1.8.4 by hand first, then Melodee, then SLOOP. The manual diffs become the patcher's rules (WP6).

### WP5 fm1-base apps

The patch is one line: `mirror = true` in the app's `fm1.toml`. 76 of 90 apps don't have it yet. Check that the app
still fits in RAM.

### WP6 The customiser (later)

```
issue form (repo URL, ref, region profile) ──► workflow: approve? ──► clone --recursive ──► detect family
   ──► detect build (repo's fm1-build workflow inputs, else ./build.sh + build/*.fwsc) ──► patch (anchors)
   ──► build (FM1_MIRROR=1) ──► artifacts: .fwsc + patch + source tarball ──► comment on the issue
```

- **Trigger:** `.github/ISSUE_TEMPLATE/build-request.yml` with fields `repo`, `ref` and `profile`. A static page
  (`site/`, GitHub Pages) builds a pre-filled
  `issues/new?template=build-request.yml&repo=…&ref=…` link. It lists the hub's firmwares, marked supported or not
  from the survey CSV, with the CC-BY attribution the hub asks for.
- **Untrusted code:** the build job runs the target repo's own build scripts.
  - Only run for issues opened by collaborators, or after a maintainer adds a `build-approved` label.
  - The build job gets `permissions: contents: read` and no secrets.
  - A separate job uploads artifacts and comments on the issue.
  - Builds have time limits.
- **Detecting the family** uses the survey's rules:
  - `fm1.toml` means fm1-base.
  - `firmware/src/lcd.c` plus `tools/build.py` means Felucca lineage, with sub-rules for Dinghy and for an existing
    `FELUCCA_MIRROR` ring.
  - Anything else is reported as unsupported.
- **Build recipe:** if the repo has a workflow that uses `zvenson/fm1-build`, take its `build:` and `packages:`
  inputs; that file is the firmware author's own build instructions. Install the same toolchain as that workflow:
  the JieLi toolchain from `pkgman.jieliapp.com` and the AC79 SDK at tag `AC79NN_SDK_V1.2.1_2023-12-13`. Cache both.
- **The patcher** (`customiser/patch.py`) applies WP4's rules by anchor. If any anchor is missing it stops with a
  report and builds nothing. The comment on the issue lists each insertion, the code and RAM size change, and links
  to the `.fwsc`.
- **Batch mode:** run the patcher across every Felucca-lineage repo in the survey, so we know the real success rate
  before advertising support.
- **Distribution:** builds are unofficial. Each one gets a version suffix such as `+mirror`, keeps the original
  package identity so users' settings carry over (to be confirmed), and ships with its full patched source. GPL-3.0
  requires the source with every distributed binary. These builds have no hub "Built from source" badge.

## 5. Milestones

Stop and report after each one.

| # | Milestone | Done when |
| --- | --- | --- |
| M0 | Recovery path verified | FM-1 restored from a deliberately interrupted flash |
| M1 | Measured with existing mirror firmwares | fps and kB/s per visualisation recorded; SysEx captures saved; downscale decision made |
| M2 | Protocol library | C and Python decoders pass golden vectors from both real encoders |
| M3 | S3 sees the FM-1 | Stock firmware enumerates, MIDI interface claimed, notes printed (brief M2) |
| M4 | S3 renders captures | UART replay of M1 captures shown correctly on the panel |
| M5 | End to end, no firmware work | An unmodified fm1-base app and an FM-1 Mirror firmware shown on the panel |
| M6 | Hook in Felucca, Melodee, SLOOP | Each works with the fm1-base web viewer and on the S3; `FM1_MIRROR=0` builds byte-identical |
| M7 | Patcher batch run | Success rate across the Felucca lineage known; failures grouped by missing anchor |
| M8 | Customiser live | Issue form → `.fwsc` + source + report, for at least Felucca, Melodee, SLOOP and one fm1-base app |
| M9 | Soak and acceptance | The brief's acceptance criteria met over a 1-hour session |

## 6. Risks and open questions

- **Real throughput** of the FM-1's single endpoint FIFO with an ESP32-S3 host, with and without the main-loop pump
  (M1, M5).
- **Main-loop cost:** encoding runs inside `lcd_blit`, so it slows the UI's redraw, not the audio. Measure it with
  the module's counters.
- **RAM:** about 14 KB per firmware. Some firmwares may not have that much free; a smaller segment-hash table or ring
  is the fallback.
- **Firmware identification** for automatic region profiles: is the USB product string different per firmware?
- **Anchors that differ** in forks, for example the main loop. The batch run (M7) will show how many need hand rules.
- **The S3 takes the FM-1's only USB port,** so no computer can be connected at the same time (brief).
- **Upstreaming:** offer the region-filter extension, and possibly the Felucca-lineage port, to fm1-base's author, so
  the protocol stays one protocol.
- **Which ESP32-S3 project:** its repo, framework and HUB75 library are still to be found (brief).

## 7. Proposed repository layout

```
docs/PLAN.md                    this plan
research/firmware-survey.csv    per-firmware classification (data: The Firmware Hub, CC-BY-4.0)
research/mirror_cost.py         bytes-per-frame estimator for the three codecs
protocol/                       C decoder library, Python reference, golden vectors      (WP2)
esp32/                          S3 receiver component                                    (WP3)
hook/felucca/                   fm1_mirror.c port, glue, insertion rules                 (WP4)
hook/fm1base/                   fm1.toml rule                                            (WP5)
customiser/                     detect / patch / build CLI                               (WP6)
.github/ISSUE_TEMPLATE/, .github/workflows/, site/                                       (WP6)
```

## Sources

- Brief: [FM-1 → HUB75 Display Mirror: Brief for a Coding Agent](https://claude.ai/code/artifact/72d7addf-b7a9-4694-81f3-f9f81d2edb1e)
- [hugelton/Felucca](https://github.com/hugelton/Felucca) 1.8.4: `firmware/src/lcd.c`, `gfx.c`, `ui.c`, `felucca.c`, `BUILDING.md`
- [hugelton/felucca-bsp](https://github.com/hugelton/felucca-bsp): `chip/usb.c` (`FELUCCA_MIRROR`, `usb_mirror_pump`), `chip/ota.c`, `docs/USB_HOST.md`
- [charlesvestal/fm1-base](https://github.com/charlesvestal/fm1-base): `device/mirror.c`, `device/lcd.c`, `web/mirror/`, README
- [zvenson/dinghy](https://github.com/zvenson/dinghy): `firmware/src/screen_mirror/`, `kit_mirror.h`
- [pfkellogg/fm1-mirror](https://github.com/pfkellogg/fm1-mirror): FM-1 Mirror viewer
- [zvenson/fm1-build](https://github.com/zvenson/fm1-build): the shared build workflow
- [The Firmware Hub](https://thefirmwarehub.com): firmware list (`catalog.json`, CC-BY-4.0), read 2026-11-28
- [m-vave/fm1_open](https://github.com/m-vave/fm1_open): M-VAVE's official open firmware
- Firmwares checked by hand: [Hortator](https://github.com/DeadActive/hortator), [Melodee](https://github.com/keremimo/melodee), [COSMOS](https://github.com/Gadlele/COSMOS), [SLOOP](https://github.com/isod89/sloop-fm1), [OFFWORLD](https://github.com/swtdr34mz-afk/OFFWORLD), [Fune](https://github.com/hugelton/Fune)
