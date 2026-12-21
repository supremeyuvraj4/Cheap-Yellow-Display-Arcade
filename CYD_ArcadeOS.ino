// ============================================================================
// ARCADE OS for ESP32-2432S028R (Cheap Yellow Display / CYD Dual-USB)
// Ported & upgraded from esp32-oled-console (MicroPython SSD1306)
//
// Features:
//   - Vibrant 320x240 color TFT Horizontal Carousel Home Menu
//   - 7 Apps: SNAKE (with on-screen D-Pad!), PONG, BREAKOUT, FLAPPY,
//             SPACE, CALC, CALIB (5-point touch calibration)
//   - Persistent High Scores & Touch Calibration via ESP32 Preferences (NVS)
//   - Flicker-free dirty-rect rendering
//   - Uses TFT_eSPI (HSPI), TFT_eWidget, and XPT2046_Touchscreen (VSPI)
// ============================================================================

#include <SPI.h>
#include <TFT_eSPI.h>
#include <TFT_eWidget.h>
#include <XPT2046_Touchscreen.h>
#include <Preferences.h>
#include <math.h>
#include <stdlib.h>

// ---------------- Hardware Pins (witnessmenow CYD PINS.md) ----------------
#define XPT2046_IRQ  36
#define XPT2046_MOSI 32
#define XPT2046_MISO 39
#define XPT2046_CLK  25
#define XPT2046_CS   33

#define LED_R 4
#define LED_G 16
#define LED_B 17

#define SCREEN_W 320
#define SCREEN_H 240
#define MIN_PRESSURE 350

// ---------------- Theme Colors (RGB565) ----------------
#define COL_BG        0x0842  // Deep midnight navy-black
#define COL_SURFACE   0x10A4  // Dark card surface
#define COL_SURFACE2  0x18E6  // Elevated surface
#define COL_BORDER    0x39E9  // Subtle slate border
#define COL_DIM       0x6B4D  // Muted text
#define COL_TEXT      0xFFFF  // Crisp white
#define COL_SHADOW    0x0000  // Drop shadow

#define COL_SNAKE     0x07E0  // Emerald green
#define COL_SNAKE_DK  0x03E0
#define COL_PONG      0x07FF  // Electric cyan
#define COL_BREAKOUT  0xFD20  // Fiery orange
#define COL_FLAPPY    0xFFE0  // Sunny gold
#define COL_SPACE     0xF81F  // Neon magenta
#define COL_CALC      0x3D9F  // Sky blue
#define COL_CALIB     0xFA68  // Coral red
#define COL_DANGER    0xF800  // Red
#define COL_SKY       0x1A93  // Flappy sky blue
#define COL_GRASS     0x3666  // Flappy grass
#define COL_DIRT      0x8A82  // Flappy ground

// ---------------- Globals ----------------
SPIClass touchSpi = SPIClass(VSPI);
XPT2046_Touchscreen ts(XPT2046_CS, XPT2046_IRQ);
TFT_eSPI tft = TFT_eSPI();
Preferences prefs;

// TFT_eWidget buttons for shared UI
ButtonWidget btnMenu(&tft);
ButtonWidget btnRetry(&tft);
ButtonWidget btnGoMenu(&tft);

// Touch calibration (saved to NVS)
struct TouchCal {
  bool valid;
  bool swapXY;
  float ax, bx;
  float ay, by;
} tcal = { false, false, 319.0f / 3500.0f, -200.0f * 319.0f / 3500.0f,
           239.0f / 3560.0f, -240.0f * 239.0f / 3560.0f };

// High scores (saved to NVS)
int hiScores[5] = { 0, 0, 0, 0, 0 }; // snake, pong, breakout, flappy, dodge

// Non-blocking onboard RGB LED feedback
unsigned long ledOffAt = 0;

void ledOff() {
  digitalWrite(LED_R, HIGH);
  digitalWrite(LED_G, HIGH);
  digitalWrite(LED_B, HIGH);
}

void ledPulse(bool r, bool g, bool b, uint16_t ms = 90) {
  digitalWrite(LED_R, r ? LOW : HIGH);
  digitalWrite(LED_G, g ? LOW : HIGH);
  digitalWrite(LED_B, b ? LOW : HIGH);
  ledOffAt = millis() + ms;
}

void ledUpdate() {
  if (ledOffAt != 0 && (long)(millis() - ledOffAt) >= 0) {
    ledOff();
    ledOffAt = 0;
  }
}

// ---------------- Persistence (NVS Preferences) ----------------
void loadStorage() {
  prefs.begin("arcade", true);
  hiScores[0] = prefs.getInt("snake", 0);
  hiScores[1] = prefs.getInt("pong", 0);
  hiScores[2] = prefs.getInt("breakout", 0);
  hiScores[3] = prefs.getInt("flappy", 0);
  hiScores[4] = prefs.getInt("dodge", 0);
  prefs.end();

  prefs.begin("touchcal", true);
  if (prefs.getBool("valid", false)) {
    tcal.valid  = true;
    tcal.swapXY = prefs.getBool("swap", false);
    tcal.ax     = prefs.getFloat("ax", tcal.ax);
    tcal.bx     = prefs.getFloat("bx", tcal.bx);
    tcal.ay     = prefs.getFloat("ay", tcal.ay);
    tcal.by     = prefs.getFloat("by", tcal.by);
  }
  prefs.end();
}

void saveHighScore(int idx, int val) {
  const char* keys[5] = { "snake", "pong", "breakout", "flappy", "dodge" };
  hiScores[idx] = val;
  prefs.begin("arcade", false);
  prefs.putInt(keys[idx], val);
  prefs.end();
}

bool recordScore(int idx, int val) {
  if (val > hiScores[idx]) {
    saveHighScore(idx, val);
    return true;
  }
  return false;
}

void saveTouchCal() {
  prefs.begin("touchcal", false);
  prefs.putBool("valid", true);
  prefs.putBool("swap", tcal.swapXY);
  prefs.putFloat("ax", tcal.ax);
  prefs.putFloat("bx", tcal.bx);
  prefs.putFloat("ay", tcal.ay);
  prefs.putFloat("by", tcal.by);
  prefs.end();
  tcal.valid = true;
}

// ---------------- Touch Helpers ----------------
bool getTouchPoint(int16_t &tx, int16_t &ty, int16_t *rawX = nullptr, int16_t *rawY = nullptr, int16_t *rawZ = nullptr) {
  if (!ts.touched()) return false;
  TS_Point p = ts.getPoint();
  if (p.z < MIN_PRESSURE) return false;
  if (rawX) *rawX = p.x;
  if (rawY) *rawY = p.y;
  if (rawZ) *rawZ = p.z;
  float u = tcal.swapXY ? p.y : p.x;
  float v = tcal.swapXY ? p.x : p.y;
  tx = constrain(lroundf(tcal.ax * u + tcal.bx), 0, SCREEN_W - 1);
  ty = constrain(lroundf(tcal.ay * v + tcal.by), 0, SCREEN_H - 1);
  return true;
}

void waitTouchRelease() {
  unsigned long lastT = millis();
  while (millis() - lastT < 140) {
    int16_t tx, ty;
    if (getTouchPoint(tx, ty)) lastT = millis();
    ledUpdate();
    delay(10);
  }
}

bool hitRect(int16_t tx, int16_t ty, int16_t x, int16_t y, int16_t w, int16_t h) {
  return (tx >= x && tx < x + w && ty >= y && ty < y + h);
}

// ---------------- Drawing Helpers ----------------
void resetTextStyle() {
  tft.setTextSize(1);
  tft.setTextDatum(TL_DATUM);
  tft.setTextPadding(0);
}

void drawBitmap16(const uint16_t bmp[16], int16_t x, int16_t y, uint8_t scale, uint16_t color) {
  for (int r = 0; r < 16; r++) {
    uint16_t row = bmp[r];
    for (int c = 0; c < 16; c++) {
      if (row & (1U << (15 - c))) {
        if (scale == 1) tft.drawPixel(x + c, y + r, color);
        else tft.fillRect(x + c * scale, y + r * scale, scale, scale, color);
      }
    }
  }
}

void drawHeart(int16_t x, int16_t y, uint8_t scale, uint16_t color) {
  static const uint8_t bits[5] = { 0b01010, 0b11111, 0b11111, 0b01110, 0b00100 };
  for (int r = 0; r < 5; r++) {
    for (int c = 0; c < 5; c++) {
      if (bits[r] & (1 << (4 - c))) {
        tft.fillRect(x + c * scale, y + r * scale, scale, scale, color);
      }
    }
  }
}

void drawHeartsHUD(int lives, int maxLives = 3) {
  int startX = SCREEN_W - maxLives * 16 - 6;
  tft.fillRect(startX - 2, 4, maxLives * 16 + 4, 18, COL_SURFACE);
  for (int i = 0; i < maxLives; i++) {
    drawHeart(startX + i * 16, 8, 2, (i < lives) ? COL_CALIB : COL_SURFACE2);
  }
}

void drawAppHeader(const char* title, uint16_t accent, const char* rightText = "") {
  resetTextStyle();
  tft.fillRect(0, 0, SCREEN_W, 27, COL_SURFACE);
  tft.drawFastHLine(0, 27, SCREEN_W, accent);

  // TFT_eWidget < MENU button (reset text state immediately after!)
  tft.setTextFont(1);
  btnMenu.initButtonUL(4, 3, 62, 21, accent, COL_SURFACE2, COL_TEXT, "< MENU", 1);
  btnMenu.drawButton();
  resetTextStyle();

  tft.setTextColor(accent, COL_SURFACE);
  tft.drawCentreString(title, SCREEN_W / 2, 6, 2);

  if (rightText && rightText[0] != '\0') {
    tft.setTextColor(COL_TEXT, COL_SURFACE);
    tft.drawRightString(rightText, SCREEN_W - 8, 6, 2);
  }
}

void updateHeaderRight(const char* rightText, uint16_t color = COL_TEXT) {
  resetTextStyle();
  tft.fillRect(216, 4, 100, 19, COL_SURFACE);
  tft.setTextColor(color, COL_SURFACE);
  tft.drawRightString(rightText, SCREEN_W - 8, 6, 2);
}

bool hitMenuBtn(int16_t tx, int16_t ty) {
  return (tx < 76 && ty < 30);
}

