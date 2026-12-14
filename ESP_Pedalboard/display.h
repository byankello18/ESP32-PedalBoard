// display.h - everything that draws on the 3.5" ST7796 (runs in its own task on core 0).
//   * boot: an intro per theme (DEFAULT draws the logo in, UFO beams it down, TUBE AMP warms up valves, AURORA fades in the sky)
//   * run screen: pages - theme animation (DEFAULT waves / UFO hyperspace / TUBE AMP valves + meters / AURORA lights),
//     CHAIN, PEDALS, MIDI, SYSTEM
//   * menu screens: lists, assign footswitch, channel colours, exclusion groups, settings, factory reset
// All text is Agency FB Bold (AgencyFB_Text.h). The main sketch only writes to the "ui" struct;
// nothing in here ever blocks the footswitch/MIDI/LED loop.
#pragma once
#include <functional>
#include <Arduino_GFX_Library.h>
#include "logo.h"
#include "AgencyFB_Text.h"

#define BLACK 0x0000
#define WHITE 0xFFFF

#define PIN_SCK   18
#define PIN_MOSI  23
#define PIN_DC    21
#define PIN_CS    5
#define PIN_RST   22

#define SWID 20                 // columns pushed to the screen at once (animated scenes)
#define WORK_SZ 30720           // shared work/canvas buffer (16-bit pixels) = 60 KB = 480 x 64

struct Sprite { uint16_t *px; int w, h, ox, oy; float sc; };   // ox,oy = saucer centre inside the sprite
struct Beam { float y0, yb, wTop, wBot, flare; };

Arduino_DataBus *bus = new Arduino_ESP32SPI(PIN_DC, PIN_CS, PIN_SCK, PIN_MOSI, GFX_NOT_DEFINED);
Arduino_GFX *gfx = new Arduino_ST7796(bus, PIN_RST, 1 /* landscape */);

float energy = 0;        // 0..1, set to 1 by a footswitch press, decays
float tSec = 0;
uint16_t *work = nullptr;       // shared drawing buffer: allocated at start-up (a 60 KB static array would not leave WiFi enough static RAM)
bool allocWork() {
  if (!work) work = (uint16_t *)malloc(WORK_SZ * sizeof(uint16_t));
  return work != nullptr;
}

const float GR = 60, GG = 255, GB = 140;      // alien green
static inline uint16_t rgb(float r, float g, float b) {
  int R = r < 0 ? 0 : (r > 255 ? 255 : (int)r);
  int G = g < 0 ? 0 : (g > 255 ? 255 : (int)g);
  int B = b < 0 ? 0 : (b > 255 ? 255 : (int)b);
  return ((R & 0xF8) << 8) | ((G & 0xFC) << 3) | (B >> 3);
}
static inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

// Ordered dithering: the display only has 32 shades of red/blue and 64 of green, so dim gradients
// (like a fading beam) would otherwise fade in visible steps. A tiny pixel pattern hides the steps.
static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
static inline uint16_t rgbD(float r, float g, float b, int x, int y) {
  float d = (BAYER[y & 3][x & 3] + 0.5f) / 16.0f;
  int R = (int)(r * (31.0f / 255.0f) + d), G = (int)(g * (63.0f / 255.0f) + d), B = (int)(b * (31.0f / 255.0f) + d);
  if (R > 31) R = 31; if (G > 63) G = 63; if (B > 31) B = 31;
  if (R < 0) R = 0; if (G < 0) G = 0; if (B < 0) B = 0;
  return (R << 11) | (G << 5) | B;
}
int gColLo = 0, gColHi = 480;     // only columns in this window are redrawn by renderBeamRegion (speed-up while fading)

// ---------------------------------------------------------------- UFO sprite
// Colour of the saucer at design coordinates (u,v) (saucer centre = 0,0). Returns false = transparent.
// Approximate distance (in design px) from (u,v) to an ellipse edge: positive = outside.
static float ellipseDist(float u, float v, float rx, float ry) {
  float a = u / rx, c = v / ry;
  float q = sqrtf(a * a + c * c);
  if (q < 1e-4f) return -ry;
  float gx = u / (rx * rx), gy = v / (ry * ry);
  float g = sqrtf(gx * gx + gy * gy) / q;
  return (q - 1.0f) / g;
}

bool ufoColor(float u, float v, float &r, float &g, float &b) {
  float sd = ellipseDist(u, v - 7.0f, 72.0f, 15.0f);          // saucer body
  if (sd <= 1.2f) {
    if (sd >= -1.2f) { r = GR; g = GG; b = GB; } else { r = 10; g = 45; b = 28; }
    return true;
  }
  if (v <= 0) {
    float dd = ellipseDist(u, v + 13.0f, 26.0f, 21.0f);       // dome
    if (dd <= 1.2f) {
      if (dd >= -1.2f) { r = GR; g = GG; b = GB; } else { r = 20; g = 120; b = 70; }
      return true;
    }
  }
  return false;
}

bool bakeUfo(Sprite &s, float sc) {
  s.sc = sc;
  s.w = (int)(150 * sc) + 6;
  s.h = (int)(62 * sc) + 6;
  s.ox = s.w / 2;
  s.oy = (int)(38 * sc) + 3;
  s.px = (uint16_t *)malloc((size_t)s.w * s.h * sizeof(uint16_t));
  if (!s.px) return false;
  for (int y = 0; y < s.h; y++)
    for (int x = 0; x < s.w; x++) {
      float R = 0, G = 0, B = 0; int hit = 0;
      for (int sy = 0; sy < 2; sy++)
        for (int sx = 0; sx < 2; sx++) {                       // 2x2 supersampling = smooth edges
          float u = (x - s.ox + 0.25f + 0.5f * sx) / sc, v = (y - s.oy + 0.25f + 0.5f * sy) / sc;
          float r, g, b;
          if (ufoColor(u, v, r, g, b)) { R += r; G += g; B += b; hit++; }
        }
      uint16_t c = 0;
      if (hit) { c = rgb(R / 4, G / 4, B / 4); if (c == 0) c = 0x0020; }   // 0 means transparent
      s.px[y * s.w + x] = c;
    }
  return true;
}

// Copies the sprite into buf (which covers screen rect bx0,by0,bw,bh); (sx,sy) = sprite top-left on screen.
void blitSprite(const Sprite &s, int sx, int sy, uint16_t *buf, int bx0, int by0, int bw, int bh) {
  if (!s.px) return;
  for (int yy = 0; yy < s.h; yy++) {
    int Y = sy + yy - by0;
    if (Y < 0 || Y >= bh) continue;
    for (int xx = 0; xx < s.w; xx++) {
      int X = sx + xx - bx0;
      if (X < 0 || X >= bw) continue;
      uint16_t c = s.px[yy * s.w + xx];
      if (c) buf[Y * bw + X] = c;
    }
  }
}

void plotDisc(uint16_t *buf, int bx0, int by0, int bw, int bh, int cx, int cy, int r, uint16_t c) {
  for (int y = -r; y <= r; y++)
    for (int x = -r; x <= r; x++) {
      if (x * x + y * y > r * r) continue;
      int X = cx + x - bx0, Y = cy + y - by0;
      if (X >= 0 && X < bw && Y >= 0 && Y < bh) buf[Y * bw + X] = c;
    }
}

// The five blinking lights on the saucer rim.
void ufoLights(uint16_t *buf, int bx0, int by0, int bw, int bh, int cx, int cy, float sc) {
  static const int K[5] = {-52, -26, 0, 26, 52};
  int phase = (int)(tSec * 3) & 1;
  int r = (int)(4 * sc + 0.5f); if (r < 2) r = 2;
  for (int i = 0; i < 5; i++)
    plotDisc(buf, bx0, by0, bw, bh, cx + (int)(K[i] * sc), cy + (int)(7 * sc), r, ((i + phase) & 1) ? WHITE : rgb(GR, GG, GB));
}

Sprite ufoBig, ufoSmall;

// ---------------------------------------------------------------- tractor beam (boot + hover)

// Draws the beam (and optionally the logo) into the region RX,RY,RW,RH, 20 columns at a time.
void renderBeamRegion(int RX, int RY, int RW, int RH, float cx, const Beam &b, float visY, float t,
                      const float *starX, const float *starY, const float *starB, int nStars,
                      bool withLogo, float logoCx, float logoCy, float logoScale, float logoAlpha) {
  static float wRow[260], ampRow[260], invW[260];
  for (int r = 0; r < RH; r++) {
    float y = RY + r + 0.5f;
    if (y < b.y0 || y > b.yb || y > visY) { wRow[r] = 0; continue; }
    float p = (y - b.y0) / (b.yb - b.y0);
    wRow[r] = b.wTop + (b.wBot - b.wTop) * p;
    invW[r] = 1.0f / wRow[r];
    ampRow[r] = (0.55f + 0.45f * (1.0f - p * 0.6f)) * b.flare * (0.88f + 0.12f * sinf(y * 0.22f - t * 7.0f));
  }
  for (int x0 = RX; x0 < RX + RW; x0 += SWID) {
    if (x0 + SWID <= gColLo || x0 >= gColHi) continue;           // unchanged column, skip
    int w = (x0 + SWID <= RX + RW) ? SWID : (RX + RW - x0);
    int n = w * RH;
    for (int i = 0; i < n; i++) work[i] = 0;
    for (int i = 0; i < nStars; i++) {                                   // twinkling stars
      int sx = (int)starX[i], sy = (int)starY[i];
      if (sx >= x0 && sx < x0 + w && sy >= RY && sy < RY + RH) { int v = (int)starB[i]; work[(sy - RY) * w + (sx - x0)] = rgb(v, v, v); }
    }
    for (int r = 0; r < RH; r++) {
      if (wRow[r] <= 0) continue;
      for (int c = 0; c < w; c++) {
        float ax = fabsf(x0 + c + 0.5f - cx);
        if (ax >= wRow[r]) continue;
        float f = 1.0f - ax * invW[r];
        float v = f * (2.0f - f) * ampRow[r] * 0.75f;
        work[r * w + c] = rgbD(GR * v, GG * v, GB * v, x0 + c, RY + r);
      }
    }
    if (withLogo) {                                      // logo materialises and grows as it travels down the beam
      int stride = (LOGO_W + 7) / 8;
      float inv = 1.0f / logoScale;
      float k = 0.45f + 0.55f * logoAlpha;
      uint16_t lc = rgb((GR + (255 - GR) * logoAlpha) * k, GG * k, (GB + (255 - GB) * logoAlpha) * k);
      int shimmer = (int)(t * 40);
      for (int r = 0; r < RH; r++) {
        int Y = RY + r;
        if (logoAlpha < 0.8f && ((Y + shimmer) % 3) == 0) continue;     // scanline flicker while materialising
        int ly = (int)((Y + 0.5f - logoCy) * inv + LOGO_H * 0.5f);
        if (ly < 0 || ly >= LOGO_H) continue;
        for (int c = 0; c < w; c++) {
          int lx = (int)((x0 + c + 0.5f - logoCx) * inv + LOGO_W * 0.5f);
          if (lx < 0 || lx >= LOGO_W) continue;
          if ((pgm_read_byte(logo_bits + ly * stride + (lx >> 3)) >> (7 - (lx & 7))) & 1) work[r * w + c] = lc;
        }
      }
    }
    gfx->draw16bitRGBBitmap(x0, RY, work, w, RH);
  }
  vTaskDelay(1);                                           // lets core 0's idle task run (watchdog) during long animations
}

// ---------------------------------------------------------------- scene: BOOT
// Tells the LED code (main loop) which part of the boot we are in, and lets a button press skip the boot.
#define BOOT_STEP(stage, prog) do { ui.bootStage = (stage); ui.bootProg = (uint8_t)(prog); \
  if (ui.skipBoot) { ui.skipBoot = false; ui.bootStage = 0; return; } } while (0)

