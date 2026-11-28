# FM-1 screen on a Patternflow panel: plan

Status: revision 2, 2026-11-28. The ESP32-S3 side is written and compiles, and is tested against simulated FM-1s.
Nothing has run on hardware yet. See [Where it stands](#where-it-stands).

**What changed from revision 1.** The ecosystem already has the hard parts. FM-1 firmwares can send their screen
over USB-MIDI with **Big Screen** (v1 since 31 Oct, v2 since 9 Nov). A "factory" publishes Big Screen builds of the
hub's firmwares every night. So we no longer write an FM-1 hook or a firmware customiser. We build the receiving
end only, as a **Patternflow** edition. History and protocol details are in
[`research/mirror-protocols.md`](../research/mirror-protocols.md). The original brief is
[FM-1 → HUB75 Display Mirror: Brief for a Coding Agent](https://claude.ai/code/artifact/72d7addf-b7a9-4694-81f3-f9f81d2edb1e);
its safety rules still apply.

## 1. Goal

A standard **Patternflow v3** board ([engmung/Patternflow](https://github.com/engmung/Patternflow): an
ESP32-S3-DevKitC-1 N16R8, a 128×64 HUB75 panel, four push-encoders) runs an unofficial edition of Patternflow,
`fm1-mirror`:

- **No FM-1 plugged in:** Patternflow plays its patterns exactly as the stock firmware does.
- **An FM-1 plugged into the DevKit's native USB port:** the panel shows the FM-1's screen, cropped to the
  interesting part and scaled to 128×64.
- **FM-1 unplugged:** the panel goes back to the pattern it was playing.

Protocols, in order:

1. **Big Screen v2** (`F0 7D 'B' 'S'`), falling back to **Big Screen v1** (`F0 7D 'F' 'S'`; "FM-1 Mirror" is its old
   name). Both are handled by the viewer half of `bigscreen.h` (MIT).
2. **The fm1-base mirror** (Charles Vestal's), as a later milestone (M6).

**Not in scope now:** our own FM-1 firmware hook, the automatic customiser, Wi-Fi or BLE transport, passive SPI
sniffing. They are parked in section 8.

## Where it stands

| Milestone | State |
| --- | --- |
| M0 safety, M1 desk check with a real FM-1 | Not started. No FM-1 at hand. |
| M2 repo scaffolding | Done. `vendor/patternflow` at v3.12.0; `tools/build-firmware.sh` and `tools/check-patternflow.sh` leave it untouched. CI builds the edition and runs the host tests. |
| M3 decoder on the desktop | Done, with simulated FM-1s instead of captures (`tests/host`, below). |
| M4 USB host on Patternflow | Written (`core_fm1mirror_usb.h`) and compiles against Patternflow's toolchain. Untested on hardware. |
| M5 mirror end to end | Written (`core_fm1mirror.h`, `feature_fm1mirror.h`) and compiles. Patternflow's boundary and source checks pass. Untested on hardware. |
| M6 fm1-base mirror, M7 soak | Not started. |

**Cost.** Against stock Patternflow v3.12.0 the edition adds 7.1 KB of static RAM (93,688 against 86,600 bytes) and
69 KB of flash. At runtime it takes about 190 KB of PSRAM: the screen copy, 113 KB, and three 24 KB panel buffers.
Internal heap for the USB host's tasks and transfers is to be measured in M4.

**What the simulation shows.** In `tests/host`, simulated FM-1s run the real encoders: `bigscreen.h` in v2 and v1,
and pfkellogg's `screen_mirror.c` v1 (the factory builds' encoder). They feed our pipeline over a USB-MIDI link
limited to 48, 64 and 128 bytes a millisecond. Konsumer measured about 64 for an FM-1; 128 is the ceiling of
Felucca's 2 kHz USB poll.

- All three rebuild the FM-1's screen pixel for pixel once it stops changing, with clock packets interleaved and
  SysEx split across USB transfers.
- First pixels arrive 5 ms after plug-in with v2, and about 750 ms with v1, after three version 2 probes 250 ms apart.
- A sequencer playhead at 30 fps: v2 gets 28-30 whole frames a second to the panel, 11-45 ms after the FM-1 drew them.
  Neither v1 encoder gets a single whole frame through at any budget: v1 resends every changed row in full, at 4 bytes
  a colour run, so the panel shows rows from different frames until the FM-1 goes still.
- The whole graph panel redrawn at 30 fps is more than any encoder gets through. The panel lags and mixes frames,
  then catches up exactly.

So smooth motion needs v2. Factory builds and the official v1 releases will show a visualisation that moves as
running rows. That limit is on the FM-1's side of the cable, not the S3's.

## 2. Which FM-1 firmwares will work

| Source | Protocol | Count (2026-11-28) | Works from |
| --- | --- | --- | --- |
| Official releases with Big Screen: OberVave, Dinghy, ShineOn, Arctic Scream, Skiff-Atlatl, FMAV1, SHRUB | v1 | 7 | M5 |
| FOMAJAM | v2 | 1 | M5 |
| [Big Screen factory builds](https://github.com/pfkellogg/fm1-big-screen-builds), including SLOOP, JIANT, Skiff, Melodee, Felucca | v1 (+ Big Knobs and Key Lights) | ~145 | M5 |
| fm1-base apps with `mirror = true` in their own release: Polly, Loom, Mutable Dreams, … | fm1-base | ~14 | M6 |
| Factory builds of fm1-base apps (their mirror turned on) | fm1-base | 38 | M6 |

A firmware that is in none of these gets nothing on the panel; the panel shows "no screen from this firmware".
The route for those is the factory ([aikellogg.com › Big Screen FWs](https://aikellogg.com/#/make-big-screen)), or
asking the firmware's author to add Big Screen.

## 3. Architecture

```
FM-1 (Big Screen firmware)          Patternflow v3 board (ESP32-S3, edition fm1-mirror)
──────────────────────────          ─────────────────────────────────────────────────────────────────────────
                                    Core 0: usb task
 USB-MIDI  ◄── hello / keepalive ─── │ ESP-IDF USB Host: enumerate; claim the MIDI streaming interface by
 EP IN     ─── screen SysEx ───────► │ class; keep 2+ IN transfers queued; reassemble SysEx
                                    │ bigscreen.h viewer: v2 hello, v1 fallback, RECT / SYNC / rows
                                    │ (M6: fm1-base decoder: request 0x50, rect / fill)
                                    │        ▼
                                    │ shadow screen 240×240 RGB565, PSRAM (113 KB) + dirty rows
                                    │        ▼  (on SYNC, a frame's last row, or after 60 ms quiet)
                                    │ crop the region, area-average to 128×64 RGB888 ─► back buffer, swap
                                    Core 1: Patternflow's frame loop
                                    │ composeFrame(): while mirroring, return the front buffer (no work)
                                    │ patterns run as normal while not mirroring
```

### Patternflow hooks we use

All of these sit in our own feature directory; no core file is edited (Patternflow's CI checkers enforce this).

| Hook | Use |
| --- | --- |
| `setup` | Start the USB-host task. Skip it if K1 is held at power-on, so the port stays USB serial for Wi-Fi setup and recovery. |
| `loop` | Attach and detach state machine. Hand the knobs to the crop controls. |
| `composeFrame` | While mirroring, return the latest 128×64 frame. It must stay well under 1 ms, so it only returns a pointer. |
| `claimsPattern` / `takePattern` | While mirroring, switch to a blank pattern our feature contributes, as the show feature contributes Black. This saves CPU. Restore the previous pattern on detach. Feature-claimed switches are not written to NVS, so the user's choice survives. |
| `fillInput` / `observeFrame` | While mirroring: K2 pans the crop, K3 zooms it, K2 push cycles profiles. K1 (brightness) and K4 (SELECT) stay Patternflow's. |
| `appendStatus` | `/api/status` reports the protocol and version, the FM-1's name, fps, KB/s and dropped frames. |

### Edition

Two files in `src/patternflow/bundles/fm1mirror/`:

- `features_local.h` lists our feature before the stock features we keep.
- `overrides.h` sets `PF_VARIANT "fm1-mirror"` and `PF_VARIANT_VERSION`.

It builds with Patternflow's default `firmware` env. That env keeps `ARDUINO_USB_MODE=1`, so the port boots as USB
serial; our task then switches the USB port over to the USB host controller at runtime. The fm1buddy project does
the same, but with TinyUSB; we use ESP-IDF's own USB Host library, which Patternflow's Arduino core 2.0.17 (IDF 4.4)
already includes (`usb_host.h`, `libusb.a`).

### Crop and scale

- **Profiles:** each profile holds the source rectangle and a fit mode. Profiles are keyed by the firmware's name:
  the USB product string, which these firmwares set to their own name, or the name the factory builds send. They are
  stored in our own NVS namespace.
- **Defaults:**
  - A known Felucca-family layout uses the graph panel, rows 76–197.
  - An unknown firmware gets an **auto** region: the 2:1 band that changed most over the last few seconds, which is
    where the visualisation is.
  - Otherwise the full screen, letterboxed to 64×64 in the middle.
- **Scaling:** area-average (box filter, fixed point), so 1-px lines survive the 0.5× reduction. Nearest-neighbour
  is an option. RGB565 is widened to RGB888; Patternflow's blit already does brightness and gamma.

## 4. Hardware

1. **Port.** The FM-1 plugs into the DevKitC-1's **native** USB-C port (GPIO19/20, labelled USB). Patternflow's pin
   map doesn't use GPIO19/20.
2. **5 V for the FM-1.** The DevKit is powered through its 5V pin from the board's J4 screw terminal. Whether the
   native port's VBUS gets 5 V depends on the DevKit revision's VBUS path, so check it against Espressif's schematic
   and measure it. If it doesn't, use a USB-C OTG Y-adapter with a power input fed from the same 5 V supply (what
   fm1buddy recommends), and include the FM-1's current in the power-bank budget next to the panel's.
3. **Flashing and logs.** With the native port hosting:
   - Flash over Wi-Fi at `http://patternflow.local/update`. Settings and Wi-Fi survive, as the norns-mirror edition
     shows.
   - Or use the DevKit's UART port, or hold BOOT for the ROM's download mode. The ROM works whatever the app does.
   - Logs go to UART0.
4. **Wi-Fi setup.** Improv over USB is not available while hosting. Set up Wi-Fi on a stock edition first, use
   Patternflow's own hotspot, or hold K1 at power-on (above).

## 5. Milestones

Stop and report after each one.

| # | Milestone | Done when |
| --- | --- | --- |
| M0 | Safety | FM-1 backed up (M-Flasher) and the way back to stock tried. Never flash the FM-1 from the S3. |
| M1 | Desk check, no S3 code | A Big Screen firmware (OberVave, or the SLOOP factory build) and FOMAJAM shown in the FM-1 Big Screen app on a computer. The USB product strings noted. Raw SysEx captured with python-rtmidi for both v1 and v2: these are the test fixtures. |
| M2 | Repo scaffolding | `vendor/patternflow` submodule at **v3.12.0**, our feature and edition, and `tools/build-firmware.sh` that copies them in, builds and cleans up (as norns-mirror does). CI builds the edition and runs Patternflow's checkers (`check_boundaries.py` and the rest). |
| M3 | Decoder on the desktop | A host test runs the captures through SysEx reassembly, the `bigscreen.h` viewer and our scaler, and writes PNGs. It also passes `bigscreen.h`'s own test. |
| M4 | USB host on Patternflow | The FM-1 enumerates, its MIDI interface is claimed, and the keepalive runs. The panel shows "FM-1: <name>". Checked: Wi-Fi updates still work, USB serial doesn't stall the loop, 5 V is solved, free internal RAM is recorded. |
| M5 | Mirror end to end | v2 is negotiated, with v1 fallback. `composeFrame` works, patterns switch away and back on attach and detach, the crop knobs and profiles work, and fps and KB/s are reported. Tested with OberVave, a factory build (SLOOP) and FOMAJAM. |
| M6 | fm1-base mirror | Our own decoder. On attach, send both the Big Screen hello and the fm1-base request; the first protocol that answers wins. Tested with Polly and a factory build of an fm1-base app. |
| M7 | Soak and acceptance | One hour of playing with the criteria below met. |

**Later, optional:**

- **Big Knobs:** Patternflow's knobs turn the FM-1's encoders (`F0 7D 'F' 'S' 04 e n F7`, factory builds only).
- A console page with a live preview and a region editor.
- Shared profile presets for popular firmwares.

## 6. Acceptance criteria

- [ ] Plugging in an FM-1 shows its screen within 2 s. Unplugging returns to the previous pattern within 1 s.
      Replugging works every time.
- [ ] Smooth on typical screens; fps and KB/s measured and recorded per protocol. v2 should beat v1.
- [ ] With no FM-1 plugged in, the edition behaves exactly like stock Patternflow. Updates over Wi-Fi still work.
      Patternflow's checkers pass and no core file is edited.
- [ ] The automatic pattern switch is not saved, so a reboot comes back on the user's own pattern.
- [ ] No audible difference on the FM-1 with the panel watching (compare recordings).

## 7. Risks and open questions

- **5 V on the native USB port** (section 4): measure before anything else in M4.
- **USB serial after the switch:** Patternflow's core prints to the USB serial port. Once the port is hosting, those
  writes must not block (the port's write timeout). Check in M4.
- **Internal RAM:** the USB host needs DMA-capable internal RAM for transfers. Patternflow keeps about 98 KB free on
  core 2.x; record it in M4. The shadow screen lives in PSRAM.
- **ESP-IDF 4.4's USB Host library is the older one,** with no MIDI class driver. We claim the interface and run bulk
  IN/OUT ourselves; fm1buddy's TinyUSB code shows the device side of what to expect.
- **Factory builds are unofficial** and untested on most units (their README). Prefer official Big Screen releases
  for testing.
- **Licences.** Our feature is MIT, like Patternflow's firmware. `bigscreen.h` is MIT and vendored. The fm1-base
  decoder is our own code written from the protocol description; fm1-base itself is MPL-2.0. fm1buddy is GPL-3.0, so
  it is a reference only, and nothing is copied from it.
- **Names.** "Patternflow" is Seunghun Lee's trademark. The edition is called unofficial, as norns-mirror does.

## 8. Parked from revision 1

- **Our own FM-1 hook.** Superseded by Big Screen. Revisit only for a firmware that neither its author nor the
  factory covers. The survey's notes on hook points (`lcd_blit` / `lcd_fill`, `usb.c`, the main loop) are in
  [`research/`](../research/).
- **The customiser.** Superseded by the Big Screen factory.
- **Device-side downscaling.** Not needed: the S3 does the scaling, and v2 already sends only what changed.

## 9. Repository layout

```
docs/PLAN.md                                    this plan
research/                                       survey, protocol comparison, cost estimator
vendor/patternflow/                             submodule, engmung/Patternflow at v3.12.0           (M2)
src/patternflow/features/fm1mirror/             our feature: feature_fm1mirror.h, core_*.h          (M2-M6)
src/patternflow/features/fm1mirror/vendor/      bigscreen.h (MIT, konsumer/foma)                     (M3)
src/patternflow/bundles/fm1mirror/              features_local.h, overrides.h                        (M2)
tools/build-firmware.sh                         compose, build, clean up                             (M2)
tests/host/                                     desktop decoder tests and SysEx fixtures             (M1, M3)
```

## Sources

- [engmung/Patternflow](https://github.com/engmung/Patternflow): `FEATURE_GUIDE.md`, `firmware/patternflow/features/README.md`, `pf_feature.h`, `config.h`, `platformio.ini`, `BUILD_GUIDE.md`
- [jonwaterschoot/patternflow-norns-mirror](https://github.com/jonwaterschoot/patternflow-norns-mirror): an out-of-tree Patternflow mirror feature and build overlay
- [konsumer/foma `bigscreen/`](https://github.com/konsumer/foma/tree/main/bigscreen): Big Screen v2 and the v1 viewer
- [pfkellogg/fm1-mirror](https://github.com/pfkellogg/fm1-mirror) (FM-1 Big Screen) and [pfkellogg/fm1-big-screen-builds](https://github.com/pfkellogg/fm1-big-screen-builds)
- [konsumer/fm1buddy](https://github.com/konsumer/fm1buddy): an ESP32-S3 USB host for the FM-1 (GPL-3.0, reference only)
- [charlesvestal/fm1-base](https://github.com/charlesvestal/fm1-base): `device/mirror.c`
- [espressif/arduino-esp32 2.0.17](https://github.com/espressif/arduino-esp32/tree/2.0.17): `tools/sdk/esp32s3/include/usb/`
