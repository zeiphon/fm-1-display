# fm1mirror

An M-VAVE FM-1's screen on a Patternflow panel. Plug the FM-1 into the ESP32-S3 DevKit's native USB port (the one
labelled USB, GPIO19/20). If its firmware sends its screen with Big Screen, the panel shows the part that moves;
unplug it and the pattern that was playing comes back.

## Which FM-1 firmwares

Any firmware that sends Big Screen:

- version 2 (`F0 7D 'B' 'S'`, `bigscreen.h` from konsumer/foma), for example FOMAJAM;
- version 1 (`F0 7D 'F' 'S'`, pfkellogg's `screen_mirror`, once called FM-1 Mirror): OberVave, Dinghy and the
  firmwares built on it, SHRUB, and the unofficial builds in pfkellogg/fm1-big-screen-builds.

The panel asks for version 2 and falls back to version 1 after three tries 250 ms apart. A firmware that sends
neither gets a card saying so for a few seconds, then the patterns again.

## Knobs, while the FM-1's screen is up

| | turn | click |
| --- | --- | --- |
| K2 | pan up and down, 2 screen pixels a detent | next view: PANEL, TOP, FULL |
| K3 | zoom, clockwise closer | put this view back as it was |

K1 (brightness) and K4 (the pattern browser) are the core's as always, and a long press on any knob still opens the
core's screens. PANEL is rows 76-197, Felucca's graph panel, which most of the hub's firmwares keep. TOP is the upper
half. FULL is the whole screen, 64x64 in the middle. What the knobs did is kept in NVS under the firmware's USB
product name, so each firmware comes back the way it was left.

## The USB port

The feature starts a USB host on the native port at boot. From then on that port is not USB serial: the log goes to
UART0 (the DevKit's UART port) and Improv Wi-Fi setup from the browser flasher does not answer. Hold K1 while
powering on to keep the port as USB serial for that session. Updates go over Wi-Fi at
`http://patternflow.local/update` (`tools/build-firmware.sh flash`), or through the UART port.

The FM-1 needs 5 V on VBUS. Check whether your DevKit's native USB port gives it; if not, a USB-C OTG adapter with
its own power input works.

## Files

| file | what |
| --- | --- |
| `feature_fm1mirror.h` | the descriptor: which hook calls what |
| `core_fm1mirror.h` | the glue: buffers between the cores, the pattern stood down and put back, knobs, NVS, `/api/status` |
| `core_fm1mirror_usb.h` | ESP-IDF 4.4 USB host: finds the MIDI streaming interface by class, IN and OUT transfers |
| `fm1mirror_config.h` | compile-time settings |
| `mirror/` | plain C++ with no Arduino, built by the host tests as well: USB-MIDI to SysEx, the Big Screen session, crop and scale, the views, the status card |
| `mirror/bigscreen.h` | konsumer/foma `bigscreen/bigscreen.h` at 142bc81 (2026-11-09), MIT, unchanged |

`/api/status` carries `"fm1Mirror":{...}`: the USB state, the device's name, the protocol, the view and crop, and
counters for frames, SysEx and USB bytes.

License: MIT.