void playBoot() {
  BOOT_STEP(1, 0);
  gfx->fillScreen(BLACK);
  randomSeed(esp_random());
  for (int i = 0; i < 70; i++) {
    int v = random(50, 150);
    gfx->drawPixel(random(0, 480), random(0, 320), rgb(v, v, v));
  }
  const int cxEnd = 240, cy = 52;
  Sprite &u = ufoBig;
  int m = 8;                                       // black margin so the moving saucer leaves no trail
  int tw = u.w + 2 * m, th = u.h;
  // 1) saucer slides in from the left edge
  float t0 = millis() / 1000.0f;
  for (int frame = 0; frame < 32; frame++) {
    BOOT_STEP(1, frame * 255 / 31);
    float p = frame / 31.0f; p = p * p * (3 - 2 * p);
    int cx = (int)(u.w / 2 + m + 2 + (cxEnd - (u.w / 2 + m + 2)) * p);
    tSec = millis() / 1000.0f;
    int bx0 = cx - u.ox - m, by0 = cy - u.oy;
    for (int i = 0; i < tw * th; i++) work[i] = 0;
    blitSprite(u, cx - u.ox, by0, work, bx0, by0, tw, th);
    ufoLights(work, bx0, by0, tw, th, cx, cy, u.sc);
    gfx->draw16bitRGBBitmap(bx0, by0, work, tw, th);
    delay(15);
  }
  // 2) beam grows downward, then 3) logo scanned in from the left
  Beam b = {78, 300, 24, 120, 1.0f};
  const int RX = 40, RY = 78, RW = 400, RH = 234;
  for (int frame = 0; frame <= 22; frame++) {
    BOOT_STEP(2, frame * 255 / 22);
    float p = frame / 22.0f;
    tSec = millis() / 1000.0f;
    renderBeamRegion(RX, RY, RW, RH, cxEnd, b, b.y0 + (b.yb - b.y0) * p, tSec, nullptr, nullptr, nullptr, 0, false, 0, 0, 1, 1);
  }
  const float logoEndX = LOGO_X + LOGO_W * 0.5f, logoEndY = LOGO_Y + LOGO_H * 0.5f;
  for (int frame = 0; frame <= 44; frame++) {              // logo is beamed down out of the saucer
    BOOT_STEP(3, frame * 255 / 44);
    float t = frame / 44.0f, p = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    tSec = millis() / 1000.0f;
    renderBeamRegion(RX, RY, RW, RH, cxEnd, b, 1e9f, tSec, nullptr, nullptr, nullptr, 0, true,
                     cxEnd + (logoEndX - cxEnd) * p, 105 + (logoEndY - 105) * p, 0.12f + 0.88f * p, 0.35f + 0.65f * p);
    int bx0 = cxEnd - u.ox - m, by0 = cy - u.oy;
    for (int i = 0; i < tw * th; i++) work[i] = 0;
    blitSprite(u, cxEnd - u.ox, by0, work, bx0, by0, tw, th);
    ufoLights(work, bx0, by0, tw, th, cxEnd, cy, u.sc);
    gfx->draw16bitRGBBitmap(bx0, by0, work, tw, th);
  }
  for (int frame = 0; frame <= 14; frame++) {              // landing: beam flares, then dims
    BOOT_STEP(4, frame * 255 / 14);
    b.flare = 1.6f - 1.1f * (frame / 14.0f);
    tSec = millis() / 1000.0f;
    renderBeamRegion(RX, RY, RW, RH, cxEnd, b, 1e9f, tSec, nullptr, nullptr, nullptr, 0, true, logoEndX, logoEndY, 1.0f, 1.0f);
    int bx0 = cxEnd - u.ox - m, by0 = cy - u.oy;
    for (int i = 0; i < tw * th; i++) work[i] = 0;
    blitSprite(u, cxEnd - u.ox, by0, work, bx0, by0, tw, th);
    ufoLights(work, bx0, by0, tw, th, cxEnd, cy, u.sc);
    gfx->draw16bitRGBBitmap(bx0, by0, work, tw, th);
  }
  // 4) hold, with the saucer lights still blinking
  auto saucer = [&]() {
    int bx0 = cxEnd - u.ox - m, by0 = cy - u.oy;
    for (int i = 0; i < tw * th; i++) work[i] = 0;
    blitSprite(u, cxEnd - u.ox, by0, work, bx0, by0, tw, th);
    ufoLights(work, bx0, by0, tw, th, cxEnd, cy, u.sc);
    gfx->draw16bitRGBBitmap(bx0, by0, work, tw, th);
  };
  // 4) the beam behind the logo fades away, the logo stays (timed, so it is smooth whatever the frame rate)
  gColLo = 100; gColHi = 380;                              // only the beam's columns change while it fades
  const unsigned long FADE_MS = 1300;
  unsigned long f0 = millis();
  while (true) {
    unsigned long el = millis() - f0;
    if (el >= FADE_MS) break;
    BOOT_STEP(5, el * 255 / FADE_MS);
    float k = 1.0f - el / (float)FADE_MS;
    b.flare = 0.5f * k * k;                                // squared = looks like an even fade to the eye
    tSec = millis() / 1000.0f;
    renderBeamRegion(RX, RY, RW, RH, cxEnd, b, 1e9f, tSec, nullptr, nullptr, nullptr, 0, true, logoEndX, logoEndY, 1.0f, 1.0f);
    saucer();
  }
  b.flare = 0;
  renderBeamRegion(RX, RY, RW, RH, cxEnd, b, 1e9f, tSec, nullptr, nullptr, nullptr, 0, true, logoEndX, logoEndY, 1.0f, 1.0f);
  gColLo = 0; gColHi = 480;
  // 5) hold for a second, saucer lights still blinking, then the boot is over
  unsigned long end = millis() + 1000;
  while (millis() < end) { BOOT_STEP(6, 255 - (end - millis()) * 255 / 1000); tSec = millis() / 1000.0f; saucer(); delay(30); }
  ui.bootStage = 0;
  (void)t0;
}

// ---------------------------------------------------------------- scene: WARP
#define N_WARP 110
float wA[N_WARP], wR[N_WARP], wV[N_WARP];
float wx1[N_WARP], wy1[N_WARP], wx2[N_WARP], wy2[N_WARP], wBright[N_WARP];

void respawn(int i, bool anywhere) {
  wA[i] = random(0, 6283) / 1000.0f;
  wR[i] = anywhere ? random(4, 260) : random(4, 30);
  wV[i] = 0.6f + random(0, 70) / 100.0f;
}

void initWarp() {
  randomSeed(11);
  for (int i = 0; i < N_WARP; i++) respawn(i, true);
}

bool toastLive = false;                                  // a pedal-name toast is showing on the animation page
static void toastOverlay(int x0, int w);                 // draws it into one strip of the UFO scene

void renderWarp(float dt) {
  for (int i = 0; i < N_WARP; i++) {
    wR[i] += (wR[i] * (0.55f + 7.0f * energy) + 12.0f) * wV[i] * dt;
    if (wR[i] > 285) respawn(i, false);
    float len = 3 + wR[i] * (0.06f + 0.45f * energy);
    float tail = wR[i] - len; if (tail < 0) tail = 0;
    float ca = cosf(wA[i]), sa = sinf(wA[i]);
    wx1[i] = 240 + wR[i] * ca; wy1[i] = 160 + wR[i] * sa;
    wx2[i] = 240 + tail * ca;  wy2[i] = 160 + tail * sa;
    wBright[i] = 70 + wR[i] * 0.75f; if (wBright[i] > 255) wBright[i] = 255;
  }
  int bob = (int)(sinf(tSec * 2.0f) * 3);
  for (int x0 = 0; x0 < 480; x0 += SWID) {
    int w = SWID, n = w * 320;
    for (int i = 0; i < n; i++) work[i] = 0;
    for (int i = 0; i < N_WARP; i++) {
      float xa = wx1[i] < wx2[i] ? wx1[i] : wx2[i], xb = wx1[i] < wx2[i] ? wx2[i] : wx1[i];
      if (xb < x0 - 1 || xa > x0 + w) continue;
      float dx = wx1[i] - wx2[i], dy = wy1[i] - wy2[i];
      int steps = (int)fmaxf(fabsf(dx), fabsf(dy)) + 1;
      bool thick = wR[i] > 110;
      for (int k = 0; k <= steps; k++) {
        float f = (float)k / steps;                       // 0 = tail (dim) .. 1 = head (bright)
        int X = (int)(wx2[i] + dx * f), Y = (int)(wy2[i] + dy * f);
        float bb = wBright[i] * (0.25f + 0.75f * f);
        uint16_t c = rgb(bb * 0.55f, bb, bb * 0.8f);
        for (int t = 0; t <= (thick ? 1 : 0); t++) {
          int XX = X - x0 + t;
          if (XX >= 0 && XX < w && Y >= 0 && Y < 320) work[Y * w + XX] = c;
        }
      }
    }
    blitSprite(ufoSmall, 240 - ufoSmall.ox, 160 + bob - ufoSmall.oy, work, x0, 0, w, 320);
    if (toastLive) toastOverlay(x0, w);
    gfx->draw16bitRGBBitmap(x0, 0, work, w, 320);
  }
}


// ---------------------------------------------------------------- UI drawing
// The main sketch must define (before including this file): Config cfg, char Str[], UiState ui,
// the UI_* mode constants, the BC_* button colours, NUM_SW/NUM_CH/NUM_GROUPS and UNASSIGNED.

#define C565(r, g, b) ((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))
#define K_BG     0x0000
#define K_TXT    0xFFFF
// Menu colours follow the theme: the selected ON colour (DEFAULT), alien green (UFO), amber (TUBE AMP), ice teal (AURORA).
static inline void themeRGB(int &r, int &g, int &b) {
  switch (cfg.theme) {
    case THEME_DEFAULT: r = PAL_RGB[cfg.onColor][0]; g = PAL_RGB[cfg.onColor][1]; b = PAL_RGB[cfg.onColor][2]; break;
    case THEME_TUBE:    r = 255; g = 165; b = 50; break;
    case THEME_AURORA:  r = 110; g = 235; b = 225; break;
    default:            r = 60;  g = 255; b = 140; break;
  }
}
static inline uint16_t themeAcc() { int r, g, b; themeRGB(r, g, b); return C565(r, g, b); }
static inline uint16_t themeAccDk() {
  int r, g, b; themeRGB(r, g, b);
  return C565((int)(r * 0.17f), (int)(g * 0.17f), (int)(b * 0.17f));
}
static inline uint16_t themeDim()  { return cfg.theme == THEME_TUBE ? C565(140, 112, 84) : (cfg.theme == THEME_AURORA ? C565(105, 128, 150) : C565(110, 130, 120)); }
static inline uint16_t themeItem() { return cfg.theme == THEME_TUBE ? C565(225, 200, 165) : (cfg.theme == THEME_AURORA ? C565(200, 216, 232) : C565(190, 205, 198)); }
static inline uint16_t themeCell() { return cfg.theme == THEME_TUBE ? C565(32, 25, 18) : (cfg.theme == THEME_AURORA ? C565(18, 26, 38) : C565(22, 30, 27)); }
static inline uint16_t themeOff()  { return cfg.theme == THEME_TUBE ? C565(86, 72, 58) : (cfg.theme == THEME_AURORA ? C565(66, 78, 94) : C565(70, 80, 75)); }
#define K_ITEM   themeItem()
#define K_DIM    themeDim()
#define K_ACC    themeAcc()
#define K_ACCDK  themeAccDk()
#define K_CELL   themeCell()
#define K_AMBER  C565(255, 190, 40)
#define K_OFF    themeOff()         // greyed-out (not available) list rows
// Chip colours = the colours of the two under-screen button LEDs (index = BC_* value)
const uint16_t CHIP_COL[4]  = {0, C565(70, 150, 255), C565(40, 230, 90), C565(255, 60, 60)};
const uint16_t CHIP_DARK[4] = {0, C565(14, 30, 52),   C565(8, 46, 18),   C565(52, 12, 12)};

#define HEAD_H   52
#define BODY_Y   52
#define BODY_H   216
#define FOOT_Y   268
#define FOOT_H   52

int cvW = 480, cvH = 64;     // size of the band currently being composed in 'work'

void bandBegin(int w, int h, uint16_t bg) {
  cvW = w; cvH = h;
  int n = w * h;
  for (int i = 0; i < n; i++) work[i] = bg;
}
void bandEnd(int x, int y) { gfx->draw16bitRGBBitmap(x, y, work, cvW, cvH); }

void rectFill(int x, int y, int w, int h, uint16_t c) {
  for (int yy = y; yy < y + h; yy++) {
    if (yy < 0 || yy >= cvH) continue;
    for (int xx = x; xx < x + w; xx++) if (xx >= 0 && xx < cvW) work[yy * cvW + xx] = c;
  }
}

void roundFill(int x, int y, int w, int h, int r, uint16_t c) {
  for (int py = 0; py < h; py++) {
    int yy = y + py;
    if (yy < 0 || yy >= cvH) continue;
    for (int px = 0; px < w; px++) {
      int xx = x + px;
      if (xx < 0 || xx >= cvW) continue;
      int dx = px < w - 1 - px ? px : w - 1 - px;
      int dy = py < h - 1 - py ? py : h - 1 - py;
      if (dx < r && dy < r) {
        float ex = r - dx - 0.5f, ey = r - dy - 0.5f;
        if (ex * ex + ey * ey > (float)r * r) continue;
      }
      work[yy * cvW + xx] = c;
    }
  }
}

void blankBand(int y, int h) {            // black rectangle, split into pieces that fit 'work'
  while (h > 0) {
    int hh = h > 64 ? 64 : h;
    bandBegin(480, hh, K_BG);
    bandEnd(0, y);
    y += hh; h -= hh;
  }
}

static inline uint16_t mix565(uint16_t bg, uint16_t fg, uint8_t a) {     // a = 0..15
  int br = (bg >> 11) & 31, bgc = (bg >> 5) & 63, bb = bg & 31;
  int fr = (fg >> 11) & 31, fgc = (fg >> 5) & 63, fb = fg & 31;
  int r = br + ((fr - br) * a) / 15, g = bgc + ((fgc - bgc) * a) / 15, b = bb + ((fb - bb) * a) / 15;
  return (r << 11) | (g << 5) | b;
}