// Returns true = Play Again, false = Menu
bool showEndCard(const char* title, uint16_t accent, const char* line1, const char* line2, bool newBest) {
  resetTextStyle();
  int16_t cx = 42, cy = 44, cw = 236, ch = 152;
  tft.fillRoundRect(cx + 4, cy + 4, cw, ch, 12, COL_SHADOW);
  tft.fillRoundRect(cx, cy, cw, ch, 12, COL_SURFACE);
  tft.drawRoundRect(cx, cy, cw, ch, 12, newBest ? COL_FLAPPY : accent);
  tft.drawRoundRect(cx + 1, cy + 1, cw - 2, ch - 2, 11, newBest ? COL_FLAPPY : accent);

  // Title banner
  tft.fillRoundRect(cx + 10, cy + 10, cw - 20, 30, 8, newBest ? COL_FLAPPY : accent);
  tft.setTextColor(TFT_BLACK, newBest ? COL_FLAPPY : accent);
  tft.drawCentreString(title, SCREEN_W / 2, cy + 17, 2);

  tft.setTextColor(COL_TEXT, COL_SURFACE);
  tft.drawCentreString(line1, SCREEN_W / 2, cy + 54, 2);
  tft.setTextColor(COL_DIM, COL_SURFACE);
  tft.drawCentreString(line2, SCREEN_W / 2, cy + 76, 2);

  // TFT_eWidget action buttons (use font 1 explicitly, then ALWAYS reset text state!)
  tft.setTextFont(1);
  btnRetry.initButtonUL(cx + 14, cy + 104, 102, 34, accent, accent, TFT_BLACK, "PLAY", 2);
  btnGoMenu.initButtonUL(cx + 120, cy + 104, 102, 34, COL_BORDER, COL_SURFACE2, COL_TEXT, "MENU", 2);
  btnRetry.drawButton();
  btnGoMenu.drawButton();
  resetTextStyle();

  waitTouchRelease();
  while (true) {
    ledUpdate();
    int16_t tx, ty;
    if (getTouchPoint(tx, ty)) {
      if (hitRect(tx, ty, cx + 10, cy + 100, 108, 42)) {
        tft.setTextFont(1);
        btnRetry.drawButton(true);
        resetTextStyle();
        waitTouchRelease();
        return true;
      }
      if (hitRect(tx, ty, cx + 118, cy + 100, 108, 42)) {
        tft.setTextFont(1);
        btnGoMenu.drawButton(true);
        resetTextStyle();
        waitTouchRelease();
        return false;
      }
    }
    delay(15);
  }
}

// ---------------- App Definitions & Icons (exact bitmaps from main.py) ----------------
const uint16_t ICON_SNAKE[16] = {
  0x0000, 0x0FF0, 0x1818, 0x300C, 0x3000, 0x1FE0, 0x0070, 0x0018,
  0x0018, 0x3018, 0x3030, 0x1FE0, 0x0000, 0x00C0, 0x00C0, 0x0000
};
const uint16_t ICON_PONG[16] = {
  0x0080, 0xC003, 0xC083, 0xC003, 0xC083, 0xC003, 0x0080, 0x0300,
  0x0380, 0x0003, 0x0083, 0x0003, 0x0083, 0x0003, 0x0080, 0x0000
};
const uint16_t ICON_BREAKOUT[16] = {
  0x0000, 0xF7DE, 0xF7DE, 0x0000, 0xDE7B, 0xDE7B, 0x0000, 0x0180,
  0x0180, 0x0000, 0x0000, 0x0000, 0x0FF0, 0x0FF0, 0x0000, 0x0000
};
const uint16_t ICON_FLAPPY[16] = {
  0x0000, 0x03E0, 0x0C30, 0x1048, 0x1048, 0x3C0E, 0x6201, 0x42FE,
  0x4402, 0x3FFC, 0x0820, 0x0410, 0x03E0, 0x0000, 0x0000, 0x0000
};
const uint16_t ICON_SPACE[16] = {
  0x0180, 0x03C0, 0x03C0, 0x07E0, 0x0660, 0x07E0, 0x0FF0, 0x1FF8,
  0x3E7C, 0x7C3E, 0x7FF6, 0x3FF4, 0x1818, 0x1008, 0x0810, 0x0000
};
const uint16_t ICON_CALC[16] = {
  0x3FFC, 0x4002, 0x5FF2, 0x5012, 0x5FF2, 0x4002, 0x5AD2, 0x4002,
  0x5AD2, 0x4002, 0x5AD2, 0x4002, 0x5BF2, 0x4002, 0x3FFC, 0x0000
};
const uint16_t ICON_CALIB[16] = {
  0x0180, 0x0180, 0x07E0, 0x1998, 0x318C, 0x2184, 0xC3C3, 0xFE7F,
  0xFE7F, 0xC3C3, 0x2184, 0x318C, 0x1998, 0x07E0, 0x0180, 0x0180
};

struct AppInfo {
  const char* title;
  const char* tag;      // "TOOL"/"SETUP" or NULL for games
  int scoreIdx;         // 0..4 for games, -1 for tools
  uint16_t accent;
  const uint16_t* icon;
  void (*runner)();
};

void runSnake();
void runPong();
void runBreakout();
void runFlappy();
void runSpace();
void runCalculator();
void runCalibration();

const AppInfo APPS[7] = {
  { "SNAKE",    nullptr, 0, COL_SNAKE,    ICON_SNAKE,    runSnake       },
  { "PONG",     nullptr, 1, COL_PONG,     ICON_PONG,     runPong        },
  { "BREAKOUT", nullptr, 2, COL_BREAKOUT, ICON_BREAKOUT, runBreakout    },
  { "FLAPPY",   nullptr, 3, COL_FLAPPY,   ICON_FLAPPY,   runFlappy      },
  { "SPACE",    nullptr, 4, COL_SPACE,    ICON_SPACE,    runSpace       },
  { "CALC",     "TOOL", -1, COL_CALC,     ICON_CALC,     runCalculator  },
  { "CALIB",    "SETUP",-1, COL_CALIB,    ICON_CALIB,    runCalibration },
};
const int NUM_APPS = 7;

// ============================================================================
// 1. SNAKE (with dedicated On-Screen D-Pad!)
// ============================================================================
struct DPadBtn {
  int16_t x, y, w, h;
  int8_t dx, dy;
};

const DPadBtn DPAD[4] = {
  { 246,  94, 36, 38,  0, -1 }, // UP
  { 246, 184, 36, 38,  0,  1 }, // DOWN
  { 212, 139, 36, 38, -1,  0 }, // LEFT
  { 280, 139, 36, 38,  1,  0 }, // RIGHT
};

void drawDPadBtn(int idx, bool pressed) {
  const DPadBtn& b = DPAD[idx];
  uint16_t fill = pressed ? COL_SNAKE : COL_SURFACE2;
  uint16_t bord = pressed ? COL_TEXT  : COL_SNAKE;
  uint16_t arr  = pressed ? TFT_BLACK : COL_TEXT;

  tft.fillRoundRect(b.x, b.y, b.w, b.h, 8, fill);
  tft.drawRoundRect(b.x, b.y, b.w, b.h, 8, bord);

  int16_t cx = b.x + b.w / 2;
  int16_t cy = b.y + b.h / 2;
  if (idx == 0) tft.fillTriangle(cx, cy - 8, cx - 9, cy + 6, cx + 9, cy + 6, arr);      // UP
  if (idx == 1) tft.fillTriangle(cx, cy + 8, cx - 9, cy - 6, cx + 9, cy - 6, arr);      // DOWN
  if (idx == 2) tft.fillTriangle(cx - 8, cy, cx + 6, cy - 9, cx + 6, cy + 9, arr);      // LEFT
  if (idx == 3) tft.fillTriangle(cx + 8, cy, cx - 6, cy - 9, cx - 6, cy + 9, arr);      // RIGHT
}

int pollDPad(int16_t tx, int16_t ty) {
  // Generous hit zones around the D-pad center (264, 158)
  if (tx < 208 || ty < 84 || ty > 234) return -1;
  int16_t dx = tx - 264;
  int16_t dy = ty - 158;
  if (abs(dx) < 10 && abs(dy) < 10) return -1;
  if (abs(dx) > abs(dy)) return (dx < 0) ? 2 : 3;
  return (dy < 0) ? 0 : 1;
}

