#pragma once
// Native 320x240 colour UI for the ESP-WROVER-KIT LCD (ESP32 build only).
//
// Included at the very end of the .ino, so every global and helper defined there
// is visible. Screens use anti-aliased Rubik text (lcd_fonts.h) and smoothed,
// tinted icons. This kit's module has no working PSRAM, so instead of a 150 KB
// frame the screen is rendered in horizontal bands of 320x48 (30 KB of RAM):
// lcdRender() runs the paint function once per band, clipped to it, and pushes
// each band straight to the panel. No blank frame in between, so no flicker.
#include "lcd_fonts.h"

static const int LW = 320, LH = 240, BH = 48;   // band height; LH is a multiple
static uint16_t *lcdFb = nullptr;               // current band, LW x BH
static int lcdBandY = 0;                        // screen y of the band's first row

// ---------------------------------------------------------------- band / GFX
class LcdFrame : public Adafruit_GFX
{
public:
  LcdFrame() : Adafruit_GFX(LW, LH) {}
  void drawPixel(int16_t x, int16_t y, uint16_t c) override
  {
    y -= lcdBandY;
    if ((uint16_t)x < LW && (uint16_t)y < BH) lcdFb[y * LW + x] = c;
  }
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) override
  {
    y -= lcdBandY;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > LW) w = LW - x;
    if (y + h > BH) h = BH - y;
    if (w <= 0 || h <= 0) return;
    for (int r = 0; r < h; r++)
    {
      uint16_t *p = lcdFb + (y + r) * LW + x;
      for (int i = 0; i < w; i++) p[i] = c;
    }
  }
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t c) override { fillRect(x, y, w, 1, c); }
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t c) override { fillRect(x, y, 1, h, c); }
  void fillScreen(uint16_t c) override { for (int i = 0; i < LW * BH; i++) lcdFb[i] = c; }
};
static LcdFrame lcdFrame;

static inline bool lcdRowsVisible(int y0, int h) { return y0 < lcdBandY + BH && y0 + h > lcdBandY; }

bool lcdFrameOk()
{
  static bool tried = false;
  if (!tried)
  {
    tried = true;
    lcdFb = (uint16_t *)malloc(LW * BH * 2);
    Log.println(lcdFb ? F("[lcd] native 320x240 UI (banded)") : F("[lcd] no RAM for a band, using 128x64 shim"));
  }
  return lcdFb != nullptr;
}

typedef void (*LcdPaint)();
static LcdPaint lcdLastPaint = nullptr;

static void lcdRender(LcdPaint paint)
{
  lcdLastPaint = paint;
  Adafruit_ILI9341 &t = display.tft;
  for (lcdBandY = 0; lcdBandY < LH; lcdBandY += BH)
  {
    paint();
    t.startWrite();
    t.setAddrWindow(0, lcdBandY, LW, BH);
    t.writePixels(lcdFb, LW * BH);
    t.endWrite();
  }
  lcdBandY = 0;
  display.forcePush = true;   // the next 128x64 shim frame must repaint the glass
}