int textW(const TFont &f, const char *s) {
  int w = 0;
  for (; *s; s++) {
    uint8_t c = *s;
    if (c < f.first || c > f.last) continue;
    TGlyph g;
    memcpy_P(&g, f.g + (c - f.first), sizeof(g));
    w += g.adv;
  }
  return w;
}

// Draws text with its baseline at 'base' into the band being composed.
void textDraw(int x, int base, const char *s, const TFont &f, uint16_t fg) {
  for (; *s; s++) {
    uint8_t c = *s;
    if (c < f.first || c > f.last) continue;
    TGlyph g;
    memcpy_P(&g, f.g + (c - f.first), sizeof(g));
    for (int gy = 0; gy < g.h; gy++) {
      int yy = base + g.yo + gy;
      if (yy < 0 || yy >= cvH) continue;
      for (int gx = 0; gx < g.w; gx++) {
        int xx = x + g.xo + gx;
        if (xx < 0 || xx >= cvW) continue;
        uint32_t idx = g.off + (uint32_t)gy * g.w + gx;
        uint8_t b = pgm_read_byte(f.bits + (idx >> 1));
        uint8_t a = (idx & 1) ? (b & 15) : (b >> 4);
        if (a) work[yy * cvW + xx] = mix565(work[yy * cvW + xx], fg, a);
      }
    }
    x += g.adv;
  }
}
void textCenter(int cx, int base, const char *s, const TFont &f, uint16_t fg) { textDraw(cx - textW(f, s) / 2, base, s, f, fg); }
void textRight(int rx, int base, const char *s, const TFont &f, uint16_t fg) { textDraw(rx - textW(f, s), base, s, f, fg); }

// ---- header / footer
void drawHeader(const char *title, const char *hint = nullptr) {
  bandBegin(480, HEAD_H, K_BG);
  textDraw(20, 46, title, F_LG, K_ACC);
  if (hint) textRight(468, 40, hint, F_SM, K_DIM);
  rectFill(0, HEAD_H - 2, 480, 2, K_ACCDK);
  bandEnd(0, 0);
}

void drawFooter(const char *mid1 = "Both buttons", const char *mid2 = "to exit") {   // two chips, coloured like the button LEDs under them
  bandBegin(480, FOOT_H, K_BG);
  if (mid1) textCenter(240, mid2 ? 22 : 32, mid1, F_SM, K_DIM);
  if (mid2) textCenter(240, 46, mid2, F_SM, K_DIM);
  for (int i = 0; i < 2; i++) {
    const char *l = ui.lbl[i];
    uint8_t c = ui.col[i];
    if (!l || c == BC_NONE) continue;
    bool en = ui.en[i];
    int w = textW(F_MD, l) + 44, x = (i == 0) ? 16 : 480 - 16 - w;
    roundFill(x, 5, w, 42, 8, en ? CHIP_COL[c] : CHIP_DARK[c]);
    textCenter(x + w / 2, 5 + (42 + F_MD.capH) / 2, l, F_MD, en ? K_BG : K_DIM);
  }
  bandEnd(0, FOOT_Y);
}

// ---- list screens
void drawList(const char *title, int n, char (*txt)[28], char (*val)[24], int cur, const uint16_t *swatch = nullptr, const char *hint = nullptr, const bool *dis = nullptr) {
  drawHeader(title, hint);
  const int MAXVIS = 7;                                           // longer lists scroll: a window of 7 rows follows the cursor
  int vis = n > MAXVIS ? MAXVIS : n;
  int off = cur >= vis ? cur - vis + 1 : 0;
  int rowH = BODY_H / vis; if (rowH > 46) rowH = 46;
  const TFont &f = (rowH >= 40) ? F_MD : F_SM;
  for (int r = 0; r < vis; r++) {
    int i = r + off;
    bool sel = (i == cur);
    bool off_ = dis && dis[i];                                    // greyed out = not available right now
    bandBegin(480, rowH, sel ? (off_ ? C565(30, 35, 33) : K_ACCDK) : K_BG);
    if (sel) rectFill(0, 0, 6, rowH, off_ ? K_OFF : K_ACC);
    int base = (rowH + f.capH) / 2;
    textDraw(26, base, txt[i], f, off_ ? K_OFF : (sel ? K_TXT : K_ITEM));
    int vr = (n > vis) ? 446 : 456;
    if (swatch && swatch[i]) {                                   // colour swatch at the right edge
      roundFill(vr - 26, 5, 26, rowH - 10, 4, swatch[i]);
      vr -= 36;
    }
    const TFont &vf = (rowH >= 40) ? F_SM : f;                  // values are a size smaller on the big-row menus
    if (val[i][0]) textRight(vr, (rowH + vf.capH) / 2, val[i], vf, off_ ? K_OFF : (sel ? K_ACC : K_DIM));
    if (n > vis) {                                               // scroll bar
      int y0 = r * rowH, t0 = BODY_H * off / n, t1 = BODY_H * (off + vis) / n;
      rectFill(472, 0, 4, rowH, C565(25, 32, 29));
      int a0 = t0 > y0 ? t0 - y0 : 0, a1 = t1 < y0 + rowH ? t1 - y0 : rowH;
      if (a1 > a0) rectFill(472, a0, 4, a1 - a0, K_DIM);
    }
    bandEnd(0, BODY_Y + r * rowH);
  }
  if (vis * rowH < BODY_H) blankBand(BODY_Y + vis * rowH, BODY_H - vis * rowH);
  drawFooter();
}

void listMenu() {
  static char t[6][28], v[6][24];
  const char *names[6] = {"ASSIGN SWITCH", "UNASSIGN SWITCH", "CHANNEL COLORS", "EXCLUSION GROUPS", "SETTINGS", "EXIT"};
  for (int i = 0; i < 6; i++) { strcpy(t[i], names[i]); v[i][0] = 0; }
  static bool dis[6];
  memset(dis, 0, sizeof(dis));
  if (cfg.mode == MODE_ONE_TO_ONE) {                                   // assigning needs custom mode: grey those rows out
    dis[0] = dis[1] = true;
    strcpy(v[0], "CUSTOM MODE"); strcpy(v[1], "CUSTOM MODE");
  }
  drawList("MENU", 6, t, v, ui.cursor, nullptr, "v" FW_VERSION, dis);
}

void listGroups() {
  static char t[7][28], v[7][24];
  for (int g = 0; g < NUM_GROUPS; g++) {
    if (grpName[g][0]) strcpy(t[g], grpName[g]); else snprintf(t[g], 28, "GROUP %d", g + 1);   // its name from the web page, if it has one
    char tmp[64] = ""; int cnt = 0;
    for (int c = 0; c < NUM_CH; c++)
      if (cfg.groups[g] & (1UL << c)) { char one[6]; snprintf(one, 6, "%s%d", cnt ? " " : "", c + 1); strncat(tmp, one, sizeof(tmp) - strlen(tmp) - 1); cnt++; }
    if (!cnt) strcpy(v[g], "EMPTY");
    else if (strlen(tmp) < 24 && textW(F_SM, tmp) <= 240) strcpy(v[g], tmp);
    else snprintf(v[g], 24, "%d CHANNELS", cnt);
  }
  strcpy(t[6], "BACK"); v[6][0] = 0;
  drawList("EXCLUSION GROUPS", 7, t, v, ui.cursor);
}

void listSettings() {
  static char t[12][28], v[12][24];
  static uint16_t sw[12];
  memset(sw, 0, sizeof(sw));
  strcpy(t[0], "FOOTSWITCH MODE"); strcpy(v[0], cfg.mode == MODE_ONE_TO_ONE ? "1 TO 1" : "CUSTOM");
  strcpy(t[1], "BRIGHTNESS");      snprintf(v[1], 24, "%d", brightLevel(cfg.brightness));
  strcpy(t[2], "ON COLOR");        strcpy(v[2], PAL_NAME[cfg.onColor]);
  sw[2] = C565(PAL_RGB[cfg.onColor][0], PAL_RGB[cfg.onColor][1], PAL_RGB[cfg.onColor][2]);
  strcpy(t[3], "IDLE COLOR");      strcpy(v[3], PAL_NAME[cfg.idleColor]);
  sw[3] = C565(PAL_RGB[cfg.idleColor][0], PAL_RGB[cfg.idleColor][1], PAL_RGB[cfg.idleColor][2]);
  strcpy(t[4], "LED COLORS");      strcpy(v[4], colMode ? "PER CHANNEL" : "UNIFORM");
  strcpy(t[5], "IDLE GLOW");       strcpy(v[5], IDLE_NAME[cfg.idleGlow]);
  strcpy(t[6], "MIDI CHANNEL");    if (cfg.midiCh) snprintf(v[6], 24, "%d", cfg.midiCh); else strcpy(v[6], "ANY");
  strcpy(t[7], "THEME");           strcpy(v[7], THEME_NAME[cfg.theme]);
  strcpy(t[8], "WIFI MODE");       strcpy(v[8], "START");
  strcpy(t[9], "CHECK FOR UPDATES"); strcpy(v[9], fwChanSel == 1 ? "DEV" : "STABLE");
  strcpy(t[10], "FACTORY RESET");  v[10][0] = 0;
  strcpy(t[11], "BACK");           v[11][0] = 0;
  drawList("SETTINGS", 12, t, v, ui.cursor, sw);
}

// ---- assign / unassign
void drawArrow(int x, int cy, uint16_t c) {            // right-pointing arrow, 80 px wide
  rectFill(x, cy - 4, 56, 8, c);
  for (int i = 0; i < 26; i++) rectFill(x + 52 + i, cy - (26 - i), 1, (26 - i) * 2 + 1, c);
}

void drawAssign() {
  bool un = ui.unassign;
  drawHeader(un ? "UNASSIGN SWITCH" : "ASSIGN SWITCH");
  if (ui.step == 0) {
    bandBegin(480, 64, K_BG);                                   // "SAVED" toast
    if (ui.toast) textCenter(240, 48, "SAVED", F_LG, K_ACC);
    bandEnd(0, BODY_Y);
    bandBegin(480, 64, K_BG);
    textCenter(240, 54, "PRESS A FOOTSWITCH", F_LG, K_TXT);
    bandEnd(0, BODY_Y + 64);
    bandBegin(480, 64, K_BG);
    textCenter(240, 40, un ? "TO UNASSIGN" : "TO ASSIGN", F_MD, K_ACC);
    bandEnd(0, BODY_Y + 128);
    blankBand(BODY_Y + 192, BODY_H - 192);
    drawFooter();
    return;
  }
  int sw = ui.selSw, ch = ui.selCh;
  char num[8];
  // left column: the footswitch
  bandBegin(180, 164, K_BG);
  textCenter(90, 22, "FOOTSWITCH", F_SM, K_DIM);
  snprintf(num, 8, "%d", sw + 1);
  textCenter(90, 152, num, F_XL, K_TXT);
  bandEnd(0, BODY_Y);
  // middle: arrow
  bandBegin(120, 164, K_BG);
  drawArrow(20, 96, (un || ch >= 0) ? K_ACC : K_DIM);
  bandEnd(180, BODY_Y);
  // right column: the channel
  bandBegin(180, 164, K_BG);
  textCenter(90, 20, "CHANNEL", F_SM, K_DIM);
  if (un) {
    textCenter(90, 118, "NONE", F_LG, K_ACC);
  } else if (ch >= 0) {
    snprintf(num, 8, "%d", ch + 1);
    bool nm = chName[ch][0] != 0;
    textCenter(90, nm ? 138 : 152, num, F_XL, K_ACC);
    if (nm) {                                                   // pedal name under the number
      char s[NAME_LEN + 1]; strcpy(s, chName[ch]);
      for (int l = (int)strlen(s); l > 1 && textW(F_XS, s) > 176; l--) s[l - 1] = 0;
      textCenter(90, 160, s, F_XS, K_ITEM);
    }
  } else {
    textCenter(90, 152, "?", F_XL, K_DIM);
  }
  bandEnd(300, BODY_Y);
  // info lines
  bandBegin(480, 52, K_BG);
  char cur[40];
  if (cfg.swToCh[sw] < NUM_CH) {
    uint8_t cc = cfg.swToCh[sw];
    if (chName[cc][0]) snprintf(cur, 40, "Currently on channel %d - %s", cc + 1, chName[cc]);
    else snprintf(cur, 40, "Currently on channel %d", cc + 1);
  } else snprintf(cur, 40, "Currently unassigned");
  textCenter(240, 22, cur, F_SM, K_DIM);
  if (un) {
    textCenter(240, 46, "This footswitch will do nothing", F_SM, K_ITEM);
  } else if (ch < 0) {
    textCenter(240, 46, "Now press the footswitch for the channel", F_SM, K_ACC);
  } else {
    int other = -1;
    for (int i = 0; i < NUM_SW; i++) if (i != sw && cfg.swToCh[i] == ch) { other = i; break; }
    if (other >= 0) {
      char w[48]; snprintf(w, 48, "Channel %d is also used by footswitch %d", ch + 1, other + 1);
      textCenter(240, 46, w, F_SM, K_AMBER);
    }
  }
  bandEnd(0, BODY_Y + 164);
  drawFooter();
}