void runSnake() {
  const int CELL = 10;
  const int COLS = 20;
  const int ROWS = 20;
  const int GX = 6;
  const int GY = 33;

  auto cellBg = [&](int cx, int cy) -> uint16_t {
    return ((cx + cy) & 1) ? 0x0842 : 0x0021;
  };

  auto drawCell = [&](int cx, int cy, uint16_t color) {
    tft.fillRoundRect(GX + cx * CELL + 1, GY + cy * CELL + 1, CELL - 2, CELL - 2, 2, color);
  };

  auto drawHead = [&](int cx, int cy, int dx, int dy) {
    int px = GX + cx * CELL;
    int py = GY + cy * CELL;
    tft.fillRoundRect(px, py, CELL, CELL, 3, 0x57EA);
    // Two cute eyes looking in travel direction
    int e1x = px + 3, e1y = py + 3, e2x = px + 6, e2y = py + 3;
    if (dx > 0)      { e1x = px + 6; e1y = py + 2; e2x = px + 6; e2y = py + 6; }
    else if (dx < 0) { e1x = px + 2; e1y = py + 2; e2x = px + 2; e2y = py + 6; }
    else if (dy > 0) { e1x = px + 2; e1y = py + 6; e2x = px + 6; e2y = py + 6; }
    else             { e1x = px + 2; e1y = py + 2; e2x = px + 6; e2y = py + 2; }
    tft.fillRect(e1x, e1y, 2, 2, TFT_BLACK);
    tft.fillRect(e2x, e2y, 2, 2, TFT_BLACK);
  };

  auto drawFood = [&](int fx, int fy, bool pulse) {
    int px = GX + fx * CELL;
    int py = GY + fy * CELL;
    tft.fillRect(px, py, CELL, CELL, cellBg(fx, fy));
    if (pulse) {
      tft.fillCircle(px + 5, py + 5, 4, COL_DANGER);
      tft.fillRect(px + 5, py + 0, 2, 2, COL_SNAKE);
    } else {
      tft.fillCircle(px + 5, py + 5, 3, COL_FLAPPY);
      tft.fillRect(px + 5, py + 1, 2, 2, COL_SNAKE);
    }
  };

  while (true) {
    int16_t sx[400], sy[400];
    int len = 3;
    sx[0] = 10; sy[0] = 10;
    sx[1] = 9;  sy[1] = 10;
    sx[2] = 8;  sy[2] = 10;
    int dx = 1, dy = 0;
    int ndx = 1, ndy = 0;
    int score = 0;
    int speedMs = 175;
    bool pulse = false;

    auto spawnFood = [&](int &fx, int &fy) {
      while (true) {
        fx = random(0, COLS);
        fy = random(0, ROWS);
        bool ok = true;
        for (int i = 0; i < len; i++) {
          if (sx[i] == fx && sy[i] == fy) { ok = false; break; }
        }
        if (ok) return;
      }
    };

    int fx, fy;
    spawnFood(fx, fy);

    // Draw full static layout once
    tft.fillScreen(COL_BG);
    drawAppHeader("SNAKE", COL_SNAKE, "S:0");

    // Playfield border + checkerboard
    tft.drawRoundRect(GX - 2, GY - 2, COLS * CELL + 4, ROWS * CELL + 4, 4, COL_SNAKE);
    for (int r = 0; r < ROWS; r++) {
      for (int c = 0; c < COLS; c++) {
        tft.fillRect(GX + c * CELL, GY + r * CELL, CELL, CELL, cellBg(c, r));
      }
    }

    // Right panel info card
    tft.fillRoundRect(214, 33, 100, 48, 8, COL_SURFACE);
    tft.drawRoundRect(214, 33, 100, 48, 8, COL_BORDER);
    char buf[24];
    tft.setTextColor(COL_FLAPPY, COL_SURFACE);
    snprintf(buf, sizeof(buf), "BEST: %d", hiScores[0]);
    tft.drawCentreString(buf, 264, 41, 2);
    tft.setTextColor(COL_DIM, COL_SURFACE);
    tft.drawCentreString("SPD LV1", 264, 60, 1);

    // D-pad hub + 4 buttons
    tft.fillRoundRect(247, 138, 34, 40, 6, COL_SURFACE);
    tft.fillCircle(264, 158, 7, COL_SURFACE2);
    tft.drawCircle(264, 158, 7, COL_BORDER);
    for (int i = 0; i < 4; i++) drawDPadBtn(i, false);

    // Initial snake + food
    drawFood(fx, fy, pulse);
    drawHead(sx[0], sy[0], dx, dy);
    for (int i = 1; i < len; i++) drawCell(sx[i], sy[i], COL_SNAKE);

    waitTouchRelease();
    int activeBtn = -1;
    unsigned long lastStep = millis();
    bool alive = true;

    while (alive) {
      ledUpdate();
      int16_t tx, ty;
      int newBtn = -1;
      if (getTouchPoint(tx, ty)) {
        if (hitMenuBtn(tx, ty)) return;
        newBtn = pollDPad(tx, ty);
        if (newBtn >= 0) {
          int8_t ddx = DPAD[newBtn].dx;
          int8_t ddy = DPAD[newBtn].dy;
          if (ddx != 0 && dx == 0) { ndx = ddx; ndy = 0; }
          else if (ddy != 0 && dy == 0) { ndx = 0; ndy = ddy; }
        }
      }
      if (newBtn != activeBtn) {
        if (activeBtn >= 0) drawDPadBtn(activeBtn, false);
        if (newBtn >= 0)    drawDPadBtn(newBtn, true);
        activeBtn = newBtn;
      }

      if (millis() - lastStep >= (unsigned long)speedMs) {
        lastStep = millis();
        pulse = !pulse;
        dx = ndx; dy = ndy;

        int nhx = sx[0] + dx;
        int nhy = sy[0] + dy;

        bool hit = (nhx < 0 || nhx >= COLS || nhy < 0 || nhy >= ROWS);
        if (!hit) {
          for (int i = 0; i < len - 1; i++) {
            if (sx[i] == nhx && sy[i] == nhy) { hit = true; break; }
          }
        }

        if (hit) {
          alive = false;
          ledPulse(true, false, false, 200);
          break;
        }

        bool ate = (nhx == fx && nhy == fy);
        int oldTailX = sx[len - 1];
        int oldTailY = sy[len - 1];
        int oldHeadX = sx[0];
        int oldHeadY = sy[0];

        if (ate && len < 400) {
          for (int i = len; i > 0; i--) { sx[i] = sx[i - 1]; sy[i] = sy[i - 1]; }
          len++;
        } else {
          for (int i = len - 1; i > 0; i--) { sx[i] = sx[i - 1]; sy[i] = sy[i - 1]; }
        }
        sx[0] = nhx;
        sy[0] = nhy;

        // Dirty-rect update (zero flicker!)
        if (!ate) {
          tft.fillRect(GX + oldTailX * CELL, GY + oldTailY * CELL, CELL, CELL, cellBg(oldTailX, oldTailY));
        }
        // Repaint old head as body cell (gradient tint every few segments)
        tft.fillRect(GX + oldHeadX * CELL, GY + oldHeadY * CELL, CELL, CELL, cellBg(oldHeadX, oldHeadY));
        drawCell(oldHeadX, oldHeadY, (len & 1) ? COL_SNAKE : 0x06C0);
        drawHead(nhx, nhy, dx, dy);

        if (ate) {
          score++;
          ledPulse(false, true, false, 70);
          if (speedMs > 72) speedMs -= 5;
          spawnFood(fx, fy);

          snprintf(buf, sizeof(buf), "S:%d", score);
          updateHeaderRight(buf, COL_SNAKE);
          int spdLv = 1 + (175 - speedMs) / 18;
          tft.fillRect(220, 58, 88, 12, COL_SURFACE);
          tft.setTextColor(COL_SNAKE, COL_SURFACE);
          snprintf(buf, sizeof(buf), "SPD LV%d", spdLv);
          tft.drawCentreString(buf, 264, 60, 1);
        }
        drawFood(fx, fy, pulse);
      }
      delay(8);
    }

    bool newBest = recordScore(0, score);
    char l1[24], l2[24];
    snprintf(l1, sizeof(l1), "Score: %d", score);
    snprintf(l2, sizeof(l2), "Best:  %d", hiScores[0]);
    if (!showEndCard(newBest ? "NEW BEST!" : "GAME OVER", COL_SNAKE, l1, l2, newBest)) return;
  }
}

// ============================================================================
// 2. PONG (Touch-drag paddle!)
// ============================================================================
void runPong() {
  const int TOP_Y = 30, BOT_Y = 234, LEFT_X = 6, RIGHT_X = 314;
  const int PAD_W = 8, PAD_H = 42, BALL = 8;
  const int P1_X = 16, AI_X = 296;
  const int WIN_SCORE = 5;

  auto drawCenterLine = [&]() {
    for (int y = TOP_Y + 6; y < BOT_Y - 4; y += 14) {
      tft.fillRect(159, y, 2, 7, COL_BORDER);
    }
  };

  while (true) {
    float p1Y = 110, aiY = 110;
    float oldP1Y = p1Y, oldAiY = aiY;
    int p1S = 0, aiS = 0;

    float bx = 156, by = 128, bvx = 3.2f, bvy = 1.9f;
    float oldBx = bx, oldBy = by;

    auto resetBall = [&](int dir) {
      int ex0 = max(LEFT_X + 2, (int)oldBx - 1);
      int ey0 = max(TOP_Y + 2, (int)oldBy - 1);
      int ex1 = min(RIGHT_X - 2, (int)oldBx + BALL + 2);
      int ey1 = min(BOT_Y - 2, (int)oldBy + BALL + 2);
      tft.fillRect(ex0, ey0, ex1 - ex0, ey1 - ey0, COL_BG);
      bx = 156; by = 128;
      bvx = dir * 3.2f;
      bvy = (random(0, 2) ? 1.8f : -1.8f);
      oldBx = bx; oldBy = by;
      drawCenterLine();
      tft.fillRoundRect(P1_X, (int)p1Y, PAD_W, PAD_H, 3, COL_PONG);
      tft.fillRoundRect(AI_X, (int)aiY, PAD_W, PAD_H, 3, COL_SPACE);
      tft.drawRoundRect(LEFT_X, TOP_Y, RIGHT_X - LEFT_X, BOT_Y - TOP_Y, 6, COL_PONG);
    };

    tft.fillScreen(COL_BG);
    drawAppHeader("PONG", COL_PONG, "0 - 0");
    tft.drawRoundRect(LEFT_X, TOP_Y, RIGHT_X - LEFT_X, BOT_Y - TOP_Y, 6, COL_PONG);
    drawCenterLine();
    tft.fillRoundRect(P1_X, (int)p1Y, PAD_W, PAD_H, 3, COL_PONG);
    tft.fillRoundRect(AI_X, (int)aiY, PAD_W, PAD_H, 3, COL_SPACE);

    waitTouchRelease();
    unsigned long lastTick = millis();

    while (p1S < WIN_SCORE && aiS < WIN_SCORE) {
      ledUpdate();
      int16_t tx, ty;
      if (getTouchPoint(tx, ty)) {
        if (hitMenuBtn(tx, ty)) return;
        if (ty >= TOP_Y) {
          float targetY = ty - PAD_H / 2.0f;
          p1Y += (targetY - p1Y) * 0.45f;
          p1Y = constrain(p1Y, TOP_Y + 3, BOT_Y - 3 - PAD_H);
        }
      }

      if (millis() - lastTick < 16) { delay(2); continue; }
      lastTick = millis();

      // CPU AI
      float aiCenter = aiY + PAD_H / 2.0f;
      if (aiCenter < by + BALL / 2.0f - 4) aiY += 2.65f;
      else if (aiCenter > by + BALL / 2.0f + 4) aiY -= 2.65f;
      aiY = constrain(aiY, TOP_Y + 3, BOT_Y - 3 - PAD_H);

      bx += bvx; by += bvy;

      // Top/bottom bounce (keep strictly inside arena border)
      if (by <= TOP_Y + 3) { by = TOP_Y + 3; bvy = fabsf(bvy); }
      else if (by >= BOT_Y - 4 - BALL) { by = BOT_Y - 4 - BALL; bvy = -fabsf(bvy); }

      // Player paddle hit
      if (bvx < 0 && bx <= P1_X + PAD_W && bx + BALL >= P1_X) {
        if (by + BALL >= p1Y && by <= p1Y + PAD_H) {
          bx = P1_X + PAD_W;
          bvx = min(6.2f, -bvx * 1.07f);
          float off = ((by + BALL / 2.0f) - (p1Y + PAD_H / 2.0f)) / (PAD_H / 2.0f);
          bvy = off * 3.8f;
          ledPulse(false, true, true, 35);
        }
      }
      // CPU paddle hit
      if (bvx > 0 && bx + BALL >= AI_X && bx <= AI_X + PAD_W) {
        if (by + BALL >= aiY && by <= aiY + PAD_H) {
          bx = AI_X - BALL;
          bvx = max(-6.2f, -bvx * 1.07f);
          float off = ((by + BALL / 2.0f) - (aiY + PAD_H / 2.0f)) / (PAD_H / 2.0f);
          bvy = off * 3.6f;
        }
      }

      // Scoring
      bool scored = false;
      if (bx < LEFT_X + 2) {
        aiS++;
        ledPulse(true, false, false, 150);
        resetBall(1);
        scored = true;
      } else if (bx + BALL > RIGHT_X - 2) {
        p1S++;
        ledPulse(false, true, false, 150);
        resetBall(-1);
        scored = true;
      }
      if (scored) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d - %d", p1S, aiS);
        updateHeaderRight(buf, COL_PONG);
        delay(260);
      }

      // Dirty-rect erase & draw (padded to eliminate fillCircle 2*r+1 trail)
      if ((int)oldP1Y != (int)p1Y) {
        tft.fillRect(P1_X, (int)oldP1Y, PAD_W, PAD_H, COL_BG);
        tft.fillRoundRect(P1_X, (int)p1Y, PAD_W, PAD_H, 3, COL_PONG);
        oldP1Y = p1Y;
      }
      if ((int)oldAiY != (int)aiY) {
        tft.fillRect(AI_X, (int)oldAiY, PAD_W, PAD_H, COL_BG);
        tft.fillRoundRect(AI_X, (int)aiY, PAD_W, PAD_H, 3, COL_SPACE);
        oldAiY = aiY;
      }
      // Erase exact ball footprint using fillCircle + safety box clamped inside border
      int ex0 = max(LEFT_X + 2, (int)oldBx - 1);
      int ey0 = max(TOP_Y + 2, (int)oldBy - 1);
      int ex1 = min(RIGHT_X - 2, (int)oldBx + BALL + 2);
      int ey1 = min(BOT_Y - 2, (int)oldBy + BALL + 2);
      tft.fillRect(ex0, ey0, ex1 - ex0, ey1 - ey0, COL_BG);
      if (ex0 <= 161 && ex1 >= 159) drawCenterLine();
      if (ex0 <= P1_X + PAD_W && ex1 >= P1_X) tft.fillRoundRect(P1_X, (int)p1Y, PAD_W, PAD_H, 3, COL_PONG);
      if (ex0 <= AI_X + PAD_W && ex1 >= AI_X) tft.fillRoundRect(AI_X, (int)aiY, PAD_W, PAD_H, 3, COL_SPACE);
      tft.fillCircle((int)bx + BALL / 2, (int)by + BALL / 2, BALL / 2, COL_TEXT);
      oldBx = bx; oldBy = by;
    }

    bool newBest = recordScore(1, p1S);
    char l1[24], l2[24];
    snprintf(l1, sizeof(l1), "YOU %d  -  %d CPU", p1S, aiS);
    snprintf(l2, sizeof(l2), "First to %d", WIN_SCORE);
    if (!showEndCard(p1S >= WIN_SCORE ? "YOU WIN!" : "CPU WINS", COL_PONG, l1, l2, newBest && p1S >= WIN_SCORE)) return;
  }
}

