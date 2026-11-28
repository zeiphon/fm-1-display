// Host tests for the fm1mirror pipeline, against simulated FM-1s.
//
//   make -C tests/host        (builds with ASan and UBSan, runs, writes out/*.ppm)
//
// License: MIT

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <random>
#include <string>
#include <vector>

#include "pipeline.h"

// bigscreen.h's code, device and viewer, in this one file (session.h has
// already included its declarations with the same settings)
#define BIGSCREEN_IMPLEMENTATION
#include "bigscreen.h"

#include "sim_fm1.h"

using namespace fm1m;

static int failures = 0, checks = 0;
#define CHECK(cond, ...)                                       \
  do {                                                         \
    checks++;                                                  \
    if (!(cond)) {                                             \
      failures++;                                              \
      printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); \
      printf(__VA_ARGS__);                                     \
      printf("\n");                                            \
    }                                                          \
  } while (0)

// ── images ─────────────────────────────────────────────────────────────

static void writePPM565(const char* path, const uint16_t* px, int w, int h) {
  FILE* f = fopen(path, "wb");
  if (!f) return;
  fprintf(f, "P6\n%d %d\n255\n", w, h);
  for (int i = 0; i < w * h; i++) {
    const uint8_t c[3] = {(uint8_t)Scaler::R8(px[i]), (uint8_t)Scaler::G8(px[i]), (uint8_t)Scaler::B8(px[i])};
    fwrite(c, 1, 3, f);
  }
  fclose(f);
}

// RGB888, each pixel blown up to s x s with a 1-pixel gap, like an LED
static void writePPMPanel(const char* path, const uint8_t* rgb, int w, int h, int s = 6) {
  FILE* f = fopen(path, "wb");
  if (!f) return;
  fprintf(f, "P6\n%d %d\n255\n", w * s, h * s);
  for (int y = 0; y < h * s; y++)
    for (int x = 0; x < w * s; x++) {
      const bool gap = (x % s == s - 1) || (y % s == s - 1);
      const uint8_t* p = rgb + ((size_t)(y / s) * w + x / s) * 3;
      const uint8_t c[3] = {gap ? (uint8_t)0 : p[0], gap ? (uint8_t)0 : p[1], gap ? (uint8_t)0 : p[2]};
      fwrite(c, 1, 3, f);
    }
  fclose(f);
}

// ── a host (our pipeline) and one simulated FM-1 on a link ──────────────

struct Rig {
  SimFM1 fm1;
  SimScope scope;
  std::vector<uint16_t> screen = std::vector<uint16_t>(SCREEN_W * SCREEN_H);
  std::vector<uint8_t> out = std::vector<uint8_t>(Pipeline::OUT_BYTES);
  Pipeline pipe;
  uint32_t now = 0;
  uint32_t firstPixelsAt = 0;
  int rendered = 0;
  std::mt19937 rng{1234};
  int maxTransferBytes = 64;  // the IN transfer size; smaller splits SysEx across transfers

  // Whole frames: each animation frame's graph panel as the FM-1 drew it,
  // and whether the panel ever showed exactly that, and how late.
  struct Drawn {
    int no;
    uint32_t at, hash;
  };
  std::vector<Drawn> drawn;
  int lastWhole = -1, whole = 0;
  uint64_t lagSum = 0;
  bool trackWhole = false;

  Rig(Encoder e, double budget) : fm1(e, budget), scope(fm1) {
    pipe.begin(screen.data());
    pipe.attach("SIM FM-1", Crop(), now);
  }

  // ms milliseconds; a new animation frame every frameMs (0: no drawing)
  void run(uint32_t ms, int frameMs = 0, int* frameNo = nullptr) {
    for (uint32_t i = 0; i < ms; i++, now++) {
      if (frameMs && frameNo && now % (uint32_t)frameMs == 0) {
        fm1.drawFrame(*frameNo);
        if (trackWhole) drawn.push_back({*frameNo, now, fm1.panelHash()});
        (*frameNo)++;
      }
      uint8_t pk[16];
      const size_t n = pipe.hello(now, pk, sizeof pk);
      if (n) fm1.hostOut(pk, n, now);
      fm1.tick(now, [&](const uint8_t* b, size_t k) {
        // the host may get a transfer in pieces (a short IN transfer size)
        for (size_t off = 0; off < k; off += (size_t)maxTransferBytes) {
          const size_t len = k - off < (size_t)maxTransferBytes ? k - off : (size_t)maxTransferBytes;
          pipe.onPackets(b + off, len, now);
        }
      });
      if (!firstPixelsAt && pipe.session().seenPixels()) firstPixelsAt = now;
      if (pipe.render(now, out.data()) && pipe.show(now) == Show::Screen) {
        rendered++;
        if (trackWhole) noteWhole();
      }
    }
  }