// ---- channel colours: press a footswitch, then step through the colours
void drawColorScreen() {
  drawHeader("CHANNEL COLORS");
  if (ui.step == 0) {
    bandBegin(480, 64, K_BG);
    if (ui.toast) textCenter(240, 48, "SAVED", F_LG, K_ACC);
    bandEnd(0, BODY_Y);
    bandBegin(480, 64, K_BG);
    textCenter(240, 54, "PRESS A FOOTSWITCH", F_LG, K_TXT);
    bandEnd(0, BODY_Y + 64);
    bandBegin(480, 64, K_BG);
    textCenter(240, 40, colMode ? "TO SET ITS COLOR" : "TO SET ITS COLOR (TURNS ON PER CHANNEL)", colMode ? F_MD : F_XS, K_ACC);
    bandEnd(0, BODY_Y + 128);
    blankBand(BODY_Y + 192, BODY_H - 192);
    drawFooter();
    return;
  }
  int ch = ui.selCh;
  uint8_t pc = ui.pend < N_PAL ? ui.pend : cfg.onColor;
  uint16_t sc = C565(PAL_RGB[pc][0], PAL_RGB[pc][1], PAL_RGB[pc][2]);
  char num[8]; snprintf(num, 8, "%d", ch + 1);
  bandBegin(180, 164, K_BG);
  textCenter(90, 20, "CHANNEL", F_SM, K_DIM);
  bool nm = chName[ch][0] != 0;
  textCenter(90, nm ? 138 : 152, num, F_XL, K_TXT);
  if (nm) {
    char s[NAME_LEN + 1]; strcpy(s, chName[ch]);
    for (int l = (int)strlen(s); l > 1 && textW(F_XS, s) > 176; l--) s[l - 1] = 0;
    textCenter(90, 160, s, F_XS, K_ITEM);
  }
  bandEnd(0, BODY_Y);
  bandBegin(300, 100, K_BG);
  roundFill(20, 12, 260, 80, 10, sc);
  bandEnd(180, BODY_Y);
  bandBegin(300, 64, K_BG);
  textCenter(150, 40, ui.pend < N_PAL ? PAL_NAME[ui.pend] : "DEFAULT", F_LG, K_ACC);
  bandEnd(180, BODY_Y + 100);
  bandBegin(480, 52, K_BG);
  textCenter(240, 22, ui.pend < N_PAL ? "Footswitch LED shows this color" : "Default = the ON color from SETTINGS", F_SM, K_DIM);
  textCenter(240, 46, "Press another footswitch to pick a different channel", F_XS, K_ITEM);
  bandEnd(0, BODY_Y + 164);
  drawFooter();
}

// ---- factory reset: asks before erasing
void drawResetScreen() {
  drawHeader("FACTORY RESET");
  bandBegin(480, 64, K_BG); textCenter(240, 52, "ERASE EVERYTHING?", F_LG, K_AMBER); bandEnd(0, BODY_Y);
  bandBegin(480, 64, K_BG);
  textCenter(240, 26, "Names, colors, assignments, groups", F_SM, K_ITEM);
  textCenter(240, 54, "and settings go back to defaults", F_SM, K_ITEM);
  bandEnd(0, BODY_Y + 64);
  bandBegin(480, 64, K_BG); textCenter(240, 30, "Your WiFi network is kept", F_SM, K_DIM); bandEnd(0, BODY_Y + 128);
  blankBand(BODY_Y + 192, BODY_H - 192);
  drawFooter();
}

// ---- exclusion group editor: the 24 channels as a number + pedal name grid; members of the group are highlighted
static void drawNameGrid(uint32_t mask, int y0, int RH);
void drawGroupEdit() {
  char title[16];
  if (grpName[ui.group][0]) strcpy(title, grpName[ui.group]); else snprintf(title, 16, "GROUP %d", ui.group + 1);
  drawHeader(title, "Press footswitches");
  drawNameGrid(ui.mask, BODY_Y, 27);
  drawFooter();
}

// ---- WIFI MODE (network setup, then the web page: names, settings, firmware)
static void upRow(int r, const char *label, const char *val, const TFont &vf, uint16_t vc, uint16_t lc = K_DIM) {
  bandBegin(480, 54, K_BG);
  if (label && label[0]) textDraw(20, 20, label, F_SM, lc);
  if (val && val[0]) textDraw(20, label && label[0] ? 52 : (54 + vf.capH) / 2, val, vf, vc);
  bandEnd(0, BODY_Y + r * 54);
}

void drawUpdate() {
  drawHeader("WIFI MODE", "v" FW_VERSION);
  char buf[48];
  switch (upUi.state) {
    case UP_SETUP: {
      for (int r = 0; r < 3; r++) {                              // three taller rows: label on top, value below
        const char *lab, *val; uint16_t vc = K_ACC, lc = K_ITEM;
        if (r == 0)      { lab = "1. JOIN THIS WIFI (PASSWORD: pedalboard)"; val = "Pedalboard-Setup"; }
        else if (r == 1) { lab = "2. THEN OPEN THIS IN A BROWSER"; val = upUi.ip[0] ? upUi.ip : "192.168.4.1"; }
        else             { lab = upUi.msg[0] ? upUi.msg : "3. PICK YOUR NETWORK, TYPE ITS PASSWORD"; val = nullptr; lc = upUi.msg[0] ? K_AMBER : K_DIM; }
        bandBegin(480, 64, K_BG);
        textDraw(20, r == 2 ? 40 : 22, lab, F_SM, lc);
        if (val) textDraw(20, 60, val, F_MD, vc);
        bandEnd(0, BODY_Y + r * 64);
      }
      blankBand(BODY_Y + 192, 24);
      break;
    }
    case UP_JOINING:
      upRow(0, nullptr, "JOINING", F_LG, K_ACC);
      upRow(1, "NETWORK", upUi.ssid, F_MD, K_TXT);
      upRow(2, upUi.msg[0] ? upUi.msg : "PLEASE WAIT...", nullptr, F_SM, K_DIM, upUi.msg[0] ? K_AMBER : K_DIM);
      upRow(3, nullptr, nullptr, F_SM, K_DIM);
      break;
    case UP_READY:
      upRow(0, nullptr, "READY", F_LG, K_ACC);
      upRow(1, "OPEN THIS ADDRESS IN A BROWSER", nullptr, F_SM, K_DIM);
      upRow(2, nullptr, upUi.ip, F_LG, K_TXT);
      snprintf(buf, sizeof(buf), "pedalboard.local   -   %s", upUi.ssid);
      upRow(3, buf, nullptr, F_SM, K_DIM);
      break;
    case UP_UPLOADING: {
      uint32_t kb = upUi.kb, tot = upUi.totalKb;
      int pct = tot ? (int)((uint64_t)kb * 100 / tot) : 0;
      if (pct > 100) pct = 100;
      const char *verb = upUi.dl ? "DOWNLOADING" : "UPLOADING";
      if (tot) snprintf(buf, sizeof(buf), "%s  %d%%", verb, pct); else snprintf(buf, sizeof(buf), "%s", verb);
      upRow(0, nullptr, buf, F_LG, K_ACC);
      bandBegin(480, 54, K_BG);                                 // progress bar (only when the total is known) and the KB count
      if (tot) {
        roundFill(20, 8, 440, 16, 6, K_CELL);
        int w = (int)((uint64_t)440 * (kb > tot ? tot : kb) / tot);
        if (w > 0) roundFill(20, 8, w < 12 ? 12 : w, 16, 6, K_ACC);
        snprintf(buf, sizeof(buf), "%lu OF %lu KB", (unsigned long)kb, (unsigned long)tot);
      } else snprintf(buf, sizeof(buf), "%lu KB", (unsigned long)kb);
      textDraw(20, 48, buf, F_SM, K_TXT);
      bandEnd(0, BODY_Y + 54);
      upRow(2, nullptr, nullptr, F_SM, K_DIM);
      upRow(3, "DO NOT POWER OFF", nullptr, F_SM, K_AMBER, K_AMBER);
      break;
    }
    default:                                                    // UP_DONE
      upRow(0, nullptr, "UPDATED", F_LG, K_ACC);
      upRow(1, "RESTARTING...", nullptr, F_SM, K_DIM);
      upRow(2, nullptr, nullptr, F_SM, K_DIM);
      upRow(3, nullptr, nullptr, F_SM, K_DIM);
      break;
  }
  drawFooter("Hold to forget", "Both to exit");
}

// ---- CHECK FOR UPDATES (join WiFi, ask GitHub, show current -> new, hold both buttons to install)
static void fwBar(int r, int pct, const char *txt) {            // a progress bar row with a caption under it
  bandBegin(480, 54, K_BG);
  roundFill(20, 8, 440, 16, 6, K_CELL);
  int w = (int)((long)440 * pct / 100);
  if (w > 0) roundFill(20, 8, w < 12 ? 12 : w, 16, 6, K_ACC);
  if (txt && txt[0]) textDraw(20, 48, txt, F_SM, K_TXT);
  bandEnd(0, BODY_Y + r * 54);
}

// Only the rows whose content changed are redrawn (a progress bar or the hold bar changes many times a second; repainting the whole screen each time flickers).
static uint32_t fwKey[6];
static void fwDrawReset() { for (int i = 0; i < 6; i++) fwKey[i] = 0; }
static uint32_t fwMix(uint32_t h, const void *p, size_t n) { const uint8_t *b = (const uint8_t *)p; for (size_t k = 0; k < n; k++) { h ^= b[k]; h *= 16777619u; } return h; }
static uint32_t fwMixS(uint32_t h, const char *t) { return t ? fwMix(h, t, strlen(t) + 1) : fwMix(h, "", 1); }
static bool fwSame(int slot, uint32_t h) { if (!h) h = 1; if (fwKey[slot] == h) return true; fwKey[slot] = h; return false; }
static void fwRow(int r, const char *label, const char *val, const TFont &vf, uint16_t vc, uint16_t lc = K_DIM) {
  uint32_t h = fwMixS(fwMixS(2166136261u, label), val);
  h = fwMix(h, &vf, sizeof(&vf)); h = fwMix(h, &vc, sizeof(vc)); h = fwMix(h, &lc, sizeof(lc));
  if (!fwSame(r, h)) upRow(r, label, val, vf, vc, lc);
}
static void fwBarC(int r, int pct, const char *txt) {
  uint32_t h = fwMix(fwMixS(777u, txt), &pct, sizeof(pct));
  if (!fwSame(r, h)) fwBar(r, pct, txt);
}
static void fwHead() { if (!fwSame(4, 4242u)) drawHeader("UPDATES", "v" FW_VERSION); }
static void fwFoot() { uint8_t st = fwUi.state, kd = fwUi.kind; uint32_t h = fwMix(fwMix(99u, &st, 1), &kd, 1); if (!fwSame(5, h)) drawFooter(nullptr, nullptr); }