// ============================================================================
// 3. BREAKOUT (Touch-drag paddle!)
// ============================================================================
void runBreakout() {
  const int TOP_Y = 30, BOT_Y = 234, LEFT_X = 6, RIGHT_X = 314;
  const int BCOLS = 8, BROWS = 4;
  const int BW = 35, BH = 13, BGAP_X = 3, BGAP_Y = 4;
  const int BX0 = 10, BY0 = 42;
  const int PAD_W = 54, PAD_H = 9, PAD_Y = 217;
  const int BALL = 7;
  const uint16_t rowColors[4] = { COL_CALIB, COL_BREAKOUT, COL_FLAPPY, COL_SNAKE };

  auto drawBrick = [&](int r, int c, bool alive) {
    int rx = BX0 + c * (BW + BGAP_X);
    int ry = BY0 + r * (BH + BGAP_Y);
    if (alive) {
      tft.fillRoundRect(rx, ry, BW, BH, 3, rowColors[r]);
      tft.drawFastHLine(rx + 3, ry + 1, BW - 6, COL_TEXT);
    } else {
      tft.fillRect(rx, ry, BW, BH, COL_BG);
    }
  };

  while (true) {
    int score = 0, lives = 3, level = 1;
    bool bricks[BROWS][BCOLS];
    auto resetBricks = [&]() {
      for (int r = 0; r < BROWS; r++)
        for (int c = 0; c < BCOLS; c++) {
          bricks[r][c] = true;
          drawBrick(r, c, true);
        }
    };

    float px = 133, oldPx = px;
    float bx = 160, by = 180, bvx = 2.6f, bvy = -3.1f;
    float oldBx = bx, oldBy = by;

    tft.fillScreen(COL_BG);
    drawAppHeader("BREAKOUT", COL_BREAKOUT, "");
    drawHeartsHUD(lives, 3);
    tft.drawRoundRect(LEFT_X, TOP_Y, RIGHT_X - LEFT_X, BOT_Y - TOP_Y, 6, COL_BREAKOUT);
    resetBricks();
    tft.fillRoundRect((int)px, PAD_Y, PAD_W, PAD_H, 4, COL_PONG);

    waitTouchRelease();
    unsigned long lastTick = millis();

    while (lives > 0) {
      ledUpdate();
      int16_t tx, ty;
      if (getTouchPoint(tx, ty)) {
        if (hitMenuBtn(tx, ty)) return;
        if (ty >= TOP_Y) {
          float targetX = tx - PAD_W / 2.0f;
          px += (targetX - px) * 0.55f;
          px = constrain(px, LEFT_X + 3, RIGHT_X - 3 - PAD_W);
        }
      }

      if (millis() - lastTick < 16) { delay(2); continue; }
      lastTick = millis();

      bx += bvx; by += bvy;

      if (bx <= LEFT_X + 3) { bx = LEFT_X + 3; bvx = fabsf(bvx); }
      else if (bx >= RIGHT_X - 4 - BALL) { bx = RIGHT_X - 4 - BALL; bvx = -fabsf(bvx); }
      if (by <= TOP_Y + 3) { by = TOP_Y + 3; bvy = fabsf(bvy); }

      // Paddle bounce
      if (bvy > 0 && by + BALL >= PAD_Y && by <= PAD_Y + PAD_H + 2) {
        if (bx + BALL >= px - 2 && bx <= px + PAD_W + 2) {
          by = PAD_Y - BALL;
          float off = ((bx + BALL / 2.0f) - (px + PAD_W / 2.0f)) / (PAD_W / 2.0f);
          bvx = off * (3.6f + 0.3f * level);
          if (fabsf(bvx) < 0.8f) bvx = (off >= 0 ? 1.0f : -1.0f);
          bvy = -fabsf(bvy);
          ledPulse(false, false, true, 30);
        }
      }

      // Brick collision
      int remaining = 0;
      bool hitOne = false;
      for (int r = 0; r < BROWS; r++) {
        for (int c = 0; c < BCOLS; c++) {
          if (!bricks[r][c]) continue;
          remaining++;
          if (hitOne) continue;
          int rx = BX0 + c * (BW + BGAP_X);
          int ry = BY0 + r * (BH + BGAP_Y);
          if (bx + BALL >= rx && bx <= rx + BW && by + BALL >= ry && by <= ry + BH) {
            bricks[r][c] = false;
            drawBrick(r, c, false);
            score += 10;
            bvy = -bvy;
            hitOne = true;
            remaining--;
            ledPulse(false, true, false, 35);
            char buf[20];
            snprintf(buf, sizeof(buf), "BREAK S:%d", score);
            tft.fillRect(76, 4, 178, 19, COL_SURFACE);
            tft.setTextColor(COL_BREAKOUT, COL_SURFACE);
            tft.drawCentreString(buf, 160, 6, 2);
          }
        }
      }

      if (remaining == 0) {
        level++;
        int bx0 = max(LEFT_X + 2, (int)oldBx - 1);
        int by0 = max(TOP_Y + 2, (int)oldBy - 1);
        int bx1 = min(RIGHT_X - 2, (int)oldBx + BALL + 2);
        int by1 = min(BOT_Y - 2, (int)oldBy + BALL + 2);
        tft.fillRect(bx0, by0, bx1 - bx0, by1 - by0, COL_BG);
        resetBricks();
        tft.drawRoundRect(LEFT_X, TOP_Y, RIGHT_X - LEFT_X, BOT_Y - TOP_Y, 6, COL_BREAKOUT);
        tft.fillRoundRect((int)px, PAD_Y, PAD_W, PAD_H, 4, COL_PONG);
        bx = px + PAD_W / 2.0f; by = 180;
        bvx = 2.6f + 0.3f * level;
        bvy = -(3.1f + 0.3f * level);
        oldBx = bx; oldBy = by;
        delay(350);
      }

      if (by > BOT_Y - 2) {
        lives--;
        drawHeartsHUD(lives, 3);
        ledPulse(true, false, false, 180);
        int bx0 = max(LEFT_X + 2, (int)oldBx - 1);
        int by0 = max(TOP_Y + 2, (int)oldBy - 1);
        int bx1 = min(RIGHT_X - 2, (int)oldBx + BALL + 2);
        int by1 = min(BOT_Y - 2, (int)oldBy + BALL + 2);
        tft.fillRect(bx0, by0, bx1 - bx0, by1 - by0, COL_BG);
        tft.drawRoundRect(LEFT_X, TOP_Y, RIGHT_X - LEFT_X, BOT_Y - TOP_Y, 6, COL_BREAKOUT);
        tft.fillRoundRect((int)px, PAD_Y, PAD_W, PAD_H, 4, COL_PONG);
        if (lives > 0) {
          bx = px + PAD_W / 2.0f; by = 180;
          bvx = random(0, 2) ? 2.6f : -2.6f;
          bvy = -3.1f;
          oldBx = bx; oldBy = by;
          delay(400);
        }
      }

      // Dirty-rect render (padded ball erase clamped inside border)
      if ((int)oldPx != (int)px) {
        tft.fillRect((int)oldPx, PAD_Y, PAD_W, PAD_H, COL_BG);
        tft.fillRoundRect((int)px, PAD_Y, PAD_W, PAD_H, 4, COL_PONG);
        oldPx = px;
      }
      int bx0 = max(LEFT_X + 2, (int)oldBx - 1);
      int by0 = max(TOP_Y + 2, (int)oldBy - 1);
      int bx1 = min(RIGHT_X - 2, (int)oldBx + BALL + 2);
      int by1 = min(BOT_Y - 2, (int)oldBy + BALL + 2);
      tft.fillRect(bx0, by0, bx1 - bx0, by1 - by0, COL_BG);
      if (lives > 0) {
        if (by1 >= PAD_Y) tft.fillRoundRect((int)px, PAD_Y, PAD_W, PAD_H, 4, COL_PONG);
        tft.fillCircle((int)bx + BALL / 2, (int)by + BALL / 2, BALL / 2, COL_TEXT);
      }
      oldBx = bx; oldBy = by;
    }

    bool newBest = recordScore(2, score);
    char l1[24], l2[24];
    snprintf(l1, sizeof(l1), "Score: %d  (Lv %d)", score, level);
    snprintf(l2, sizeof(l2), "Best:  %d", hiScores[2]);
    if (!showEndCard(newBest ? "NEW BEST!" : "GAME OVER", COL_BREAKOUT, l1, l2, newBest)) return;
  }
}