  // Is the panel just rendered exactly a frame the FM-1 drew (a newer one
  // than the last such)? Torn or half-sent panels do not count.
  void noteWhole() {
    const uint32_t h = SimFM1::bandHash(screen.data(), 76, 198);
    for (size_t i = drawn.size(); i-- > 0;) {
      if (drawn[i].no <= lastWhole) break;
      if (drawn[i].hash == h) {
        lastWhole = drawn[i].no;
        whole++;
        lagSum += now - drawn[i].at;
        break;
      }
    }
  }

  // run with no drawing until the FM-1 has nothing left to send
  void drain(uint32_t maxMs = 20000) {
    for (uint32_t t = 0; t < maxMs; t += 50) {
      run(50);
      if (fm1.idle()) {
        run(100);
        if (fm1.idle()) return;
      }
    }
  }

  int mismatches() {
    std::vector<uint16_t> dev(SCREEN_W * SCREEN_H);
    fm1.screenNumbers(dev.data());
    int bad = 0;
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) bad += dev[i] != screen[i];
    return bad;
  }
};

// ── USB-MIDI and SysEx ───────────────────────────────────────────────────

static void testUsbMidi() {
  printf("usbmidi: SysEx through event packets\n");
  std::mt19937 rng(7);
  SysexAssembler<1024> a;
  for (int trial = 0; trial < 2000; trial++) {
    const size_t n = 2 + rng() % 900;
    std::vector<uint8_t> m(n);
    m[0] = 0xF0;
    for (size_t i = 1; i + 1 < n; i++) m[i] = (uint8_t)(rng() & 0x7F);
    m[n - 1] = 0xF7;
    uint8_t p[4096];
    const size_t k = sysexToPackets(m.data(), n, p, sizeof p);
    CHECK(k == ((n + 2) / 3) * 4, "n=%zu k=%zu", n, k);
    // realtime and note packets between them, as a device may send
    std::vector<uint8_t> wire;
    for (size_t i = 0; i < k; i += 4) {
      if (rng() % 5 == 0) wire.insert(wire.end(), {0x0F, 0xF8, 0, 0});
      wire.insert(wire.end(), p + i, p + i + 4);
    }
    int got = 0;
    a.feedAll(wire.data(), wire.size(), [&](const uint8_t* d, size_t len) {
      got++;
      CHECK(len == n && memcmp(d, m.data(), n) == 0, "trial %d: len %zu want %zu", trial, len, n);
    });
    CHECK(got == 1, "trial %d: got %d messages", trial, got);
  }
  // too long: dropped whole, and the next one still comes through
  {
    std::vector<uint8_t> big(1500, 0x11);
    big[0] = 0xF0, big.back() = 0xF7;
    const uint8_t small[] = {0xF0, 0x7D, 0x01, 0xF7};
    uint8_t p[4096];
    size_t k = sysexToPackets(big.data(), big.size(), p, sizeof p);
    k += sysexToPackets(small, sizeof small, p + k, sizeof p - k);
    int got = 0;
    const uint32_t before = a.overflows;
    a.feedAll(p, k, [&](const uint8_t*, size_t len) {
      got++;
      CHECK(len == 4, "len %zu", len);
    });
    CHECK(got == 1 && a.overflows == before + 1, "got %d overflows %u", got, a.overflows - before);
  }
  // a new F0 before the F7: the first is cut short, the second arrives
  {
    const uint8_t w[] = {0x04, 0xF0, 0x7D, 0x01, 0x04, 0xF0, 0x7D, 0x02, 0x06, 0x03, 0xF7, 0x00};
    int got = 0;
    const uint32_t before = a.aborted;
    a.feedAll(w, sizeof w, [&](const uint8_t* d, size_t len) {
      got++;
      CHECK(len == 5 && d[2] == 0x02 && d[3] == 0x03, "len %zu", len);
    });
    CHECK(got == 1 && a.aborted == before + 1, "got %d aborted %u", got, a.aborted - before);
  }
  // 1- and 2-byte endings, and an empty SysEx
  {
    const uint8_t w[] = {0x06, 0xF0, 0xF7, 0x00, 0x04, 0xF0, 0x01, 0x02, 0x05, 0xF7, 0x00, 0x00};
    std::vector<size_t> lens;
    a.feedAll(w, sizeof w, [&](const uint8_t*, size_t len) { lens.push_back(len); });
    CHECK(lens.size() == 2 && lens[0] == 2 && lens[1] == 4, "lens %zu", lens.size());
  }
  // garbage does not crash and yields nothing whole by accident too often
  {
    std::vector<uint8_t> g(1 << 16);
    for (auto& b : g) b = (uint8_t)rng();
    a.feedAll(g.data(), g.size(), [&](const uint8_t* d, size_t len) {
      CHECK(len >= 2 && d[0] == 0xF0 && d[len - 1] == 0xF7, "len %zu", len);
    });
  }
}