void drawFw() {
  fwHead();
  char buf[64], ver[40];
  const char *chn = fwUi.chan == 1 ? "DEV" : "STABLE";
  switch (fwUi.state) {
    case FW_JOIN:
      fwRow(0, nullptr, "CONNECTING", F_LG, K_ACC);
      fwRow(1, "NETWORK", fwUi.ssid, F_MD, K_TXT);
      fwRow(2, fwUi.msg[0] ? fwUi.msg : "PLEASE WAIT...", nullptr, F_SM, K_DIM, fwUi.msg[0] ? K_AMBER : K_DIM);
      fwRow(3, nullptr, nullptr, F_SM, K_DIM);
      fwFoot();
      break;
    case FW_CHECK:
      fwRow(0, nullptr, "CHECKING GITHUB", F_LG, K_ACC);
      fwRow(1, "CHANNEL", chn, F_MD, K_TXT);
      snprintf(ver, sizeof(ver), "v%s", fwUi.cur);
      fwRow(2, "RUNNING", ver, F_MD, K_TXT);
      fwRow(3, "PLEASE WAIT...", nullptr, F_SM, K_DIM);
      fwFoot();
      break;
    case FW_SAME:
      fwRow(0, nullptr, "UP TO DATE", F_LG, K_ACC);
      snprintf(ver, sizeof(ver), "v%s", fwUi.cur);
      fwRow(1, "RUNNING", ver, F_MD, K_TXT);
      fwRow(2, "CHANNEL", chn, F_MD, K_TXT);
      fwRow(3, nullptr, nullptr, F_SM, K_DIM);
      drawFooter("Nothing newer", "on GitHub");
      break;
    case FW_AVAIL: {
      const char *head = fwUi.kind == GK_UPDATE ? "UPDATE AVAILABLE" : (fwUi.kind == GK_DOWNGRADE ? "OLDER VERSION" : "OTHER VERSION");
      fwRow(0, nullptr, head, F_LG, fwUi.kind == GK_UPDATE ? K_ACC : K_AMBER);
      snprintf(ver, sizeof(ver), "v%s", fwUi.cur);
      fwRow(1, "CURRENT", ver, F_MD, K_TXT);
      snprintf(ver, sizeof(ver), "v%s", fwUi.nw);
      fwRow(2, "ON GITHUB", ver, F_MD, K_ACC);
      snprintf(buf, sizeof(buf), "CHANNEL: %s", chn);
      fwRow(3, buf, nullptr, F_SM, K_DIM);
      fwFoot();
      break;
    }
    case FW_CONFIRM:
      fwRow(0, nullptr, "HOLD BOTH BUTTONS", F_LG, K_AMBER);
      snprintf(buf, sizeof(buf), "FOR 3 SECONDS TO INSTALL v%s", fwUi.nw);
      fwRow(1, buf, nullptr, F_SM, K_ITEM, K_ITEM);
      fwBarC(2, fwUi.hold, nullptr);
      fwRow(3, "ANY SINGLE PRESS CANCELS", nullptr, F_SM, K_DIM);
      fwFoot();
      break;
    case FW_DOWNLOAD: {
      uint32_t kb = fwUi.kb, tot = fwUi.totalKb;
      int pct = tot ? (int)((uint64_t)kb * 100 / tot) : 0;
      if (pct > 100) pct = 100;
      snprintf(buf, sizeof(buf), "DOWNLOADING  %d%%", pct);
      fwRow(0, nullptr, buf, F_LG, K_ACC);
      snprintf(buf, sizeof(buf), "%lu OF %lu KB", (unsigned long)kb, (unsigned long)tot);
      fwBarC(1, pct, buf);
      fwRow(2, nullptr, nullptr, F_SM, K_DIM);
      fwRow(3, "DO NOT POWER OFF", nullptr, F_SM, K_AMBER, K_AMBER);
      fwFoot();
      break;
    }
    case FW_DONE:
      fwRow(0, nullptr, "UPDATED", F_LG, K_ACC);
      fwRow(1, "RESTARTING...", nullptr, F_SM, K_DIM);
      fwRow(2, nullptr, nullptr, F_SM, K_DIM);
      fwRow(3, nullptr, nullptr, F_SM, K_DIM);
      fwFoot();
      break;
    default:                                                    // FW_ERR
      fwRow(0, nullptr, "COULDN'T UPDATE", F_LG, K_AMBER);
      fwRow(1, fwUi.msg, nullptr, F_SM, K_ITEM, K_ITEM);
      if (fwUi.detail[0]) {
        fwRow(2, fwUi.detail, nullptr, F_SM, K_DIM);
        if (fwUi.heapKb) { snprintf(buf, sizeof(buf), "MEMORY FREE %u KB, LARGEST BLOCK %u KB", (unsigned)fwUi.heapKb, (unsigned)fwUi.blockKb); fwRow(3, buf, nullptr, F_SM, K_DIM); }
        else fwRow(3, "NOTHING WAS CHANGED", nullptr, F_SM, K_DIM);
      }
      else                { fwRow(2, "NOTHING WAS CHANGED", nullptr, F_SM, K_DIM); fwRow(3, nullptr, nullptr, F_SM, K_DIM); }
      fwFoot();
      break;
  }
}

void drawScreen(uint8_t m) {
  switch (m) {
    case UI_MENU:       listMenu(); break;
    case UI_ASSIGN:     drawAssign(); break;
    case UI_GROUPS:     listGroups(); break;
    case UI_GROUP_EDIT: drawGroupEdit(); break;
    case UI_SETTINGS:   listSettings(); break;
    case UI_UPDATE:     drawUpdate(); break;
    case UI_FW:         drawFw(); break;
    case UI_COLOR:      drawColorScreen(); break;
    case UI_RESET:      drawResetScreen(); break;
  }
}


// ---------------------------------------------------------------- DEFAULT theme: run screen + intro
static inline uint16_t onScaled(float k) { return rgb(PAL_RGB[cfg.onColor][0] * k, PAL_RGB[cfg.onColor][1] * k, PAL_RGB[cfg.onColor][2] * k); }

// Intro: a line draws out from the middle, the logo is wiped in, the tagline fades up, hold, fade to black.
#define INTRO_LINE_Y 206
static void introLogo(float edge, float lvl) {
  bandBegin(LOGO_W, LOGO_H, BLACK);
  const int stride = (LOGO_W + 7) / 8;
  for (int y = 0; y < LOGO_H; y++)
    for (int x = 0; x < LOGO_W; x++) {
      if (!((pgm_read_byte(logo_bits + y * stride + (x >> 3)) >> (7 - (x & 7))) & 1)) continue;
      float f = clamp01((edge - x) / 40.0f), a = f * lvl;            // the wipe's leading edge glows in the ON colour, then turns white
      if (a > 0) work[y * LOGO_W + x] = rgb((PAL_RGB[cfg.onColor][0] + (255 - PAL_RGB[cfg.onColor][0]) * f) * lvl,
                                            (PAL_RGB[cfg.onColor][1] + (255 - PAL_RGB[cfg.onColor][1]) * f) * lvl,
                                            (PAL_RGB[cfg.onColor][2] + (255 - PAL_RGB[cfg.onColor][2]) * f) * lvl);
    }
  bandEnd(LOGO_X, LOGO_Y);
}
static void introLine(float len, float lvl) {
  bandBegin(480, 4, BLACK);
  int half = (int)(len / 2);
  rectFill(240 - half, 1, half * 2, 2, onScaled(lvl));
  bandEnd(0, INTRO_LINE_Y);
}
static void introText(float lvl) {
  bandBegin(480, 34, BLACK);
  textCenter(240, 26, "FOOTSWITCH CONTROLLER", F_SM, onScaled(lvl));
  bandEnd(0, 226);
  bandBegin(480, 34, BLACK);
  textCenter(240, 26, "v" FW_VERSION, F_SM, onScaled(0.55f * lvl));
  bandEnd(0, 266);
}

void playBootDefault() {
  gfx->fillScreen(BLACK);
  auto step = [&](uint8_t stage, uint32_t ms, const std::function<void(float)> &draw) -> bool {          // true = skipped
    unsigned long s0 = millis();
    for (;;) {
      unsigned long el = millis() - s0;
      bool last = el >= ms;
      if (last) el = ms;
      ui.bootStage = stage; ui.bootProg = (uint8_t)(el * 255 / ms);
      if (ui.skipBoot) { ui.skipBoot = false; ui.bootStage = 0; return true; }
      draw(el / (float)ms);
      vTaskDelay(1);
      if (last) return false;
    }
  };
  auto ease = [](float p) { return p * p * (3 - 2 * p); };
  const float LW = (float)LOGO_W;
  if (step(1, 800, [&](float p) { introLine(LW * ease(p), 1.0f); })) return;
  if (step(2, 1400, [&](float p) { introLogo(-40 + (LW + 80) * ease(p), 1.0f); })) return;
  if (step(3, 800, [&](float p) { introText(p); })) return;
  if (step(4, 900, [&](float) { })) return;
  if (step(5, 900, [&](float p) {
        float k = 1.0f - p; k = k * k;
        introLine(LW, k); introLogo(LW + 80, k); introText(k); })) return;
  if (step(6, 300, [&](float) { })) return;
  ui.bootStage = 0;
}

// ---------------------------------------------------------------- page dots (which run-screen page is showing)
void pageDots(uint16_t *buf, int bx0, int by0, int bw, int bh) {
  const int gap = 18, y = 306;
  int x = 240 - (N_PAGES - 1) * gap / 2;
  for (int i = 0; i < N_PAGES; i++)
    plotDisc(buf, bx0, by0, bw, bh, x + i * gap, y, i == ui.page ? 4 : 3, i == ui.page ? K_ACC : C565(55, 65, 60));
}
void dotsBand() {                                        // bottom strip of the info pages (which page you are on)
  bandBegin(480, 24, K_BG);
  pageDots(work, 0, 296, 480, 24);
  bandEnd(0, 296);
}

// ---------------------------------------------------------------- scene: WAVES (DEFAULT theme animation)
// Three calm drifting waves in your ON colour. A footswitch press sends a ripple out from where that switch sits.
#define WAVE_Y0  60
#define WAVE_H   200
#define WAVE_STRIP 16
#define N_WAVES  3
struct Pulse { float x0, t0; bool active; };
Pulse pulses[6];
float yw[N_WAVES][480];
float disp[480];
float wavePhase[N_WAVES];

void initWave() { for (int i = 0; i < 6; i++) pulses[i].active = false; energy = 0; wavePhase[0] = wavePhase[1] = wavePhase[2] = 0; }

void addShock(float x0, float now) {
  int slot = 0; float oldest = 1e9f;
  for (int i = 0; i < 6; i++) {
    if (!pulses[i].active) { slot = i; break; }
    if (pulses[i].t0 < oldest) { oldest = pulses[i].t0; slot = i; }
  }
  pulses[slot] = { x0, now, true };
  energy = 1.0f;
}

void computeWaves(float t, float dt) {
  static const float amp[N_WAVES] = {64, 44, 28};
  static const float ph0[N_WAVES] = {0.0f, 1.2f, 2.4f};
  energy *= expf(-dt / 0.9f);
  if (energy < 0.002f) energy = 0;
  for (int x = 0; x < 480; x++) disp[x] = 0;
  for (int p = 0; p < 6; p++) {
    if (!pulses[p].active) continue;
    float age = t - pulses[p].t0, front = age * 520.0f, e = expf(-age / 0.7f);
    for (int x = 0; x < 480; x++) {
      float u = fabsf(x - pulses[p].x0) - front;
      disp[x] += 55.0f * e * expf(-(u * u) / 3200.0f) * sinf(u * 0.30f);
    }
    if (age > 2.5f) pulses[p].active = false;
  }
  for (int j = 0; j < N_WAVES; j++) {
    wavePhase[j] += dt * (0.45f + 0.18f * j) * (1.0f + 2.5f * energy);         // speeds up on a hit; phase is accumulated so it never jumps while settling
    float ph = ph0[j] + wavePhase[j];
    float shockScale = 1.0f - 0.2f * j;
    for (int x = 0; x < 480; x++) {
      float y = amp[j] * (1.0f + 0.9f * energy) * sinf(x / 38.0f + ph) * sinf(x / 170.0f + ph * 0.5f)
              + 8.0f * sinf(x / 9.0f + ph) * sinf(x / 90.0f) + disp[x] * shockScale;
      if (y > WAVE_H / 2 - 4) y = WAVE_H / 2 - 4;
      if (y < -WAVE_H / 2 + 4) y = -WAVE_H / 2 + 4;
      yw[j][x] = y;
    }
  }
}

void renderWave(float t, float dt) {
  computeWaves(t, dt);
  static const float shade[N_WAVES] = {0.43f, 0.70f, 1.0f};
  static const int thick[N_WAVES] = {1, 2, 2};
  uint16_t col[N_WAVES];
  float w = energy * 0.85f;
  for (int j = 0; j < N_WAVES; j++) {
    float r = PAL_RGB[cfg.onColor][0] * shade[j], g = PAL_RGB[cfg.onColor][1] * shade[j], b = PAL_RGB[cfg.onColor][2] * shade[j];
    col[j] = rgb(r + (255 - r) * w, g + (255 - g) * w, b + (255 - b) * w);                // brightens toward white when shocked
  }
  const float cy = WAVE_H / 2.0f;
  for (int x0 = 0; x0 < 480; x0 += WAVE_STRIP) {
    int n = WAVE_STRIP * WAVE_H;
    for (int i = 0; i < n; i++) work[i] = 0;
    for (int c = 0; c < WAVE_STRIP; c++) {
      int x = x0 + c;
      for (int j = 0; j < N_WAVES; j++) {
        float y = cy + yw[j][x], yp = cy + yw[j][x > 0 ? x - 1 : 0];
        int lo = (int)fminf(y, yp) - thick[j], hi = (int)fmaxf(y, yp) + thick[j];
        if (lo < 0) lo = 0;
        if (hi > WAVE_H - 1) hi = WAVE_H - 1;
        for (int r = lo; r <= hi; r++) work[r * WAVE_STRIP + c] = col[j];
      }
    }
    gfx->draw16bitRGBBitmap(x0, WAVE_Y0, work, WAVE_STRIP, WAVE_H);
  }
  vTaskDelay(1);
}


// ---------------------------------------------------------------- TUBE AMP and AURORA themes
static bool bootStep(uint8_t stage, uint32_t ms, const std::function<void(float)> &draw) {       // true = skipped
  unsigned long s0 = millis();
  for (;;) {
    unsigned long el = millis() - s0;
    bool last = el >= ms;
    if (last) el = ms;
    ui.bootStage = stage; ui.bootProg = (uint8_t)(el * 255 / ms);
    if (ui.skipBoot) { ui.skipBoot = false; ui.bootStage = 0; return true; }
    draw(el / (float)ms);
    vTaskDelay(1);
    if (last) return false;
  }
}
static inline float bEase(float p) { return p * p * (3 - 2 * p); }