// ============================================================================
// 4. FLAPPY BIRD (Tap anywhere to flap!)
// ============================================================================
void runFlappy() {
  const int TOP_Y = 28, GROUND_Y = 222;
  const int BIRD_X = 72, BIRD_W = 18, BIRD_H = 14;
  const int PIPE_W = 34, CAP_EXTRA = 3, CAP_H = 10, GAP = 80;
  const int SPEED = 3;
  const int PIPE_SPACING = 185;

  struct Pipe { int x, oldX, gapY; bool passed; };

  auto drawBird = [&](int y, bool wingUp, bool erase) {
    if (erase) {
      int ey0 = max(TOP_Y, y - 2);
      int ey1 = min(GROUND_Y, y + BIRD_H + 3);
      tft.fillRect(BIRD_X - 2, ey0, BIRD_W + 10, max(0, ey1 - ey0), COL_SKY);
      return;
    }
    tft.fillRoundRect(BIRD_X, y, BIRD_W, BIRD_H, 6, COL_FLAPPY);
    tft.drawRoundRect(BIRD_X, y, BIRD_W, BIRD_H, 6, 0xCA00);
    // Eye
    tft.fillCircle(BIRD_X + 13, y + 4, 3, COL_TEXT);
    tft.fillRect(BIRD_X + 14, y + 3, 2, 2, TFT_BLACK);
    // Beak
    tft.fillTriangle(BIRD_X + BIRD_W, y + 6, BIRD_X + BIRD_W + 5, y + 8, BIRD_X + BIRD_W, y + 10, COL_BREAKOUT);
    // Wing
    int wy = wingUp ? y + 4 : y + 8;
    tft.fillRoundRect(BIRD_X + 3, wy, 9, 4, 2, 0xFEE0);
  };

  auto fillClipped = [&](int x, int y, int w, int h, uint16_t color) {
    int x0 = max(0, x);
    int y0 = max(TOP_Y, y);
    int x1 = min(SCREEN_W, x + w);
    int y1 = min(GROUND_Y, y + h);
    if (x1 > x0 && y1 > y0) tft.fillRect(x0, y0, x1 - x0, y1 - y0, color);
  };

  auto erasePipeBand = [&](int px, int gapY) {
    int bodyTrail = px + PIPE_W - SPEED;
    int capTrail  = px + PIPE_W + CAP_EXTRA - SPEED;
    int botY = gapY + GAP;
    fillClipped(bodyTrail, TOP_Y, SPEED + 2, gapY - TOP_Y, COL_SKY);
    fillClipped(capTrail, gapY - CAP_H, SPEED + 2, CAP_H, COL_SKY);
    fillClipped(capTrail, botY, SPEED + 2, CAP_H, COL_SKY);
    fillClipped(bodyTrail, botY + CAP_H, SPEED + 2, GROUND_Y - (botY + CAP_H), COL_SKY);
  };

  auto drawPipe = [&](int px, int gapY) {
    int topH = gapY - TOP_Y - CAP_H;
    if (topH > 0) {
      fillClipped(px, TOP_Y, PIPE_W, topH, 0x25E5);
      fillClipped(px + 4, TOP_Y, 5, topH, 0x57EA);
      if (px >= 0 && px < SCREEN_W) tft.drawFastVLine(px, TOP_Y, topH, 0x1322);
      if (px + PIPE_W - 1 >= 0 && px + PIPE_W - 1 < SCREEN_W) tft.drawFastVLine(px + PIPE_W - 1, TOP_Y, topH, 0x1322);
    }
    if (gapY > TOP_Y + 2) {
      int ch = min(CAP_H, gapY - TOP_Y);
      int cy = gapY - ch;
      fillClipped(px - CAP_EXTRA, cy, PIPE_W + 2 * CAP_EXTRA, ch, 0x25E5);
      fillClipped(px - CAP_EXTRA + 4, cy + 1, 6, max(0, ch - 2), 0x57EA);
      if (px - CAP_EXTRA >= 0 && px + PIPE_W + CAP_EXTRA <= SCREEN_W)
        tft.drawRect(px - CAP_EXTRA, cy, PIPE_W + 2 * CAP_EXTRA, ch, 0x1322);
    }
    int botY = gapY + GAP;
    fillClipped(px - CAP_EXTRA, botY, PIPE_W + 2 * CAP_EXTRA, CAP_H, 0x25E5);
    fillClipped(px - CAP_EXTRA + 4, botY + 1, 6, CAP_H - 2, 0x57EA);
    if (px - CAP_EXTRA >= 0 && px + PIPE_W + CAP_EXTRA <= SCREEN_W)
      tft.drawRect(px - CAP_EXTRA, botY, PIPE_W + 2 * CAP_EXTRA, CAP_H, 0x1322);

    int botH = GROUND_Y - (botY + CAP_H);
    if (botH > 0) {
      fillClipped(px, botY + CAP_H, PIPE_W, botH, 0x25E5);
      fillClipped(px + 4, botY + CAP_H, 5, botH, 0x57EA);
      if (px >= 0 && px < SCREEN_W) tft.drawFastVLine(px, botY + CAP_H, botH, 0x1322);
      if (px + PIPE_W - 1 >= 0 && px + PIPE_W - 1 < SCREEN_W) tft.drawFastVLine(px + PIPE_W - 1, botY + CAP_H, botH, 0x1322);
    }
  };

  while (true) {
    float by = 115, oldBy = by, bvy = 0;
    int score = 0, wingTimer = 0, bobTick = 0;
    bool started = false, alive = true, prevTouch = false, pendingFlap = false;
    Pipe pipes[2] = {
      { 330, 330, (int)random(56, 122), false },
      { 330 + PIPE_SPACING, 330 + PIPE_SPACING, (int)random(56, 122), false },
    };

    tft.fillRect(0, TOP_Y, SCREEN_W, GROUND_Y - TOP_Y, COL_SKY);
    tft.fillRect(0, GROUND_Y, SCREEN_W, 5, COL_GRASS);
    tft.fillRect(0, GROUND_Y + 5, SCREEN_W, SCREEN_H - GROUND_Y - 5, COL_DIRT);
    // Subtle ground stripe texture
    for (int gx = 0; gx < SCREEN_W; gx += 16) {
      tft.fillRect(gx, GROUND_Y + 1, 8, 3, 0x4FE6);
    }
    drawAppHeader("FLAPPY", COL_FLAPPY, "S:0");

    drawBird((int)by, false, false);
    tft.setTextColor(COL_TEXT, COL_SKY);
    tft.drawCentreString("TAP TO FLAP", 160, 68, 2);

    waitTouchRelease();
    unsigned long lastTick = millis();

    while (alive) {
      ledUpdate();
      int16_t tx, ty;
      bool down = getTouchPoint(tx, ty);
      if (down && hitMenuBtn(tx, ty)) return;

      // Latch rising-edge tap so fast taps between physics ticks are NEVER dropped!
      if (down && !prevTouch && ty >= TOP_Y) {
        pendingFlap = true;
      }
      prevTouch = down;

      if (!started) {
        if (pendingFlap) {
          pendingFlap = false;
          started = true;
          tft.fillRect(90, 64, 140, 24, COL_SKY);
          bvy = -5.0f;
          wingTimer = 7;
          lastTick = millis();
        } else {
          // Gentle idle bobbing animation
          if (millis() - lastTick >= 40) {
            lastTick = millis();
            bobTick++;
            drawBird((int)oldBy, false, true);
            by = 115.0f + sinf(bobTick * 0.22f) * 6.0f;
            drawBird((int)by, (bobTick & 4) != 0, false);
            oldBy = by;
          }
          delay(4);
          continue;
        }
      }

      if (millis() - lastTick < 22) { delay(2); continue; }
      lastTick = millis();

      if (pendingFlap) {
        pendingFlap = false;
        bvy = -5.0f;
        wingTimer = 7;
      }
      bvy += 0.34f;
      if (bvy > 6.2f) bvy = 6.2f;
      by += bvy;
      if (wingTimer > 0) wingTimer--;

      if (by < TOP_Y + 2 || by + BIRD_H >= GROUND_Y) {
        alive = false;
        ledPulse(true, false, false, 200);
        break;
      }

      // Erase old bird
      drawBird((int)oldBy, false, true);

      for (int i = 0; i < 2; i++) {
        pipes[i].oldX = pipes[i].x;
        pipes[i].x -= SPEED;

        if (!pipes[i].passed && pipes[i].x + PIPE_W < BIRD_X) {
          pipes[i].passed = true;
          score++;
          ledPulse(false, true, false, 60);
          char buf[16];
          snprintf(buf, sizeof(buf), "S:%d", score);
          updateHeaderRight(buf, COL_FLAPPY);
        }

        // Forgiving hitbox check (3px inset)
        if (BIRD_X + BIRD_W - 3 >= pipes[i].x && BIRD_X + 3 <= pipes[i].x + PIPE_W) {
          if (by + 3 < pipes[i].gapY || by + BIRD_H - 3 > pipes[i].gapY + GAP) {
            alive = false;
            ledPulse(true, false, false, 200);
          }
        }

        if (pipes[i].x + PIPE_W + CAP_EXTRA < 0) {
          // Clear any leftover sliver along left edge
          tft.fillRect(0, TOP_Y, SPEED + CAP_EXTRA + 10, GROUND_Y - TOP_Y, COL_SKY);
          int otherX = pipes[1 - i].x;
          pipes[i].x = max(330, otherX + PIPE_SPACING);
          pipes[i].oldX = pipes[i].x;
          pipes[i].gapY = random(56, 122);
          pipes[i].passed = false;
        } else if (pipes[i].x < SCREEN_W + CAP_EXTRA) {
          erasePipeBand(pipes[i].oldX, pipes[i].gapY);
          drawPipe(pipes[i].x, pipes[i].gapY);
        }
      }

      drawBird((int)by, wingTimer > 0, false);
      oldBy = by;
    }

    bool newBest = recordScore(3, score);
    char l1[24], l2[24];
    snprintf(l1, sizeof(l1), "Score: %d", score);
    snprintf(l2, sizeof(l2), "Best:  %d", hiScores[3]);
    if (!showEndCard(newBest ? "NEW BEST!" : "CRASHED!", COL_FLAPPY, l1, l2, newBest)) return;
  }
}