// ── crop and scale ───────────────────────────────────────────────────────

static void testScaler() {
  printf("scale: area-averaged crop\n");
  std::vector<uint16_t> s(SCREEN_W * SCREEN_H);
  std::vector<uint8_t> o(Pipeline::OUT_BYTES);
  Scaler sc;
  // a flat colour stays exactly itself
  for (auto& p : s) p = 0xF81F;  // magenta
  CHECK(sc.configure({0, 76, 240, 122}, 240, 240, 128, 64, Fit::Fill), "configure");
  sc.run(s.data(), o.data());
  bool flat = true;
  for (int i = 0; i < 128 * 64; i++) flat &= o[i * 3] == 255 && o[i * 3 + 1] == 0 && o[i * 3 + 2] == 255;
  CHECK(flat, "flat magenta");
  // a 1-pixel white line on black survives, at about half brightness
  for (auto& p : s) p = 0;
  for (int y = 0; y < 240; y++) s[y * 240 + 101] = 0xFFFF;
  sc.run(s.data(), o.data());
  int best = 0;
  for (int x = 0; x < 128; x++) best = o[(30 * 128 + x) * 3] > best ? o[(30 * 128 + x) * 3] : best;
  CHECK(best >= 100 && best <= 255, "line peak %d", best);
  // so does a 1-pixel horizontal line, in every view
  for (auto& p : s) p = 0;
  for (int x = 0; x < 240; x++) s[137 * 240 + x] = 0xFFFF;
  sc.run(s.data(), o.data());
  best = 0;
  for (int y = 0; y < 64; y++) best = o[(y * 128 + 64) * 3] > best ? o[(y * 128 + 64) * 3] : best;
  CHECK(best >= 100, "hline peak %d", best);
  // Keep: the whole screen as a 64x64 square in the middle, black beside it
  for (auto& p : s) p = 0xFFFF;
  CHECK(sc.configure({0, 0, 240, 240}, 240, 240, 128, 64, Fit::Keep), "configure keep");
  sc.run(s.data(), o.data());
  CHECK(o[(32 * 128 + 10) * 3] == 0 && o[(32 * 128 + 117) * 3] == 0, "sides black");
  CHECK(o[(32 * 128 + 32) * 3] == 255 && o[(32 * 128 + 95) * 3] == 255, "square white");
  // crops that cannot be done are refused and keep the last one
  CHECK(!sc.configure({0, 0, 241, 10}, 240, 240, 128, 64, Fit::Fill), "too wide");
  CHECK(!sc.configure({-1, 0, 10, 10}, 240, 240, 128, 64, Fit::Fill), "negative");
  CHECK(sc.ready(), "still ready");
}

static void testViews() {
  printf("views: pan, zoom, next\n");
  Crop c;
  Rect r = c.rect();
  CHECK(r.x == 0 && r.y == 76 && r.w == 240 && r.h == 122, "panel %d %d %d %d", r.x, r.y, r.w, r.h);
  for (int i = 0; i < 100; i++) c.pan(1);
  r = c.rect();
  CHECK(r.y + r.h == 240, "pan to the bottom: y %d h %d", r.y, r.h);
  c.pan(-1);
  CHECK(c.rect().y == r.y - 2, "one detent back moves at once: %d", c.rect().y);
  c.reset();
  for (int i = 0; i < 100; i++) c.zoom(-1);
  r = c.rect();
  CHECK(r.h == Crop::MIN_H && r.w > 0, "zoomed in to %dx%d", r.w, r.h);
  for (int i = 0; i < 100; i++) c.zoom(1);
  r = c.rect();
  CHECK(r.w == 240 && r.h == 122, "zoomed out to the full width %dx%d", r.w, r.h);
  c.nextView();
  CHECK(strcmp(c.base().name, "TOP") == 0 && c.rect().y == 0 && c.rect().h == 120, "TOP");
  c.nextView();
  r = c.rect();
  CHECK(strcmp(c.base().name, "FULL") == 0 && r.w == 240 && r.h == 240, "FULL %dx%d", r.w, r.h);
  c.nextView();
  CHECK(c.view == 0, "wraps to PANEL");
  // every crop the knobs can reach is one the scaler takes
  Scaler sc;
  for (int v = 0; v < VIEW_COUNT; v++) {
    Crop k;
    k.view = (uint8_t)v;
    for (int z = -40; z <= 40; z++)
      for (int p = -60; p <= 60; p += 7) {
        Crop t = k;
        t.zoom(z);
        t.pan(p);
        const Rect q = t.rect();
        CHECK(sc.configure(q, 240, 240, 128, 64, t.base().fit), "view %d zoom %d pan %d: %d %d %d %d", v, z, p, q.x,
              q.y, q.w, q.h);
      }
  }
  char key[9];
  cropKey("SLOOP", key);
  CHECK(strlen(key) == 8, "key %s", key);
}

