# fm-1-display: where things stand

2026-11-28. The ESP32-S3 software for the Patternflow edition `fm1-mirror` is written, compiles against
Patternflow v3.12.0's own toolchain, and passes tests against simulated FM-1s. Nothing has run on a real Patternflow
board or FM-1 yet. The plan, with its milestones, is in [PLAN.md](PLAN.md).

## What the edition does

Patterns play as usual. When an FM-1 is plugged into the board's ESP32-S3 USB port, the panel shows a card ("FM-1 /
<its name> / looking for Big Screen"), then the FM-1's screen as soon as pixels arrive. Unplug it and the previous
pattern returns; that automatic switch is not saved. If the firmware sends no Big Screen, the card says so for 5 s and
the patterns come back.

Knobs while mirroring:

| | turn | click |
| --- | --- | --- |
| K2 | pan up and down | next view: graph panel (rows 76-197), top half, whole screen |
| K3 | zoom | reset the view |

Each firmware's crop is remembered, keyed by its USB product name. K1 (brightness) and K4 (pattern browser), and every
long press, still do what they do on stock Patternflow.

## How it is built

- A self-contained Patternflow feature (`src/patternflow/features/fm1mirror/`) plus a two-file edition
  (`src/patternflow/bundles/fm1mirror/`), with no Patternflow files edited. Patternflow's own boundary and source
  checks pass with it included.
- Patternflow is pinned as a shallow submodule at v3.12.0 (`vendor/patternflow`). `tools/build-firmware.sh` and
  `tools/check-patternflow.sh` copy the feature in, run, and leave the submodule untouched.
- Big Screen decoding uses konsumer's `bigscreen.h` (MIT): version 2 first, falling back to version 1 after three
  probes 250 ms apart.
- The USB host is ESP-IDF 4.4's USB Host Library, as Arduino core 2.0.17 ships it. It finds the FM-1's MIDI streaming
  interface by class, not by VID:PID.
- Frames pass from the USB task (core 0) to `composeFrame` (core 1) through a lock-free triple buffer.
- Cost over stock Patternflow v3.12.0: 7.1 KB of static RAM (93,688 against 86,600 bytes) and 69 KB of flash, plus
  about 190 KB of the board's 8 MB PSRAM.

## What the tests show

`make -C tests/host` runs simulated FM-1s with the real encoders: `bigscreen.h` v2 and v1, and pfkellogg's
`screen_mirror.c` v1, the encoder the Big Screen factory builds carry. They send over a USB-MIDI link limited to 48,
64 and 128 bytes a millisecond, with clock messages mixed in and SysEx split across USB transfers.

- All three rebuild the FM-1's screen pixel for pixel once it stops changing.
- First pixels arrive 5 ms after plug-in with v2, and about 0.75 s with v1.
- A sequencer playhead at 30 fps reaches the panel as 28-30 whole frames a second with v2, 11-45 ms behind the FM-1.
  Neither v1 encoder gets a single whole frame through, because v1 resends entire rows. So the factory builds and the
  official v1 firmwares will show moving visualisations as running rows until the screen goes still. That limit is in
  the FM-1's firmware, not the ESP32.
- A full-panel scope redrawn at 30 fps is more than any encoder gets through; the panel lags and mixes frames, then
  catches up exactly.
- Pictures of the panel output and the status cards are written to `tests/host/out/`.

## CI

`.github/workflows/ci.yml` runs on every push. The first run
([46154119170](https://github.com/zeiphon/fm-1-display/actions/runs/46154119170)) passed:

- host tests under AddressSanitizer and UBSan, in about 20 s; the panel pictures are the `host-test-pictures`
  artifact;
- Patternflow's checks with the feature included, then the edition build, in about 5 minutes; the image is the
  `fm1-mirror-firmware` artifact, ready to upload to a Patternflow.

## What hardware testing still needs

1. **5 V for the FM-1.** The DevKit's native USB port may not supply it. If not, use a USB-C OTG adapter with its own
   power input. Check this first.
2. **The USB port handover.** At boot the code takes the USB port from USB serial and makes it a USB host. This is the
   main untested step.
3. **Logs and Wi-Fi setup.** While hosting, the USB port gives no log and no browser Wi-Fi setup. Logs go to the
   DevKit's UART port; holding K1 at power-on keeps USB serial for that session; updates go over Wi-Fi to
   `http://patternflow.local/update`.

Once a board is at hand: `tools/build-firmware.sh flash`, then check `/api/status`, which reports the device name,
protocol and frame counts under `"fm1Mirror"`.

## Still to come

- M0/M1: with a real FM-1, back it up, then check a Big Screen firmware in the FM-1 Big Screen app and capture its
  SysEx as test fixtures.
- M4/M5 on hardware: the USB host and the mirror end to end.
- M6: the fm1-base mirror decoder (about 52 more firmwares).
- M7: notes to knobs. The FM-1's notes, velocities and mod wheel drive the knob lanes, so ordinary Patternflow
  patterns follow its playing when its screen is not shown (PLAN.md section 3a).
- M8: a one-hour soak against the acceptance criteria in [PLAN.md](PLAN.md).