// ---------------------------------------------------------------- colours
static inline uint16_t rgb(uint8_t r, uint8_t g, uint8_t b)
{
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
static const uint16_t C_BG = 0x0000;
static const uint16_t C_TEXT = rgb(235, 235, 240);
static const uint16_t C_DIM = rgb(150, 155, 165);
static const uint16_t C_RULE = rgb(55, 58, 68);

static inline void lcdBlend(int x, int y, uint16_t c, uint8_t a)   // a: 0..15
{
  y -= lcdBandY;
  if (a == 0 || (uint16_t)x >= LW || (uint16_t)y >= BH) return;
  uint16_t &d = lcdFb[y * LW + x];
  if (a >= 15) { d = c; return; }
  uint8_t na = 15 - a;
  uint16_t r = (((c >> 11) & 31) * a + ((d >> 11) & 31) * na) / 15;
  uint16_t g = (((c >> 5) & 63) * a + ((d >> 5) & 63) * na) / 15;
  uint16_t b = ((c & 31) * a + (d & 31) * na) / 15;
  d = (r << 11) | (g << 5) | b;
}

// Temperature -> colour: blue when frosty, white-ish around zero, orange/red when hot.
static uint16_t tempColor(float t)
{
  struct Stop { float t; uint8_t r, g, b; };
  static const Stop S[] = { {-25, 90, 140, 255}, {-10, 120, 185, 255}, {0, 190, 225, 255},
                            {10, 255, 235, 150}, {22, 255, 175, 70},   {32, 255, 90, 60} };
  if (t <= S[0].t) return rgb(S[0].r, S[0].g, S[0].b);
  for (unsigned i = 1; i < sizeof S / sizeof S[0]; i++)
    if (t <= S[i].t)
    {
      float k = (t - S[i - 1].t) / (S[i].t - S[i - 1].t);
      return rgb(S[i - 1].r + (S[i].r - S[i - 1].r) * k, S[i - 1].g + (S[i].g - S[i - 1].g) * k,
                 S[i - 1].b + (S[i].b - S[i - 1].b) * k);
    }
  const Stop &e = S[sizeof S / sizeof S[0] - 1];
  return rgb(e.r, e.g, e.b);
}

// ---------------------------------------------------------------- text
static uint16_t lcdNextCp(const String &s, int &p)
{
  uint8_t c = (uint8_t)s[p++];
  if (c < 0x80) return c;
  if ((c & 0xE0) == 0xC0 && p < (int)s.length()) return ((c & 0x1F) << 6) | ((uint8_t)s[p++] & 0x3F);
  if ((c & 0xF0) == 0xE0 && p + 1 < (int)s.length())
  {
    uint16_t cp = ((c & 0x0F) << 12) | (((uint8_t)s[p] & 0x3F) << 6) | ((uint8_t)s[p + 1] & 0x3F);
    p += 2;
    return cp;
  }
  while (p < (int)s.length() && ((uint8_t)s[p] & 0xC0) == 0x80) p++;   // skip 4-byte / junk
  return '?';
}

static const LcdGlyph *lcdGlyph(const LcdFont &f, uint16_t cp)
{
  int lo = 0, hi = f.count - 1;
  while (lo <= hi)
  {
    int mid = (lo + hi) / 2;
    uint16_t m = f.glyphs[mid].cp;
    if (m == cp) return &f.glyphs[mid];
    if (m < cp) lo = mid + 1; else hi = mid - 1;
  }
  return nullptr;
}

static int lcdCharAdv(const LcdFont &f, uint16_t cp)
{
  const LcdGlyph *g = lcdGlyph(f, cp);
  if (!g) g = lcdGlyph(f, '?');
  return g ? g->adv : 0;
}

static void lcdDrawGlyph(const LcdFont &f, const LcdGlyph *g, int x, int base, uint16_t c)
{
  int top = base + g->yo;
  if (!lcdRowsVisible(top, g->h)) return;
  const uint8_t *p = f.bmp + g->off;
  int stride = (g->w + 1) / 2;
  for (int r = 0; r < g->h; r++, p += stride)
    if (lcdRowsVisible(top + r, 1))
    for (int i = 0; i < g->w; i++)
    {
      uint8_t v = p[i >> 1];
      lcdBlend(x + g->xo + i, base + g->yo + r, c, (i & 1) ? (v & 15) : (v >> 4));
    }
}

// ---------------------------------------------------------------- dot matrix
// LED-board look: every text font is mapped to a 5x7 dot matrix (classic GFX
// font for Latin/digits, RU5X7 for Cyrillic) with one anti-aliased round dot per
// lit pixel. Set LCD_DOT_STYLE to false to go back to the smooth Rubik faces.
static const bool LCD_DOT_STYLE = true;

static int dotPitch(const LcdFont &f)
{
  if (!LCD_DOT_STYLE) return 0;
  if (&f == &lcdFontR20) return 2;
  if (&f == &lcdFontR26 || &f == &lcdFontB30) return 3;
  if (&f == &lcdFontB64) return 7;
  return 11;                                   // the big time faces
}

// One glyph as 8 rows x 5 columns (bit 4 = leftmost); row 7 is the descender.
static void dotGlyph(uint16_t cp, uint8_t rows[8])
{
  memset(rows, 0, 8);
  if (cp == 0xB0)                              // degree: a hollow 4x4 ring, no inner dots
  {
    static const uint8_t DEG[4] = { 0x0C, 0x12, 0x12, 0x0C };   // .XX. / X..X / X..X / .XX.
    for (int r = 0; r < 4; r++) rows[r] = DEG[r];               // bit 4 = column 0
    return;
  }
  int gi = ruGlyphIndex(cp);
  if (gi >= 0)
  {
    for (int r = 0; r < 7; r++) rows[r] = pgm_read_byte(&RU5X7[gi][r]);
    return;
  }
  char c = cp < 128 ? (char)cp : (cp == 0xB0 ? (char)247 : (cp == 0x2026 ? '.' : '?'));
  static GFXcanvas1 cell(8, 8);
  cell.fillScreen(0);
  cell.drawChar(0, 0, c, 1, 0, 1);
  for (int r = 0; r < 8; r++)
    for (int k = 0; k < 5; k++)
      if (cell.getPixel(k, r)) rows[r] |= 16 >> k;
}

// Dot shape: square pixels (true) or round LEDs (false).
static const bool LCD_DOT_SQUARE = true;

// Anti-aliased dot sprite for a pitch (0.84 * pitch across), 4x4 supersampled.
static const uint8_t *dotSprite(int p)
{
  static uint8_t spr[16 * 16];
  static int have = 0;
  if (have != p)
  {
    have = p;
    float r = 0.42f * p, c = p / 2.0f;
    for (int y = 0; y < p; y++)
      for (int x = 0; x < p; x++)
      {
        int n = 0;
        for (int j = 0; j < 4; j++)
          for (int i = 0; i < 4; i++)
          {
            float dx = x + (i + 0.5f) / 4 - c, dy = y + (j + 0.5f) / 4 - c;
            n += LCD_DOT_SQUARE ? (fabsf(dx) <= r && fabsf(dy) <= r) : (dx * dx + dy * dy <= r * r);
          }
        spr[y * p + x] = n == 16 ? 15 : n * 15 / 16;
      }
  }
  return spr;
}

static void dotAt(int x, int y, int p, uint16_t c)
{
  if (!lcdRowsVisible(y, p)) return;
  const uint8_t *spr = dotSprite(p);
  for (int j = 0; j < p; j++)
    for (int i = 0; i < p; i++) lcdBlend(x + i, y + j, c, spr[j * p + i]);
}

// Columns a glyph actually uses (for the narrow colon in the time).
static void dotInk(const uint8_t rows[8], int &first, int &last)
{
  uint8_t all = 0;
  for (int r = 0; r < 8; r++) all |= rows[r];
  first = 0; last = 4;
  while (first < 5 && !(all & (16 >> first))) first++;
  while (last >= 0 && !(all & (16 >> last))) last--;
}

// Monospace 5 + 1 gap, except the minus: 3 dots wide so "-8" does not look like a dash.
static inline bool dotIsMinus(uint16_t cp) { return cp == '-' || cp == 0x2212; }
static int dotCharW(uint16_t cp, int p) { return (dotIsMinus(cp) ? 4 : cp == 0xB0 ? 5 : 6) * p; }

static int dotTextWidth(int p, const String &s)
{
  int w = 0, i = 0;
  while (i < (int)s.length()) { w += dotCharW(lcdNextCp(s, i), p); }
  return w ? w - p : 0;                        // no gap after the last glyph
}

static int dotDrawGlyph(uint16_t cp, int x, int base, int p, uint16_t c, int fromCol = 0, int toCol = 4)
{
  uint8_t rows[8];
  dotGlyph(cp == 0x2212 ? '-' : cp, rows);
  if (dotIsMinus(cp)) { fromCol = 1; toCol = 3; }
  else if (cp == 0xB0) { fromCol = 0; toCol = 3; }
  int top = base - 7 * p;
  for (int r = 0; r < 8; r++)
    for (int k = fromCol; k <= toCol; k++)
      if (rows[r] & (16 >> k)) dotAt(x + (k - fromCol) * p, top + r * p, p, c);
  return x + (toCol - fromCol + 2) * p;
}

static int dotText(int p, int x, int base, const String &s, uint16_t c)
{
  int i = 0;
  while (i < (int)s.length()) x = dotDrawGlyph(lcdNextCp(s, i), x, base, p, c);
  return x;                                    // pen after the inter-glyph gap, so pieces chain
}

static int lcdTextWidth(const LcdFont &f, const String &s)
{
  if (int p = dotPitch(f)) return dotTextWidth(p, s);
  int w = 0, p = 0;
  while (p < (int)s.length()) w += lcdCharAdv(f, lcdNextCp(s, p));
  return w;
}

// Draws s with its baseline at `base`; returns the pen x after the last glyph.
static int lcdText(const LcdFont &f, int x, int base, const String &s, uint16_t c)
{
  if (int p = dotPitch(f)) return dotText(p, x, base, s, c);
  int p = 0;
  while (p < (int)s.length())
  {
    uint16_t cp = lcdNextCp(s, p);
    const LcdGlyph *g = lcdGlyph(f, cp);
    if (!g) g = lcdGlyph(f, '?');
    if (!g) continue;
    if (g->w) lcdDrawGlyph(f, g, x, base, c);
    x += g->adv;
  }
  return x;
}

static void lcdTextC(const LcdFont &f, int cx, int base, const String &s, uint16_t c)
{
  lcdText(f, cx - lcdTextWidth(f, s) / 2, base, s, c);
}
static void lcdTextR(const LcdFont &f, int right, int base, const String &s, uint16_t c)
{
  lcdText(f, right - lcdTextWidth(f, s), base, s, c);
}

// Shortens s (UTF-8 aware) with an ellipsis until it fits maxW pixels.
static String lcdFit(const LcdFont &f, String s, int maxW)
{
  if (lcdTextWidth(f, s) <= maxW) return s;
  const String ell = "\xE2\x80\xA6";   // U+2026
  while (s.length() && lcdTextWidth(f, s + ell) > maxW)
  {
    int cut = s.length() - 1;
    while (cut > 0 && ((uint8_t)s[cut] & 0xC0) == 0x80) cut--;
    s.remove(cut);
  }
  s.trim();
  return s + ell;
}

// Cap height of a font = height of its '0' glyph above the baseline.
static int lcdCapH(const LcdFont &f)
{
  if (int p = dotPitch(f)) return 7 * p;
  const LcdGlyph *g = lcdGlyph(f, '0');
  return g ? -g->yo : f.ascent;
}

// Digits in fixed-width cells (Rubik's figures are proportional), so the time
// does not shift sideways as it ticks. Returns the total width; draws only when draw=true.
// Cells are sized from the inked glyph widths (not the advances) with a small
// pad, which packs the big time noticeably tighter than the font's own spacing.
static int lcdDigits(const LcdFont &f, int x, int base, const char *s, uint16_t c, bool draw)
{
  if (int p = dotPitch(f))
  {
    // Digits are 5 dots wide (monospace already); the colon keeps only its inked
    // columns. Unlit matrix positions under the digits glow faintly, LED-board style.
    const uint16_t ghost = rgb(14, 15, 20);   // just visible: brighter reads as noise
    int x0 = x;
    for (const char *q = s; *q; q++)
    {
      uint8_t rows[8];
      dotGlyph((uint8_t)*q, rows);
      int a = 0, b = 4;
      if (*q == ':') dotInk(rows, a, b);
      if (draw)
      {
        if (*q != ':')
          for (int r = 0; r < 7; r++)
            for (int k = 0; k < 5; k++)
              if (!(rows[r] & (16 >> k))) dotAt(x + k * p, base - 7 * p + r * p, p, ghost);
        dotDrawGlyph((uint8_t)*q, x, base, p, c, a, b);
      }
      x += (b - a + 2) * p;
    }
    return x - x0 - p;
  }
  int ink = 0;
  for (char d = '0'; d <= '9'; d++) { const LcdGlyph *g = lcdGlyph(f, d); if (g) ink = max(ink, (int)g->w); }
  const int pad = max(2, lcdCapH(f) / 20);
  int x0 = x;
  for (const char *q = s; *q; q++)
  {
    const LcdGlyph *g = lcdGlyph(f, (uint8_t)*q);
    if (!g) continue;
    int w = ((*q >= '0' && *q <= '9') ? ink : g->w) + 2 * pad;
    if (draw && g->w) lcdDrawGlyph(f, g, x + (w - g->w) / 2 - g->xo, base, c);
    x += w;
  }
  return x - x0;
}

// ---------------------------------------------------------------- icons
// 1-bit Adafruit bitmap (w multiple of 8, <= 32) -> Scale2x twice -> 4x4
// supersampled into a dw x dh box, tinted with colour c.
static void lcdIcon(const uint8_t *bmp, int w, int h, int dx, int dy, int dw, int dh, uint16_t c)
{
  static uint8_t a[32 * 32 / 8], b[64 * 64 / 8], q[128 * 128 / 8];
  if (w > 32 || h > 32 || (w & 7) || !lcdRowsVisible(dy, dh)) return;
  memcpy_P(a, bmp, w * h / 8);
  LcdShim::scale2x(a, w, h, b);
  LcdShim::scale2x(b, 2 * w, 2 * h, q);
  const int W = 4 * w, H = 4 * h, stride = W / 8;
  for (int oy = 0; oy < dh; oy++)
    if (lcdRowsVisible(dy + oy, 1))
    for (int ox = 0; ox < dw; ox++)
    {
      uint8_t n = 0;
      for (int j = 0; j < 4; j++)
      {
        int sy = ((2 * (4 * oy + j) + 1) * H) / (8 * dh);
        const uint8_t *row = q + sy * stride;
        for (int i = 0; i < 4; i++)
        {
          int sx = ((2 * (4 * ox + i) + 1) * W) / (8 * dw);
          n += (row[sx >> 3] & (0x80 >> (sx & 7))) != 0;
        }
      }
      if (n) lcdBlend(dx + ox, dy + oy, c, n == 16 ? 15 : n * 15 / 16);
    }
}

static uint16_t iconColor(const unsigned char *icon)
{
  if (icon == icon_sun)                                   return rgb(255, 200, 40);
  if (icon == icon_sun_night)                             return rgb(225, 225, 255);
  if (icon == icon_partly)                                return rgb(255, 215, 110);
  if (icon == icon_partly_night)                          return rgb(200, 205, 235);
  if (icon == icon_cloud)                                 return rgb(200, 205, 215);
  if (icon == icon_fog || icon == icon_fog_night)         return rgb(165, 170, 180);
  if (icon == icon_rain || icon == icon_rain_night)       return rgb(95, 165, 255);
  if (icon == icon_heavy_rain)                            return rgb(70, 125, 255);
  if (icon == icon_sleet)                                 return rgb(150, 195, 255);
  if (icon == icon_snow || icon == icon_snow_night)       return rgb(225, 240, 255);
  if (icon == icon_thunder)                               return rgb(255, 210, 50);
  return C_TEXT;
}

static void lcdDrop(int cx, int cy, uint16_t c)     // humidity droplet, ~12x16
{
  lcdFrame.fillCircle(cx, cy + 3, 5, c);
  lcdFrame.fillTriangle(cx - 5, cy + 2, cx + 5, cy + 2, cx, cy - 9, c);
}
static void lcdWind(int x, int cy, uint16_t c)       // three streaks, ~18 wide
{
  lcdFrame.fillRoundRect(x, cy - 7, 14, 3, 1, c);
  lcdFrame.fillRoundRect(x + 4, cy - 1, 14, 3, 1, c);
  lcdFrame.fillRoundRect(x, cy + 5, 10, 3, 1, c);
}
static void lcdGauge(int cx, int cy, uint16_t c)     // barometer dial, r=8
{
  lcdFrame.drawCircle(cx, cy, 8, c);
  lcdFrame.drawCircle(cx, cy, 7, c);
  lcdFrame.drawLine(cx, cy, cx + 4, cy - 4, c);
  lcdFrame.drawLine(cx + 1, cy, cx + 5, cy - 4, c);
  lcdFrame.fillCircle(cx, cy, 2, c);
}
static void lcdDelta(int x, int base, int size, uint16_t c)   // outlined triangle
{
  int top = base - size;
  for (int k = 0; k < 2; k++)
  {
    lcdFrame.drawLine(x + size / 2, top + k, x + k, base - 1, c);
    lcdFrame.drawLine(x + size / 2, top + k, x + size - k, base - 1, c);
  }
  lcdFrame.drawFastHLine(x, base - 1, size + 1, c);
  lcdFrame.drawFastHLine(x, base - 2, size + 1, c);
}

// WiFi bars (and the Netatmo dot) in the top-right corner. Returns their left x.
static int lcdStatusIcons()
{
  const int bw = 5, gap = 3, base = 24, right = 312;
  int x0 = right - (4 * bw + 3 * gap);
  int bars = wifiBars();
  // Lit bars take the colour of the signal level: red (1) -> orange -> yellow-green -> green (4).
  static const uint16_t LEVEL[5] = { C_RULE, rgb(235, 70, 60), rgb(245, 160, 50),
                                     rgb(190, 215, 70), rgb(80, 205, 120) };
  for (int i = 0; i < 4; i++)
  {
    int h = 6 + 4 * i;
    lcdFrame.fillRoundRect(x0 + i * (bw + gap), base - h, bw, h, 1, i < bars ? LEVEL[bars] : C_RULE);
  }
  int left = x0;
  if (config_netatmo_enabled)
  {
    // Outdoor-sensor thermometer: green = last Netatmo read OK, red = failing,
    // grey = no attempt yet.
    uint16_t c = (netatmoLastAttemptMs != 0 && netatmoLastAttemptOk) ? rgb(80, 205, 120)
               : (netatmoConsecFails > 0 ? rgb(235, 70, 60) : C_DIM);
    int cx = x0 - 16;
    lcdFrame.drawRoundRect(cx - 4, 2, 9, 18, 4, c);      // stem outline
    lcdFrame.drawRoundRect(cx - 3, 3, 7, 16, 3, c);
    lcdFrame.fillCircle(cx, 20, 6, c);                  // bulb
    lcdFrame.fillRect(cx - 1, 8, 3, 10, c);             // mercury
    lcdFrame.fillCircle(cx, 20, 3, C_BG);               // bulb highlight ring
    lcdFrame.fillCircle(cx, 20, 2, c);
    for (int y = 6; y <= 14; y += 4) lcdFrame.drawFastHLine(cx + 5, y, 3, c);   // scale ticks
    left = cx - 8;
  }
  return left;
}

static void lcdHeart()
{
  if (!g_updateAvailable) return;
  bool big = heartBeatBig();
  int s = big ? 22 : 18, o = (22 - s) / 2;
  lcdIcon(big ? heartBig : heartSmall, 8, 8, 8 + o, 4 + o, s, s, rgb(240, 70, 90));
}

// "770mm" -> "770 мм" / "770 mm"; "1020hPa" -> "1020 гПа".
static String lcdPressureText(const String &p)
{
  int i = 0;
  while (i < (int)p.length() && (isdigit((uint8_t)p[i]) || p[i] == '.' || p[i] == '-')) i++;
  String num = p.substring(0, i), unit = p.substring(i);
  unit.trim();
  if (config_displayRussian)
  {
    if (unit.equalsIgnoreCase("mm")) unit = "мм";
    else if (unit.equalsIgnoreCase("hPa")) unit = "гПа";
  }
  return unit.length() ? num + " " + unit : num;
}

static String lcdTempText(bool withUnit)
{
  String t = tempForDisplay(weather_temp);
  t.replace("-", "\xE2\x88\x92");   // proper minus sign if the font has it
  if (!lcdGlyph(lcdFontB30, 0x2212)) t.replace("\xE2\x88\x92", "-");
  return withUnit ? t + "\xC2\xB0" + (config_imperial ? "F" : "C") : t;
}

// ---------------------------------------------------------------- screens
static void lcdPaintTime()
{
  struct tm ti;
  getLocalTime(&ti);
  lcdFrame.fillScreen(C_BG);

  static const char *const RU[] = { "ВОСКРЕСЕНЬЕ", "ПОНЕДЕЛЬНИК", "ВТОРНИК", "СРЕДА",
                                    "ЧЕТВЕРГ", "ПЯТНИЦА", "СУББОТА" };
  static const char *const EN[] = { "Sunday", "Monday", "Tuesday", "Wednesday",
                                    "Thursday", "Friday", "Saturday" };
  int iconsLeft = lcdStatusIcons();
  String day = config_displayRussian ? RU[ti.tm_wday] : EN[ti.tm_wday];
  // Left-aligned (after the update heart, when shown) so it keeps clear of the status icons.
  int dayX = g_updateAvailable ? 38 : 12;
  day = lcdFit(lcdFontR26, day, iconsLeft - 10 - dayX);
  lcdText(lcdFontR26, dayX, 28, day, C_DIM);
  lcdHeart();

  // Big time, seconds to its right in the same baseline.
  // Big HH:MM across (almost) the full width; seconds and AM/PM sit small
  // underneath, right-aligned to the time, so they cost no width.
  char hm[6], sub[12] = "";
  snprintf(hm, sizeof hm, "%02d:%02d", displayHour(ti.tm_hour), ti.tm_min);
  if (config_showSeconds) snprintf(sub, sizeof sub, ":%02d", ti.tm_sec);
  if (config_time12h) strlcat(sub, ti.tm_hour < 12 ? " AM" : " PM", sizeof sub);
  static const LcdFont *const TF[] = { &lcdFontTime112, &lcdFontTime104, &lcdFontTime96, &lcdFontTime84 };
  const LcdFont *tfp = TF[3];
  for (const LcdFont *f : TF)
    if (lcdDigits(*f, 0, 0, "00:00", 0, false) <= LW - 12) { tfp = f; break; }
  const LcdFont &tf = *tfp;
  int w = lcdDigits(tf, 0, 0, hm, 0, false);
  int x = (LW - w) / 2;
  int capH = lcdCapH(tf);
  const int top = 38, bottom = 176;             // between the day row and the rule
  int subH = sub[0] ? 12 + lcdCapH(lcdFontB30) : 0;
  int base = top + (bottom - top - capH - subH) / 2 + capH;
  lcdDigits(tf, x, base, hm, C_TEXT, true);
  if (sub[0]) lcdTextR(lcdFontB30, x + w - 4, base + subH, sub, C_DIM);

  lcdFrame.drawFastHLine(12, 182, LW - 24, C_RULE);

  // Bottom row: temperature + humidity on the left, date on the right.
  const int by = 222;
  int lx = 14;
  if (weather_valid && weather_temp != "N/A")
  {
    lx = lcdText(lcdFontB30, lx, by, lcdTempText(true), tempColor(tempForDisplay(weather_temp).toFloat()));
    if (weather_hum.length())
    {
      lcdDrop(lx + 18, by - 10, rgb(95, 170, 255));
      lx = lcdText(lcdFontR26, lx + 30, by, weather_hum, C_TEXT);
    }
  }
  else
    lx = lcdText(lcdFontR26, lx, by, "N/A", C_DIM);

  char db[12];
  int day_ = ti.tm_mday, mon = ti.tm_mon + 1, yr = ti.tm_year + 1900;
  snprintf(db, sizeof db, "%02d/%02d/%04d", config_dateUS ? mon : day_, config_dateUS ? day_ : mon, yr);
  const LcdFont &df = (lx + 16 + lcdTextWidth(lcdFontR26, db) <= 306) ? lcdFontR26 : lcdFontR20;
  lcdTextR(df, 306, by, db, C_DIM);

}

static void lcdPaintWeather()
{
  lcdFrame.fillScreen(C_BG);
  int iconsLeft = lcdStatusIcons();
  lcdHeart();

  String title = (config_displayRussian && config_displayCity.length()) ? config_displayCity : config_city;
  int maxTitle = 2 * (iconsLeft - 8 - 160);
  if (lcdTextWidth(lcdFontR26, title) > maxTitle && title.indexOf(',') > 0)
  {
    title = title.substring(0, title.indexOf(','));
    title.trim();
  }
  lcdTextC(lcdFontR26, 160, 28, lcdFit(lcdFontR26, title, maxTitle), C_TEXT);

  bool haveTemp = weather_valid && weather_temp != "N/A";
  const unsigned char *icon = (config_showWeatherIcon && haveTemp)
                                ? weatherIconForCode(weather_code, isNightNow()) : nullptr;
  if (haveTemp)
  {
    String num = lcdTempText(false);
    num.replace("\xE2\x88\x92", "-");                 // B64 only carries ASCII '-'
    String deg = "\xC2\xB0";
    String unit = config_imperial ? "F" : "C";
    int tw = lcdTextWidth(lcdFontB64, num) + lcdTextWidth(lcdFontB64, deg) + lcdTextWidth(lcdFontB64, unit);
    const int ICON = 96, GAP = 14;
    int total = icon ? ICON + GAP + tw : tw;
    int x = (LW - total) / 2;
    if (icon)
    {
      lcdIcon(icon, WEATHER_ICON_W, WEATHER_ICON_H, x, 42, ICON, ICON, iconColor(icon));
      x += ICON + GAP;
    }
    uint16_t tc = tempColor(tempForDisplay(weather_temp).toFloat());
    int base = 90 + lcdCapH(lcdFontB64) / 2;
    x = lcdText(lcdFontB64, x, base, num, tc);
    x = lcdText(lcdFontB64, x, base, deg, tc);
    lcdText(lcdFontB64, x, base, unit, tc);
  }
  else
    lcdTextC(lcdFontB64, 160, 90 + lcdCapH(lcdFontB64) / 2, "N/A", C_DIM);

  String cond = weather_valid ? weather_cond : "";
  cond.trim();
  lcdTextC(lcdFontR26, 160, 168, lcdFit(lcdFontR26, cond, LW - 16), C_TEXT);

  lcdFrame.drawFastHLine(12, 182, LW - 24, C_RULE);

  // Bottom: humidity / wind / pressure in three equal columns.
  const int by = 222;
  String hum = haveTemp && weather_hum.length() ? weather_hum : "N/A";
  String wind = haveTemp ? sanitizeWindForDisplay(weather_wind) + " " +
                  (config_imperial ? "mph" : (config_displayRussian ? "км/ч" : "km/h")) : "N/A";
  String press = haveTemp && weather_press.length() ? lcdPressureText(weather_press) : "N/A";
  const LcdFont &f = lcdFontR20;
  const int colW = LW / 3, ICW = 24;
  int cx;
  cx = colW / 2 - (ICW + lcdTextWidth(f, hum)) / 2;
  lcdDrop(cx + 7, by - 8, rgb(95, 170, 255));       lcdText(f, cx + ICW, by, hum, C_TEXT);
  cx = colW + colW / 2 - (ICW + lcdTextWidth(f, wind)) / 2;
  lcdWind(cx, by - 8, rgb(120, 215, 200));          lcdText(f, cx + ICW, by, wind, C_TEXT);
  cx = 2 * colW + colW / 2 - (ICW + lcdTextWidth(f, press)) / 2;
  lcdGauge(cx + 8, by - 8, rgb(190, 150, 255));     lcdText(f, cx + ICW, by, press, C_TEXT);

}

static void lcdPaintPressure()
{
  lcdFrame.fillScreen(C_BG);
  const uint16_t C_LINE = rgb(110, 200, 255), C_FILL = rgb(18, 50, 72);

  const uint8_t oldest = (pressureHistoryHead + PRESSURE_HISTORY_SIZE - pressureHistoryCount)
                           % PRESSURE_HISTORY_SIZE;
  // Plot whole units, like every pressure reading on the clock: a 765.4 mm
  // sample sits exactly on the 765 line, and MIN/MAX/delta agree with the trace.
  auto sample = [&](uint8_t i) -> int16_t {
    int16_t v = pressureDisplayDeci(pressureHistory[(oldest + i) % PRESSURE_HISTORY_SIZE]);
    return (int16_t)(lroundf(v / 10.0f) * 10);
  };
  int16_t minV = sample(0), maxV = minV;
  for (uint8_t i = 1; i < pressureHistoryCount; i++) { int16_t v = sample(i); minV = min(minV, v); maxV = max(maxV, v); }
  const int16_t STEP = 50;
  int16_t lo = (minV / STEP) * STEP, hi = ((maxV + STEP - 1) / STEP) * STEP;
  if (hi - lo < 100)
  {
    int16_t mid = (minV + maxV) / 2;
    lo = ((mid - 50) / STEP) * STEP; hi = lo + 100;
    if (minV < lo) { lo -= STEP; hi -= STEP; }
    if (maxV > hi) { lo += STEP; hi += STEP; }
  }
  int16_t newest = sample(pressureHistoryCount - 1), delta = newest - sample(0);
  String unit = config_pressure_mmhg ? (config_displayRussian ? "мм" : "mm")
                                     : (config_displayRussian ? "гПа" : "hPa");

  // Header: title, period, current value.
  lcdText(lcdFontR26, 12, 28, config_displayRussian ? "ДАВЛЕНИЕ" : "PRESSURE", C_TEXT);
  lcdHeart();
  int ux = lcdTextWidth(lcdFontR20, unit);
  int vx = 308 - ux - 6;
  lcdTextR(lcdFontB30, vx, 28, String((int)lroundf(newest / 10.0f)), C_LINE);
  lcdText(lcdFontR20, vx + 6, 28, unit, C_DIM);

  // Graph box.
  const int L = 56, R = 308, T = 46, B = 186;
  for (int k = 0; k <= 2; k++)
  {
    int y = T + (B - T) * k / 2;
    for (int x = L; x < R; x += 6) lcdFrame.drawFastHLine(x, y, 3, C_RULE);
  }
  for (int h = 12; h < 48; h += 12)
  {
    int x = L + (R - L) * h / 48;
    for (int y = T; y < B; y += 6) lcdFrame.drawFastVLine(x, y, 3, C_RULE);
  }
  lcdTextR(lcdFontR20, L - 8, T + 7, String((int)lroundf(hi / 10.0f)), C_DIM);
  lcdTextR(lcdFontR20, L - 8, (T + B) / 2 + 7, String((int)lroundf((lo + hi) / 20.0f)), C_DIM);
  lcdTextR(lcdFontR20, L - 8, B + 7, String((int)lroundf(lo / 10.0f)), C_DIM);
  lcdTextR(lcdFontR20, R, B + 22, config_displayRussian ? "48 Ч" : "48 H", C_DIM);

  // Trace: area fill, then a 2 px line; samples placed on the fixed 48 h axis.
  auto X = [&](int i) { return L + (int)((long)(R - L) * (PRESSURE_HISTORY_SIZE - pressureHistoryCount + i) / (PRESSURE_HISTORY_SIZE - 1)); };
  // Same mapping as the grid lines (lo -> B, hi -> T), rounded, so a value sits exactly on its line.
  auto Y = [&](int16_t v) { return B - (int)(((int32_t)(v - lo) * (B - T) + (hi - lo) / 2) / (hi - lo)); };
  for (uint8_t i = 1; i < pressureHistoryCount; i++)
  {
    int x0 = X(i - 1), x1 = X(i), y0 = Y(sample(i - 1)), y1 = Y(sample(i));
    for (int x = x0; x <= x1; x++)
    {
      int y = x1 == x0 ? y1 : y0 + (y1 - y0) * (x - x0) / (x1 - x0);
      lcdFrame.drawFastVLine(x, y, B - y, C_FILL);
    }
  }
  for (uint8_t i = 1; i < pressureHistoryCount; i++)
  {
    int x0 = X(i - 1), x1 = X(i), y0 = Y(sample(i - 1)), y1 = Y(sample(i));
    lcdFrame.drawLine(x0, y0, x1, y1, C_LINE);
    lcdFrame.drawLine(x0, y0 - 1, x1, y1 - 1, C_LINE);
  }
  int nx = X(pressureHistoryCount - 1), ny = Y(newest);
  lcdFrame.fillCircle(nx, ny, 4, C_BG);
  lcdFrame.fillCircle(nx, ny, 3, C_TEXT);

  // Footer: min, delta, max.
  const int fy = 230;
  int x = lcdText(lcdFontR20, 12, fy, config_displayRussian ? "МИН " : "MIN ", C_DIM);
  lcdText(lcdFontR20, x, fy, String((int)lroundf(minV / 10.0f)), rgb(120, 185, 255));
  String d = String((int)lroundf(delta / 10.0f));
  if (delta >= 0) d = "+" + d;
  int dw = 16 + 6 + lcdTextWidth(lcdFontR20, d);
  lcdDelta(160 - dw / 2, fy, 15, C_DIM);
  lcdText(lcdFontR20, 160 - dw / 2 + 22, fy, d, C_TEXT);
  String mx = String((int)lroundf(maxV / 10.0f));
  int mw = lcdTextWidth(lcdFontR20, mx);
  lcdText(lcdFontR20, 308 - mw, fy, mx, rgb(255, 175, 90));
  lcdTextR(lcdFontR20, 308 - mw, fy, config_displayRussian ? "МАКС " : "MAX ", C_DIM);

}

void lcdDrawTimeScreen()          { lcdRender(lcdPaintTime); }
void lcdDrawWeatherScreen()       { lcdRender(lcdPaintWeather); }
void lcdDrawPressureTrendScreen() { lcdRender(lcdPaintPressure); }

// GET /lcd.bmp: the current 320x240 frame as a 16-bit BMP (for checking the UI remotely).
void lcdServeBmp()
{
  if (!lcdFb || !lcdLastPaint) { server.send(503, "text/plain", "no LCD frame"); return; }
  uint8_t h[66] = { 'B', 'M' };
  auto le32 = [&](int o, uint32_t v) { for (int i = 0; i < 4; i++) h[o + i] = v >> (8 * i); };
  const uint32_t img = LW * LH * 2;
  le32(2, sizeof h + img); le32(10, sizeof h); le32(14, 40);
  le32(18, LW); le32(22, (uint32_t)(-LH));                  // negative height = top-down rows
  h[26] = 1; h[28] = 16; le32(30, 3); le32(34, img);         // BI_BITFIELDS
  le32(54, 0xF800); le32(58, 0x07E0); le32(62, 0x001F);
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.setContentLength(sizeof h + img);
  server.send(200, "image/bmp", "");
  WiFiClient c = server.client();
  c.write(h, sizeof h);
  for (lcdBandY = 0; lcdBandY < LH; lcdBandY += BH)   // re-render the last screen band by band
  {
    lcdLastPaint();
    c.write((const uint8_t *)lcdFb, LW * BH * 2);
  }
  lcdBandY = 0;
}