// ============================================================================
// 5. SPACE SHOOTER (Touch-drag ship, auto-fire while touching!)
// ============================================================================
void runSpace() {
  const int TOP_Y = 30, BOT_Y = 234, LEFT_X = 6, RIGHT_X = 314;

  struct Bullet { bool active; int x, y, oldX; };
  struct Enemy  { bool active; int x, y, oldX, speed; uint16_t color; };
  struct Star   { int x, y, spd; };

  auto drawShip = [&](int x, int y, bool flame) {
    tft.fillTriangle(x, y, x, y + 16, x + 22, y + 8, COL_PONG);
    tft.fillRect(x + 4, y + 5, 10, 6, COL_TEXT);
    tft.fillRect(x + 12, y + 6, 4, 4, COL_BG);
    if (flame) tft.fillTriangle(x - 1, y + 5, x - 1, y + 11, x - 8, y + 8, COL_BREAKOUT);
  };
  auto eraseShip = [&](int x, int y) {
    int x0 = max(LEFT_X + 2, x - 9);
    int y0 = max(TOP_Y + 2, y - 2);
    int x1 = min(RIGHT_X - 2, x + 24);
    int y1 = min(BOT_Y - 2, y + 18);
    tft.fillRect(x0, y0, x1 - x0, y1 - y0, COL_BG);
  };

  auto drawEnemy = [&](int x, int y, uint16_t color) {
    tft.fillTriangle(x, y + 7, x + 14, y, x + 14, y + 14, color);
    tft.fillRect(x + 6, y + 5, 4, 4, COL_FLAPPY);
  };
  auto eraseEnemy = [&](int x, int y) {
    int x0 = max(LEFT_X + 2, x - 1);
    int y0 = max(TOP_Y + 2, y - 1);
    int x1 = min(RIGHT_X - 2, x + 16);
    int y1 = min(BOT_Y - 2, y + 16);
    tft.fillRect(x0, y0, x1 - x0, y1 - y0, COL_BG);
  };

  while (true) {
    float sx = 28, sy = 124, oldSx = sx, oldSy = sy;
    int score = 0, lives = 3;
    int spawnTimer = 0, fireCd = 0, flameTick = 0;

    Bullet bullets[12];
    for (int i = 0; i < 12; i++) bullets[i].active = false;
    Enemy enemies[10];
    for (int i = 0; i < 10; i++) enemies[i].active = false;
    Star stars[18];
    for (int i = 0; i < 18; i++) {
      stars[i] = { (int)random(LEFT_X + 3, RIGHT_X - 3), (int)random(TOP_Y + 3, BOT_Y - 3), (int)random(1, 3) };
    }

    tft.fillScreen(COL_BG);
    drawAppHeader("SPACE", COL_SPACE, "");
    drawHeartsHUD(lives, 3);
    tft.drawRoundRect(LEFT_X, TOP_Y, RIGHT_X - LEFT_X, BOT_Y - TOP_Y, 6, COL_SPACE);
    drawShip((int)sx, (int)sy, true);

    waitTouchRelease();
    unsigned long lastTick = millis();

    while (lives > 0) {
      ledUpdate();
      int16_t tx, ty;
      bool touching = getTouchPoint(tx, ty);
      if (touching) {
        if (hitMenuBtn(tx, ty)) return;
        if (ty >= TOP_Y) {
          float targetX = constrain(tx - 10, LEFT_X + 12, 160);
          float targetY = constrain(ty - 8,  TOP_Y + 4,  BOT_Y - 22);
          sx += (targetX - sx) * 0.45f;
          sy += (targetY - sy) * 0.45f;
        }
      }

      if (millis() - lastTick < 20) { delay(2); continue; }
      lastTick = millis();
      flameTick++;

      // Auto-fire while touching
      if (fireCd > 0) fireCd--;
      if (touching && fireCd == 0) {
        for (int i = 0; i < 12; i++) {
          if (!bullets[i].active) {
            bullets[i] = { true, (int)sx + 23, (int)sy + 7, (int)sx + 23 };
            fireCd = 7;
            break;
          }
        }
      }

      // Scrolling stars
      for (int i = 0; i < 18; i++) {
        tft.drawPixel(stars[i].x, stars[i].y, COL_BG);
        stars[i].x -= stars[i].spd;
        if (stars[i].x <= LEFT_X + 2) {
          stars[i].x = RIGHT_X - 3;
          stars[i].y = random(TOP_Y + 3, BOT_Y - 3);
        }
        tft.drawPixel(stars[i].x, stars[i].y, (stars[i].spd == 2) ? COL_TEXT : COL_DIM);
      }

      // Spawn enemies
      spawnTimer++;
      int rate = max(12, 34 - score / 50);
      if (spawnTimer >= rate) {
        spawnTimer = 0;
        for (int i = 0; i < 10; i++) {
          if (!enemies[i].active) {
            uint16_t cols[3] = { COL_SPACE, COL_CALIB, COL_BREAKOUT };
            enemies[i] = { true, RIGHT_X - 18, (int)random(TOP_Y + 5, BOT_Y - 20), RIGHT_X - 18, (int)random(3, 6), cols[random(0, 3)] };
            break;
          }
        }
      }

      // Update bullets (clamped cleanly inside border)
      for (int i = 0; i < 12; i++) {
        if (!bullets[i].active) continue;
        int bx0 = max(LEFT_X + 2, bullets[i].oldX);
        int bx1 = min(RIGHT_X - 2, bullets[i].oldX + 10);
        if (bx1 > bx0) tft.fillRect(bx0, bullets[i].y, bx1 - bx0, 3, COL_BG);
        bullets[i].oldX = bullets[i].x;
        bullets[i].x += 9;
        if (bullets[i].x + 10 >= RIGHT_X - 2) {
          bullets[i].active = false;
        }
      }

      // Update enemies & collisions
      bool scoreChanged = false;
      for (int i = 0; i < 10; i++) {
        if (!enemies[i].active) continue;
        eraseEnemy(enemies[i].oldX, enemies[i].y);
        enemies[i].oldX = enemies[i].x;
        enemies[i].x -= enemies[i].speed;

        bool dead = false;
        for (int b = 0; b < 12; b++) {
          if (!bullets[b].active) continue;
          if (bullets[b].x + 10 >= enemies[i].x && bullets[b].x <= enemies[i].x + 14 &&
              bullets[b].y + 3 >= enemies[i].y && bullets[b].y <= enemies[i].y + 14) {
            dead = true;
            int bx0 = max(LEFT_X + 2, bullets[b].oldX);
            int bx1 = min(RIGHT_X - 2, bullets[b].oldX + 10);
            if (bx1 > bx0) tft.fillRect(bx0, bullets[b].y, bx1 - bx0, 3, COL_BG);
            bullets[b].active = false;
            score += 10;
            scoreChanged = true;
            ledPulse(false, true, false, 35);
            break;
          }
        }
        if (dead) {
          enemies[i].active = false;
          continue;
        }

        // Hit ship?
        if (enemies[i].x <= sx + 20 && enemies[i].x + 14 >= sx &&
            enemies[i].y <= sy + 15 && enemies[i].y + 14 >= sy + 1) {
          enemies[i].active = false;
          lives--;
          drawHeartsHUD(lives, 3);
          ledPulse(true, false, false, 180);
          continue;
        }

        if (enemies[i].x <= LEFT_X + 3) {
          enemies[i].active = false;
          score += 1;
          scoreChanged = true;
        } else {
          drawEnemy(enemies[i].x, enemies[i].y, enemies[i].color);
        }
      }

      if (scoreChanged) {
        char buf[20];
        snprintf(buf, sizeof(buf), "SPACE S:%d", score);
        tft.fillRect(76, 4, 178, 19, COL_SURFACE);
        tft.setTextColor(COL_SPACE, COL_SURFACE);
        tft.drawCentreString(buf, 160, 6, 2);
      }

      // Draw bullets
      for (int i = 0; i < 12; i++) {
        if (bullets[i].active) {
          tft.fillRect(bullets[i].x, bullets[i].y, 10, 3, COL_FLAPPY);
        }
      }

      // Draw ship
      eraseShip((int)oldSx, (int)oldSy);
      drawShip((int)sx, (int)sy, (flameTick & 2) != 0);
      oldSx = sx; oldSy = sy;
    }

    bool newBest = recordScore(4, score);
    char l1[24], l2[24];
    snprintf(l1, sizeof(l1), "Score: %d", score);
    snprintf(l2, sizeof(l2), "Best:  %d", hiScores[4]);
    if (!showEndCard(newBest ? "NEW BEST!" : "SHIP LOST", COL_SPACE, l1, l2, newBest)) return;
  }
}