static void testText() {
  printf("text: the card's font\n");
  std::vector<uint8_t> o(Pipeline::OUT_BYTES, 0);
  drawCentered(o.data(), 128, 64, 10, "FM-1 SLOOP 2.8.5", 255, 255, 255);
  int lit = 0;
  for (size_t i = 0; i < o.size(); i += 3) lit += o[i] == 255;
  CHECK(lit > 60, "lit %d", lit);
  for (char c = 'A'; c <= 'Z'; c++) CHECK(glyph5x7::find(c), "glyph %c", c);
  for (char c = '0'; c <= '9'; c++) CHECK(glyph5x7::find(c), "glyph %c", c);
}

// ── end to end, against each encoder ─────────────────────────────────────

static void testEndToEnd(Encoder e) {
  printf("end to end: %s\n", encoderName(e));
  Rig rig(e, 64);  // about what an FM-1 gets out: 64 B of packets a ms
  rig.fm1.clockEvery = 23;
  rig.maxTransferBytes = 20;  // SysEx split across transfers on purpose
  int frame = 0;
  rig.run(3000, 33, &frame);  // 30 fps animation for 3 s
  rig.drain();
  const Proto want = e == Encoder::BS2 ? Proto::BigScreen2 : Proto::BigScreen1;
  CHECK(rig.pipe.proto() == want, "proto %s", protoName(rig.pipe.proto()));
  CHECK(rig.mismatches() == 0, "%d pixels differ", rig.mismatches());
  CHECK(rig.pipe.show(rig.now) == Show::Screen, "shows the screen");
  const uint32_t limit = e == Encoder::BS2 ? 300 : 1500;
  CHECK(rig.firstPixelsAt && rig.firstPixelsAt <= limit, "first pixels at %u ms (limit %u)", rig.firstPixelsAt, limit);
  CHECK(rig.pipe.assembler().overflows == 0, "overflows %u", rig.pipe.assembler().overflows);
  printf("  first pixels after %u ms, %d panel frames, %u SysEx, %u hellos\n", rig.firstPixelsAt, rig.rendered,
         rig.pipe.stats().messages, rig.fm1.hellos);
}

static void testNoBigScreen() {
  printf("no Big Screen in the firmware: a card, then the patterns\n");
  Rig rig(Encoder::NONE, 64);
  rig.run(100);
  CHECK(rig.pipe.show(rig.now) == Show::Card, "card at first");
  std::vector<uint8_t> early(rig.out);
  rig.run(Pipeline::NO_SCREEN_MS);
  CHECK(rig.pipe.show(rig.now) == Show::Card, "card while late");
  CHECK(early != rig.out, "the late card says something else");
  writePPMPanel("out/card_late.ppm", rig.out.data(), 128, 64);
  writePPMPanel("out/card_looking.ppm", early.data(), 128, 64);
  rig.run(Pipeline::CARD_MS);
  CHECK(rig.pipe.show(rig.now) == Show::Nothing, "then the patterns");
  CHECK(rig.pipe.proto() == Proto::Probing, "still asking: %s", protoName(rig.pipe.proto()));
  CHECK(rig.fm1.hellos > 10, "hellos %u", rig.fm1.hellos);
}

static void testReattach() {
  printf("unplug and plug in again\n");
  Rig rig(Encoder::BS2, 64);
  int frame = 0;
  rig.run(1000, 33, &frame);
  rig.pipe.detach();
  CHECK(rig.pipe.show(rig.now) == Show::Nothing, "nothing after detach");
  rig.run(4000);  // the FM-1 stops sending 3 s after the last hello
  rig.pipe.attach("SIM FM-1", Crop(), rig.now);
  rig.firstPixelsAt = 0;
  const uint32_t t0 = rig.now;
  rig.run(1000, 33, &frame);
  rig.drain();
  CHECK(rig.firstPixelsAt && rig.firstPixelsAt - t0 < 300, "back after %u ms", rig.firstPixelsAt - t0);
  CHECK(rig.mismatches() == 0, "%d pixels differ", rig.mismatches());
}

