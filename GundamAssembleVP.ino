/*
  ============================================================================
   VICTORY POINT TRACKER  -  for Gundam Assemble tabletop games
   Target: ESP32 "Cheap Yellow Display" (ESP32-2432S028R, 320x240 ILI9341 + XPT2046 touch)

   Unofficial fan-made tool. All graphics are original, drawn in code.

   Display modes (choose in the Settings screen, remembered after power-off):
     RED   - whole screen is the Red team tracker  (one CYD per team)
     BLUE  - whole screen is the Blue team tracker
     BOTH  - split screen, Red left / Blue right   (one CYD for the table)

   Controls:
     -1 / +1 buttons ......... change Victory Points (hold to repeat)
     PHASE box (top) ......... advance the phase (1..9, then wraps to 1)
     Menu button ............. Settings: display mode, current phase, new game, display test
   Highest score after the last phase wins, so team colours never change.
  ============================================================================
*/
#include <Arduino.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>
#include <Preferences.h>
#include <math.h>

// ---------------------------------------------------------------------------
// Hardware: touch controller lives on its own SPI bus on the CYD
// ---------------------------------------------------------------------------
#define XPT2046_IRQ  36
#define XPT2046_MOSI 32
#define XPT2046_MISO 39
#define XPT2046_CLK  25
#define XPT2046_CS   33

// Raw touch calibration. If taps land in the wrong place, open the Serial
// Monitor (115200 baud), tap the screen corners and adjust these numbers.
#define TS_MINX 200
#define TS_MAXX 3700
#define TS_MINY 240
#define TS_MAXY 3800
#define TS_FLIP_X 0   // set to 1 if left/right touches are mirrored
#define TS_FLIP_Y 0   // set to 1 if up/down touches are mirrored

// Colour order / inversion / gamma are set on the board: Settings > DISPLAY TEST

#ifndef TFT_BL
#define TFT_BL 21
#endif

// ---------------------------------------------------------------------------
// Colours
// ---------------------------------------------------------------------------
#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

const uint16_t C_BG    = RGB(6, 8, 14);
const uint16_t C_PANEL = RGB(22, 26, 36);
const uint16_t C_LINE  = RGB(60, 68, 88);
const uint16_t C_TEXT  = RGB(235, 238, 244);
const uint16_t C_MUTED = RGB(130, 140, 160);
const uint16_t C_GOLD  = RGB(255, 196, 40);
const uint16_t C_OK    = RGB(60, 210, 120);

struct Palette {
  uint16_t main, dark, deep, accent;
  const char* name;
};
const Palette TEAM[2] = {
  { RGB(232, 36, 48),  RGB(120, 14, 22), RGB(38, 6, 10),  RGB(255, 150, 60), "RED"  },
  { RGB(40, 124, 255), RGB(16, 54, 132), RGB(6, 16, 44),  RGB(100, 225, 255), "BLUE" },
};

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
#define MAX_VP 200   // highest score per team

enum Mode : uint8_t { MODE_RED = 0, MODE_BLUE = 1, MODE_DUEL = 2 };
enum Screen : uint8_t { SCR_GAME, SCR_MENU, SCR_DISPLAY };

// Display tuning, changeable live on the Settings > DISPLAY TEST page (saved per board)
// Defaults = what worked on the owner's CYD batch (BGR + inverted + gamma A)
#define DEFAULT_BGR   1
#define DEFAULT_INV   1
#define DEFAULT_GAMMA 0
uint8_t dispBgr   = DEFAULT_BGR;     // 0 = RGB, 1 = BGR colour order
uint8_t dispInv   = DEFAULT_INV;     // 1 = inverted colours
uint8_t dispGamma = DEFAULT_GAMMA;   // 0 = gamma table A, 1 = gamma table B

// Gamma tables from TFT_eSPI: A = ILI9341_DRIVER, B = ILI9341_2_DRIVER
const uint8_t GAMMA_P[2][15] = {
  { 0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1, 0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00 },
  { 0x0F, 0x2A, 0x28, 0x08, 0x0E, 0x08, 0x54, 0xA9, 0x43, 0x0A, 0x0F, 0x00, 0x00, 0x00, 0x00 },
};
const uint8_t GAMMA_N[2][15] = {
  { 0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1, 0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F },
  { 0x00, 0x15, 0x17, 0x07, 0x11, 0x06, 0x2B, 0x56, 0x3C, 0x05, 0x10, 0x0F, 0x3F, 0x3F, 0x0F },
};

