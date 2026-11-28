# FM-1 screen mirror implementations: timeline and comparison

Survey of 2026-11-28. Sources: each project's git history and README, The Firmware Hub catalogue (CC-BY-4.0),
mutant.cloud's `firmware.json`, and [`firmware-survey.csv`](firmware-survey.csv). Counts of "official" releases cover
the hub's 341 entries only. mutant.cloud lists about 850 firmwares that were not scanned, so those counts are lower
bounds.

## Timeline (2026)

| Date | Event |
| --- | --- |
| 11 Oct | **Polly** (Charles Vestal): the first FM-1 screen mirror over USB-MIDI, view-only in a browser (`web/mirror`). Remote panel control and test sessions follow on 12 Oct. |
| 17 Oct | **fm1-base mirror**: Polly's mirror moves into fm1-base (`device/mirror.c`), switched on with `mirror = true`. The same day, **felucca-bsp** gets `FELUCCA_MIRROR`, a low-priority transmit ring for big SysEx frames. |
| 18 Oct | RemoteFM1 (Quixotic7) is listed. It is the inverse: the firmware runs on a computer or phone and the FM-1 is its panel and screen. Not a mirror. |
| 31 Oct | **FM-1 Mirror** app (Patrick F. Kellogg), later renamed **FM-1 Big Screen**, with the **Big Screen v1** protocol (`F0 7D 'F' 'S'`, `screen_mirror.c`, MIT). Its first firmware is "Big Screen V14": M-VAVE's FM1 Open plus the mirror. |
| 1–2 Nov | Android viewer app (1 Nov) and a Bluetooth viewer (2 Nov). **OberVave 3.3.2** is the first community firmware to ship Big Screen v1 in its own release. |
| 2–14 Nov | Hand-made Big Screen forks by pfkellogg: ChoralRoot (2 Nov), JIANT and Skiff (3 Nov), SLOOP and Melodee (7 Nov), Erik37 (14 Nov). Pull requests are offered upstream: FM1 Open #24, SLOOP #263, Erik37 #13, NACHTFAHRT #9. |
| 8 Nov | **fm1buddy** (David Konsumer), an ESP32-S3 companion box, shows the FM-1's screen (Big Screen). |
| 9 Nov | **Big Screen v2**: `bigscreen.h` in `konsumer/foma` (MIT), `F0 7D 'B' 'S'`. Changed 16×16 tiles, a colour cache, and a frame-complete SYNC. FOMAJAM uses it. |
| 20 Nov | felucca-bsp `usb_mirror_pump()`: the main loop sends mirror packets at the host's pace, beyond the 2 kHz poll's 128 KB/s. |
| 21 Nov | FM-1 Big Screen app 1.3.17 also shows the **fm1-base mirror**: the first viewer that speaks both families. |
| 23 Nov | The Big Screen app asks for v2 first and falls back to v1. |
| 24 Nov | **Big Knobs and Key Lights**: Big Screen v1 extensions (types 04–07: turn encoders, set MASTER, press buttons, report LEDs). **fm1-big-screen-builds** "factory": unofficial Big Screen builds of the hub's firmwares, rebuilt nightly. **Dinghy 0.6** ships Big Screen v1 in its starter kit. |
| 25 Nov | **SHRUB** (Steve Duda, Xfer Records) adds Big Screen to its own release (Big Screen app 1.3.29–1.3.30). |
| 28 Nov | The factory has 183 builds. The brief's `F0 7D 46 4D` proposal was never built. |

## Comparison

| | fm1-base mirror | Big Screen v1 (FM-1 Mirror) | Big Screen v2 | Brief's proposal |
| --- | --- | --- | --- | --- |
| Author, first date | Charles Vestal, 11 Oct (Polly) / 17 Oct (fm1-base) | Patrick F. Kellogg, 31 Oct | David Konsumer, 9 Nov | this project, 28 Nov |
| Licence | MPL-2.0 | MIT | MIT | n/a |
| SysEx header | `F0` pack7(`00 59 cmd len24 body ~sum`) `F7` (the update framing) | `F0 7D 46 53` ("FS") | `F0 7D 42 53` ("BS") | `F0 7D 46 4D` ("FM") |
| What is sent | Changed rectangles and fills; only changed 30-px segments of full-width rows | Every pixel row drawn, as runs | Changed 16×16 tiles, plus a SYNC when a frame is complete | Whole 120×60 frames, downscaled on the FM-1 |
| Coding | Runs with a 64-colour cache: 1–3 B per run | 4 B per run, row messages ≤ 70 B | Runs with a 64-colour cache: 1–3 B per run, messages ≤ 128–256 B | RGB332 byte RLE |
| Keepalive | Request cmd `0x50` (1 on, 2 refresh); off after 6 s | Hello every 1 s; off after 3 s | Hello with version every 1 s; off after 3 s; falls back to v1 | HELLO every 1 s; 3 s |
| Frame-complete marker | No | No | Yes (SYNC) | Last-chunk flag |
| Extras | Remote panel, input reports, test sessions, events mode | Big Knobs, Key Lights, firmware name | Device and viewer in one header file | None |
| Device needs | Hooks in `lcd_blit` / `lcd_fill`; about 14 KB RAM | Hooks in `lcd_blit` / `lcd_fill`; 6–16 KB buffer | A full framebuffer to read tiles from (about 113 KB). FOMA has one; the Felucca lineage doesn't. | Hooks plus a 14 KB buffer |
| Transmit path | Own low-priority ring (felucca-bsp `mr_q`) | The firmware's SysEx ring, non-blocking (goes ahead of notes) | The app's choice | n/a |
| Bytes per frame, estimated worst case (Felucca band, every row changed) | 1.4–19 KB | 4.8–32 KB | 2.6–22 KB | 0.6–4 KB |
| Bytes per frame, measured average (FOMAJAM, by its author) | n/a | 1.8 KB | 0.7 KB | n/a |
| Official releases with it | about 14 (fm1-base apps whose own `fm1.toml` has `mirror = true`) | 7: OberVave, Dinghy, ShineOn, Arctic Scream, Skiff-Atlatl, FMAV1, SHRUB | 1 confirmed: FOMAJAM | 0 |
| Unofficial builds | 38 factory builds (fm1-base apps with it turned on) | about 7 hand-made forks plus 145 factory builds | 0 | 0 |
| Viewers | fm1-base `web/mirror`, `fm1_mirror.py`; FM-1 Big Screen since 1.3.17 | FM-1 Big Screen (Mac, Windows, Linux, Android, iOS, Bluetooth), fm1buddy | FM-1 Big Screen since 23 Nov, `bigscreen.h` viewer side | n/a |

The estimates come from [`mirror_cost.py`](mirror_cost.py) and are upper bounds: every row is treated as changed,
so segment and tile skipping is not credited. In practice skipping is where v2 gains most over v1. v2's worst-case
figures cover whole tiles (rows 64–207) and its 128-byte messages.