static void bootLogo(float edge, float lvl, float cr, float cg, float cb) {           // the logo, wiped in left to right, tinted
  bandBegin(LOGO_W, LOGO_H, BLACK);
  const int stride = (LOGO_W + 7) / 8;
  for (int y = 0; y < LOGO_H; y++)
    for (int x = 0; x < LOGO_W; x++) {
      if (!((pgm_read_byte(logo_bits + y * stride + (x >> 3)) >> (7 - (x & 7))) & 1)) continue;
      float f = clamp01((edge - x) / 40.0f);
      if (f > 0) work[y * LOGO_W + x] = rgb((cr + (255 - cr) * f * 0.45f) * lvl, (cg + (255 - cg) * f * 0.45f) * lvl, (cb + (255 - cb) * f * 0.45f) * lvl);
    }
  bandEnd(LOGO_X, LOGO_Y);
}

// ---- TUBE AMP: glowing valves, two VU meters (LEVEL = how many pedals are on, DRIVE = kicks on every press)
#define TUBE_W 96
#define TUBE_H 106
static void drawTubeAt(int cx, int y0, float heat) {              // one valve, 96 x 106 region whose top-left is (cx - 48, y0)
  bandBegin(TUBE_W, TUBE_H, BLACK);
  const float R = 17.0f;
  const int top = 14, cyc = top + 17, bot = 94;
  for (int y = 0; y < TUBE_H; y++) {
    for (int x = 0; x < TUBE_W; x++) {
      float dx = (float)(x - 48), d;
      if (y < cyc) d = sqrtf(dx * dx + (float)((y - cyc) * (y - cyc))) - R;
      else if (y <= bot) d = fabsf(dx) - R;
      else { float ex = fabsf(dx) - R; if (ex < 0) ex = 0; d = sqrtf(ex * ex + (float)((y - bot) * (y - bot))); }
      float r = 0, g = 0, b = 0;
      if (y > bot && y <= bot + 6 && fabsf(dx) <= R + 3) { r = 46; g = 38; b = 32; }                    // base
      else if (d < 0) {
        if (d > -2.5f) { float k = 0.5f + 0.5f * heat; r = 96 * k; g = 84 * k; b = 74 * k; }          // glass edge
        else {
          float depth = clamp01(-d / R), gl = heat * (0.2f + 0.8f * depth) ; gl *= gl;
          r = 14 + 255 * 0.6f * gl; g = 10 + 120 * 0.6f * gl; b = 8 + 30 * 0.6f * gl;
          if (y > cyc + 10 && y < bot - 12 && (abs((int)dx) <= 1 || abs((int)dx - 8) <= 1 || abs((int)dx + 8) <= 1)) {   // three filaments
            r += 255 * heat; g += 190 * heat; b += 80 * heat;
          }
        }
      } else if (d < 16) {                                                                              // halo
        float h = 1.0f - d / 16.0f; h = heat * 0.45f * h * h;
        r = 255 * h; g = 120 * h; b = 30 * h;
      }
      work[y * TUBE_W + x] = rgbD(r, g, b, x, y);
    }
  }
  bandEnd(cx - 48, y0);
}

static void bufLine(int x0, int y0, int x1, int y1, int th, uint16_t c) {          // thick line into the band being composed
  int dx = x1 - x0, dy = y1 - y0, n = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
  if (!n) n = 1;
  for (int i = 0; i <= n; i++) {
    int x = x0 + dx * i / n, y = y0 + dy * i / n;
    for (int oy = 0; oy < th; oy++)
      for (int ox = 0; ox < th; ox++) {
        int px = x + ox - th / 2, py = y + oy - th / 2;
        if (px >= 0 && px < cvW && py >= 0 && py < cvH) work[py * cvW + px] = c;
      }
  }
}
static void drawVu(int x, int y, float val, const char *label) {                 // 200 x 110 meter, centre of the dial at (100, 100)
  bandBegin(200, 110, BLACK);
  const uint16_t brown = C565(70, 45, 22), cream = C565(238, 214, 160);
  for (int yy = 0; yy < 110; yy++)
    for (int xx = 0; xx < 200; xx++) {
      int dx = xx - 100, dy = yy - 100, r2 = dx * dx + dy * dy;
      if (dy <= 0 && r2 <= 8100) work[yy * 200 + xx] = (r2 >= 7569) ? brown : cream;
      else if (dy > 0 && dy <= 9 && abs(dx) <= 90) work[yy * 200 + xx] = brown;
    }
  for (int i = 0; i < 11; i++) {
    float a = (200 + i * 14) * 0.0174533f, ca = cosf(a), sa = sinf(a);
    bufLine(100 + (int)(ca * 74), 100 + (int)(sa * 74), 100 + (int)(ca * 85), 100 + (int)(sa * 85), 2, i > 7 ? C565(170, 30, 20) : C565(60, 40, 22));
  }
  textCenter(100, 72, label, F_XS, C565(95, 58, 24));
  float a = (200 + clamp01(val) * 140) * 0.0174533f;
  bufLine(100, 100, 100 + (int)(cosf(a) * 80), 100 + (int)(sinf(a) * 80), 2, C565(30, 20, 10));
  for (int yy = -6; yy <= 6; yy++) for (int xx = -6; xx <= 6; xx++) if (xx * xx + yy * yy <= 36) work[(100 + yy) * 200 + 100 + xx] = C565(40, 30, 20);
  bandEnd(x, y);
}

static float tubeLv = 0, tubeDr = 0, vuDrawnL = -1, vuDrawnD = -1, tubeDrawn[4];     // needle positions, and what is currently drawn (redraw only on change)
static void initTube() {
  energy = 0; tubeLv = 0; tubeDr = 0; vuDrawnL = vuDrawnD = -1;
  for (int i = 0; i < 4; i++) tubeDrawn[i] = -1;
}
static void renderTube(float t, float dt) {
  energy *= expf(-dt / 0.8f);
  if (energy < 0.003f) energy = 0;
  int nOn = __builtin_popcount((uint32_t)ui.runOn);
  float target = nOn / 8.0f; if (target > 1) target = 1;
  float k = 1.0f - expf(-dt / 0.22f);
  tubeLv += (target - tubeLv) * k;
  float drT = 0.1f + 0.04f * sinf(t * 1.9f) + 0.85f * energy; if (drT > 1) drT = 1;
  tubeDr += (drT - tubeDr) * (1.0f - expf(-dt / 0.08f));
  float lv = tubeLv + 0.012f * sinf(t * 3.1f), dr = tubeDr;
  if (fabsf(lv - vuDrawnL) > 0.004f) { drawVu(20, 62, lv, "LEVEL"); vuDrawnL = lv; }
  if (fabsf(dr - vuDrawnD) > 0.004f) { drawVu(260, 62, dr, "DRIVE"); vuDrawnD = dr; }
  for (int i = 0; i < 4; i++) {
    float h = 0.58f + 0.1f * sinf(t * 0.9f + i * 1.7f) + 0.42f * energy; if (h > 1) h = 1;
    if (fabsf(h - tubeDrawn[i]) > 0.012f) { drawTubeAt(120 + 80 * i, 190, h); tubeDrawn[i] = h; }
  }
  vTaskDelay(1);
}

static uint16_t amb(float k) { return rgb(255 * k, 160 * k, 60 * k); }
void playBootTube() {
  gfx->fillScreen(BLACK);
  auto warmText = [&](float k) {
    bandBegin(480, 34, BLACK); textCenter(240, 26, "WARMING UP", F_SM, amb(0.55f * k)); bandEnd(0, 215);
  };
  auto tubes = [&](float h0, float flick) {
    for (int i = 0; i < 4; i++) drawTubeAt(120 + 80 * i, 16, clamp01(h0 + flick * sinf(i * 2.0f + millis() * 0.02f)));
  };
  warmText(1.0f);
  if (bootStep(1, 1800, [&](float p) {
        for (int i = 0; i < 4; i++) drawTubeAt(120 + 80 * i, 16, clamp01(p * 4.0f - i * 0.75f));
        bandBegin(200, 10, BLACK); rectFill(0, 0, 200, 1, amb(0.4f)); rectFill(0, 9, 200, 1, amb(0.4f));
        rectFill(0, 0, 1, 10, amb(0.4f)); rectFill(199, 0, 1, 10, amb(0.4f)); rectFill(2, 2, (int)(196 * p), 6, amb(0.9f)); bandEnd(140, 262); })) return;
  bandBegin(480, 60, BLACK); bandEnd(0, 215); bandBegin(480, 20, BLACK); bandEnd(0, 255);
  if (bootStep(2, 1200, [&](float p) {
        bootLogo(-40 + (LOGO_W + 80) * bEase(p), 1.0f, 255, 170, 70);
        bandBegin(480, 34, BLACK); textCenter(240, 26, "FOOTSWITCH CONTROLLER", F_SM, amb(0.6f * p)); bandEnd(0, 215); })) return;
  if (bootStep(3, 1300, [&](float p) {
        tubes(0.94f, 0.06f);
        bandBegin(480, 34, BLACK); textCenter(240, 26, "v" FW_VERSION, F_SM, amb(0.45f)); bandEnd(0, 255); (void)p; })) return;
  if (bootStep(4, 900, [&](float p) {
        float k = 1.0f - p; k = k * k;
        tubes(k, 0);
        bootLogo(LOGO_W + 80, k, 255, 170, 70);
        bandBegin(480, 34, BLACK); textCenter(240, 26, "FOOTSWITCH CONTROLLER", F_SM, amb(0.6f * k)); bandEnd(0, 215);
        bandBegin(480, 34, BLACK); textCenter(240, 26, "v" FW_VERSION, F_SM, amb(0.45f * k)); bandEnd(0, 255); })) return;
  if (bootStep(5, 300, [&](float) { })) return;
  ui.bootStage = 0;
}

// ---- AURORA: curtains of green light hanging in a night sky, rays streaking upward, mountains and stars below.
// Full screen. A press makes the curtains surge. Drawn in 48-px strips at half resolution (2x2 blocks) to stay fast.
#define AUR_Y0 0
#define AUR_H 320
#define AUR_STRIP 48
static float aPh[2], aTw = 0;
static void initAurora() { energy = 0; aPh[0] = aPh[1] = 0; aTw = 0; }
static inline uint32_t aHash(uint32_t x, uint32_t y) {
  uint32_t h = x * 374761393u + y * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}
