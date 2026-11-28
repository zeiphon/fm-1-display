# fm-1-display

An M-VAVE FM-1's screen on a [Patternflow](https://github.com/engmung/Patternflow) LED panel (ESP32-S3, 128×64
HUB75). The FM-1 plugs into the panel's ESP32-S3 by USB; if its firmware sends its screen with **Big Screen**
(version 1 or 2), the panel shows the part that moves. This is an unofficial Patternflow edition, `fm1-mirror`:
stock Patternflow plus one feature.

- Where things stand: [docs/SUMMARY.md](docs/SUMMARY.md)
- The plan and its milestones: [docs/PLAN.md](docs/PLAN.md)
- How the FM-1 mirror protocols came about and compare: [research/mirror-protocols.md](research/mirror-protocols.md)
- The feature itself, knobs and all: [src/patternflow/features/fm1mirror/README.md](src/patternflow/features/fm1mirror/README.md)

## Get the source

```
git clone --recurse-submodules --shallow-submodules https://github.com/zeiphon/fm-1-display
```

`vendor/patternflow` is Patternflow at v3.12.0. The edition never edits it: the build copies the feature in, builds,
and takes it out again.

## Test on a computer (no FM-1, no panel)

```
make -C tests/host
```

Needs a C++17 compiler. Simulated FM-1s send Big Screen v2 (`bigscreen.h`), v1 (`bigscreen.h`) and v1
(`screen_mirror.c`, as the factory builds carry it) over a USB-MIDI link with an FM-1's byte budget, and the
tests check that the panel's copy of the screen comes out pixel for pixel, how soon the first pixels arrive, what
the card says for a firmware without Big Screen, unplugging and plugging in again, and garbage on the link. They
print how many whole frames reach the panel at 48, 64 and 128 bytes a millisecond, and write pictures of the panel
to `tests/host/out/` (PNG with Pillow installed).

## Build the firmware

```
pip install platformio==6.1.19
tools/build-firmware.sh                 # build/fm1-mirror-<version>.bin
tools/build-firmware.sh flash           # and upload to http://patternflow.local/update
tools/check-patternflow.sh              # Patternflow's boundary and source checks, with the feature in
```

The first build downloads the ESP32 toolchain and takes a few minutes. Flash the image to a Patternflow already on
your Wi-Fi from its `/update` page, or `tools/build-firmware.sh flash`; Wi-Fi, patterns and settings survive, and any
stock edition goes back on the same way.