uint8_t mode    = MODE_DUEL;
uint8_t roundNo = 1;   // current phase
uint8_t score[2] = { 0, 0 };
Screen  screen  = SCR_GAME;
uint32_t resetArmedUntil = 0;

struct Btn {
  int x, y, w, h;
  bool hit(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

struct Layout {
  int sx, sy, sw, sh;   // score sprite
  int ex, ey, er;       // emblem centre + radius
  Btn minus, plus;
};

Btn btnRound, btnMenu;

const Btn M_MODE[3] = { { 10, 58, 96, 40 }, { 112, 58, 96, 40 }, { 214, 58, 96, 40 } };
const Btn M_PMINUS  = { 70, 124, 60, 40 };
const Btn M_PPLUS   = { 190, 124, 60, 40 };

// Hold-to-repeat for score buttons
enum RepeatKind : uint8_t { REP_NONE, REP_SCORE };
RepeatKind repKind = REP_NONE;
uint8_t repTeam = 0;
int repDelta = 0;
Btn repBtn = { 0, 0, 0, 0 };
uint32_t repNext = 0;
uint16_t repCount = 0;
const Btn M_RESET   = { 6, 182, 142, 52 };
const Btn M_DISPLAY = { 154, 182, 78, 52 };
const Btn M_BACK    = { 238, 182, 76, 52 };

// Display test page
const Btn D_ORDER[2] = { { 120, 56, 94, 38 }, { 220, 56, 94, 38 } };
const Btn D_INV[2]   = { { 120, 100, 94, 38 }, { 220, 100, 94, 38 } };
const Btn D_GAMMA[2] = { { 120, 144, 94, 38 }, { 220, 144, 94, 38 } };
const Btn D_BACK     = { 6, 194, 100, 42 };

TFT_eSPI tft;
TFT_eSprite spr(&tft);
SPIClass touchSPI(VSPI);
XPT2046_Touchscreen ts(XPT2046_CS, XPT2046_IRQ);
Preferences prefs;

// ---------------------------------------------------------------------------
// Persistence
// ---------------------------------------------------------------------------
void loadState() {
  mode     = prefs.getUChar("mode", MODE_DUEL);
  roundNo  = prefs.getUChar("round", 1);
  score[0] = prefs.getUChar("red", 0);
  score[1] = prefs.getUChar("blue", 0);
  if (mode > MODE_DUEL) mode = MODE_DUEL;
  if (roundNo < 1 || roundNo > 9) roundNo = 1;
  if (score[0] > MAX_VP) score[0] = 0;
  if (score[1] > MAX_VP) score[1] = 0;
  dispBgr   = prefs.getUChar("dbgr", DEFAULT_BGR) ? 1 : 0;
  dispInv   = prefs.getUChar("dinv", DEFAULT_INV) ? 1 : 0;
  dispGamma = prefs.getUChar("dgam", DEFAULT_GAMMA) ? 1 : 0;
}

void saveDisplay() {
  prefs.putUChar("dbgr", dispBgr);
  prefs.putUChar("dinv", dispInv);
  prefs.putUChar("dgam", dispGamma);
}

// Push colour order, inversion and gamma straight to the ILI9341 controller
void applyDisplay() {
  tft.writecommand(0x36);                        // MADCTL, rotation 1 = MV
  tft.writedata(0x20 | (dispBgr ? 0x08 : 0x00));
  tft.invertDisplay(dispInv);
  tft.writecommand(0xE0);
  for (uint8_t i = 0; i < 15; i++) tft.writedata(GAMMA_P[dispGamma][i]);
  tft.writecommand(0xE1);
  for (uint8_t i = 0; i < 15; i++) tft.writedata(GAMMA_N[dispGamma][i]);
}

bool dirty = false;
uint32_t dirtyAt = 0;

// Batch rapid changes (hold-to-repeat) into one flash write
void saveSoon() {
  dirty = true;
  dirtyAt = millis();
}

void saveState() {
  dirty = false;
  prefs.putUChar("mode", mode);
  prefs.putUChar("round", roundNo);
  prefs.putUChar("red", score[0]);
  prefs.putUChar("blue", score[1]);
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------
Layout layoutFor(uint8_t t) {
  Layout L;
  if (mode != MODE_DUEL) {
    L.sx = 140; L.sy = 52;  L.sw = 172; L.sh = 118;
    L.ex = 70;  L.ey = 102; L.er = 54;
    L.minus = { 6, 178, 92, 58 };
    L.plus  = { 104, 178, 150, 58 };
  } else {
    int x0 = (t == 0) ? 0 : 162;
    L.sx = x0 + 4;  L.sy = 86;  L.sw = 150; L.sh = 80;
    L.ex = x0 + 79; L.ey = 58;  L.er = 24;
    L.minus = { x0 + 4, 186, 58, 50 };
    L.plus  = { x0 + 66, 186, 88, 50 };
  }
  return L;
}

bool teamActive(uint8_t t) { return mode == MODE_DUEL || mode == t; }

// ---------------------------------------------------------------------------
// Drawing primitives
// ---------------------------------------------------------------------------
// Rectangle with two cut corners (top-left, bottom-right) - "armour plate" look
void panel(int x, int y, int w, int h, int c, uint16_t fill, uint16_t edge, uint16_t bg) {
  tft.fillRect(x, y, w, h, fill);
  if (c > 0) {
    tft.fillTriangle(x, y, x + c, y, x, y + c, bg);
    tft.fillTriangle(x + w - 1, y + h - 1, x + w - 1 - c, y + h - 1, x + w - 1, y + h - 1 - c, bg);
  }
  tft.drawLine(x + c, y, x + w - 1, y, edge);
  tft.drawLine(x + w - 1, y, x + w - 1, y + h - 1 - c, edge);
  tft.drawLine(x + w - 1, y + h - 1 - c, x + w - 1 - c, y + h - 1, edge);
  tft.drawLine(x + w - 1 - c, y + h - 1, x, y + h - 1, edge);
  tft.drawLine(x, y + h - 1, x, y + c, edge);
  tft.drawLine(x, y + c, x + c, y, edge);
}

void hazard(int x, int y, int w, int h, uint16_t c1, uint16_t c2) {
  tft.setViewport(x, y, w, h);
  tft.fillRect(0, 0, w, h, c2);
  for (int i = -h; i < w; i += 12) {
    tft.fillTriangle(i, h, i + h, 0, i + h + 6, 0, c1);
    tft.fillTriangle(i, h, i + h + 6, 0, i + 6, h, c1);
  }
  tft.resetViewport();
}

void hexagon(int cx, int cy, int r, uint16_t col) {
  int px[6], py[6];
  for (int i = 0; i < 6; i++) {
    float a = (-90 + 60 * i) * DEG_TO_RAD;
    px[i] = cx + lroundf(r * cosf(a));
    py[i] = cy + lroundf(r * sinf(a));
  }
  for (int i = 0; i < 6; i++) {
    int j = (i + 1) % 6;
    tft.fillTriangle(cx, cy, px[i], py[i], px[j], py[j], col);
  }
}

void hexOutline(int cx, int cy, int r, uint16_t col) {
  int px[6], py[6];
  for (int i = 0; i < 6; i++) {
    float a = (-90 + 60 * i) * DEG_TO_RAD;
    px[i] = cx + lroundf(r * cosf(a));
    py[i] = cy + lroundf(r * sinf(a));
  }
  for (int i = 0; i < 6; i++) {
    int j = (i + 1) % 6;
    tft.drawLine(px[i], py[i], px[j], py[j], col);
  }
}

// Thick upward chevron, apex at (cx, cy - s/2)
void chevron(int cx, int cy, int s, int t, uint16_t col) {
  int ax = cx - s, ay = cy + s / 2, bx = cx, by = cy - s / 2, rx = cx + s;
  tft.fillTriangle(ax, ay, bx, by, bx, by + t, col);
  tft.fillTriangle(ax, ay, bx, by + t, ax, ay + t, col);
  tft.fillTriangle(rx, ay, bx, by, bx, by + t, col);
  tft.fillTriangle(rx, ay, bx, by + t, rx, ay + t, col);
}

// Four-point star
void star4(int cx, int cy, int R, int ri, uint16_t col) {
  for (int i = 0; i < 4; i++) {
    float a = i * HALF_PI - HALF_PI;
    int ox = cx + lroundf(R * cosf(a)), oy = cy + lroundf(R * sinf(a));
    const float q = PI / 4;
    int ax = cx + lroundf(ri * cosf(a - q)), ay = cy + lroundf(ri * sinf(a - q));
    int bx = cx + lroundf(ri * cosf(a + q)), by = cy + lroundf(ri * sinf(a + q));
    tft.fillTriangle(cx, cy, ox, oy, ax, ay, col);
    tft.fillTriangle(cx, cy, ox, oy, bx, by, col);
  }
}

// Team crest. Red = "Assault" triple chevron, Blue = "Vanguard" star compass.
void drawEmblem(uint8_t t, int cx, int cy, int r) {
  const Palette& P = TEAM[t];
  int b = max(2, r / 12);
  hexagon(cx, cy, r, P.main);
  hexagon(cx, cy, r - b, P.dark);
  hexagon(cx, cy, r - 2 * b, P.deep);
  hexOutline(cx, cy, r - 4 * b, P.dark);

  if (t == 0) {
    int s = r * 45 / 100, th = max(3, r / 7);
    chevron(cx, cy - r * 42 / 100, s, th, P.accent);
    chevron(cx, cy - r * 8 / 100, s, th, P.main);
    chevron(cx, cy + r * 26 / 100, s, th, P.dark);
  } else {
    int rr = r * 40 / 100;
    tft.drawCircle(cx, cy, rr, P.main);
    tft.drawCircle(cx, cy, rr - 1, P.main);
    star4(cx, cy, r * 64 / 100, max(3, r * 15 / 100), P.accent);
    star4(cx, cy, r * 34 / 100, max(2, r * 8 / 100), P.main);
    tft.fillCircle(cx, cy, max(2, r / 10), P.deep);
  }
}

void bigLabel(const Btn& b, const char* label, uint16_t txt, uint16_t bg) {
  tft.setFreeFont(&FreeSansBold18pt7b);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(txt, bg);
  tft.drawString(label, b.x + b.w / 2, b.y + b.h / 2 - 2);
}

void button(const Btn& b, const char* label, uint16_t fill, uint16_t edge, uint16_t txt,
            bool pressed = false, uint16_t bg = C_BG, bool big = true) {
  int c = min(b.h / 4, 12);
  uint16_t f = pressed ? edge : fill;
  uint16_t t = pressed ? C_BG : txt;
  panel(b.x, b.y, b.w, b.h, c, f, edge, bg);
  if (!pressed) tft.drawFastHLine(b.x + c + 3, b.y + 3, b.w / 3, edge);  // accent notch
  if (big) {
    bigLabel(b, label, t, f);
  } else {
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(t, f);
    tft.drawString(label, b.x + b.w / 2, b.y + b.h / 2, 4);
  }
}

// ---------------------------------------------------------------------------
// Game screen pieces
// ---------------------------------------------------------------------------
void ensureSprite(int w, int h) {
  if (spr.created() && spr.width() == w && spr.height() == h) return;
  if (spr.created()) spr.deleteSprite();
  spr.setColorDepth(16);
  spr.createSprite(w, h);
}

void drawScore(uint8_t t) {
  Layout L = layoutFor(t);
  const Palette& P = TEAM[t];
  ensureSprite(L.sw, L.sh);

  spr.fillSprite(C_BG);
  for (int y = 1; y < L.sh; y += 4) spr.drawFastHLine(0, y, L.sw, P.deep);   // scanlines
  // HUD corner brackets
  uint16_t bc = P.dark;
  int k = 10;
  spr.drawFastHLine(0, 0, k, bc);              spr.drawFastVLine(0, 0, k, bc);
  spr.drawFastHLine(L.sw - k, 0, k, bc);       spr.drawFastVLine(L.sw - 1, 0, k, bc);
  spr.drawFastHLine(0, L.sh - 1, k, bc);       spr.drawFastVLine(0, L.sh - k, k, bc);
  spr.drawFastHLine(L.sw - k, L.sh - 1, k, bc); spr.drawFastVLine(L.sw - 1, L.sh - k, k, bc);

  char num[5];
  snprintf(num, sizeof num, "%u", score[t]);
  uint8_t font = (spr.textWidth(num, 8) <= L.sw - 8) ? 8 : 7;   // 3 digits may need the narrower font
  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(P.dark);
  spr.drawString(num, L.sw / 2 + 3, L.sh / 2 + 4, font);   // drop shadow
  spr.setTextColor(P.main);
  spr.drawString(num, L.sw / 2, L.sh / 2 + 1, font);
  spr.pushSprite(L.sx, L.sy);
}

// Split-screen only: red-vs-blue tug-of-war bar showing who is ahead
void drawLeadBar() {
  if (mode != MODE_DUEL) return;
  const int x = 8, y = 170, w = 304, h = 10;
  int total = score[0] + score[1];
  int rw = total ? (w * score[0] + total / 2) / total : w / 2;
  tft.fillRect(x, y, rw, h, TEAM[0].main);
  tft.fillRect(x + rw, y, w - rw, h, TEAM[1].main);
  tft.drawFastVLine(160, y - 3, h + 6, C_TEXT);   // centre mark
}

uint16_t headerBgAtRound() { return mode == MODE_DUEL ? C_BG : TEAM[mode].deep; }

void drawRound() {
  uint16_t bg = headerBgAtRound();
  panel(btnRound.x, btnRound.y, btnRound.w, btnRound.h, 6, C_BG, C_GOLD, bg);
  char num[4];
  snprintf(num, sizeof num, "%u", roundNo);
  int w1 = tft.textWidth("PHASE ", 2), w2 = tft.textWidth(num, 2);
  int x = btnRound.x + (btnRound.w - w1 - w2) / 2;
  int y = btnRound.y + btnRound.h / 2;
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString("PHASE ", x, y, 2);
  tft.setTextColor(C_GOLD, C_BG);
  tft.drawString(num, x + w1, y, 2);
}

void drawMenuBtn(bool pressed = false) {
  uint16_t bg = C_BG;
  uint16_t fill = pressed ? C_LINE : C_PANEL;
  panel(btnMenu.x, btnMenu.y, btnMenu.w, btnMenu.h, min(btnMenu.h / 4, 10), fill, C_LINE, bg);
  bool small = btnMenu.h < 30;
  int lw = small ? 18 : 24, th = small ? 2 : 3, sp = small ? 5 : 7;
  int cx = btnMenu.x + btnMenu.w / 2, cy = btnMenu.y + btnMenu.h / 2;
  for (int i = -1; i <= 1; i++) tft.fillRect(cx - lw / 2, cy + i * sp - th / 2, lw, th, C_TEXT);
}

void drawTeamButtons(uint8_t t, int pressedDir = 0) {
  Layout L = layoutFor(t);
  const Palette& P = TEAM[t];
  button(L.minus, "-1", C_PANEL, P.dark, C_TEXT, pressedDir < 0);
  button(L.plus, "+1", P.dark, P.main, C_TEXT, pressedDir > 0);
}

void drawHeaderSingle(uint8_t t) {
  const Palette& P = TEAM[t];
  tft.fillRectHGradient(0, 0, 320, 30, P.dark, P.deep);
  tft.drawFastHLine(0, 30, 320, P.main);
  tft.drawFastHLine(0, 31, 320, P.dark);
  hazard(184, 5, 58, 20, P.main, P.deep);

  char buf[16];
  snprintf(buf, sizeof buf, "%s TEAM", P.name);
  tft.setFreeFont(&FreeSansBoldOblique12pt7b);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(C_TEXT);
  tft.drawString(buf, 10, 14);
}

void drawHeaderDuel() {
  tft.fillRectHGradient(0, 0, 160, 28, TEAM[0].dark, C_BG);
  tft.fillRectHGradient(160, 0, 160, 28, C_BG, TEAM[1].dark);
  tft.drawFastHLine(0, 28, 160, TEAM[0].main);
  tft.drawFastHLine(160, 28, 160, TEAM[1].main);

  tft.setFreeFont(&FreeSansBoldOblique12pt7b);
  tft.setTextColor(C_TEXT);
  tft.setTextDatum(ML_DATUM);
  tft.drawString("RED", 8, 13);
  tft.setTextDatum(MR_DATUM);
  tft.drawString("BLUE", 312, 13);

  // centre divider with a small diamond
  tft.drawFastVLine(160, 32, 208, C_LINE);
  tft.fillTriangle(160, 120, 155, 128, 165, 128, C_LINE);
  tft.fillTriangle(160, 136, 155, 128, 165, 128, C_LINE);
}

void drawTeamStatic(uint8_t t) {
  Layout L = layoutFor(t);
  if (mode != MODE_DUEL) {
    tft.drawCircle(L.ex, L.ey, L.er + 8, C_PANEL);
    tft.drawCircle(L.ex, L.ey, L.er + 12, C_PANEL);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(C_MUTED, C_BG);
    tft.drawString("VICTORY POINTS", 140, 33, 2);
  }
  drawEmblem(t, L.ex, L.ey, L.er);
  drawTeamButtons(t);
}

void drawGame() {
  screen = SCR_GAME;
  tft.fillScreen(C_BG);
  if (mode == MODE_DUEL) {
    btnRound = { 92, 2, 70, 24 };
    btnMenu  = { 166, 2, 52, 24 };
    drawHeaderDuel();
  } else {
    btnRound = { 244, 3, 72, 24 };
    btnMenu  = { 260, 178, 54, 58 };
    drawHeaderSingle(mode);
  }
  for (uint8_t t = 0; t < 2; t++) {
    if (!teamActive(t)) continue;
    drawTeamStatic(t);
    drawScore(t);
  }
  drawLeadBar();
  drawRound();
  drawMenuBtn();
}

void changeScore(uint8_t t, int d) {
  int v = constrain((int)score[t] + d, 0, MAX_VP);
  if (v == score[t]) return;
  score[t] = v;
  saveSoon();
  drawScore(t);
  drawLeadBar();
}

void changePhase(int d) {
  int p = constrain((int)roundNo + d, 1, 9);
  if (p == roundNo) return;
  roundNo = p;
  saveState();
  drawPhaseValue();
}

void startRepeat(RepeatKind k, uint8_t t, int d, const Btn& b) {
  repKind = k;
  repTeam = t;
  repDelta = d;
  repBtn = b;
  repNext = millis() + 450;   // hold this long before repeating starts
  repCount = 0;
}

void serviceRepeat(int x, int y) {
  if (repKind == REP_NONE || millis() < repNext) return;
  if (!repBtn.hit(x, y)) { repKind = REP_NONE; return; }   // finger slid off the button
  changeScore(repTeam, repDelta);
  repCount++;
  repNext = millis() + (repCount > 10 ? 50 : 120);         // speeds up after 10 steps
}

// ---------------------------------------------------------------------------
// Settings screen
// ---------------------------------------------------------------------------
void drawModeButtons() {
  const char* labels[3] = { "RED", "BLUE", "BOTH" };
  for (int i = 0; i < 3; i++) {
    bool sel = mode == i;
    uint16_t edge = i == 2 ? C_GOLD : TEAM[i].main;
    uint16_t fill = sel ? (i == 2 ? C_GOLD : TEAM[i].main) : C_PANEL;
    uint16_t txt  = sel ? (i == 2 ? C_BG : C_TEXT) : C_MUTED;
    int c = 10;
    panel(M_MODE[i].x, M_MODE[i].y, M_MODE[i].w, M_MODE[i].h, c, fill, edge, C_BG);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(txt, fill);
    tft.drawString(labels[i], M_MODE[i].x + M_MODE[i].w / 2, M_MODE[i].y + M_MODE[i].h / 2, 4);
  }
}

void drawPhaseValue() {
  tft.fillRect(132, 124, 56, 40, C_BG);
  char buf[4];
  snprintf(buf, sizeof buf, "%u", roundNo);
  tft.setFreeFont(&FreeSansBold18pt7b);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_GOLD, C_BG);
  tft.drawString(buf, 160, 142);
}

void drawResetBtn(const char* note = nullptr) {
  bool armed = resetArmedUntil != 0;
  if (note) {
    button(M_RESET, note, RGB(10, 60, 30), C_OK, C_TEXT, false, C_BG, false);
  } else if (armed) {
    button(M_RESET, "CONFIRM?", TEAM[0].dark, C_GOLD, C_GOLD, false, C_BG, false);
  } else {
    button(M_RESET, "NEW GAME", C_PANEL, TEAM[0].main, C_TEXT, false, C_BG, false);
  }
}

void drawDisplayBtn(bool pressed = false);

void drawMenu() {
  screen = SCR_MENU;
  tft.fillScreen(C_BG);
  tft.fillRectHGradient(0, 0, 320, 30, C_PANEL, C_BG);
  tft.drawFastHLine(0, 30, 320, C_LINE);
  hazard(228, 6, 84, 18, TEAM[0].dark, TEAM[1].dark);
  tft.setFreeFont(&FreeSansBoldOblique12pt7b);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(C_TEXT);
  tft.drawString("SETTINGS", 10, 14);

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString("THIS SCREEN SHOWS", 10, 39, 2);
  tft.drawString("CURRENT PHASE", 10, 105, 2);

  drawModeButtons();
  button(M_PMINUS, "-", C_PANEL, C_LINE, C_TEXT);
  button(M_PPLUS, "+", C_PANEL, C_LINE, C_TEXT);
  drawPhaseValue();
  drawResetBtn();
  drawDisplayBtn();
  button(M_BACK, "BACK", C_PANEL, C_GOLD, C_TEXT, false, C_BG, false);
}

void drawDisplayBtn(bool pressed) {
  uint16_t fill = pressed ? C_LINE : C_PANEL;
  panel(M_DISPLAY.x, M_DISPLAY.y, M_DISPLAY.w, M_DISPLAY.h, 10, fill, C_LINE, C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_TEXT, fill);
  int cx = M_DISPLAY.x + M_DISPLAY.w / 2, cy = M_DISPLAY.y + M_DISPLAY.h / 2;
  tft.drawString("DISPLAY", cx, cy - 8, 2);
  tft.drawString("TEST", cx, cy + 9, 2);
}

// ---------------------------------------------------------------------------
// Display test page: colour swatches + live colour fixes
// ---------------------------------------------------------------------------
void choice(const Btn& b, const char* label, bool sel) {
  uint16_t fill = sel ? C_GOLD : C_PANEL;
  panel(b.x, b.y, b.w, b.h, 8, fill, sel ? C_GOLD : C_LINE, C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(sel ? C_BG : C_MUTED, fill);
  tft.drawString(label, b.x + b.w / 2, b.y + b.h / 2, 2);
}

void drawDisplayChoices() {
  choice(D_ORDER[0], "RGB", dispBgr == 0);
  choice(D_ORDER[1], "BGR", dispBgr == 1);
  choice(D_INV[0], "NORMAL", dispInv == 0);
  choice(D_INV[1], "INVERTED", dispInv == 1);
  choice(D_GAMMA[0], "GAMMA A", dispGamma == 0);
  choice(D_GAMMA[1], "GAMMA B", dispGamma == 1);
}

void drawDisplayTest() {
  screen = SCR_DISPLAY;
  tft.fillScreen(C_BG);
  struct Sw { uint16_t c; const char* name; };
  const Sw sw[7] = { { RGB(255, 0, 0), "RED" },  { RGB(0, 255, 0), "GREEN" }, { RGB(0, 0, 255), "BLUE" },
                     { RGB(255, 255, 255), "WHITE" }, { TEAM[0].main, "TEAM R" }, { TEAM[1].main, "TEAM B" },
                     { C_GOLD, "GOLD" } };
  for (int i = 0; i < 7; i++) {
    int x = 4 + i * 45;
    tft.fillRect(x, 4, 42, 32, sw[i].c);
    tft.drawRect(x, 4, 42, 32, C_LINE);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(C_MUTED, C_BG);
    tft.drawString(sw[i].name, x + 21, 39, 1);
  }
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString("COLOUR ORDER", 6, 75, 2);
  tft.drawString("COLOURS", 6, 119, 2);
  tft.drawString("GAMMA", 6, 163, 2);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString("Pick what makes the", 118, 205, 2);
  tft.drawString("swatches match their names", 118, 223, 2);
  drawDisplayChoices();
  button(D_BACK, "BACK", C_PANEL, C_GOLD, C_TEXT, false, C_BG, false);
}

void displayTap(int x, int y) {
  bool changed = true;
  if      (D_ORDER[0].hit(x, y)) dispBgr = 0;
  else if (D_ORDER[1].hit(x, y)) dispBgr = 1;
  else if (D_INV[0].hit(x, y))   dispInv = 0;
  else if (D_INV[1].hit(x, y))   dispInv = 1;
  else if (D_GAMMA[0].hit(x, y)) dispGamma = 0;
  else if (D_GAMMA[1].hit(x, y)) dispGamma = 1;
  else changed = false;

  if (changed) {
    applyDisplay();
    saveDisplay();
    drawDisplayChoices();
    Serial.printf("display: order=%s invert=%d gamma=%c\n", dispBgr ? "BGR" : "RGB", dispInv, dispGamma ? 'B' : 'A');
  } else if (D_BACK.hit(x, y)) {
    drawMenu();
  }
}

void flash(const Btn& b, const char* label, uint16_t fill, uint16_t edge, uint16_t txt, bool big = true) {
  button(b, label, fill, edge, txt, true, C_BG, big);
  delay(70);
  button(b, label, fill, edge, txt, false, C_BG, big);
}

void menuTap(int x, int y) {
  for (uint8_t i = 0; i < 3; i++) {
    if (M_MODE[i].hit(x, y)) {
      if (mode != i) { mode = i; saveState(); drawModeButtons(); }
      return;
    }
  }
  if (M_PMINUS.hit(x, y)) {
    flash(M_PMINUS, "-", C_PANEL, C_LINE, C_TEXT);
    changePhase(-1);
  } else if (M_PPLUS.hit(x, y)) {
    flash(M_PPLUS, "+", C_PANEL, C_LINE, C_TEXT);
    changePhase(1);
  } else if (M_RESET.hit(x, y)) {
    if (resetArmedUntil && millis() < resetArmedUntil) {
      score[0] = score[1] = 0;
      roundNo = 1;
      saveState();
      resetArmedUntil = 0;
      drawResetBtn("CLEARED");
      delay(700);
      drawResetBtn();
    } else {
      resetArmedUntil = millis() + 3000;
      drawResetBtn();
    }
  } else if (M_DISPLAY.hit(x, y)) {
    resetArmedUntil = 0;
    drawDisplayBtn(true);
    delay(80);
    drawDisplayTest();
  } else if (M_BACK.hit(x, y)) {
    resetArmedUntil = 0;
    drawGame();
  }
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------
int lastRawX = 0, lastRawY = 0;

bool readTouch(int& x, int& y) {
  if (!ts.touched()) return false;
  TS_Point p = ts.getPoint();
  x = map(p.x, TS_MINX, TS_MAXX, 0, 319);
  y = map(p.y, TS_MINY, TS_MAXY, 0, 239);
  if (TS_FLIP_X) x = 319 - x;
  if (TS_FLIP_Y) y = 239 - y;
  x = constrain(x, 0, 319);
  y = constrain(y, 0, 239);
  lastRawX = p.x;
  lastRawY = p.y;
  return true;
}

void gameTap(int x, int y) {
  if (btnMenu.hit(x, y)) {
    drawMenuBtn(true);
    delay(80);
    drawMenu();
    return;
  }
  if (btnRound.hit(x, y)) {
    roundNo = roundNo >= 9 ? 1 : roundNo + 1;
    saveState();
    drawRound();
    return;
  }
  for (uint8_t t = 0; t < 2; t++) {
    if (!teamActive(t)) continue;
    Layout L = layoutFor(t);
    int d = L.plus.hit(x, y) ? 1 : (L.minus.hit(x, y) ? -1 : 0);
    if (d) {
      drawTeamButtons(t, d);
      delay(60);
      drawTeamButtons(t, 0);
      startRepeat(REP_SCORE, t, d, d > 0 ? L.plus : L.minus);
      changeScore(t, d);
      return;
    }
  }
}

void splash() {
  tft.fillScreen(C_BG);
  hazard(0, 0, 320, 10, TEAM[0].dark, C_BG);
  hazard(0, 230, 320, 10, TEAM[1].dark, C_BG);
  drawEmblem(0, 112, 78, 44);
  drawEmblem(1, 208, 78, 44);
  tft.setFreeFont(&FreeSansBoldOblique12pt7b);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_TEXT);
  tft.drawString("GUNDAM ASSEMBLE", 160, 150);
  tft.setTextColor(C_GOLD);
  tft.drawString("VICTORY POINTS", 160, 178, 4);
  tft.setTextColor(C_MUTED);
  tft.drawString("unofficial fan tracker", 160, 206, 2);
  uint32_t until = millis() + 2000;
  while (millis() < until && !ts.touched()) delay(10);
  while (ts.touched()) delay(10);
}

// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);

  touchSPI.begin(XPT2046_CLK, XPT2046_MISO, XPT2046_MOSI, XPT2046_CS);
  ts.begin(touchSPI);
  ts.setRotation(1);

  tft.init();
  tft.setRotation(1);
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);

  prefs.begin("gavp", false);
  loadState();
  applyDisplay();   // per-board colour fixes from the DISPLAY TEST page

  splash();
  drawGame();
}

void loop() {
  static bool held = false;
  static uint32_t lastDown = 0;
  uint32_t now = millis();
  int x, y;

  if (readTouch(x, y)) {
    lastDown = now;
    if (!held) {
      held = true;
      Serial.printf("tap raw=(%d,%d) -> screen=(%d,%d)\n", lastRawX, lastRawY, x, y);
      if (screen == SCR_GAME) gameTap(x, y);
      else if (screen == SCR_MENU) menuTap(x, y);
      else displayTap(x, y);
      lastDown = millis();
    } else {
      serviceRepeat(x, y);
    }
  } else if (held && now - lastDown > 90) {
    held = false;   // finger lifted (with a little debounce)
    repKind = REP_NONE;
  }

  if (dirty && millis() - dirtyAt > 1500) saveState();

  if (resetArmedUntil && millis() > resetArmedUntil) {
    resetArmedUntil = 0;
    if (screen == SCR_MENU) drawResetBtn();
  }
  delay(5);
}