static void renderAurora(float t, float dt, float inten, float logoEdge, float logoLvl) {
  (void)t;
  energy *= expf(-dt / 0.9f);
  if (energy < 0.003f) energy = 0;
  aTw += dt;
  static const float spd[2] = {0.30f, 0.21f};
  for (int k = 0; k < 2; k++) aPh[k] += dt * spd[k] * (1.0f + 2.5f * energy);
  const float gain = inten * (1.0f + 0.7f * energy);
  const int HC = AUR_STRIP / 2;
  const int stride = (LOGO_W + 7) / 8;
  // layer 0 = back (taller, dimmer, blue/violet), layer 1 = front (brighter, green to violet)
  static const float topC[2][3] = {{150, 70, 255}, {200, 70, 255}};
  static const float botC[2][3] = {{50, 190, 255}, {50, 255, 130}};
  static const float baseY[2] = {198, 234}, baseH[2] = {185, 140}, layerA[2] = {0.55f, 1.0f};
  for (int x0 = 0; x0 < 480; x0 += AUR_STRIP) {
    float yb[2][HC], ih[2][HC], am[2][HC], ridge[HC];
    for (int c = 0; c < HC; c++) {
      float x = (float)(x0 + c * 2);
      for (int k = 0; k < 2; k++) {
        float ph = aPh[k], ke = 1.0f + 0.35f * energy;
        yb[k][c] = baseY[k] + 26.0f * sinf(x / 95.0f + ph + k * 2.0f) + 11.0f * sinf(x / 33.0f + ph * 1.7f);
        float hh = (baseH[k] + 30.0f * sinf(x / 58.0f + ph * 0.6f + k)) * ke;
        ih[k][c] = 1.0f / hh;
        float ray = 0.62f + 0.38f * sinf(x * 0.33f + ph * 2.3f + 3.0f * sinf(x * 0.09f + k));      // vertical streaks
        am[k][c] = gain * layerA[k] * ray;
      }
      ridge[c] = 272.0f + 11.0f * sinf(x / 47.0f) + 8.0f * sinf(x / 19.0f + 2.0f) + (float)(aHash((uint32_t)x >> 2, 7) & 7);
    }
    for (int r = 0; r < AUR_H; r += 2) {
      for (int c = 0; c < HC; c++) {
        int x = x0 + c * 2;
        float R, G, B;
        if (r >= ridge[c]) {                                                                          // mountains
          R = 1.5f * inten; G = 2.5f * inten; B = 6 * inten;
          if (r < ridge[c] + 3) { R += 10 * gain; G += 22 * gain; B += 18 * gain; }                    // faint rim light
        } else {
          R = 2; G = 4; B = 14 + 8.0f * r / 320.0f;                                                   // sky, a touch lighter near the horizon
          for (int k = 0; k < 2; k++) {
            float d = yb[k][c] - r, v;
            if (d >= 0) { float tt = d * ih[k][c]; if (tt >= 1) continue; v = 1.0f - tt; v *= v; v *= (0.35f + 0.65f * (1.0f - tt)); float u = tt;
              float a = am[k][c] * v;
              R += a * (botC[k][0] + (topC[k][0] - botC[k][0]) * u); G += a * (botC[k][1] + (topC[k][1] - botC[k][1]) * u); B += a * (botC[k][2] + (topC[k][2] - botC[k][2]) * u); }
            else if (d > -16) { v = 1.0f + d / 16.0f; v *= v; float a = am[k][c] * v * 0.45f;
              R += a * botC[k][0]; G += a * botC[k][1]; B += a * botC[k][2]; }
          }
          uint32_t h = aHash((uint32_t)x, (uint32_t)(r + AUR_Y0));
          if ((h & 0xFF) == 0 && R < 140) {                                                           // a star, twinkling
            float tw = 0.55f + 0.45f * sinf(aTw * (1.5f + (h >> 8 & 7) * 0.3f) + (h >> 12 & 63));
            float lv = (110 + (h >> 20 & 127)) * tw * inten;
            R += lv; G += lv; B += lv * 1.05f;
          }
        }
        uint16_t px = rgbD(R, G, B, x, r);
        int o = r * AUR_STRIP + c * 2;
        work[o] = px; work[o + 1] = px; work[o + AUR_STRIP] = px; work[o + AUR_STRIP + 1] = px;
      }
    }
    if (logoLvl > 0) {                                                                                  // boot: the logo wiped in over the sky
      int xa = x0 > LOGO_X ? x0 : LOGO_X, xb = (x0 + AUR_STRIP) < (LOGO_X + LOGO_W) ? (x0 + AUR_STRIP) : (LOGO_X + LOGO_W);
      for (int ly = 0; ly < LOGO_H; ly++) {
        int yy = LOGO_Y + ly - AUR_Y0;
        if (yy < 0 || yy >= AUR_H) continue;
        for (int x = xa; x < xb; x++) {
          int lx = x - LOGO_X;
          if (!((pgm_read_byte(logo_bits + ly * stride + (lx >> 3)) >> (7 - (lx & 7))) & 1)) continue;
          float f = clamp01((logoEdge - lx) / 40.0f) * logoLvl;
          if (f > 0) {
            uint16_t q = work[yy * AUR_STRIP + (x - x0)];
            int qr = (q >> 11) << 3, qg = ((q >> 5) & 63) << 2, qb = (q & 31) << 3;
            work[yy * AUR_STRIP + (x - x0)] = rgb(qr + (235 - qr) * f, qg + (245 - qg) * f, qb + (255 - qb) * f);
          }
        }
      }
    }
    if (!ui.bootStage) {                                                                                // run screen: toast + page dots drawn into the strip
      if (toastLive) toastOverlay(x0, AUR_STRIP);
    }
    gfx->draw16bitRGBBitmap(x0, AUR_Y0, work, AUR_STRIP, AUR_H);
  }
  vTaskDelay(1);
}
void playBootAurora() {
  gfx->fillScreen(BLACK);
  initAurora();
  unsigned long last = millis();
  auto dtNow = [&]() { unsigned long n = millis(); float dt = (n - last) / 1000.0f; last = n; return dt > 0.2f ? 0.2f : dt; };
  if (bootStep(1, 1500, [&](float p) { renderAurora(0, dtNow(), bEase(p), 0, 0); })) return;
  if (bootStep(2, 1300, [&](float p) { renderAurora(0, dtNow(), 1.0f, -40 + (LOGO_W + 80) * bEase(p), 1.0f); })) return;
  if (bootStep(3, 1300, [&](float) { renderAurora(0, dtNow(), 1.0f, LOGO_W + 80, 1.0f); })) return;
  if (bootStep(4, 1000, [&](float p) { float k = 1.0f - p; renderAurora(0, dtNow(), k * k, LOGO_W + 80, k * k); })) return;
  gfx->fillScreen(BLACK);
  if (bootStep(5, 300, [&](float) { })) return;
  ui.bootStage = 0;
}

// ---------------------------------------------------------------- info pages (shared by every theme)
static const uint8_t GRP_RGB[NUM_GROUPS][3] = {{255, 90, 90}, {255, 170, 0}, {240, 235, 70}, {70, 220, 255}, {190, 130, 255}, {255, 120, 190}};
static inline uint16_t grpCol(int g) { return C565(GRP_RGB[g][0], GRP_RGB[g][1], GRP_RGB[g][2]); }

// ---- PEDALS: what is on each channel (names come from the WiFi mode web page)
static uint16_t onTextCol() {                                // readable text colour on the ON colour
  int r, g, b; themeRGB(r, g, b);
  int lum = (r * 3 + g * 6 + b) / 10;
  return lum > 120 ? K_BG : K_TXT;
}
// Name grid: the 24 channels as 3 columns x 8 rows (number + pedal name). Highlighted = in 'mask'. Rows of 32+ px use bigger text.
static void drawNameGrid(uint32_t mask, int y0, int RH) {
  const TFont &big = (RH >= 32) ? F_SM : F_XS;
  for (int r = 0; r < 8; r++) {
    bandBegin(480, RH, K_BG);
    for (int k = 0; k < 3; k++) {
      int ch = k * 8 + r, x = 6 + k * 158;
      bool isOn = (mask >> ch) & 1;
      uint16_t fill = isOn ? themeAcc() : K_CELL, tc = isOn ? onTextCol() : K_DIM;
      roundFill(x, 1, 154, RH - 2, 5, fill);
      char num[6]; snprintf(num, sizeof(num), "%d", ch + 1);
      textDraw(x + 8, (RH + big.capH) / 2, num, big, tc);
      if (chName[ch][0]) {                                      // name: the big font if it fits, else the small one, else shortened
        char nm[NAME_LEN + 1]; strcpy(nm, chName[ch]);
        const TFont &nf = (textW(big, nm) <= 108) ? big : F_XS;
        for (int l = (int)strlen(nm); l > 1 && textW(nf, nm) > 108; l--) nm[l - 1] = 0;
        textDraw(x + 40, (RH + nf.capH) / 2, nm, nf, isOn ? tc : K_ITEM);
      }
    }
    bandEnd(0, y0 + r * RH);
  }
}

void drawPedalsPage() {                                          // no header: the whole screen is the grid
  uint32_t on = ui.runOn;
  int named = 0;
  for (int c = 0; c < NUM_CH; c++) if (chName[c][0]) named++;
  drawNameGrid(on, 0, 34);
  bandBegin(480, 24, K_BG);
  if (!named) textCenter(240, 19, "NAME YOUR PEDALS IN WIFI MODE", F_XS, K_OFF);
  bandEnd(0, 272);
  dotsBand();
}

static void fitTrunc(char *s, const TFont &f, int maxw) { for (int l = (int)strlen(s); l > 1 && textW(f, s) > maxw; l--) s[l - 1] = 0; }
// ---- CHAIN: the signal chain as it sits on a pedalboard. IN at the bottom right, AMP at the top left, every row read right
// to left (owner's layout). Every named pedal is a tile in channel order; an exclusion group is ONE tile: while a member is
// on, that pedal, at its own place in the chain; while all are off, the group's name at the middle of its members (median
// channel: where most of them are). Both owner's choices. Unnamed channels only show while they are on. The tuner channel is left out. No channel
// numbers: names can take two lines. The cable runs along the top of each row: pedals that are on are outlined in the ON
// colour and the cable goes into them; pedals that are off are dimmed and the cable runs over them, above their names.
// Tuner on: everything greyed, with a "TUNER - MUTED" band across the middle.
struct ChainSlot { int8_t grp; bool on; char name[NAME_LEN + 1]; };

static int chainGroupOf(int c, uint32_t tunM) {               // first group the channel is in (-1 none)
  for (int k = 0; k < NUM_GROUPS; k++) if ((cfg.groups[k] & ~tunM) & MASK(c)) return k;
  return -1;
}

static int chainSlots(ChainSlot *s) {
  uint32_t on = ui.runOn;
  int tun = (tunerCh >= 1 && tunerCh <= NUM_CH) ? tunerCh - 1 : -1;
  uint32_t tunM = tun >= 0 ? MASK(tun) : 0;
  int anchor[NUM_GROUPS];                                     // the channel where each group's tile goes: the member that is
  for (int g = 0; g < NUM_GROUPS; g++) {                      // on (its true place in the chain), else the median member
    int mem[NUM_CH], k = 0, oc = -1;
    for (int c = 0; c < NUM_CH; c++) if (c != tun && chainGroupOf(c, tunM) == g) { mem[k++] = c; if (oc < 0 && (on & MASK(c))) oc = c; }
    anchor[g] = oc >= 0 ? oc : (k ? mem[(k - 1) / 2] : -1);
  }
  int n = 0;
  for (int c = 0; c < NUM_CH; c++) {
    if (c == tun) continue;
    int g = chainGroupOf(c, tunM);
    ChainSlot &z = s[n];
    if (g >= 0) {
      if (c != anchor[g]) continue;
      uint32_t mem = cfg.groups[g] & ~tunM;
      int oc = -1;
      for (int m = 0; m < NUM_CH && oc < 0; m++) if ((mem & on) & MASK(m)) oc = m;
      z.grp = g; z.on = oc >= 0;
      if (z.on) { if (chName[oc][0]) strcpy(z.name, chName[oc]); else snprintf(z.name, sizeof(z.name), "CH %d", oc + 1); }
      else      { if (grpName[g][0]) strcpy(z.name, grpName[g]); else snprintf(z.name, sizeof(z.name), "GROUP %d", g + 1); }
    } else {
      bool o = (on & MASK(c)) != 0;
      if (!chName[c][0] && !o) continue;
      z.grp = -1; z.on = o;
      if (chName[c][0]) strcpy(z.name, chName[c]); else snprintf(z.name, sizeof(z.name), "CH %d", c + 1);
    }
    n++;
  }
  return n;
}

// A name in a tile: one line in F_SM if it fits, else two lines (split at the space that keeps both shortest), else F_XS,
// shortened if it still does not fit. Centred in the box (x, top)..(x + w, bottom).
static void chainName(const char *name, int x, int top, int w, int bottom, uint16_t col) {
  int cx = x + w / 2, ah = bottom - top;
  const TFont *fs[2] = {&F_SM, &F_XS};
  for (int fi = 0; fi < 2; fi++) {
    const TFont &f = *fs[fi];
    if (textW(f, name) <= w - 8 && ah >= f.capH) { textCenter(cx, top + (ah + f.capH) / 2, name, f, col); return; }
    int gap = f.capH / 4 + 2, need = 2 * f.capH + gap, best = -1, bw = 9999, len = (int)strlen(name);
    if (ah < need) continue;
    for (int i = 1; i < len - 1; i++) {
      if (name[i] != ' ') continue;
      char a[NAME_LEN + 1]; memcpy(a, name, i); a[i] = 0;
      int wa = textW(f, a), wb = textW(f, name + i + 1), m = wa > wb ? wa : wb;
      if (m <= w - 8 && m < bw) { bw = m; best = i; }
    }
    if (best < 0) continue;
    char a[NAME_LEN + 1]; memcpy(a, name, best); a[best] = 0;
    int b1 = top + (ah - need) / 2 + f.capH;
    textCenter(cx, b1, a, f, col);
    textCenter(cx, b1 + f.capH + gap, name + best + 1, f, col);
    return;
  }
  char t[NAME_LEN + 1]; strcpy(t, name); fitTrunc(t, F_XS, w - 6);
  textCenter(cx, top + (ah + F_XS.capH) / 2, t, F_XS, col);
}