// ============================================================================
// 6. CALCULATOR (Direct Touch Keypad + exact evaluator from calculator.py)
// ============================================================================
String evalExpr(const String& expr) {
  if (expr.length() == 0) return "0";

  double nums[32];
  char ops[32];
  int numCnt = 0, opCnt = 0;
  int i = 0, n = expr.length();

  while (i < n) {
    char ch = expr[i];
    bool expectNum = (numCnt == opCnt);
    if (isdigit(ch) || ch == '.' || (ch == '-' && expectNum)) {
      int j = i + (ch == '-' ? 1 : 0);
      if (j >= n || (!isdigit(expr[j]) && expr[j] != '.')) return "Err";
      int dots = 0;
      while (j < n && (isdigit(expr[j]) || expr[j] == '.')) {
        if (expr[j] == '.') dots++;
        j++;
      }
      if (dots > 1 || numCnt >= 32) return "Err";
      nums[numCnt++] = expr.substring(i, j).toDouble();
      i = j;
    } else if ((ch == '+' || ch == '-' || ch == '*' || ch == '/' || ch == '%') && !expectNum) {
      if (opCnt >= 32) return "Err";
      ops[opCnt++] = ch;
      i++;
    } else {
      return "Err";
    }
  }
  if (numCnt != opCnt + 1) return "Err";

  // Pass 1: *, /, %
  double vals[32];
  char addOps[32];
  int vCnt = 1, aCnt = 0;
  vals[0] = nums[0];
  for (int k = 0; k < opCnt; k++) {
    char op = ops[k];
    double rhs = nums[k + 1];
    if (op == '*') vals[vCnt - 1] *= rhs;
    else if (op == '/') { if (rhs == 0.0) return "Div0"; vals[vCnt - 1] /= rhs; }
    else if (op == '%') { if (rhs == 0.0) return "Div0"; vals[vCnt - 1] = fmod(vals[vCnt - 1], rhs); }
    else { addOps[aCnt++] = op; vals[vCnt++] = rhs; }
  }

  // Pass 2: +, -
  double res = vals[0];
  for (int k = 0; k < aCnt; k++) {
    res = (addOps[k] == '+') ? (res + vals[k + 1]) : (res - vals[k + 1]);
  }

  if (fabs(res) < 1e12 && fabs(res - round(res)) < 1e-9) {
    char buf[24];
    snprintf(buf, sizeof(buf), "%.0f", round(res));
    return String(buf);
  }
  char buf[24];
  snprintf(buf, sizeof(buf), "%.6f", res);
  String s(buf);
  while (s.endsWith("0")) s.remove(s.length() - 1);
  if (s.endsWith(".")) s.remove(s.length() - 1);
  if (s.length() > 14) {
    snprintf(buf, sizeof(buf), "%.5g", res);
    s = String(buf);
  }
  return s;
}

void runCalculator() {
  static const char* KEYS[4][5] = {
    { "7", "8", "9", "/", "BS" },
    { "4", "5", "6", "*", "C"  },
    { "1", "2", "3", "-", "%"  },
    { "0", ".", "=", "+", "EX" },
  };
  const int SX = 8, SY = 86, BW = 58, BH = 34, GX = 4, GY = 4;

  auto keyColor = [&](const char* k) -> uint16_t {
    if (strcmp(k, "=") == 0)  return COL_SNAKE_DK;
    if (strcmp(k, "EX") == 0) return 0x8000;
    if (strcmp(k, "C") == 0 || strcmp(k, "BS") == 0) return 0x8280;
    if (strchr("+-*/%", k[0]) && k[1] == '\0') return 0x1A75;
    return COL_SURFACE2;
  };

  auto drawKey = [&](int r, int c, bool pressed) {
    const char* k = KEYS[r][c];
    int x = SX + c * (BW + GX);
    int y = SY + r * (BH + GY);
    uint16_t bg = pressed ? COL_TEXT : keyColor(k);
    uint16_t fg = pressed ? TFT_BLACK : COL_TEXT;
    tft.fillRoundRect(x, y, BW, BH, 7, bg);
    tft.drawRoundRect(x, y, BW, BH, 7, pressed ? COL_CALC : COL_BORDER);
    tft.setTextColor(fg, bg);
    tft.drawCentreString(k, x + BW / 2, y + 9, 2);
  };

  auto drawReadout = [&](const String& text, bool evaled) {
    tft.fillRoundRect(8, 32, 304, 46, 8, 0x0861);
    tft.drawRoundRect(8, 32, 304, 46, 8, COL_CALC);
    bool isErr = (text == "Err" || text == "Div0");
    if (isErr) {
      tft.fillRoundRect(16, 44, 22, 22, 5, COL_DANGER);
      tft.setTextColor(COL_TEXT, COL_DANGER);
      tft.drawCentreString("!", 27, 47, 2);
    } else if (evaled) {
      tft.setTextColor(COL_SNAKE, 0x0861);
      tft.drawCentreString("=", 24, 47, 2);
    }
    String shown = text.length() > 16 ? text.substring(text.length() - 16) : text;
    tft.setTextColor(isErr ? COL_CALIB : COL_TEXT, 0x0861);
    if (shown.length() <= 11) {
      tft.drawRightString(shown, 302, 43, 4);
    } else {
      tft.drawRightString(shown, 302, 47, 2);
    }
  };

  String expr = "", display = "0";
  bool evaled = false;

  tft.fillScreen(COL_BG);
  drawAppHeader("CALCULATOR", COL_CALC, "TOUCH");
  drawReadout(display, false);
  for (int r = 0; r < 4; r++)
    for (int c = 0; c < 5; c++)
      drawKey(r, c, false);

  waitTouchRelease();
  while (true) {
    ledUpdate();
    int16_t tx, ty;
    if (!getTouchPoint(tx, ty)) { delay(12); continue; }
    if (hitMenuBtn(tx, ty)) return;

    int c = (tx - SX) / (BW + GX);
    int r = (ty - SY) / (BH + GY);
    if (r >= 0 && r < 4 && c >= 0 && c < 5) {
      const char* k = KEYS[r][c];
      drawKey(r, c, true);
      ledPulse(false, false, true, 25);
      waitTouchRelease();
      drawKey(r, c, false);

      if (strcmp(k, "EX") == 0) return;
      else if (strcmp(k, "C") == 0) {
        expr = ""; display = "0"; evaled = false;
      } else if (strcmp(k, "BS") == 0) {
        if (evaled) { expr = ""; display = "0"; evaled = false; }
        else {
          if (expr.length() > 0) expr.remove(expr.length() - 1);
          display = expr.length() ? expr : "0";
        }
      } else if (strcmp(k, "=") == 0) {
        String res = evalExpr(expr);
        display = res;
        expr = (res == "Err" || res == "Div0") ? "" : res;
        evaled = true;
      } else if (strchr("+-*/%", k[0]) && k[1] == '\0') {
        if (evaled) evaled = false;
        if (expr.length() == 0) { if (k[0] == '-') expr = "-"; }
        else if (strchr("+-*/%", expr[expr.length() - 1])) expr[expr.length() - 1] = k[0];
        else expr += k;
        display = expr.length() ? expr : "0";
      } else if (strcmp(k, ".") == 0) {
        if (evaled) { expr = "0."; evaled = false; }
        else {
          bool hasDot = false;
          for (int i = expr.length() - 1; i >= 0 && !strchr("+-*/%", expr[i]); i--) {
            if (expr[i] == '.') { hasDot = true; break; }
          }
          if (!hasDot) {
            if (expr.length() == 0 || strchr("+-*/%", expr[expr.length() - 1])) expr += "0.";
            else expr += ".";
          }
        }
        display = expr;
      } else {
        if (evaled) { expr = k; evaled = false; }
        else expr += k;
        display = expr;
      }
      drawReadout(display, evaled);
    }
  }
}

// ============================================================================
// 7. 5-POINT TOUCH CALIBRATION (Saves to NVS Preferences!)
// ============================================================================
void runCalibration() {
  resetTextStyle();
  struct Target { int16_t x, y; const char* name; };
  const Target targets[5] = {
    { 20,  20,  "TOP-LEFT"     },
    { 300, 20,  "TOP-RIGHT"    },
    { 300, 220, "BOTTOM-RIGHT" },
    { 20,  220, "BOTTOM-LEFT"  },
    { 160, 120, "CENTER"       }
  };
  auto drawX = [&](int16_t x, int16_t y, uint16_t col, int16_t r = 12) {
    tft.drawCircle(x, y, r, col);
    tft.drawLine(x - r - 4, y, x + r + 4, y, col);
    tft.drawLine(x, y - r - 4, x, y + r + 4, col);
    tft.fillCircle(x, y, 2, col);
  };

  float rx[5], ry[5];
  waitTouchRelease();

  for (int idx = 0; idx < 5; idx++) {
    tft.fillScreen(COL_BG);
    for (int i = 0; i < idx; i++) drawX(targets[i].x, targets[i].y, COL_SNAKE_DK, 8);
    drawX(targets[idx].x, targets[idx].y, COL_FLAPPY, 12);

    tft.setTextColor(COL_TEXT, COL_BG);
    char buf[36];
    snprintf(buf, sizeof(buf), "Point %d/5: Tap %s", idx + 1, targets[idx].name);
    tft.drawCentreString(buf, 160, idx == 4 ? 54 : 108, 2);
    tft.setTextColor(COL_DIM, COL_BG);
    tft.drawCentreString("Hold steady until green", 160, idx == 4 ? 76 : 130, 2);

    long sx = 0, sy = 0;
    int cnt = 0;
    while (cnt < 12) {
      int16_t dummyX, dummyY, rawX, rawY;
      if (getTouchPoint(dummyX, dummyY, &rawX, &rawY)) {
        sx += rawX; sy += rawY; cnt++;
        delay(15);
      } else {
        sx = 0; sy = 0; cnt = 0;
        delay(10);
      }
    }
    rx[idx] = (float)sx / 12.0f;
    ry[idx] = (float)sy / 12.0f;
    drawX(targets[idx].x, targets[idx].y, COL_SNAKE, 12);
    ledPulse(false, true, false, 60);
    waitTouchRelease();
  }

  float dRx = ((rx[1] - rx[0]) + (rx[2] - rx[3])) / 2.0f;
  float dRy = ((ry[1] - ry[0]) + (ry[2] - ry[3])) / 2.0f;
  bool swapXY = (fabsf(dRy) > fabsf(dRx));
  auto uOf = [&](int i) { return swapXY ? ry[i] : rx[i]; };
  auto vOf = [&](int i) { return swapXY ? rx[i] : ry[i]; };

  float uL = (uOf(0) + uOf(3)) / 2.0f;
  float uR = (uOf(1) + uOf(2)) / 2.0f;
  float vT = (vOf(0) + vOf(1)) / 2.0f;
  float vB = (vOf(3) + vOf(2)) / 2.0f;

  if (fabsf(uR - uL) > 200 && fabsf(vB - vT) > 200) {
    tcal.swapXY = swapXY;
    tcal.ax = 280.0f / (uR - uL);
    tcal.bx = 20.0f - tcal.ax * uL;
    tcal.ay = 200.0f / (vB - vT);
    tcal.by = 20.0f - tcal.ay * vT;
    saveTouchCal();
  }

  // Verify pad
  auto drawPad = [&]() {
    tft.fillScreen(COL_BG);
    drawAppHeader("CALIB SAVED", COL_CALIB, "CLEAR");
    for (int x = 40; x < SCREEN_W; x += 40) tft.drawFastVLine(x, 28, SCREEN_H - 28, 0x10A4);
    for (int y = 60; y < SCREEN_H; y += 40) tft.drawFastHLine(0, y, SCREEN_W, 0x10A4);
    for (int i = 0; i < 5; i++) drawX(targets[i].x, targets[i].y, COL_PONG, 8);
    tft.setTextColor(COL_DIM, COL_BG);
    tft.drawCentreString("Draw to test accuracy  |  < MENU when done", 160, 222, 1);
  };
  drawPad();

  while (true) {
    ledUpdate();
    int16_t tx, ty;
    if (getTouchPoint(tx, ty)) {
      if (hitMenuBtn(tx, ty)) return;
      if (tx > 240 && ty < 30) { drawPad(); waitTouchRelease(); continue; }
      if (ty >= 30) tft.fillCircle(tx, ty, 3, COL_SNAKE);
    }
    delay(12);
  }
}