static void testGarbage() {
  printf("garbage on the link\n");
  std::vector<uint16_t> screen(SCREEN_W * SCREEN_H);
  std::vector<uint8_t> out(Pipeline::OUT_BYTES);
  Pipeline p;
  p.begin(screen.data());
  p.attach("X", Crop(), 0);
  std::mt19937 rng(99);
  for (uint32_t t = 0; t < 2000; t++) {
    uint8_t b[64];
    for (auto& x : b) x = (uint8_t)rng();
    // half the time, a plausible Big Screen header with random contents
    if (t & 1) {
      uint8_t m[60];
      m[0] = 0xF0, m[1] = 0x7D, m[2] = (t & 2) ? 'B' : 'F', m[3] = 'S';
      for (int i = 4; i < 59; i++) m[i] = (uint8_t)(rng() & 0x7F);
      m[59] = 0xF7;
      sysexToPackets(m, sizeof m, b, sizeof b);
    }
    p.onPackets(b, sizeof b, t);
    p.render(t, out.data());
  }
  CHECK(true, "survived");
}

// ── how fast, under an FM-1's USB budget ────────────────────────────────

static void testThroughput() {
  printf("frames under a USB budget (30 fps animation, 10 s)\n");
  printf("  %-9s %-20s %7s %11s %8s %9s %s\n", "scene", "encoder", "B/ms", "whole fps", "lag ms", "B/frame",
         "after");
  for (int scene : {0, 1}) {
    for (Encoder e : {Encoder::BS2, Encoder::BS1, Encoder::SM1}) {
      for (double budget : {48.0, 64.0, 128.0}) {
        Rig rig(e, budget);
        rig.fm1.scene = scene;
        int frame = 0;
        rig.run(2000, 33, &frame);  // settle: the first full screen
        const uint64_t s0 = rig.fm1.sent;
        const int f0 = frame;
        rig.trackWhole = true;
        rig.run(10000, 33, &frame);
        const double fps = rig.whole / 10.0;
        const double lag = rig.whole ? (double)rig.lagSum / rig.whole : 0;
        const double bpf = (double)(rig.fm1.sent - s0) / (frame - f0);
        rig.trackWhole = false;
        rig.drain();
        printf("  %-9s %-20s %7.0f %11.1f %8.0f %9.0f %s\n", scene ? "playhead" : "scope", encoderName(e), budget, fps,
               lag, bpf, rig.mismatches() == 0 ? "caught up" : "DIFFERS");
        CHECK(rig.mismatches() == 0, "%s at %.0f B/ms: %d pixels differ", encoderName(e), budget, rig.mismatches());
        // Version 2 sends only the tiles that changed: a playhead at 30 fps
        // fits in what an FM-1 gets out. Version 1 sends whole rows, so it is
        // reported here, not held to a number.
        if (scene == 1 && e == Encoder::BS2 && budget >= 64)
          CHECK(fps >= 25 && lag < 40, "%s: %.1f whole fps, %.0f ms lag", encoderName(e), fps, lag);
      }
    }
  }
}

// ── pictures to look at ──────────────────────────────────────────────────

static void writePictures() {
  printf("pictures: out/*.ppm\n");
  Rig rig(Encoder::BS2, 128);
  int frame = 0;
  rig.run(1500, 33, &frame);
  rig.drain();
  std::vector<uint16_t> dev(SCREEN_W * SCREEN_H);
  rig.fm1.screenNumbers(dev.data());
  writePPM565("out/fm1_screen.ppm", dev.data(), 240, 240);
  writePPM565("out/viewer_screen.ppm", rig.screen.data(), 240, 240);
  const char* names[] = {"panel_view_panel.ppm", "panel_view_top.ppm", "panel_view_full.ppm"};
  for (int v = 0; v < VIEW_COUNT; v++) {
    rig.run(5);
    rig.pipe.render(rig.now, rig.out.data());
    std::string path = std::string("out/") + names[v];
    writePPMPanel(path.c_str(), rig.out.data(), 128, 64);
    rig.pipe.nextView();
  }
}

int main() {
  testUsbMidi();
  testScaler();
  testViews();
  testText();
  testEndToEnd(Encoder::BS2);
  testEndToEnd(Encoder::BS1);
  testEndToEnd(Encoder::SM1);
  testNoBigScreen();
  testReattach();
  testGarbage();
  testThroughput();
  writePictures();
  printf("\n%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