void drawChainPage() {
  static ChainSlot sl[NUM_CH];                                // static: off the display task's small stack
  static int sx[NUM_CH], sy[NUM_CH];
  int n = chainSlots(sl);
  bool tun = tunerOn();
  const int L = 24, R = 456, GX = 12, GY = 26, TOP = 4, AREA = 288;
  int rows = n <= 4 ? 1 : (n <= 10 ? 2 : (n <= 15 ? 3 : 4));
  int cols = (n + rows - 1) / rows; if (cols < 1) cols = 1;
  int tw = (R - L - (cols - 1) * GX) / cols; if (tw > 120) tw = 120;
  int th = (AREA - (rows - 1) * GY) / rows; if (th > 80) th = 80;
  int y0 = TOP + (AREA - (rows * th + (rows - 1) * GY)) / 2;
  int rowTop[4], cnt[4];                                      // row 0 = bottom (first in the chain)
  for (int r = 0; r < rows; r++) { rowTop[r] = y0 + (rows - 1 - r) * (th + GY); cnt[r] = n / rows + (r < n % rows ? 1 : 0); }
  for (int r = 0, i = 0; r < rows; r++)
    for (int k = 0; k < cnt[r]; k++, i++) {                   // right to left, spread over the whole row
      sx[i] = cnt[r] > 1 ? R - tw - k * (R - L - tw) / (cnt[r] - 1) : (L + R - tw) / 2;
      sy[i] = rowTop[r];
    }
  uint16_t acc = themeAcc();
  uint16_t lit = tun ? mix565(K_BG, acc, 5) : acc;           // outline + cable
  uint16_t txt = tun ? K_OFF : K_TXT;
  uint16_t offRing = mix565(K_BG, K_OFF, 7), offFill = mix565(K_BG, K_CELL, 9), offTxt = K_OFF;
  const int co = th >= 60 ? 16 : 11;                          // the cable's line: this far below the top of each row
  for (int bandY = 0; bandY < 296; bandY += 64) {
    int h = (296 - bandY) < 64 ? (296 - bandY) : 64;
    bandBegin(480, h, K_BG);
    auto tile = [&](int i) {
      int x = sx[i], y = sy[i] - bandY;
      if (y + th < 0 || y > h) return;
      const ChainSlot &z = sl[i];
      bool o = z.on;
      roundFill(x, y, tw, th, 8, o ? lit : offRing);
      roundFill(x + (o ? 3 : 2), y + (o ? 3 : 2), tw - (o ? 6 : 4), th - (o ? 6 : 4), 6, o ? K_CELL : offFill);
      if (z.grp >= 0) rectFill(x + 12, y + th - 7, tw - 24, 3, o && !tun ? grpCol(z.grp) : mix565(K_BG, grpCol(z.grp), 6));
      chainName(z.name, x, y + co + 7, tw, y + th - 8, o ? txt : offTxt);    // below the cable's line
    };
    for (int i = 0; i < n; i++) if (!sl[i].on) tile(i);      // off pedals first: the cable runs over them
    if (n) {
      auto hl = [&](int xa, int xb, int y) { rectFill(xa, y - 2 - bandY, xb - xa, 4, lit); };
      auto vl = [&](int x, int ya, int yb) { rectFill(x - 2, ya - 2 - bandY, 4, yb - ya + 4, lit); };
      for (int r = 0; r < rows; r++) {
        int cy = rowTop[r] + co;
        hl(r + 1 < rows ? 10 : 16, 470, cy);
        if (r + 1 < rows) {                                   // up the left side, back across the gap, up into the next row
          int ym = rowTop[r] - GY / 2, cn = rowTop[r + 1] + co;
          vl(10, ym, cy); hl(10, 470, ym); vl(470, cn, ym);
        }
      }
      int cy0 = rowTop[0] + co, cyN = rowTop[rows - 1] + co;
      roundFill(464, cy0 - 10 - bandY, 12, 20, 3, K_OFF);    // IN jack (bottom right) and AMP jack (top left)
      roundFill(4, cyN - 10 - bandY, 12, 20, 3, K_OFF);
    }
    for (int i = 0; i < n; i++) if (sl[i].on) tile(i);
    if (!n && !tun) textCenter(240, 150 - bandY, "NAME YOUR PEDALS IN WIFI MODE", F_SM, K_OFF);
    if (tun) {                                                // the band: 106..190
      rectFill(0, 106 - bandY, 480, 84, acc);
      uint16_t dk = K_BG;
      int wa = textW(F_LG, "TUNER"), wb = textW(F_LG, "MUTED"), gap = 34, x = 240 - (wa + gap + wb) / 2, base = 148 + F_LG.capH / 2;
      textDraw(x, base - bandY, "TUNER", F_LG, dk);
      roundFill(x + wa + gap / 2 - 4, 148 - 4 - bandY, 8, 8, 4, dk);
      textDraw(x + wa + gap, base - bandY, "MUTED", F_LG, dk);
    }
    bandEnd(0, bandY);
  }
  dotsBand();
}

// Pedal-name toast: when a named channel is switched, its name and ON/OFF show at the top of the animation page for a moment.
static char toastName[NAME_LEN + 1];
static bool toastOnState = false;
static bool toastPlain = false;                              // MIDI toast: just the word, no ON/OFF
static void toastDrawText(int x0) {                          // draws into the band being composed; x0 = band's left edge on screen
  if (toastPlain) { textCenter(240 - x0, 46, toastName, F_MD, K_ACC); return; }
  const char *st = toastOnState ? " ON" : " OFF";
  int total = textW(F_MD, toastName) + textW(F_MD, st);
  int x = 240 - total / 2 - x0;
  textDraw(x, 46, toastName, F_MD, K_TXT);
  textDraw(x + textW(F_MD, toastName), 46, st, F_MD, toastOnState ? K_ACC : K_DIM);
}
static void toastOverlay(int x0, int w) {
  int sw = cvW, sh = cvH; cvW = w; cvH = 320;                 // the strip being composed is w x 320
  toastDrawText(x0);
  cvW = sw; cvH = sh;
}

// ---- MIDI: the last few program changes, newest at the top
void drawMidiPage() {                                            // no header: five lines of history, newest first, then a status line
  for (int i = 0; i < 5; i++) {
    bool newest = (i == 0);
    bandBegin(480, 52, newest && midiLog.line[0][0] ? K_ACCDK : K_BG);
    if (newest && midiLog.line[0][0]) rectFill(0, 0, 6, 52, K_ACC);
    if (midiLog.line[i][0]) {
      bool ign = strstr(midiLog.line[i], "IGNORED") != nullptr;
      uint16_t c = ign ? K_AMBER : (newest ? K_TXT : (i < 3 ? K_ITEM : K_DIM));
      textDraw(26, (52 + F_MD.capH) / 2, midiLog.line[i], F_MD, c);
    } else if (newest) textDraw(26, (52 + F_SM.capH) / 2, "WAITING FOR A PROGRAM CHANGE...", F_SM, K_OFF);
    bandEnd(0, i * 52);
  }
  bandBegin(480, 36, K_BG);
  if (ui.staged) textDraw(20, 26, "STAGED - SEND PC 100", F_SM, K_AMBER);
  else           textDraw(20, 26, "RACK IN SYNC", F_SM, K_DIM);
  char tot[40];
  if (cfg.midiCh) snprintf(tot, sizeof(tot), "CH %d   %lu RECEIVED", cfg.midiCh, (unsigned long)midiLog.count);
  else            snprintf(tot, sizeof(tot), "CH ANY   %lu RECEIVED", (unsigned long)midiLog.count);
  textRight(462, 26, tot, F_SM, K_DIM);
  bandEnd(0, 260);
  dotsBand();
}

// ---- SYSTEM: status at a glance
void drawSysPage() {                                             // no header: nine rows of status
  unsigned long s = millis() / 1000;
  char val[9][24];
  const char *lab[9] = {"UPTIME", "VERSION", "THEME", "FOOTSWITCH MODE", "MIDI CHANNEL", "BRIGHTNESS", "FOOTSWITCH PRESSES", "SENT TO RACK", "FREE MEMORY"};
  snprintf(val[0], 24, "%lu:%02lu:%02lu", s / 3600, (s / 60) % 60, s % 60);
  strcpy(val[1], "v" FW_VERSION);
  strcpy(val[2], THEME_NAME[cfg.theme]);
  strcpy(val[3], cfg.mode == MODE_ONE_TO_ONE ? "1 TO 1" : "CUSTOM");
  if (cfg.midiCh) snprintf(val[4], 24, "%d", cfg.midiCh); else strcpy(val[4], "ANY");
  snprintf(val[5], 24, "%d", brightLevel(cfg.brightness));
  snprintf(val[6], 24, "%lu", (unsigned long)ui.pressCount);
  snprintf(val[7], 24, "%lu", (unsigned long)ui.txCount);
  snprintf(val[8], 24, "%u KB", (unsigned)(ESP.getFreeHeap() / 1024));
  for (int i = 0; i < 9; i++) {
    bandBegin(480, 32, (i & 1) ? K_BG : C565(10, 14, 12));
    textDraw(20, (32 + F_SM.capH) / 2, lab[i], F_SM, K_DIM);
    textRight(460, (32 + F_SM.capH) / 2, val[i], F_SM, i == 0 ? K_ACC : K_ITEM);
    bandEnd(0, i * 32);
  }
  blankBand(288, 8);
  dotsBand();
}

// ---------------------------------------------------------------- display task
uint8_t  shownMode = 255;
uint32_t shownVersion = 0xFFFFFFFF;
uint32_t lastPress = 0;
unsigned long lastMs = 0;

uint8_t  shownPage = 255;
uint32_t shownSec = 0xFFFFFFFF;
uint32_t shownNameSeq = 0, toastEnd = 0;
bool     toastBandOn = false;                            // DEFAULT / TUBE AMP themes: the toast band at the top is currently drawn

void displayTick() {
  unsigned long ms = millis();
  uint8_t m = ui.mode;
  if (m == UI_RUN) {
    uint8_t pg = ui.page;
    bool fresh = (shownMode != UI_RUN || shownPage != pg);
    if (pg == PAGE_ANIM) {
      uint8_t th = cfg.theme;
      bool ufo = (th == THEME_UFO);
      bool overlay = ufo || th == THEME_AURORA;           // these draw the toast and page dots into their own strips
      if (fresh) {                                   // coming from a menu or another page
        shownMode = UI_RUN; shownPage = pg;
        gfx->fillScreen(BLACK);
        if (ufo) initWarp();
        else if (th == THEME_AURORA) initAurora();
        else { if (th == THEME_TUBE) initTube(); else initWave(); }
        lastMs = ms;
        lastPress = ui.pressCount;
        toastEnd = 0; toastLive = false; toastBandOn = false; shownNameSeq = ui.nameSeq;
      }
      if (ui.nameSeq != shownNameSeq) {                  // a footswitch was pressed: show the pedal's name if it has one
        shownNameSeq = ui.nameSeq;
        int8_t c = ui.nameCh;
        if (c == 100) {                                  // change came from MIDI (can be several at once): just say MIDI
          strcpy(toastName, "MIDI"); toastPlain = true;
          toastEnd = ms + 1600; if (!toastEnd) toastEnd = 1;
        } else if (c >= 0 && c < NUM_CH && chName[c][0]) {
          toastPlain = false;
          strncpy(toastName, chName[c], NAME_LEN); toastName[NAME_LEN] = 0;
          toastOnState = ui.nameOn;
          toastEnd = ms + 1600; if (!toastEnd) toastEnd = 1;
        }
      }
      toastLive = toastEnd && (int32_t)(ms - toastEnd) < 0;
      if (!overlay) {                                    // waves / tube amp: the top strip is free, so draw/clear the toast there
        if (toastLive && !toastBandOn) { bandBegin(480, 56, K_BG); toastDrawText(0); bandEnd(0, 0); toastBandOn = true; }
        else if (!toastLive && toastBandOn) { blankBand(0, 56); toastBandOn = false; }
      }
      float dt = (ms - lastMs) / 1000.0f;
      if (dt > 0.2f) dt = 0.2f;
      lastMs = ms;
      tSec = ms / 1000.0f;
      if (ui.pressCount != lastPress) {
        lastPress = ui.pressCount;
        if (th == THEME_DEFAULT) addShock(ui.pressX, tSec); else energy = 1.0f;
      }
      if (ufo) {
        energy *= expf(-dt / 0.8f);
        if (energy < 0.003f) energy = 0;
        renderWarp(dt);
      } else if (th == THEME_TUBE) renderTube(tSec, dt);
      else if (th == THEME_AURORA) renderAurora(tSec, dt, 1.0f, 0, 0);
      else renderWave(tSec, dt);
    } else {
      uint32_t sec = ms / 1000;
      bool redraw = fresh || shownVersion != ui.version || (pg == PAGE_SYS && sec != shownSec);
      if (redraw) {
        shownMode = UI_RUN; shownPage = pg; shownVersion = ui.version; shownSec = sec;
        if (fresh) gfx->fillScreen(BLACK);
        switch (pg) {
          case PAGE_CHAIN: drawChainPage(); break;
          case PAGE_PEDALS: drawPedalsPage(); break;
          case PAGE_MIDI: drawMidiPage(); break;
          case PAGE_SYS:  drawSysPage(); break;
        }
      }
    }
  } else {
    uint32_t v = ui.version;
    if (shownMode != m || shownVersion != v) {
      if (shownMode != m) fwDrawReset();                  // a different screen was showing: redraw every row of the update screen
      shownMode = m;
      shownVersion = v;
      drawScreen(m);
    }
  }
}

void displayTask(void *) {
  gfx->begin();
  gfx->fillScreen(BLACK);
  bakeUfo(ufoSmall, 0.4f);
  if (!fwQuickBoot) switch (cfg.theme) {             // restarted to install from the web page: no boot show, straight to the update screens
    case THEME_DEFAULT: playBootDefault(); break;
    case THEME_TUBE:    playBootTube(); break;
    case THEME_AURORA:  playBootAurora(); break;
    default:
      bakeUfo(ufoBig, 1.1f);                         // the big saucer is only used by this boot animation (25 KB)
      playBoot();
      free(ufoBig.px); ufoBig.px = nullptr;          // give it back: the secure connection for updates needs a large free block
      break;
  }
  lastMs = millis();
  lastPress = ui.pressCount;
  for (;;) {
    displayTick();
    vTaskDelay(1);                                   // lets the idle task run (watchdog)
  }
}

void displayStart() {
  // core 0; the Arduino loop runs on core 1. Stack: the most used, measured on the spare over every theme's boot and run
  // screen, the info pages, the menus and the WiFi / update screens, was 1.7 KB (AURORA boot); 6 KB leaves a wide margin.
  xTaskCreatePinnedToCore(displayTask, "display", 6144, NULL, 1, NULL, 0);
}