// ============================================================================
// SPLASH & HOME CAROUSEL MENU
// ============================================================================
void drawSplash() {
  resetTextStyle();
  static const uint16_t PAD[10] = {
    0x0000, 0x3FFC, 0x7FFE, 0xDBDF, 0xC3CF, 0xDBDF, 0xFFFF, 0xF00F, 0x6006, 0x0000
  };
  tft.fillScreen(COL_BG);
  tft.drawRoundRect(10, 10, 300, 220, 16, COL_PONG);
  tft.drawRoundRect(14, 14, 292, 212, 13, 0x1A75);

  // Scaled 4x gamepad icon (64x40)
  for (int r = 0; r < 10; r++) {
    for (int c = 0; c < 16; c++) {
      if (PAD[r] & (1U << (15 - c))) {
        tft.fillRect(128 + c * 4, 42 + r * 4, 4, 4, COL_PONG);
      }
    }
  }
  tft.setTextColor(COL_TEXT, COL_BG);
  tft.drawCentreString("ARCADE OS", 160, 98, 4);
  tft.setTextColor(COL_FLAPPY, COL_BG);
  tft.drawCentreString("CYD 2.8\" TOUCH CONSOLE", 160, 130, 2);

  tft.drawRoundRect(60, 166, 200, 16, 8, COL_BORDER);
  for (int step = 1; step <= 20; step++) {
    int16_t tx, ty;
    if (getTouchPoint(tx, ty)) break;
    int w = (194 * step) / 20;
    uint16_t col = (step < 10) ? COL_PONG : ((step < 16) ? COL_SNAKE : COL_FLAPPY);
    tft.fillRoundRect(63, 169, w, 10, 5, col);
    delay(45);
  }
  waitTouchRelease();
}

void drawHomeMenu(int selected) {
  resetTextStyle();
  const AppInfo& app = APPS[selected];
  const AppInfo& prevApp = APPS[(selected - 1 + NUM_APPS) % NUM_APPS];
  const AppInfo& nextApp = APPS[(selected + 1) % NUM_APPS];

  tft.fillScreen(COL_BG);

  // Sleek Top Header Bar
  tft.fillRect(0, 0, SCREEN_W, 28, COL_SURFACE);
  tft.drawFastHLine(0, 28, SCREEN_W, app.accent);
  tft.setTextColor(COL_PONG, COL_SURFACE);
  tft.drawString("ARCADE OS", 10, 6, 2);

  // Right status / HI score pill
  char rtxt[20];
  if (app.tag) snprintf(rtxt, sizeof(rtxt), "%s", app.tag);
  else if (hiScores[app.scoreIdx] > 0) snprintf(rtxt, sizeof(rtxt), "HI: %d", hiScores[app.scoreIdx]);
  else snprintf(rtxt, sizeof(rtxt), "GAME");

  tft.fillRoundRect(230, 4, 82, 20, 10, COL_SURFACE2);
  tft.drawRoundRect(230, 4, 82, 20, 10, app.accent);
  tft.setTextColor(app.accent, COL_SURFACE2);
  tft.drawCentreString(rtxt, 271, 10, 1);

  // Left & Right Arrow buttons
  tft.fillTriangle(7, 112, 17, 99, 17, 125, COL_DIM);
  tft.fillTriangle(313, 112, 303, 99, 303, 125, COL_DIM);

  // Left Peek Card
  tft.fillRoundRect(22, 68, 56, 88, 10, COL_SURFACE);
  tft.drawRoundRect(22, 68, 56, 88, 10, COL_BORDER);
  drawBitmap16(prevApp.icon, 34, 90, 2, COL_DIM);
  tft.setTextColor(COL_DIM, COL_SURFACE);
  String pLbl = String(prevApp.title);
  if (pLbl.length() > 6) pLbl = pLbl.substring(0, 6);
  tft.drawCentreString(pLbl, 50, 134, 1);

  // Right Peek Card
  tft.fillRoundRect(242, 68, 56, 88, 10, COL_SURFACE);
  tft.drawRoundRect(242, 68, 56, 88, 10, COL_BORDER);
  drawBitmap16(nextApp.icon, 254, 90, 2, COL_DIM);
  tft.setTextColor(COL_DIM, COL_SURFACE);
  String nLbl = String(nextApp.title);
  if (nLbl.length() > 6) nLbl = nLbl.substring(0, 6);
  tft.drawCentreString(nLbl, 270, 134, 1);

  // Hero Center Card with drop shadow + glowing accent border
  int16_t cx = 88, cy = 40, cw = 144, ch = 146;
  tft.fillRoundRect(cx + 5, cy + 5, cw, ch, 14, COL_SHADOW);
  tft.fillRoundRect(cx, cy, cw, ch, 14, COL_SURFACE);
  tft.drawRoundRect(cx, cy, cw, ch, 14, app.accent);
  tft.drawRoundRect(cx + 1, cy + 1, cw - 2, ch - 2, 13, app.accent);

  // Icon glow backdrop + 4x scaled 16x16 bitmap (64x64)
  tft.fillRoundRect(120, 50, 80, 74, 12, COL_SURFACE2);
  drawBitmap16(app.icon, 128, 55, 4, app.accent);

  // Title
  tft.setTextColor(COL_TEXT, COL_SURFACE);
  tft.drawCentreString(app.title, 160, 130, 2);

  // Launch pill inside hero card
  tft.fillRoundRect(114, 152, 92, 24, 12, app.accent);
  tft.setTextColor(TFT_BLACK, app.accent);
  tft.drawCentreString(app.tag ? "OPEN" : "PLAY", 160, 156, 2);

  // Bottom pagination dots (active stretches into pill)
  int totalW = (NUM_APPS - 1) * 18 + 16;
  int dx = (SCREEN_W - totalW) / 2;
  for (int i = 0; i < NUM_APPS; i++) {
    if (i == selected) {
      tft.fillRoundRect(dx, 202, 18, 7, 3, app.accent);
      dx += 24;
    } else {
      tft.fillCircle(dx + 4, 205, 3, COL_BORDER);
      dx += 16;
    }
  }

  tft.setTextColor(COL_DIM, COL_BG);
  tft.drawCentreString("Tap card to launch  |  < > or side cards", 160, 221, 1);
}

// ============================================================================
// SETUP & MAIN LOOP
// ============================================================================
int selectedApp = 0;

void setup() {
  Serial.begin(115200);

  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  ledOff();

  loadStorage();
  randomSeed(esp_random());

  // Initialize VSPI touch bus (separate from HSPI display in User_Setup.h)
  touchSpi.begin(XPT2046_CLK, XPT2046_MISO, XPT2046_MOSI, XPT2046_CS);
  ts.begin(touchSpi);
  ts.setRotation(1);

  // Initialize HSPI TFT display
  tft.init();
  tft.setRotation(1);

  drawSplash();
  drawHomeMenu(selectedApp);
}

void loop() {
  ledUpdate();
  int16_t tx, ty;
  if (!getTouchPoint(tx, ty)) {
    delay(15);
    return;
  }

  // Left side / peek card / arrow -> Previous app
  if (tx < 82 && ty > 35 && ty < 200) {
    selectedApp = (selectedApp - 1 + NUM_APPS) % NUM_APPS;
    ledPulse(false, false, true, 30);
    drawHomeMenu(selectedApp);
    waitTouchRelease();
  }
  // Right side / peek card / arrow -> Next app
  else if (tx > 238 && ty > 35 && ty < 200) {
    selectedApp = (selectedApp + 1) % NUM_APPS;
    ledPulse(false, false, true, 30);
    drawHomeMenu(selectedApp);
    waitTouchRelease();
  }
  // Center hero card -> Launch app!
  else if (tx >= 88 && tx <= 232 && ty >= 40 && ty <= 188) {
    ledPulse(false, true, false, 50);
    waitTouchRelease();
    APPS[selectedApp].runner();
    ledOff();
    drawHomeMenu(selectedApp);
    waitTouchRelease();
  }
  // Pagination dots quick jump
  else if (ty >= 194 && ty <= 220) {
    int idx = constrain((tx - 80) / 23, 0, NUM_APPS - 1);
    if (idx != selectedApp) {
      selectedApp = idx;
      drawHomeMenu(selectedApp);
    }
    waitTouchRelease();
  }
}
