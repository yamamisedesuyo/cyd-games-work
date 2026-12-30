// MorseKeyer V1.167 for ESP32-2432S028R CYD
// V1.167: wifiLoop stays idle while WIFI WAIT BT
// V1.167: Boot BT first, WIFI starts after keyboard connects or 30 sec
// V1.167: BT restart guard, coex balance, saved keyboard direct connect
// V1.167: Keep SD mounted (no SD.end) so SLOT LIST works after BT/WiFi start
// V1.167: BT indicator green same size as WIFI, SET header/NEXT overlap fix
// V1.167: WiFi+BT trial: coex prefer WiFi, static web page, poll guard, BT update throttle
// V1.162: Bluetooth Classic keyboard. EDIT typing, F1-F3 = PLAY M1-M3
// V1.162: WIFI/BT individual ON/OFF, SET 10/10 BT page, TOP BT display, HLP version only
// V1.162: rename btKbStart/btKbStarted (ESP32 core name conflict), fix BtKeyEvent prototypes
// V1.162: SET 9/10 COLOR theme 6 patterns for main screen
// V1.162: SET NEXT label on pages 7/8 and 8/8, REP STOP label, M button text alignment
// V1.153: Message area background red to dark grey
// V1.152: WiFi ON/OFF in SET 8/10, green WIFI indicator on TOP, RGB order fix
// V1.146: SET 8/10 WiFi IP and QR code
// V1.147: Web TOP control, long press repeat, state display
// V1.148: Web SET items
// V1.149: Fix forward declarations and raw HTML quote
// V1.150: Fix Web text input overwrite
// V1.151: Fix Web text save echo and cache
// V1.151: WiFi STA from wifi.txt, browser M1-M3 edit and PLAY
// V1.151: Partial redraw in QWERTY and picker edit
// V1.151: QWERTY SPACE 78, orange filled arrows 30
// V1.151: Remove opening dot/dash flow, DE+callsign only
// V1.151: Opening DE display fix + version hold 2.5s
// V1.151: Startup opening when STARTUP ON only
// Based on V1.110 - Display / Touch / Timing NOT changed (SET only)
// V1.151: V1.135 + DETAIL M1/M2/M3 white frames
// Display/Touch: LGFX_CYD, rotation 5, touch offset 3 - UNCHANGED
#include <esp_ota_ops.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <EspBleClassic.h>
#if __has_include(<esp_coexist.h>)
#include <esp_coexist.h>
#define MK_HAS_COEX 1
#else
#define MK_HAS_COEX 0
#endif
void coexSetPreference(bool preferWifi) {
#if MK_HAS_COEX
  esp_coex_preference_set(preferWifi ? ESP_COEX_PREFER_WIFI : ESP_COEX_PREFER_BALANCE);
#else
  (void)preferWifi;
#endif
}
// V1.151 forward declarations
void drawScreen();
void drawSettingsScreen();
bool sdReinit(); bool sdForceRemount();
void sdRestoreTouch();
String slotPath(int idx);
String unescStr(String s);
void btKbStart();
void btKbStop();
void btLoop();
void btUpdateOnly();
class LGFX_CYD : public lgfx::LGFX_Device {
  lgfx::Panel_ILI9341 _panel;
  lgfx::Bus_SPI _bus;
  lgfx::Light_PWM _light;
  lgfx::Touch_XPT2046 _touch;
public:
  LGFX_CYD() {
    { auto cfg = _bus.config(); cfg.spi_host = SPI2_HOST; cfg.spi_mode = 0; cfg.freq_write = 20000000; cfg.freq_read = 8000000; cfg.spi_3wire = false; cfg.use_lock = true; cfg.dma_channel = 0; cfg.pin_sclk = 14; cfg.pin_mosi = 13; cfg.pin_miso = 12; cfg.pin_dc = 2; _bus.config(cfg); _panel.setBus(&_bus); }
    { auto cfg = _panel.config(); cfg.pin_cs = 15; cfg.pin_rst = 4; cfg.pin_busy = -1; cfg.memory_width = 320; cfg.memory_height = 240; cfg.panel_width = 320; cfg.panel_height = 240; cfg.offset_x = 0; cfg.offset_y = 0; cfg.offset_rotation = 0; cfg.dummy_read_pixel = 8; cfg.dummy_read_bits = 1; cfg.readable = true; cfg.invert = false; cfg.rgb_order = true; cfg.dlen_16bit = false; cfg.bus_shared = true; _panel.config(cfg); }
    { auto cfg = _light.config(); cfg.pin_bl = 21; cfg.invert = false; cfg.freq = 44100; cfg.pwm_channel = 7; _light.config(cfg); _panel.setLight(&_light); }
    { auto cfg = _touch.config(); cfg.x_min = 200; cfg.x_max = 3800; cfg.y_min = 200; cfg.y_max = 3800; cfg.pin_cs = 33; cfg.pin_int = -1; cfg.bus_shared = true; cfg.offset_rotation = 3; cfg.spi_host = SPI3_HOST; cfg.freq = 1000000; cfg.pin_sclk = 25; cfg.pin_mosi = 32; cfg.pin_miso = 39; _touch.config(cfg); _panel.setTouch(&_touch); }
    setPanel(&_panel);
  }
};
LGFX_CYD tft;
Preferences prefs;
const int PIN_DOT = 35;
const int PIN_DASH = 22;
const int PIN_KEY = 27;
const int PIN_TONE = 26;
const char* CHAR_ORDER = "_/?=<>()0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ@";
int charToIdx(char c) {
  if (c == ' ') return 0;
  if (c == '/') return 1;
  if (c == '?') return 2;
  if (c == '=') return 3;
  if (c == '<') return 4;
  if (c == '>') return 5;
  if (c == '(') return 6;
  if (c == ')') return 7;
  if (c >= '0' && c <= '9') return 8 + (c - '0');
  if (c >= 'A' && c <= 'Z') return 18 + (c - 'A');
  if (c >= 'a' && c <= 'z') return 18 + (c - 'a');
  if (c == '@') return 44;
  return 0;
}
String msgs[4] = {"CQ DE <CALL> <JCCG> <POTA> K", "UR RST 599 5NN BK", "73 TU E E", "TU E E"};
int wpm = 20; int lowWpm = 12; int midWpm = 20; int highWpm = 28;
bool isPlaying = false; bool isRepeating = false; int playingIdx = -1;
unsigned long lastTouch = 0; bool editing = false; bool showingHelp = false; bool showingSettings = false;
int helpPage = 0; int editIdx = 0; String editMsg = ""; int editPos = 0; int pickerIdx = 0; bool insertMode = true;
bool spkOn = true; int volume = 7; int repeatSec = 3; bool ignoreStopUntilRelease = false;
String callsign = "JS6UWQ"; bool startupMorse = true; int toneHz = 700; bool paddleRev = false;
unsigned long lastBeaconTime = 0; int settingsPage = 0; int editTarget = 0;
String slotTitleCur = "SLOT000"; int curSlot = 0; bool showingSlotConfirm = false; int slotConfirmMode = 0; bool showingSlotList = false; int slotListPage = 0; int slotListCount = 0; int slotListIdx[1000];
int inputMode = 0;
bool tuningOn = false; bool tuningToneOn = false; bool keyOutputOff = false; bool editFromDetail = false;
bool showingSlotDetail = false; bool showingSlotDelete = false; int slotDetailIdx = 0; String slotDetailTitle = ""; String slotDetailMsgs[3]; bool slotDetailHasFile = false;
String jccCode = "JCC4713"; String potaCode = "JP1234"; bool toneIsOn = false; int lastToneHz = -1;
float nattoFactor = 1.0; bool inNatto = false; float dashRatio = 3.0; float atSpeed = 2.0; int backlight = 200;
bool yuragiOn = false; float yuragiPct = 10.0; bool yuragiMemory = true; bool yuragiPaddle = false; float yuragiClamp = 0.5;
int paddleTarget = 0; int keyMode = 0; bool halfSpeed = false; bool straightWasOn = false;
bool beepOn = true; bool sdOk = false; int sdErr = 0; SPIClass spiSD(VSPI); bool sdMounted = false;
int latchMs = 0;
// V1.151 WiFi globals
WebServer webServer(80);
struct WifiProfile { String name; String ssid; String pass; };
WifiProfile wifiProfiles[5];
int wifiProfileCount = 0;
bool wifiOn = true;
bool wifiConnected = false;
bool wifiTrying = false;
bool webServerStarted = false;
bool webPlayRequest = false;
bool webRepeatRequest = false;
bool webStopRequest = false;
int webPlayIdx = -1;
int wifiTryIdx = 0;
unsigned long wifiTryStart = 0;
unsigned long wifiNextTryAt = 0;
unsigned long wifiBannerUntil = 0;
bool wifiBannerShown = false;
String wifiStatus = "WIFI OFF";
String wifiIpStr = "";
String wifiSsidCur = "";
enum PaddleState { P_IDLE, P_DOT_ON, P_DOT_GAP, P_DASH_ON, P_DASH_GAP };
PaddleState paddleState = P_IDLE; unsigned long paddleTimer = 0; bool dotLatch = false; bool dashLatch = false; bool lastWasDot = false;
int colorThemeIdx = 0;
const char* colorThemeNames[6] = {"STANDARD", "OUTDOOR", "DAYLIGHT", "NIGHT", "RETRO", "BLUE-ORANGE"};
uint16_t thBg = TFT_BLACK;
uint16_t thHeaderBg = TFT_NAVY;
uint16_t thHeaderText = TFT_WHITE;
uint16_t thMsgBg = 0x4208;
uint16_t thMsgText = TFT_WHITE;
uint16_t thPlayBg = TFT_DARKGREEN;
uint16_t thStopBg = TFT_RED;
uint16_t thRepBg = TFT_ORANGE;
uint16_t thSpeedSelBg = TFT_BLUE;
uint16_t thSpeedBg = TFT_DARKGREY;
uint16_t thBtnBg = TFT_DARKGREY;
uint16_t thBtnText = TFT_WHITE;
void applyColorTheme() {
  if (colorThemeIdx < 0 || colorThemeIdx > 5) colorThemeIdx = 0;
  switch (colorThemeIdx) {
    case 1:
      thBg = TFT_BLACK; thHeaderBg = TFT_BLACK; thHeaderText = TFT_YELLOW;
      thMsgBg = TFT_BLACK; thMsgText = TFT_YELLOW;
      thPlayBg = TFT_DARKGREEN; thStopBg = TFT_RED; thRepBg = TFT_ORANGE;
      thSpeedSelBg = TFT_BLUE; thSpeedBg = 0x4208; thBtnBg = 0x4208; thBtnText = TFT_WHITE;
      break;
    case 2:
      thBg = TFT_WHITE; thHeaderBg = TFT_NAVY; thHeaderText = TFT_WHITE;
      thMsgBg = TFT_WHITE; thMsgText = TFT_BLACK;
      thPlayBg = TFT_DARKGREEN; thStopBg = TFT_RED; thRepBg = TFT_ORANGE;
      thSpeedSelBg = TFT_BLUE; thSpeedBg = TFT_DARKGREY; thBtnBg = TFT_NAVY; thBtnText = TFT_WHITE;
      break;
    case 3:
      thBg = TFT_NAVY; thHeaderBg = TFT_BLACK; thHeaderText = TFT_CYAN;
      thMsgBg = TFT_BLACK; thMsgText = TFT_CYAN;
      thPlayBg = TFT_DARKGREEN; thStopBg = 0x8000; thRepBg = TFT_BROWN;
      thSpeedSelBg = TFT_BLUE; thSpeedBg = 0x4208; thBtnBg = 0x4208; thBtnText = TFT_WHITE;
      break;
    case 4:
      thBg = TFT_BLACK; thHeaderBg = TFT_BLACK; thHeaderText = TFT_GREEN;
      thMsgBg = TFT_BLACK; thMsgText = TFT_GREEN;
      thPlayBg = TFT_DARKGREEN; thStopBg = TFT_ORANGE; thRepBg = TFT_MAGENTA;
      thSpeedSelBg = TFT_DARKGREEN; thSpeedBg = 0x4208; thBtnBg = 0x4208; thBtnText = TFT_WHITE;
      break;
    case 5:
      thBg = TFT_BLACK; thHeaderBg = TFT_BLUE; thHeaderText = TFT_WHITE;
      thMsgBg = 0x4208; thMsgText = TFT_WHITE;
      thPlayBg = TFT_BLUE; thStopBg = TFT_ORANGE; thRepBg = TFT_MAGENTA;
      thSpeedSelBg = TFT_ORANGE; thSpeedBg = TFT_BLUE; thBtnBg = TFT_BLUE; thBtnText = TFT_WHITE;
      break;
    default:
      thBg = TFT_BLACK; thHeaderBg = TFT_NAVY; thHeaderText = TFT_WHITE;
      thMsgBg = 0x4208; thMsgText = TFT_WHITE;
      thPlayBg = TFT_DARKGREEN; thStopBg = TFT_RED; thRepBg = TFT_ORANGE;
      thSpeedSelBg = TFT_BLUE; thSpeedBg = TFT_DARKGREY; thBtnBg = TFT_DARKGREY; thBtnText = TFT_WHITE;
      break;
  }
}
bool idleSaveOn = false;
int idleSaveSec = 60;
bool memoryDimOn = false;
unsigned long psLastAction = 0;
int psState = 0;
unsigned long psDimStart = 0;
unsigned long psWakeGuardUntil = 0;
bool psWakeWaitRelease = false;
bool psMemoryDimActive = false;
int psCurrentBrightness = -1;
bool isPaddlePressed();
void keyOff();
void psSetBrightness(int v) { if (v < 0) v = 0; if (v > 255) v = 255; if (v != psCurrentBrightness) { psCurrentBrightness = v; tft.setBrightness(v); } }
void psRestoreBrightness() { psCurrentBrightness = backlight; tft.setBrightness(backlight); }
void psResetIdle() { psLastAction = millis(); if (psState == 1) { psState = 0; psRestoreBrightness(); } }
int psStage1Brightness() { int v = backlight * 2 / 3; if (v > 100) v = 100; if (v < 10) v = 10; return v; }
int psStage2Brightness() { int v = backlight / 3; if (v > 50) v = 50; if (v < 5) v = 5; return v; }
void psMemoryDimStart() { if (!memoryDimOn) return; psMemoryDimActive = true; psState = 3; psDimStart = millis(); psSetBrightness(psStage1Brightness()); }
void psMemoryTick() { if (!psMemoryDimActive || !memoryDimOn) return; unsigned long e = millis() - psDimStart; if (e < 700) psSetBrightness(psStage1Brightness()); else if (e < 1400) psSetBrightness(psStage2Brightness()); else psSetBrightness(10); }
void psMemoryDimEnd() { if (psMemoryDimActive) { psMemoryDimActive = false; if (psState == 3) psState = 0; psRestoreBrightness(); } psLastAction = millis(); }
bool psLoopGate(bool inNormalScreen, bool paddleNow) {
  unsigned long now = millis();
  if (psLastAction == 0) psLastAction = now;
  bool touched = false;
  if (psWakeWaitRelease || psState == 2 || psState == 1 || idleSaveOn) { uint16_t ptx, pty; touched = tft.getTouch(&ptx, &pty); }
  if (psWakeWaitRelease) {
    if (touched || paddleNow) return true;
    if ((long)(now - psWakeGuardUntil) < 0) return true;
    psWakeWaitRelease = false; dotLatch = false; dashLatch = false; paddleState = P_IDLE; straightWasOn = false; psLastAction = now; lastTouch = now - 301; return false;
  }
  if (psState == 2) {
    if (paddleNow) { psState = 0; psRestoreBrightness(); psWakeWaitRelease = false; dotLatch = false; dashLatch = false; paddleState = P_IDLE; straightWasOn = false; psLastAction = now; lastTouch = now; return false; }
    if (touched) { psState = 0; psRestoreBrightness(); psWakeGuardUntil = now + 500; psWakeWaitRelease = true; dotLatch = false; dashLatch = false; paddleState = P_IDLE; straightWasOn = false; keyOff(); psLastAction = now; }
    return true;
  }
  if (!inNormalScreen) { psLastAction = now; if (psState == 1) { psState = 0; psRestoreBrightness(); } return false; }
  if (touched || paddleNow || paddleState != P_IDLE || straightWasOn) { psLastAction = now; if (psState == 1) { psState = 0; psRestoreBrightness(); } return false; }
  if (!idleSaveOn) { psLastAction = now; if (psState == 1) { psState = 0; psRestoreBrightness(); } return false; }
  unsigned long idleMs = now - psLastAction;
  unsigned long limitMs = (unsigned long)idleSaveSec * 1000UL;
  if (idleMs < limitMs) return false;
  psState = 1;
  if (idleMs < limitMs + 1000UL) psSetBrightness(psStage1Brightness());
  else if (idleMs < limitMs + 2000UL) psSetBrightness(psStage2Brightness());
  else { psState = 2; psSetBrightness(0); }
  return false;
}
String fmt3(int v){ if(v<10) return "00"+String(v); if(v<100) return "0"+String(v); return String(v); }
int dotLen() { return 1200 / wpm; }
float gaussRandom() { static bool hasSpare = false; static float spare = 0; if (hasSpare) { hasSpare = false; return spare; } float u1,u2; do { u1 = (float)esp_random() / 4294967295.0f; } while (u1 <= 0.000001f || u1 >= 1.0f); u2 = (float)esp_random() / 4294967295.0f; float r = sqrtf(-2.0f * logf(u1)); float theta = 2.0f * PI * u2; spare = r * sinf(theta); hasSpare = true; return r * cosf(theta); }
int yuragiApply(int base, bool target) { if (!yuragiOn || !target) return base; if (yuragiPct <= 0.001f) return base; float g = gaussRandom(); float factor = 1.0f + g * (yuragiPct / 100.0f); float lo = 1.0f - yuragiClamp; float hi = 1.0f + yuragiClamp; if (factor < lo) factor = lo; if (factor > hi) factor = hi; int v = (int)(base * factor + 0.5f); if (v < 1) v = 1; return v; }
void keyOn() { if (!keyOutputOff) digitalWrite(PIN_KEY, LOW); if (!spkOn) { if (toneIsOn) { ledcWriteTone(PIN_TONE, 0); toneIsOn = false; lastToneHz = -1; } return; } if (!toneIsOn || lastToneHz != toneHz) { ledcWriteTone(PIN_TONE, toneHz); toneIsOn = true; lastToneHz = toneHz; } int duty = volume * 25; if (duty > 250) duty = 250; if (duty < 0) duty = 0; ledcWrite(PIN_TONE, duty); }
void keyOff() { digitalWrite(PIN_KEY, HIGH); if (toneIsOn) { ledcWriteTone(PIN_TONE, 0); toneIsOn = false; lastToneHz = -1; } }
void playBeep() { if (!beepOn || !spkOn || volume <= 0) return; if (toneIsOn) return; ledcWriteTone(PIN_TONE, 1000); int duty = volume * 25; if (duty > 250) duty = 250; if (duty < 0) duty = 0; ledcWrite(PIN_TONE, duty); delay(30); ledcWriteTone(PIN_TONE, 0); ledcWriteTone(PIN_TONE, 0); toneIsOn = false; lastToneHz = -1; }
bool isPaddlePressed() { return (digitalRead(PIN_DOT) == LOW || digitalRead(PIN_DASH) == LOW); }
void handleStraightKey() { bool pressed = (digitalRead(PIN_DOT) == LOW || digitalRead(PIN_DASH) == LOW); if (pressed && !straightWasOn) { keyOn(); straightWasOn = true; } else if (!pressed && straightWasOn) { keyOff(); straightWasOn = false; } }
int latchGap(int baseGap) { int g = baseGap + latchMs; if (g < 0) g = 0; if (g > 1000) g = 1000; return g; }
void handlePaddle() {
  bool rawDot = (digitalRead(PIN_DOT) == LOW); bool rawDash = (digitalRead(PIN_DASH) == LOW); bool dotPressed = paddleRev ? rawDash : rawDot; bool dashPressed = paddleRev ? rawDot : rawDash; unsigned long now = millis();
  switch (paddleState) {
    case P_IDLE: { if (dotLatch || dashLatch) { if (dotLatch && dashLatch) { if (lastWasDot) { dashLatch = false; lastWasDot = false; keyOn(); paddleTimer = now; paddleTarget = yuragiApply((int)(dotLen() * dashRatio + 0.5), yuragiPaddle); paddleState = P_DASH_ON; } else { dotLatch = false; lastWasDot = true; keyOn(); paddleTimer = now; paddleTarget = yuragiApply(dotLen(), yuragiPaddle); paddleState = P_DOT_ON; } } else if (dotLatch) { dotLatch = false; lastWasDot = true; keyOn(); paddleTimer = now; paddleTarget = yuragiApply(dotLen(), yuragiPaddle); paddleState = P_DOT_ON; } else { dashLatch = false; lastWasDot = false; keyOn(); paddleTimer = now; paddleTarget = yuragiApply((int)(dotLen() * dashRatio + 0.5), yuragiPaddle); paddleState = P_DASH_ON; } } else if (dotPressed || dashPressed) { if (dotPressed && dashPressed) { if (lastWasDot) { lastWasDot = false; keyOn(); paddleTimer = now; paddleTarget = yuragiApply((int)(dotLen() * dashRatio + 0.5), yuragiPaddle); paddleState = P_DASH_ON; } else { lastWasDot = true; keyOn(); paddleTimer = now; paddleTarget = yuragiApply(dotLen(), yuragiPaddle); paddleState = P_DOT_ON; } } else if (dotPressed) { lastWasDot = true; keyOn(); paddleTimer = now; paddleTarget = yuragiApply(dotLen(), yuragiPaddle); paddleState = P_DOT_ON; } else { lastWasDot = false; keyOn(); paddleTimer = now; paddleTarget = yuragiApply((int)(dotLen() * dashRatio + 0.5), yuragiPaddle); paddleState = P_DASH_ON; } } else { keyOff(); } break; }
    case P_DOT_ON: { if (dashPressed) dashLatch = true; if (now - paddleTimer >= (unsigned long)paddleTarget) { keyOff(); paddleTimer = now; paddleTarget = latchGap(yuragiApply(dotLen(), yuragiPaddle)); paddleState = P_DOT_GAP; } break; }
    case P_DOT_GAP: { if (dashPressed) dashLatch = true; if (now - paddleTimer >= (unsigned long)paddleTarget) { bool wantDot = dotPressed; bool wantDash = dashLatch || dashPressed; dotLatch = false; dashLatch = false; if (wantDot && wantDash) { if (lastWasDot) { lastWasDot = false; keyOn(); paddleTimer = now; paddleTarget = yuragiApply((int)(dotLen() * dashRatio + 0.5), yuragiPaddle); paddleState = P_DASH_ON; } else { lastWasDot = true; keyOn(); paddleTimer = now; paddleTarget = yuragiApply(dotLen(), yuragiPaddle); paddleState = P_DOT_ON; } } else if (wantDash) { lastWasDot = false; keyOn(); paddleTimer = now; paddleTarget = yuragiApply((int)(dotLen() * dashRatio + 0.5), yuragiPaddle); paddleState = P_DASH_ON; } else if (wantDot) { lastWasDot = true; keyOn(); paddleTimer = now; paddleTarget = yuragiApply(dotLen(), yuragiPaddle); paddleState = P_DOT_ON; } else { paddleState = P_IDLE; } } break; }
    case P_DASH_ON: { if (dotPressed) dotLatch = true; if (now - paddleTimer >= (unsigned long)paddleTarget) { keyOff(); paddleTimer = now; paddleTarget = latchGap(yuragiApply(dotLen(), yuragiPaddle)); paddleState = P_DASH_GAP; } break; }
    case P_DASH_GAP: { if (dotPressed) dotLatch = true; if (now - paddleTimer >= (unsigned long)paddleTarget) { bool wantDot = dotLatch || dotPressed; bool wantDash = dashPressed; dotLatch = false; dashLatch = false; if (wantDot && wantDash) { if (lastWasDot) { lastWasDot = false; keyOn(); paddleTimer = now; paddleTarget = yuragiApply((int)(dotLen() * dashRatio + 0.5), yuragiPaddle); paddleState = P_DASH_ON; } else { lastWasDot = true; keyOn(); paddleTimer = now; paddleTarget = yuragiApply(dotLen(), yuragiPaddle); paddleState = P_DOT_ON; } } else if (wantDot) { lastWasDot = true; keyOn(); paddleTimer = now; paddleTarget = yuragiApply(dotLen(), yuragiPaddle); paddleState = P_DOT_ON; } else if (wantDash) { lastWasDot = false; keyOn(); paddleTimer = now; paddleTarget = yuragiApply((int)(dotLen() * dashRatio + 0.5), yuragiPaddle); paddleState = P_DASH_ON; } else { paddleState = P_IDLE; } } break; }
  }
}
void handleTuningPaddle() { if (tuningToneOn) return; digitalWrite(PIN_KEY, LOW); ledcWriteTone(PIN_TONE, toneHz); int duty = volume * 25; if (duty > 250) duty = 250; if (duty < 0) duty = 0; if (duty == 0) duty = 100; ledcWrite(PIN_TONE, duty); tuningToneOn = true; toneIsOn = true; lastToneHz = toneHz; }
void stopTuningTone() { if (!tuningToneOn) return; keyOff(); tuningToneOn = false; }
bool checkStopTouch() { btUpdateOnly(); if (playingIdx < 0) return false; if (wifiConnected) { webServer.handleClient(); if (webStopRequest) { webStopRequest = false; return true; } } uint16_t tx, ty; bool touched = tft.getTouch(&tx, &ty); if (ignoreStopUntilRelease) { if (touched) return false; else { ignoreStopUntilRelease = false; return false; } } if (!touched) return false; (void)tx; (void)ty; return true; }
bool waitMs(int ms) { unsigned long s = millis(); while (millis() - s < (unsigned)ms) { psMemoryTick(); if (checkStopTouch()) return true; if (isPaddlePressed()) return true; delay(5); } return false; }
bool sendDot() { int onLen = yuragiApply(dotLen(), yuragiMemory); int offLen = yuragiApply(dotLen(), yuragiMemory); if (halfSpeed) { onLen *= atSpeed; offLen *= atSpeed; } keyOn(); if (waitMs(onLen)) { keyOff(); return true; } keyOff(); if (waitMs(offLen)) return true; return false; }
bool sendDash() { int dashLen = (int)(dotLen() * dashRatio + 0.5); if (inNatto) dashLen = (int)(dotLen() * dashRatio * nattoFactor + 0.5); int onLen = yuragiApply(dashLen, yuragiMemory); int offLen = yuragiApply(dotLen(), yuragiMemory); if (halfSpeed) { onLen *= atSpeed; offLen *= atSpeed; } keyOn(); if (waitMs(onLen)) { keyOff(); return true; } keyOff(); if (waitMs(offLen)) return true; return false; }
const char* getMorse(char c) { c = toupper(c); if (c == '=') return "-...-"; if (c == '/') return "-..-."; if (c == '?') return "..--.."; const char* table[] = {".-","-...","-.-.","-..",".","..-.","--.","....","..",".---","-.-",".-..","--","-.","---",".--.","--.-",".-.","...","-","..-","...-",".--","-..-","-.--","--..","-----",".----","..---","...--","....-",".....","-....","--...","---..","----."}; const char* chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"; const char* p = strchr(chars, c); if (!p) return nullptr; return table[p - chars]; }
bool sendChar(char c) { c = toupper(c); if (c == '<') return false; if (c == '>') return false; if (c == '@') return false; if (c == ' ') { int gap = yuragiApply(dotLen() * 4, yuragiMemory); if (halfSpeed) gap *= atSpeed; if (waitMs(gap)) return true; return false; } const char* code = getMorse(c); if (!code) return false; for (int i = 0; code[i]; i++) { if (code[i] == '.') { if (sendDot()) return true; } else { if (sendDash()) return true; } } int charGap = yuragiApply(dotLen() * 2, yuragiMemory); if (halfSpeed) charGap *= atSpeed; if (waitMs(charGap)) return true; return false; }
bool sendProsign(String content) { for (unsigned int k = 0; k < content.length(); k++) { const char* code = getMorse(content[k]); if (!code) continue; for (int i = 0; code[i]; i++) { if (code[i] == '.') { if (sendDot()) return true; } else { if (sendDash()) return true; } } } int gap = yuragiApply(dotLen() * 2, yuragiMemory); if (halfSpeed) gap *= atSpeed; if (waitMs(gap)) return true; return false; }
bool sendText(String s) { for (unsigned int i = 0; i < s.length(); i++) { if (s[i] == '@') { halfSpeed = !halfSpeed; continue; } if (s[i] == '(') { inNatto = true; continue; } if (s[i] == ')') { inNatto = false; continue; } if (s[i] == '<') { int j = s.indexOf('>', i); if (j < 0) break; String content = s.substring(i + 1, j); content.toUpperCase(); if (content == "JCCG" || content == "JCC") { if (jccCode.length() > 0) { if (sendText(jccCode)) return true; } i = (unsigned int)j; continue; } else if (content == "POTA") { if (potaCode.length() > 0) { if (sendText(potaCode)) return true; } i = (unsigned int)j; continue; } else if (content == "CALL") { if (callsign.length() > 0) { if (sendText(callsign)) return true; } i = (unsigned int)j; continue; } else { if (sendProsign(content)) return true; i = (unsigned int)j; continue; } } if (sendChar(s[i])) return true; } return false; }
void drawRepeatButtonRE(int idx) { int W = tft.width(); int H = tft.height(); int y0 = 24; int bh = (H - y0 - 4) / 4 - 2; int y = y0 + idx * (bh + 2); uint16_t col = TFT_ORANGE; tft.fillRoundRect(W - 84, y, 82, bh, 6, col); tft.setTextColor(TFT_WHITE, col); tft.setTextSize(2); int tw = tft.textWidth("REP"); tft.setCursor(W - 84 + (82 - tw) / 2, y + bh / 2 - 18); tft.print("REP"); tw = tft.textWidth("STOP"); tft.setCursor(W - 84 + (82 - tw) / 2, y + bh / 2 + 4); tft.print("STOP"); }
void drawRepeatCountdown(int idx, int remain) { int W = tft.width(); int H = tft.height(); int y0 = 24; int bh = (H - y0 - 4) / 4 - 2; int y = y0 + idx * (bh + 2); uint16_t col = TFT_ORANGE; tft.fillRoundRect(W - 84, y, 82, bh, 6, col); tft.setTextColor(TFT_WHITE, col); tft.setTextSize(2); String num = String(remain); int tw = tft.textWidth(num); tft.setCursor(W - 84 + (82 - tw) / 2, y + bh / 2 - 18); tft.print(num); tw = tft.textWidth("STOP"); tft.setCursor(W - 84 + (82 - tw) / 2, y + bh / 2 + 4); tft.print("STOP"); }
void sendMsg(int idx, bool repeatMode) { playingIdx = idx; isPlaying = true; isRepeating = repeatMode; halfSpeed = false; drawScreen(); while (true) { if (repeatMode) drawRepeatButtonRE(idx); String s = msgs[idx]; bool stopped = false; inNatto = false; halfSpeed = false; psMemoryDimStart(); if (sendText(s)) { stopped = true; } if (!stopped) { if (isPaddlePressed()) { stopped = true; } } keyOff(); halfSpeed = false; psMemoryDimEnd(); if (stopped) break; if (!repeatMode) break; unsigned long ws = millis(); int lastShown = -1; bool stopWait = false; while (true) { unsigned long elapsed = millis() - ws; if (elapsed >= (unsigned long)repeatSec * 1000) break; int remain = repeatSec - (int)(elapsed / 1000); if (remain != lastShown) { lastShown = remain; drawRepeatCountdown(idx, remain); } if (checkStopTouch()) { stopWait = true; break; } if (isPaddlePressed()) { stopWait = true; break; } delay(10); } if (stopWait) break; drawRepeatCountdown(idx, 0); unsigned long z0 = millis(); bool stopZero = false; while (millis() - z0 < 80) { if (checkStopTouch()) { stopZero = true; break; } if (isPaddlePressed()) { stopZero = true; break; } delay(5); } if (stopZero) break; } keyOff(); psMemoryDimEnd(); isPlaying = false; isRepeating = false; playingIdx = -1; ignoreStopUntilRelease = false; halfSpeed = false; drawScreen(); uint16_t tx, ty; while (tft.getTouch(&tx, &ty)) delay(10); lastTouch = millis(); }
// V1.151 WiFi code
String htmlEsc(String s) { s.replace("&", "&amp;"); s.replace("<", "&lt;"); s.replace(">", "&gt;"); s.replace("\"", "&quot;"); s.replace("'", "&#39;"); return s; }
String cleanWebMsg(String s) { s.trim(); s.replace("\r", " "); s.replace("\n", " "); s.toUpperCase(); if (s.length() > 60) s = s.substring(0, 60); s.trim(); return s; }
String buildWebPage(String msg) {
  String h = "<!DOCTYPE html><html lang='ja'><head><meta charset='utf-8'>";
  h += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  h += "<title>MorseKeyer V1.167</title><style>body{font-family:sans-serif;margin:16px}input{width:100%;font-size:18px;padding:8px;box-sizing:border-box;margin:4px 0 12px}button{font-size:18px;padding:10px 18px;margin:6px 4px 6px 0}</style></head><body>";
  h += "<h2>MorseKeyer V1.167</h2>";
  h += "<p>" + htmlEsc(callsign) + " / " + htmlEsc(wifiStatus) + "</p>";
  if (msg.length() > 0) h += "<p><b>" + htmlEsc(msg) + "</b></p>";
  h += "<form method='POST' action='/save'>";
  for (int i = 0; i < 3; i++) {
    h += "<label>M" + String(i + 1) + "</label><input name='m" + String(i + 1) + "' maxlength='60' value='" + htmlEsc(msgs[i]) + "'>";
  }
  h += "<button type='submit'>保存 SAVE</button></form><hr>";
  for (int i = 0; i < 3; i++) {
    h += "<form method='POST' action='/play' style='display:inline'><input type='hidden' name='i' value='" + String(i) + "'><button type='submit'>PLAY M" + String(i + 1) + "</button></form>";
  }
  h += "<form method='POST' action='/stop' style='display:inline'><button type='submit'>STOP</button></form>";
  h += "<p>PLAYは本体がトップ画面の時だけ使えます。</p></body></html>";
  return h;
}
// V1.147 Web TOP control
String jsonEsc(String s) { s.replace("\\", "\\\\"); s.replace("\"", "\\\""); s.replace("\n", " "); s.replace("\r", " "); return s; }
String webStateJson() {
  String scr = "TOP";
  if (editing) scr = "EDIT";
  else if (showingSettings) scr = showingSlotList ? "LIST" : (showingSlotDetail ? "DETAIL" : ("SET " + String(settingsPage + 1) + "/10"));
  else if (showingHelp) scr = "HLP";
  String j; j.reserve(640); j = "{";
  j += "\"callsign\":\"" + jsonEsc(callsign) + "\",";
  j += "\"screen\":\"" + scr + "\",";
  j += "\"ssid\":\"" + jsonEsc(wifiSsidCur) + "\",";
  j += "\"ip\":\"" + jsonEsc(wifiIpStr) + "\",";
  j += "\"playing\":" + String(isPlaying ? "true" : "false") + ",";
  j += "\"repeating\":" + String(isRepeating ? "true" : "false") + ",";
  j += "\"idx\":" + String(playingIdx) + ",";
  j += "\"wpm\":" + String(wpm) + ",";
  j += "\"low\":" + String(lowWpm) + ",";
  j += "\"mid\":" + String(midWpm) + ",";
  j += "\"high\":" + String(highWpm) + ",";
  j += "\"rpt\":" + String(repeatSec) + ",";
  j += "\"tuning\":" + String(tuningOn ? "true" : "false") + ",";
  j += "\"beep\":" + String(beepOn ? "true" : "false") + ",";
  j += "\"tone\":" + String(toneHz) + ",";
  j += "\"vol\":" + String(volume) + ",";
  j += "\"spk\":" + String(spkOn ? "true" : "false") + ",";
  j += "\"startup\":" + String(startupMorse ? "true" : "false") + ",";
  j += "\"rev\":" + String(paddleRev ? "true" : "false") + ",";
  j += "\"dash\":" + String(dashRatio, 1) + ",";
  j += "\"natto\":" + String(nattoFactor, 1) + ",";
  j += "\"at\":" + String(atSpeed, 1) + ",";
  j += "\"jcc\":\"" + jsonEsc(jccCode) + "\",";
  j += "\"pota\":\"" + jsonEsc(potaCode) + "\",";
  j += "\"backlight\":" + String(backlight) + ",";
  j += "\"latch\":" + String(latchMs) + ",";
  j += "\"yuragi\":" + String(yuragiOn ? "true" : "false") + ",";
  j += "\"yuragiPct\":" + String(yuragiPct, 1) + ",";
  j += "\"yuragiMem\":" + String(yuragiMemory ? "true" : "false") + ",";
  j += "\"yuragiPad\":" + String(yuragiPaddle ? "true" : "false") + ",";
  j += "\"clamp\":" + String(yuragiClamp, 1) + ",";
  j += "\"keyMode\":" + String(keyMode) + ",";
  j += "\"inputMode\":" + String(inputMode) + ",";
  j += "\"idleSave\":" + String(idleSaveOn ? "true" : "false") + ",";
  j += "\"idleSec\":" + String(idleSaveSec) + ",";
  j += "\"memDim\":" + String(memoryDimOn ? "true" : "false") + ",";  j += "\"msgs\":[\"" + jsonEsc(msgs[0]) + "\",\"" + jsonEsc(msgs[1]) + "\",\"" + jsonEsc(msgs[2]) + "\"]";
  j += "}";
  return j;
}
static const char WEB_PAGE2[] PROGMEM = R"HTML(<!DOCTYPE html><html lang='ja'><head><meta charset='utf-8'>
<meta name='viewport' content='width=device-width,initial-scale=1'>
<title>MorseKeyer V1.167</title>
<style>
body{font-family:sans-serif;margin:0;padding:14px 14px 96px;background:#f4f4f4;color:#222}
.wrap{max-width:560px;margin:0 auto}
h2{margin:4px 0 8px}
#status{background:#000080;color:#fff;border-radius:10px;padding:10px 12px;font-size:16px;line-height:1.5}
#msg{min-height:24px;font-weight:bold;margin:8px 2px}
.card{background:#fff;border-radius:12px;padding:12px;margin:12px 0;box-shadow:0 1px 4px rgba(0,0,0,.15)}
.row{display:flex;gap:8px;align-items:center;margin:10px 0}
.row label{font-weight:bold;width:34px}
input{flex:1;min-width:0;font-size:17px;padding:10px;box-sizing:border-box}
button{font-size:17px;padding:12px 14px;border-radius:10px;border:1px solid #888;background:#eee;
user-select:none;-webkit-user-select:none;-webkit-touch-callout:none;touch-action:none}
button:disabled{opacity:.4}
.play{background:#008000;color:#fff;font-weight:bold;min-width:96px;min-height:56px}
.play.holding{background:#e07000}
.speed{flex:1;min-height:56px;font-weight:bold}
.speed.sel{background:#0000c0;color:#fff}
#saveBtn{width:100%;min-height:52px;font-weight:bold}
#stopBar{position:fixed;left:0;right:0;bottom:0;padding:10px 14px;background:rgba(255,255,255,.95);border-top:1px solid #ccc}
#stopBtn{display:block;width:100%;max-width:560px;margin:0 auto;min-height:60px;background:#c00000;color:#fff;font-size:22px;font-weight:bold}
.note{font-size:14px;color:#555;line-height:1.6}
h3{margin:2px 0 8px}
.setrow{display:flex;gap:8px;align-items:center;margin:10px 0}
.setlabel{width:118px;font-weight:bold;font-size:15px}
.toggle{min-width:84px;min-height:48px;font-weight:bold}
.toggle.sel,.choice.sel{background:#008000;color:#fff}
.choicewrap{flex:1;display:flex;gap:8px}
.choice{flex:1;min-height:48px;font-weight:bold}
.slider{flex:1;min-width:0;height:40px;padding:0;touch-action:pan-y}
.setval{width:74px;text-align:right;font-weight:bold}
.settext{flex:1;min-width:0}</style></head><body><div class='wrap'>
<h2>MorseKeyer V1.167</h2>
<div id='status'>接続中...</div>
<div id='msg'></div>
<div class='card'>
<div class='row'>
<button class='speed' id='sp0'>LOW</button>
<button class='speed' id='sp1'>MID</button>
<button class='speed' id='sp2'>HIGH</button>
</div>
<div class='note'>速度切替です。PLAYは短押しで1回、0.8秒長押しでリピート送信です。</div>
</div>
<div class='card'>
<div class='row'><label>M1</label><input id='m1' maxlength='60'><button class='play' data-i='0'>PLAY</button></div>
<div class='row'><label>M2</label><input id='m2' maxlength='60'><button class='play' data-i='1'>PLAY</button></div>
<div class='row'><label>M3</label><input id='m3' maxlength='60'><button class='play' data-i='2'>PLAY</button></div>
<button id='saveBtn'>保存 SAVE</button>
<div class='note'>PLAYは本体がトップ画面の時だけ使えます。保存は送信中できません。</div>
</div>
<div class='card'><h3>SET項目</h3><div class='note'>送信中と、本体が編集画面の時は変更できません。TUNINGとSLOTはスマホに入れていません。</div></div>
<div id='setRoot'></div>
</div>
<div id='stopBar'><button id='stopBtn'>STOP</button></div>
<script>
let dirty=false;
let polling=false;
let lastState=null;
const msgEl=document.getElementById('msg');
document.addEventListener('contextmenu',e=>{e.preventDefault();});
document.querySelectorAll('input').forEach(el=>{el.addEventListener('input',()=>{dirty=true;});});
async function post(path,params){
  try{
    const r=await fetch(path,{method:'POST',cache:'no-store',body:new URLSearchParams(params)});
    const t=await r.text();
    msgEl.textContent=t;
    poll();
    return t;
  }catch(e){
    msgEl.textContent='通信エラー';
    return '';
  }
}
function play(i,rpt){ post('/play',{i:i,r:rpt}); }
document.querySelectorAll('.play').forEach(btn=>{
  let timer=null;
  let longFired=false;
  btn.addEventListener('pointerdown',e=>{
    e.preventDefault();
    if(btn.disabled) return;
    try{btn.setPointerCapture(e.pointerId);}catch(err){}
    longFired=false;
    btn.classList.add('holding');
    timer=setTimeout(()=>{
      longFired=true;
      btn.classList.remove('holding');
      if(navigator.vibrate) navigator.vibrate(60);
      play(btn.dataset.i,1);
    },800);
  });
  btn.addEventListener('pointerup',e=>{
    e.preventDefault();
    if(timer) clearTimeout(timer);
    btn.classList.remove('holding');
    if(btn.disabled) return;
    if(!longFired) play(btn.dataset.i,0);
  });
  btn.addEventListener('pointercancel',()=>{
    if(timer) clearTimeout(timer);
    btn.classList.remove('holding');
  });
});
for(let k=0;k<3;k++){
  document.getElementById('sp'+k).addEventListener('click',()=>{ post('/speed',{v:k}); });
}
document.getElementById('saveBtn').addEventListener('click',async()=>{
  const t=await post('/save',{
    m1:document.getElementById('m1').value,
    m2:document.getElementById('m2').value,
    m3:document.getElementById('m3').value
  });
  if(t==='SAVED') dirty=false;
});
document.getElementById('stopBtn').addEventListener('click',()=>{ post('/stop',{}); });
async function poll(){
  if(polling) return;
  polling=true;
  try{
    const r=await fetch('/state',{cache:'no-store'});
    const s=await r.json();
    lastState=s;
    let st=s.callsign+' / '+s.screen+' / '+s.wpm+'WPM / RPT '+s.rpt+'s';
    st+='<br>'+s.ssid+' '+s.ip;
    st+='<br>JCC '+s.jcc+' / POTA '+s.pota;
    if(s.playing) st+='<br><b>送信中 M'+(s.idx+1)+(s.repeating?' REPEAT':'')+'</b>';
    if(s.tuning) st+='<br><b>TUNING ON</b>';
    document.getElementById('status').innerHTML=st;
    const vals=[s.low,s.mid,s.high];
    const names=['LOW ','MID ','HIGH '];
    for(let k=0;k<3;k++){
      const b=document.getElementById('sp'+k);
      b.textContent=names[k]+vals[k];
      b.classList.toggle('sel',s.wpm===vals[k]);
      b.disabled=s.playing;
    }
    const canPlay=!s.playing && s.screen==='TOP' && !s.tuning;
    document.querySelectorAll('.play').forEach(b=>{b.disabled=!canPlay;});
    document.getElementById('saveBtn').disabled=s.playing;
    updateSet(s);
    document.getElementById('stopBtn').disabled=!s.playing;
    if(!dirty && document.activeElement.tagName!=='INPUT'){
      document.getElementById('m1').value=s.msgs[0];
      document.getElementById('m2').value=s.msgs[1];
      document.getElementById('m3').value=s.msgs[2];
    }
  }catch(e){
    document.getElementById('status').textContent='接続待ち...';
  }finally{polling=false;}
}
const setEls={};
const GROUPS=[
{title:'SET 1',items:[
{k:'beep',label:'BEEP',type:'toggle'}
]},
{title:'SET 2 速度・音',items:[
{k:'low',label:'LOW',type:'range',min:5,max:50,step:1,unit:'WPM'},
{k:'mid',label:'MID',type:'range',min:5,max:50,step:1,unit:'WPM'},
{k:'high',label:'HIGH',type:'range',min:5,max:50,step:1,unit:'WPM'},
{k:'rpt',label:'RPT',type:'range',min:1,max:10,step:1,unit:'秒'},
{k:'tone',label:'TONE',type:'range',min:400,max:1000,step:50,unit:'Hz'},
{k:'vol',label:'VOL',type:'range',min:0,max:10,step:1,unit:''},
{k:'spk',label:'SPK',type:'toggle'}
]},
{title:'SET 3 コールサイン・符号',items:[
{k:'callsign',label:'CALLSIGN',type:'text',maxlen:10},
{k:'startup',label:'STARTUP',type:'toggle'},
{k:'rev',label:'PADDLE REV',type:'toggle'},
{k:'dash',label:'DASH RATIO',type:'range',min:2.5,max:5,step:0.1,dec:1,unit:''},
{k:'natto',label:'NATTO',type:'range',min:1,max:10,step:0.1,dec:1,unit:'x'},
{k:'at',label:'@ SPEED',type:'range',min:0.1,max:3,step:0.1,dec:1,unit:'x'},
{k:'jcc',label:'JCC',type:'text',maxlen:10},
{k:'pota',label:'POTA',type:'text',maxlen:12}
],note:'<a href=\'https://myqth.sotalive.net/\' target=\'_blank\' rel=\'noopener\'>myqthで現在地を確認</a>して、JCC欄へ入力してください。'},
{title:'SET 4 明るさ・LATCH',items:[
{k:'backlight',label:'BACKLIGHT',type:'range',min:50,max:255,step:1,unit:''},
{k:'latch',label:'LATCH',type:'range',min:0,max:50,step:5,unit:'ms'}
]},
{title:'SET 5 ゆらぎ',items:[
{k:'yuragi',label:'YURAGI',type:'toggle'},
{k:'yuragiPct',label:'YURAGI %',type:'range',min:0,max:25,step:0.5,dec:1,unit:'%'},
{k:'yuragiMem',label:'MEMORY-YURAGI',type:'toggle'},
{k:'yuragiPad',label:'PADDLE-YURAGI',type:'toggle'},
{k:'clamp',label:'CLAMP',type:'range',min:0.1,max:0.9,step:0.1,dec:1,unit:''}
]},
{title:'SET 6 キー・入力',items:[
{k:'keyMode',label:'KEY MODE',type:'choice',options:['PADDLE','STRAIGHT']},
{k:'inputMode',label:'INPUT',type:'choice',options:['PICKER','QWERTY']}
]},
{title:'SET 7 省電力',items:[
{k:'idleSave',label:'IDLE SAVE',type:'toggle'},
{k:'idleSec',label:'TIME',type:'range',min:10,max:180,step:10,unit:'秒'},
{k:'memDim',label:'MEMORY DIM',type:'toggle'}
]}
];
function fmtVal(it,v){return Number(v).toFixed(it.dec||0)+(it.unit||'');}
function setVal(k,v){return post('/set',{k:k,v:v});}
const setRoot=document.getElementById('setRoot');
GROUPS.forEach(g=>{
  const card=document.createElement('div');card.className='card';
  const h=document.createElement('h3');h.textContent=g.title;card.appendChild(h);
  g.items.forEach(it=>{
    const row=document.createElement('div');row.className='setrow';
    const lab=document.createElement('div');lab.className='setlabel';lab.textContent=it.label;row.appendChild(lab);
    if(it.type==='toggle'){
      const b=document.createElement('button');b.className='toggle';b.textContent='-';
      b.addEventListener('click',()=>{if(lastState)setVal(it.k,lastState[it.k]?0:1);});
      row.appendChild(b);setEls[it.k]={it:it,el:b};
    }else if(it.type==='choice'){
      const wrap=document.createElement('div');wrap.className='choicewrap';const btns=[];
      it.options.forEach((op,idx)=>{
        const b=document.createElement('button');b.className='choice';b.textContent=op;
        b.addEventListener('click',()=>setVal(it.k,idx));
        wrap.appendChild(b);btns.push(b);
      });
      row.appendChild(wrap);setEls[it.k]={it:it,btns:btns};
    }else if(it.type==='range'){
      const inp=document.createElement('input');inp.type='range';inp.min=it.min;inp.max=it.max;inp.step=it.step;inp.className='slider';
      const val=document.createElement('div');val.className='setval';val.textContent='-';
      inp.addEventListener('input',()=>{val.textContent=fmtVal(it,inp.value);});
      inp.addEventListener('change',()=>setVal(it.k,inp.value));
      row.appendChild(inp);row.appendChild(val);setEls[it.k]={it:it,el:inp,val:val};
    }else if(it.type==='text'){
      const inp=document.createElement('input');inp.type='text';inp.maxLength=it.maxlen||12;inp.className='settext';inp.autocomplete='off';
      const o={it:it,el:inp,btn:null,dirty:false};
      inp.addEventListener('input',()=>{o.dirty=true;});
      const b=document.createElement('button');o.btn=b;b.textContent='保存';
      b.addEventListener('click',async()=>{const val=inp.value.toUpperCase();const t=await setVal(it.k,val);if(t.indexOf('OK')===0){o.dirty=false;const p=t.indexOf('=');if(p>=0)inp.value=t.substring(p+1);const old=b.textContent;b.textContent=t;setTimeout(()=>{b.textContent=old;},2000);poll();}});
      row.appendChild(inp);row.appendChild(b);setEls[it.k]=o;
    }
    card.appendChild(row);
  });
  if(g.note){const n=document.createElement('div');n.className='note';n.innerHTML=g.note;card.appendChild(n);}
  setRoot.appendChild(card);
});
function updateSet(s){
  const canSet=!s.playing && s.screen!=='EDIT';
  Object.keys(setEls).forEach(k=>{
    const o=setEls[k];const it=o.it;const v=s[k];
    if(it.type==='toggle'){
      o.el.disabled=!canSet;o.el.textContent=v?'ON':'OFF';o.el.classList.toggle('sel',!!v);
    }else if(it.type==='choice'){
      o.btns.forEach((b,idx)=>{b.disabled=!canSet;b.classList.toggle('sel',v===idx);});
    }else if(it.type==='range'){
      o.el.disabled=!canSet;
      if(document.activeElement!==o.el){o.el.value=v;o.val.textContent=fmtVal(it,v);}
    }else if(it.type==='text'){
      o.el.disabled=!canSet;o.btn.disabled=!canSet;
      if(!o.init){o.init=true;o.el.value=v;}
    }
  });
}poll();
setInterval(poll,1500);
</script></body></html>)HTML";
void setupWebServer() {
  if (webServerStarted) return;
  webServer.on("/", HTTP_GET, []() {
    webServer.sendHeader("Cache-Control", "no-store");
    webServer.send_P(200, "text/html; charset=utf-8", WEB_PAGE2);
  });
  webServer.on("/state", HTTP_GET, []() {
    webServer.sendHeader("Cache-Control", "no-store");
    webServer.send(200, "application/json; charset=utf-8", webStateJson());
  });
  webServer.on("/speed", HTTP_POST, []() {
    if (isPlaying) { webServer.send(200, "text/plain; charset=utf-8", "BUSY"); return; }
    int v = webServer.arg("v").toInt();
    if (v == 0) wpm = lowWpm;
    else if (v == 2) wpm = highWpm;
    else wpm = midWpm;
    prefs.putInt("wpm", wpm);
    if (!editing && !showingHelp && !showingSettings) drawScreen();
    else if (showingSettings && !showingSlotList && !showingSlotDetail) drawSettingsScreen();
    webServer.send(200, "text/plain; charset=utf-8", "OK " + String(wpm) + "WPM");
  });
  webServer.on("/set", HTTP_POST, []() {
    if (isPlaying || editing) { webServer.send(200, "text/plain; charset=utf-8", "BUSY"); return; }
    String k = webServer.arg("k");
    String v = webServer.arg("v");
    bool ok = true;
    auto getI = [&](int lo, int hi) { int x = v.toInt(); if (x < lo) x = lo; if (x > hi) x = hi; return x; };
    auto getF = [&](float lo, float hi) { float x = v.toFloat(); if (x < lo) x = lo; if (x > hi) x = hi; return x; };
    auto clean = [&](int maxlen, bool slash, bool hyphen) {
      String out = ""; String up = v; up.toUpperCase();
      for (unsigned int i = 0; i < up.length() && (int)out.length() < maxlen; i++) {
        char c = up[i];
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (slash && c == '/') || (hyphen && c == '-')) out += c;
      }
      return out;
    };
    if (k == "beep") { beepOn = (v == "1"); prefs.putBool("beep", beepOn); }
    else if (k == "low") { int old = lowWpm; lowWpm = getI(5, 50); prefs.putInt("lowWpm", lowWpm); if (wpm == old) { wpm = lowWpm; prefs.putInt("wpm", wpm); } }
    else if (k == "mid") { int old = midWpm; midWpm = getI(5, 50); prefs.putInt("midWpm", midWpm); if (wpm == old) { wpm = midWpm; prefs.putInt("wpm", wpm); } }
    else if (k == "high") { int old = highWpm; highWpm = getI(5, 50); prefs.putInt("highWpm", highWpm); if (wpm == old) { wpm = highWpm; prefs.putInt("wpm", wpm); } }
    else if (k == "rpt") { repeatSec = getI(1, 10); prefs.putInt("rptSec", repeatSec); }
    else if (k == "tone") { toneHz = (getI(400, 1000) / 50) * 50; prefs.putInt("toneHz", toneHz); }
    else if (k == "vol") { volume = getI(0, 10); prefs.putInt("vol", volume); }
    else if (k == "spk") { spkOn = (v == "1"); prefs.putBool("spkOn", spkOn); }
    else if (k == "callsign") { String c = clean(10, true, false); if (c.length() == 0) ok = false; else { callsign = c; prefs.putString("callsign", callsign); } }
    else if (k == "startup") { startupMorse = (v == "1"); prefs.putBool("startupMorse", startupMorse); }
    else if (k == "rev") { paddleRev = (v == "1"); prefs.putBool("paddleRev", paddleRev); }
    else if (k == "dash") { dashRatio = round(getF(2.5, 5.0) * 10) / 10.0f; prefs.putFloat("dash", dashRatio); }
    else if (k == "natto") { nattoFactor = round(getF(1.0, 10.0) * 10) / 10.0f; prefs.putFloat("natto", nattoFactor); }
    else if (k == "at") { atSpeed = round(getF(0.1, 3.0) * 10) / 10.0f; prefs.putFloat("atSpeed", atSpeed); }
    else if (k == "jcc") { jccCode = clean(10, false, false); prefs.putString("jcc", jccCode); }
    else if (k == "pota") { potaCode = clean(12, false, true); prefs.putString("pota", potaCode); }
    else if (k == "backlight") { backlight = getI(50, 255); prefs.putInt("backlight", backlight); if (psState == 0) { psCurrentBrightness = backlight; tft.setBrightness(backlight); } }
    else if (k == "latch") { latchMs = (getI(0, 50) / 5) * 5; prefs.putInt("latchMs", latchMs); }
    else if (k == "yuragi") { yuragiOn = (v == "1"); prefs.putBool("yuragiOn", yuragiOn); }
    else if (k == "yuragiPct") { yuragiPct = round(getF(0, 25) * 2) / 2.0f; prefs.putFloat("yuragiPct", yuragiPct); }
    else if (k == "yuragiMem") { yuragiMemory = (v == "1"); prefs.putBool("yuragiMem", yuragiMemory); }
    else if (k == "yuragiPad") { yuragiPaddle = (v == "1"); prefs.putBool("yuragiPad", yuragiPaddle); }
    else if (k == "clamp") { yuragiClamp = round(getF(0.1, 0.9) * 10) / 10.0f; prefs.putFloat("yuragiClamp", yuragiClamp); }
    else if (k == "keyMode") { keyMode = getI(0, 1); prefs.putInt("keyMode", keyMode); keyOff(); straightWasOn = false; dotLatch = false; dashLatch = false; paddleState = P_IDLE; }
    else if (k == "inputMode") { inputMode = getI(0, 1); prefs.putInt("inputMode", inputMode); }
    else if (k == "idleSave") { idleSaveOn = (v == "1"); prefs.putBool("idleSave", idleSaveOn); psResetIdle(); }
    else if (k == "idleSec") { idleSaveSec = ((getI(10, 180) + 5) / 10) * 10; if (idleSaveSec < 10) idleSaveSec = 10; if (idleSaveSec > 180) idleSaveSec = 180; prefs.putInt("idleSec", idleSaveSec); psResetIdle(); }
    else if (k == "memDim") { memoryDimOn = (v == "1"); prefs.putBool("memDim", memoryDimOn); }
    else ok = false;
    if (ok) {
      if (showingSettings && !showingSlotList && !showingSlotDetail) drawSettingsScreen();
      else if (!editing && !showingHelp && !showingSettings) drawScreen();
    }
    if (ok && k == "jcc") { jccCode = clean(10, false, false); prefs.putString("jcc", jccCode); }
    else if (ok && k == "pota") { potaCode = clean(12, false, true); prefs.putString("pota", potaCode); }
    else if (ok && k == "callsign") { String c = clean(10, true, false); if (c.length() > 0) { callsign = c; prefs.putString("callsign", callsign); } }
    String resp = ok ? "OK" : "NG";
    if (ok && k == "jcc") resp = "OK JCC=" + jccCode;
    else if (ok && k == "pota") resp = "OK POTA=" + potaCode;
    else if (ok && k == "callsign") resp = "OK CALLSIGN=" + callsign;
    webServer.send(200, "text/plain; charset=utf-8", resp);
  });
  webServer.on("/save", HTTP_POST, []() {
    if (isPlaying) { webServer.send(200, "text/plain; charset=utf-8", "BUSY"); return; }
    msgs[0] = cleanWebMsg(webServer.arg("m1"));
    msgs[1] = cleanWebMsg(webServer.arg("m2"));
    msgs[2] = cleanWebMsg(webServer.arg("m3"));
    for (int i = 0; i < 3; i++) prefs.putString(("m" + String(i)).c_str(), msgs[i]);
    if (!editing && !showingHelp && !showingSettings) drawScreen();
    webServer.send(200, "text/plain; charset=utf-8", "SAVED");
  });
  webServer.on("/play", HTTP_POST, []() {
    int idx = webServer.arg("i").toInt();
    if (idx < 0 || idx > 2 || isPlaying || editing || showingSettings || showingHelp || tuningOn || isPaddlePressed()) {
      webServer.send(200, "text/plain; charset=utf-8", "NOT READY");
      return;
    }
    webPlayIdx = idx;
    webRepeatRequest = (webServer.arg("r") == "1");
    webPlayRequest = true;
    webServer.send(200, "text/plain; charset=utf-8", (webRepeatRequest ? "REPEAT M" : "PLAY M") + String(idx + 1));
  });
  webServer.on("/stop", HTTP_POST, []() {
    if (isPlaying) webStopRequest = true;
    webServer.send(200, "text/plain; charset=utf-8", "STOP");
  });
  webServer.onNotFound([]() {
    webServer.send(404, "text/plain; charset=utf-8", "NOT FOUND");
  });
  webServer.begin();
  webServerStarted = true;
}
bool loadWifiProfiles() {
  wifiProfileCount = 0;
  for (int i = 0; i < 5; i++) { wifiProfiles[i].name = ""; wifiProfiles[i].ssid = ""; wifiProfiles[i].pass = ""; }
  if (!sdReinit()) { sdRestoreTouch(); wifiStatus = "WIFI NO SD"; return false; }
  if (!SD.exists("/0001_morsekeyer/wifi.txt")) { sdRestoreTouch(); wifiStatus = "WIFI NO FILE"; return false; }
  File f = SD.open("/0001_morsekeyer/wifi.txt", FILE_READ);
  if (!f) { sdRestoreTouch(); wifiStatus = "WIFI NO FILE"; return false; }
  int cur = -1;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.length() == 0 || line[0] == '#') continue;
    if (line.startsWith("[PROFILE")) {
      if (wifiProfileCount < 5) cur = wifiProfileCount++;
      else cur = -1;
      continue;
    }
    if (cur < 0) continue;
    if (line.startsWith("NAME=")) wifiProfiles[cur].name = line.substring(5);
    else if (line.startsWith("SSID=")) wifiProfiles[cur].ssid = line.substring(5);
    else if (line.startsWith("PASS=")) wifiProfiles[cur].pass = line.substring(5);
  }
  f.close();
  sdRestoreTouch();
  int w = 0;
  for (int r = 0; r < wifiProfileCount; r++) {
    if (wifiProfiles[r].ssid.length() > 0) wifiProfiles[w++] = wifiProfiles[r];
  }
  wifiProfileCount = w;
  if (wifiProfileCount == 0) { wifiStatus = "WIFI NO PROFILE"; return false; }
  return true;
}
void wifiBeginTry() {
  if (wifiProfileCount == 0) return;
  if (wifiTryIdx < 0 || wifiTryIdx >= wifiProfileCount) wifiTryIdx = 0;
  wifiSsidCur = wifiProfiles[wifiTryIdx].ssid;
  WiFi.disconnect();
  if (wifiProfiles[wifiTryIdx].pass.length() > 0) WiFi.begin(wifiProfiles[wifiTryIdx].ssid.c_str(), wifiProfiles[wifiTryIdx].pass.c_str());
  else WiFi.begin(wifiProfiles[wifiTryIdx].ssid.c_str());
  wifiTrying = true;
  wifiTryStart = millis();
  wifiStatus = "WIFI CONNECTING";
}
void drawWifiIndicator() { tft.setFont(&fonts::Font0); if (wifiConnected) { tft.fillRect(84, 2, 44, 18, TFT_GREEN); tft.setTextColor(TFT_BLACK, TFT_GREEN); tft.setTextSize(1); tft.setCursor(94, 7); tft.print("WIFI"); } else { tft.fillRect(84, 2, 44, 18, thHeaderBg); } }
void wifiStop() { wifiConnected = false; wifiTrying = false; wifiIpStr = ""; wifiSsidCur = ""; wifiStatus = "WIFI OFF"; wifiBannerShown = false; WiFi.disconnect(); WiFi.mode(WIFI_OFF); coexSetPreference(false); }
void showWifiBanner() {
  if (editing || showingHelp || showingSettings || isPlaying || psState == 2) return;
  int W = tft.width();
  tft.fillRoundRect(10, 100, W - 20, 76, 8, TFT_WHITE);
  tft.setFont(&fonts::lgfxJapanGothicP_16);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.setTextSize(1);
  tft.setCursor(20, 112); tft.print("WIFI OK");
  String ss = wifiSsidCur;
  if (ss.length() > 36) ss = ss.substring(0, 36);
  tft.setCursor(20, 134); tft.print(ss);
  tft.setCursor(20, 156); tft.print(wifiIpStr);
  wifiBannerShown = true;
  wifiBannerUntil = millis() + 3000;
}
void wifiStart() {
  loadWifiProfiles();
  if (!editing && !showingHelp && !showingSettings && !isPlaying) drawScreen();
  if (wifiProfileCount == 0) return;
  WiFi.mode(WIFI_STA);
  extern bool btOn;
  WiFi.setSleep(btOn);
  coexSetPreference(false);
  WiFi.setHostname("morsekeyer");
  wifiTryIdx = 0;
  wifiNextTryAt = millis();
  wifiStatus = "WIFI CONNECTING";
}
bool wifiLoop() { extern bool wifiBootPending; if (wifiBootPending) return false;
  if (!wifiOn) return false;
  if (wifiProfileCount == 0) return false;
  unsigned long now = millis();
  if (WiFi.status() == WL_CONNECTED) {
    if (!wifiConnected) {
      wifiConnected = true;
      wifiTrying = false;
      wifiIpStr = WiFi.localIP().toString();
      wifiStatus = "WIFI " + wifiIpStr;
      setupWebServer();
      extern bool btOn; if (!btOn) MDNS.begin("morsekeyer");
      Serial.printf("[HEAP] wifi connected free=%u\n", ESP.getFreeHeap());
      if (showingSettings && settingsPage == 7 && !showingSlotList && !showingSlotDetail) drawSettingsScreen();
      else showWifiBanner();
      if (!editing && !showingHelp && !showingSettings && !isPlaying) drawWifiIndicator();
    }
  } else {
    if (wifiConnected) {
      wifiConnected = false;
      wifiIpStr = "";
      wifiStatus = "WIFI DISCONNECTED";
      wifiTrying = false;
      wifiNextTryAt = now + 2000;
      if (showingSettings && settingsPage == 7 && !showingSlotList && !showingSlotDetail) drawSettingsScreen();
      if (!editing && !showingHelp && !showingSettings && !isPlaying) drawWifiIndicator();
    }
    if (wifiTrying) {
      if (now - wifiTryStart >= 7000) {
        wifiTrying = false;
        WiFi.disconnect();
        wifiTryIdx = (wifiTryIdx + 1) % wifiProfileCount;
        wifiNextTryAt = now + ((wifiTryIdx == 0) ? 10000 : 1000);
        wifiStatus = "WIFI CONNECTING";
      }
    } else if (now >= wifiNextTryAt) {
      wifiBeginTry();
    }
  }
  bool paddleActive = (paddleState != P_IDLE || straightWasOn || isPaddlePressed());
  if (wifiConnected && !paddleActive) webServer.handleClient();
  if (wifiBannerShown && now >= wifiBannerUntil) {
    wifiBannerShown = false;
    if (!editing && !showingHelp && !showingSettings && !isPlaying) drawScreen();
  }
  if (webPlayRequest) {
    webPlayRequest = false;
    int idx = webPlayIdx;
    webPlayIdx = -1;
    if (idx >= 0 && idx < 3 && !isPlaying && !editing && !showingHelp && !showingSettings && !tuningOn) {
      if (psState == 2) { psState = 0; psRestoreBrightness(); }
      wifiBannerShown = false;
      webStopRequest = false;
      ignoreStopUntilRelease = false;
      bool rpt = webRepeatRequest;
      webRepeatRequest = false;
      sendMsg(idx, rpt);
      return true;
    }
  }
  return false;
}
// V1.162 Bluetooth Classic keyboard
void drawEditTextOnly();
void drawPickerCharOnly();
void drawSlotListScreen();
bool saveSlotMsgOnly(int idx, int msgIdx, String newMsg);
EspBleClassic classicBt;
bool btKbStarted = false;
bool btOn = false;
String btStatus = "BT OFF";
bool btNeedRedrawTop = false;
unsigned long btLastUpdateMs = 0;
bool btEverEnded = false;
bool wifiBootPending = false;
unsigned long wifiBootPendingSince = 0;
bool btConnected = false;
bool btConnecting = false;
bool btPendingConnect = false;
bool btNeedInquiry = false;
unsigned long btPendingSince = 0;
unsigned long btConnectStart = 0;
unsigned long btLastAttempt = 0;
unsigned long btLastInquiry = 0;
int btConnectAttempts = 0;
String btTargetAddress = "";
struct BtKeyEvent { uint8_t usage; uint8_t modifiers; };
volatile BtKeyEvent btQueue[32];
volatile int btQHead = 0;
volatile int btQTail = 0;
void btEnqueue(uint8_t usage, uint8_t modifiers) {
  int next = (btQHead + 1) % 32;
  if (next == btQTail) return;
  btQueue[btQHead].usage = usage;
  btQueue[btQHead].modifiers = modifiers;
  btQHead = next;
}
bool btDequeue(uint8_t &usage, uint8_t &modifiers) {
  if (btQTail == btQHead) return false;
  usage = btQueue[btQTail].usage;
  modifiers = btQueue[btQTail].modifiers;
  btQTail = (btQTail + 1) % 32;
  return true;
}
bool isBtKeyboardName(const String &name) {
  String n = name; n.toUpperCase();
  return n.indexOf("BK3001") >= 0 || n.indexOf("LBR") >= 0 || n.indexOf("BTK") >= 0 || n.indexOf("KEYBOARD") >= 0;
}
void btRestartInquiry() {
  btConnecting = false; btPendingConnect = false; btConnectStart = 0; btConnectAttempts = 0;
  btStatus = "BT SEARCH"; btNeedRedrawTop = true;
  Serial.println("[BT] inquiry restart");
  classicBt.inquiry().start();
  btLastInquiry = millis();
}
void btUpdateOnly() { if (!btKbStarted) return; unsigned long nowMs = millis(); if (nowMs - btLastUpdateMs < 10) return; btLastUpdateMs = nowMs; classicBt.update(); }
void btKbStop() {
  if (!btKbStarted) { btStatus = "BT OFF"; return; }
  classicBt.end();
  btEverEnded = true;
  if (wifiOn) WiFi.setSleep(false);
  btKbStarted = false; btConnected = false; btConnecting = false; btPendingConnect = false; btNeedInquiry = false; btConnectStart = 0; btQTail = btQHead;
  btStatus = "BT OFF"; btNeedRedrawTop = true;
  coexSetPreference(wifiOn);
  Serial.println("[BT] stopped");
}
void btKbStart() {
  if (btKbStarted) return;
  if (btEverEnded) { btStatus = "REBOOT FOR BT"; btNeedRedrawTop = true; Serial.println("[BT] restart needs reboot"); return; }
  btKbStarted = true;
  classicBt.hidHost().onKeyboard([](const auto &event) {
    if (event.pressed) btEnqueue(event.usage, event.modifiers);
  });
  classicBt.hidHost().onConnectionFailed([](const auto &failure) {
    (void)failure;
    Serial.println("[HID] connection failed");
    btConnected = false; btNeedInquiry = true;
  });
  classicBt.hidHost().onConnected([](const auto &connection) {
    (void)connection;
    btConnected = true; btConnecting = false; btPendingConnect = false; btConnectStart = 0;
    btStatus = "BT CONNECTED"; btNeedRedrawTop = true;
    if (btTargetAddress.length() > 0) prefs.putString("btAddr", btTargetAddress);
    Serial.printf("[HEAP] bt connected free=%u\n", ESP.getFreeHeap());
    Serial.printf("[BT] connected: %s\n", btTargetAddress.c_str());
  });
  classicBt.hidHost().onDisconnected([](const auto &connection) {
    (void)connection;
    btConnected = false; btNeedInquiry = true;
    btStatus = "BT SEARCH"; btNeedRedrawTop = true;
    Serial.printf("[BT] disconnected: %s\n", btTargetAddress.c_str());
  });
  classicBt.inquiry().onResult([](const EspBleClassicInquiryResult &result) {
    Serial.printf("[FOUND] %s name=%s\n", result.address.c_str(), result.name.c_str());
    if (!btConnected && !btConnecting && isBtKeyboardName(result.name)) {
      btTargetAddress = result.address; prefs.putString("btAddr", btTargetAddress);
      btConnecting = true; btPendingConnect = true; btPendingSince = 0; btConnectAttempts = 0;
      Serial.printf("[HID] target saved: %s\n", btTargetAddress.c_str());
    }
  });
  EspBleClassicConfig config;
  config.deviceName = "MorseKeyer";
  if (!classicBt.begin(config)) {
    Serial.printf("[BT] begin failed: %s\n", classicBt.lastErrorDetail().c_str());
    btStatus = "BT NG"; btKbStarted = false; btEverEnded = true;
    return;
  }
  bool hidOk = classicBt.hidHost().begin();
  Serial.printf("[HID] hidHost begin=%u error=%s\n", hidOk ? 1 : 0, classicBt.lastErrorDetail().c_str());
  if (!hidOk) { btStatus = "BT NG"; btKbStarted = false; btEverEnded = true; classicBt.end(); return; }
  if (btTargetAddress.length() == 0) btTargetAddress = prefs.getString("btAddr", "");
  coexSetPreference(false);
  if (wifiOn && WiFi.getMode() != WIFI_OFF) WiFi.setSleep(true);
  if (btTargetAddress.length() > 0) {
    btConnecting = true; btPendingConnect = false; btPendingSince = 0; btConnectAttempts = 0; btLastAttempt = 0; btConnectStart = 0;
    btStatus = "BT CONNECT"; btNeedRedrawTop = true;
    Serial.printf("[BT] direct connect: %s\n", btTargetAddress.c_str());
  } else {
    btStatus = "BT SEARCH"; btNeedRedrawTop = true;
    Serial.println("[BT] inquiry start. Press CONNECT button on keyboard.");
    classicBt.inquiry().start();
  }
  btLastInquiry = millis();
}
char btCharFromUsage(uint8_t usage, bool shift) {
  if (usage >= 0x04 && usage <= 0x1D) return (char)('A' + (usage - 0x04));
  if (usage >= 0x1E && usage <= 0x27) {
    const char* d = "1234567890";
    const char* sh = "!@#$%^&*()";
    char c = shift ? sh[usage - 0x1E] : d[usage - 0x1E];
    if (c == '@' || c == '(' || c == ')' || (c >= '0' && c <= '9')) return c;
    return 0;
  }
  switch (usage) {
    case 0x2C: return ' ';
    case 0x2E: return shift ? 0 : '=';
    case 0x36: return shift ? '<' : 0;
    case 0x37: return shift ? '>' : 0;
    case 0x38: return shift ? '?' : '/';
    default: return 0;
  }
}
void btEditRefresh() {
  if (editPos < (int)editMsg.length()) pickerIdx = charToIdx(editMsg[editPos]);
  drawEditTextOnly();
  if (inputMode == 0) drawPickerCharOnly();
}
void btEditInsert(char c) {
  if (editTarget == 2 && editMsg.length() >= 10 && insertMode) return;
  if (editTarget == 2 && editPos >= 10) return;
  if (insertMode) {
    editMsg = editMsg.substring(0, editPos) + String(c) + editMsg.substring(editPos);
    editPos++;
  } else {
    if (editPos < (int)editMsg.length()) { editMsg.setCharAt(editPos, c); editPos++; }
    else { editMsg += String(c); editPos++; }
  }
  btEditRefresh();
}
void btEditOk() {
  String toSave = editMsg;
  while (toSave.length() > 0 && toSave[toSave.length() - 1] == ' ') toSave.remove(toSave.length() - 1);
  if (editTarget == 1) {
    callsign = toSave; prefs.putString("callsign", callsign);
    editing = false; showingSettings = true; drawSettingsScreen(); playBeep(); return;
  }
  if (editTarget == 2) {
    if (toSave.length() > 10) toSave = toSave.substring(0, 10);
    slotTitleCur = toSave; prefs.putString("slotTitleCur", slotTitleCur);
    editing = false; showingSettings = true; drawSettingsScreen(); playBeep(); return;
  }
  msgs[editIdx] = toSave;
  prefs.putString(("m" + String(editIdx)).c_str(), toSave);
  editing = false;
  if (editFromDetail) {
    saveSlotMsgOnly(curSlot, editIdx, toSave);
    editFromDetail = false; showingSlotDetail = false; showingSlotList = true; drawSlotListScreen();
  } else {
    showingSettings = false; drawScreen();
  }
  playBeep();
}
void btEditCancel() {
  if (editTarget == 1 || editTarget == 2) {
    editing = false; showingSettings = true; drawSettingsScreen(); playBeep(); return;
  }
  editing = false;
  if (editFromDetail) {
    editFromDetail = false; showingSlotDetail = false; showingSlotList = true; drawSlotListScreen();
  } else {
    showingSettings = false; drawScreen();
  }
  playBeep();
}
void btHandleKey(uint8_t usage, uint8_t modifiers) {
  bool shift = (modifiers & 0x22) != 0;
  if (editing) {
    switch (usage) {
      case 0x2A:
        if (editPos > 0) { editMsg.remove(editPos - 1, 1); editPos--; btEditRefresh(); }
        return;
      case 0x4C:
        if (editPos < (int)editMsg.length()) { editMsg.remove(editPos, 1); btEditRefresh(); }
        return;
      case 0x50:
        if (editPos > 0) { editPos--; btEditRefresh(); }
        return;
      case 0x4F:
        if (editPos < (int)editMsg.length()) { editPos++; btEditRefresh(); }
        return;
      case 0x4A:
        editPos = 0; btEditRefresh(); return;
      case 0x4D:
        editPos = editMsg.length(); btEditRefresh(); return;
      case 0x28:
        btEditOk(); return;
      case 0x29:
        btEditCancel(); return;
      default: {
        char c = btCharFromUsage(usage, shift);
        if (c) btEditInsert(c);
        return;
      }
    }
  }
  if (!showingSettings && !showingHelp && !isPlaying && !tuningOn && psState != 2) {
    if (usage >= 0x3A && usage <= 0x3C) {
      int idx = usage - 0x3A;
      ignoreStopUntilRelease = false;
      sendMsg(idx, false);
      btQTail = btQHead;
      lastTouch = millis();
    }
  }
}
void btLoop() {
  if (btNeedRedrawTop && !showingSettings && !showingHelp && !editing && !showingSlotList && !showingSlotDetail && !isPlaying) { btNeedRedrawTop = false; drawScreen(); }
  if (wifiBootPending) {
    if (!wifiOn) wifiBootPending = false;
    else if (btConnected || !btOn || !btKbStarted || millis() - wifiBootPendingSince > 30000) {
      wifiBootPending = false;
      void wifiStart();
      Serial.println("[WIFI] boot start after BT");
      wifiStart();
    }
  }
  if (!btKbStarted) return;
  btUpdateOnly();
  if (btNeedInquiry) { btNeedInquiry = false; btRestartInquiry(); }
  if (btPendingConnect && btPendingSince == 0) {
    classicBt.inquiry().stop();
    btPendingSince = millis();
  }
  if (btPendingConnect && btPendingSince != 0 && millis() - btPendingSince > 2000) {
    btPendingConnect = false; btPendingSince = 0; btLastAttempt = 0;
  }
  if (btConnecting && !btConnected && !btPendingConnect && btConnectStart == 0) {
    if (btLastAttempt == 0 || millis() - btLastAttempt > 2000) {
      btLastAttempt = millis();
      btConnectAttempts++;
      Serial.printf("[HID] connect try %d to %s\n", btConnectAttempts, btTargetAddress.c_str());
      bool accepted = classicBt.hidHost().connect(btTargetAddress.c_str());
      Serial.printf("[HID] accepted=%u error=%s\n", accepted ? 1 : 0, classicBt.lastErrorDetail().c_str());
      if (accepted) btConnectStart = millis();
      else if (btConnectAttempts >= 15) btRestartInquiry();
    }
  }
  if (btConnecting && !btConnected && btConnectStart != 0 && millis() - btConnectStart > 20000) {
    Serial.println("[HID] connect timeout.");
    btRestartInquiry();
  }
  if (!btConnected && !btConnecting && millis() - btLastInquiry > (wifiOn ? 60000UL : 20000UL)) btRestartInquiry();
  uint8_t keyUsage; uint8_t keyModifiers;
  while (btDequeue(keyUsage, keyModifiers)) btHandleKey(keyUsage, keyModifiers);
}
void drawBtIndicator() { tft.setFont(&fonts::Font0); if (btConnected) { tft.fillRect(4, 2, 28, 18, TFT_GREEN); tft.setTextColor(TFT_BLACK, TFT_GREEN); tft.setTextSize(1); tft.setCursor(12, 7); tft.print("BT"); } else { tft.fillRect(4, 2, 28, 18, thHeaderBg); } }
void drawScreen() { tft.setFont(&fonts::Font0); int W = tft.width(); int H = tft.height(); tft.fillScreen(thBg); tft.fillRect(0, 0, W, 22, thHeaderBg); tft.setTextColor(thHeaderText, thHeaderBg); tft.setTextSize(2); tft.fillRect(140, 1, 44, 20, thBtnBg); tft.setTextColor(thBtnText, thBtnBg); tft.setCursor(144, 4); tft.print("SET"); tft.fillRect(188, 1, 50, 20, thBtnBg); tft.setTextColor(thBtnText, thBtnBg); tft.setCursor(195, 4); tft.print("HLP"); int y0 = 24; int bh = (H - y0 - 4) / 4 - 2; for (int i = 0; i < 3; i++) { int y = y0 + i * (bh + 2); tft.fillRoundRect(2, y, W - 88, bh, 6, thMsgBg); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(thMsgText, thMsgBg); tft.setTextSize(1); String s = msgs[i]; int perLine = 13; for (int line = 0; line < 4; line++) { int start = line * perLine; if (start >= (int)s.length()) break; String part = s.substring(start, min(start + perLine, (int)s.length())); for (int k = 0; k < (int)part.length(); k++) { if (part[k] == ' ') part[k] = '_'; } tft.setCursor(6, y + 4 + line * 16); tft.print(part); } tft.setFont(&fonts::Font0); bool nowPlaying = (isPlaying && i == playingIdx); if (nowPlaying && isRepeating) { uint16_t col = thRepBg; tft.fillRoundRect(W - 84, y, 82, bh, 6, col); tft.setTextColor(thBtnText, col); tft.setTextSize(2); int tw = tft.textWidth("REP"); tft.setCursor(W - 84 + (82 - tw) / 2, y + bh / 2 - 18); tft.print("REP"); tw = tft.textWidth("STOP"); tft.setCursor(W - 84 + (82 - tw) / 2, y + bh / 2 + 4); tft.print("STOP"); } else { uint16_t playCol = nowPlaying ? thStopBg : thPlayBg; tft.fillRoundRect(W - 84, y, 82, bh, 6, playCol); tft.setTextColor(thBtnText, playCol); tft.setTextSize(2); String mLabel = "M" + String(i + 1); int twM = tft.textWidth(mLabel); tft.setCursor(W - 84 + (82 - twM) / 2, y + bh / 2 - 18); tft.print(mLabel); tft.setTextSize(2); String label = nowPlaying ? "STOP" : "PLAY"; int tw = tft.textWidth(label); tft.setCursor(W - 84 + (82 - tw) / 2, y + bh / 2 + 4); tft.print(label); } } int py = y0 + 3 * (bh + 2); int bw = 76; int bx[3] = {2, 82, 162}; const char* labs[3] = {"LOW", "MID", "HIGH"}; int vals[3] = {lowWpm, midWpm, highWpm}; for (int k = 0; k < 3; k++) { uint16_t col = (wpm == vals[k]) ? thSpeedSelBg : thSpeedBg; tft.fillRoundRect(bx[k], py, bw, bh, 6, col); tft.setTextColor(thBtnText, col); tft.setTextSize(2); int tw = tft.textWidth(labs[k]); tft.setCursor(bx[k] + (bw - tw) / 2, py + bh / 2 - 16); tft.print(labs[k]); String vs = String(vals[k]); tw = tft.textWidth(vs); tft.setCursor(bx[k] + (bw - tw) / 2, py + bh / 2 + 6); tft.print(vs); } if (tuningOn) { tft.setTextColor(TFT_YELLOW, TFT_BLACK); tft.setTextSize(1); tft.setCursor(2, H - 10); tft.print("TUNING ON"); } else { tft.setTextColor(thBtnText, TFT_BLACK); tft.setTextSize(1); tft.setCursor(2, H - 10); if (keyMode == 1) tft.print("STRAIGHT HOLD LEFT=EDIT PLAY=SEND"); else tft.print("HOLD LEFT=EDIT  PLAY=SEND  PLAY HOLD=RPT"); } drawBtIndicator(); drawWifiIndicator(); }
void drawHelpScreen() {
  tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY);
  tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("HLP");
  tft.setTextSize(1); tft.setCursor(180, 8); tft.print("1/1");
  tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(2);
  int tw = tft.textWidth("MORSE KEYER"); tft.setCursor((W - tw) / 2, 110); tft.print("MORSE KEYER");
  tw = tft.textWidth("V1.167"); tft.setCursor((W - tw) / 2, 140); tft.print("V1.167");
  tft.fillRoundRect(2, 268, 76, 30, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(1); tft.setCursor(14, 278); tft.print("PREV");
  tft.fillRoundRect(82, 268, 76, 30, 6, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(100, 274); tft.print("OK");
  tft.fillRoundRect(162, 268, 76, 30, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(1); tft.setCursor(174, 278); tft.print("NEXT");
  tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(2, 302); tft.print("OK=TOP");
}
void drawSettingsScreen0() { tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("SET1/10"); tft.fillRoundRect(104, 1, 80, 20, 4, TFT_YELLOW); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_YELLOW); tft.setTextSize(1); tft.setCursor(112, 3); tft.print("NEXT >"); tft.setFont(&fonts::Font0); tft.fillRect(188, 1, 50, 20, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(200, 4); tft.print("OK"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 28); tft.print("SLOT"); tft.setFont(&fonts::Font0); tft.setTextColor(TFT_YELLOW, TFT_BLACK); tft.setTextSize(2); tft.setCursor(80, 28); tft.print(fmt3(curSlot)); tft.fillRoundRect(98, 44, 138, 26, 6, TFT_DARKGREY); tft.drawRoundRect(98, 44, 138, 26, 6, TFT_WHITE); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(104, 50); tft.print(slotTitleCur); const char* jumps[6] = {"-100", "-10", "-1", "+1", "+10", "+100"}; int jx[6] = {2, 42, 82, 122, 162, 202}; for (int k = 0; k < 6; k++) { tft.fillRoundRect(jx[k], 88, 36, 26, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(1); int tw = tft.textWidth(jumps[k]); tft.setCursor(jx[k] + (36 - tw) / 2, 97); tft.print(jumps[k]); } tft.fillRoundRect(2, 128, 116, 26, 6, TFT_DARKGREEN); tft.setTextColor(TFT_WHITE, TFT_DARKGREEN); tft.setTextSize(1); tft.setCursor(46, 136); tft.print("SAVE"); tft.fillRoundRect(122, 128, 116, 26, 6, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setCursor(166, 136); tft.print("LOAD"); tft.fillRoundRect(2, 160, 236, 26, 6, TFT_BLUE); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(1); tft.setCursor(20, 167); tft.print("SLOT LIST"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 200); tft.print("BEEP"); tft.setFont(&fonts::Font0); uint16_t bc = beepOn ? TFT_DARKGREEN : TFT_RED; tft.fillRoundRect(160, 198, 70, 26, 6, bc); tft.setTextColor(TFT_WHITE, bc); tft.setTextSize(1); tft.setCursor(176, 206); tft.print(beepOn ? "ON" : "OFF"); uint16_t tuneCol = tuningOn ? TFT_RED : TFT_DARKGREY; tft.fillRoundRect(2, 240, 236, 30, 6, tuneCol); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, tuneCol); tft.setTextSize(1); tft.setCursor(20, 247); tft.print("TUNING"); tft.setFont(&fonts::Font0); tft.setTextColor(TFT_WHITE, tuneCol); tft.setTextSize(2); tft.setCursor(180, 246); tft.print(tuningOn ? "ON" : "OFF"); }
void drawSettingsScreen1() { tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("SET2/10"); tft.fillRoundRect(104, 1, 80, 20, 4, TFT_YELLOW); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_YELLOW); tft.setTextSize(1); tft.setCursor(112, 3); tft.print("NEXT >"); tft.setFont(&fonts::Font0); tft.fillRect(188, 1, 50, 20, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(200, 4); tft.print("OK"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); const char* labs[4] = {"LOW", "MID", "HIGH", "RPT"}; int vals[4] = {lowWpm, midWpm, highWpm, repeatSec}; int lys[4] = {28, 58, 88, 118}; for (int k = 0; k < 4; k++) { tft.setTextSize(1); tft.setCursor(6, lys[k]); tft.print(labs[k]); tft.setFont(&fonts::Font0); tft.fillRoundRect(60, lys[k] - 2, 30, 26, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(70, lys[k] + 4); tft.print("-"); tft.fillRoundRect(170, lys[k] - 2, 30, 26, 6, TFT_DARKGREY); tft.setCursor(180, lys[k] + 4); tft.print("+"); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(2); tft.setCursor(112, lys[k] + 2); if (k == 4) tft.print(String(vals[k]) + "s"); else tft.print(String(vals[k])); tft.setFont(&fonts::lgfxJapanGothicP_16); } tft.setTextSize(1); tft.setCursor(6, 178); tft.print("TONE"); tft.setCursor(90, 178); tft.print(String(toneHz) + "Hz"); tft.setFont(&fonts::Font0); tft.fillRoundRect(6, 198, 30, 26, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(16, 204); tft.print("-"); tft.fillRoundRect(204, 198, 30, 26, 6, TFT_DARKGREY); tft.setCursor(214, 204); tft.print("+"); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(2); tft.setCursor(50, 204); tft.print("400-1000"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 230); tft.print("VOL"); tft.setCursor(90, 230); tft.print(String(volume)); tft.fillRoundRect(120, 232, 110, 10, 3, TFT_DARKGREY); int volFillW = (110 * volume) / 10; if (volFillW > 0) { tft.fillRoundRect(120, 232, volFillW, 10, 3, TFT_GREEN); } tft.setFont(&fonts::Font0); tft.fillRoundRect(6, 248, 30, 26, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(16, 254); tft.print("-"); tft.fillRoundRect(204, 248, 30, 26, 6, TFT_DARKGREY); tft.setCursor(214, 254); tft.print("+"); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setCursor(50, 254); tft.print("0-10"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 282); tft.print("SPK"); tft.setFont(&fonts::Font0); uint16_t spkCol = spkOn ? TFT_DARKGREEN : TFT_RED; tft.fillRoundRect(160, 280, 70, 26, 6, spkCol); tft.setTextColor(TFT_WHITE, spkCol); tft.setTextSize(1); tft.setCursor(176, 288); tft.print(spkOn ? "ON" : "OFF"); }
void drawSettingsScreen2() { tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("SET3/10"); tft.fillRoundRect(104, 1, 80, 20, 4, TFT_YELLOW); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_YELLOW); tft.setTextSize(1); tft.setCursor(112, 3); tft.print("NEXT >"); tft.setFont(&fonts::Font0); tft.fillRect(188, 1, 50, 20, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(200, 4); tft.print("OK"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 28); tft.print("CALLSIGN"); tft.setFont(&fonts::Font0); tft.setTextColor(TFT_YELLOW, TFT_BLACK); tft.setTextSize(2); tft.setCursor(6, 48); tft.print(callsign); tft.fillRoundRect(160, 44, 70, 26, 6, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(1); tft.setCursor(172, 52); tft.print("EDIT"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 78); tft.print("STARTUP"); tft.setFont(&fonts::Font0); uint16_t c1 = startupMorse ? TFT_DARKGREEN : TFT_RED; tft.fillRoundRect(160, 76, 70, 26, 6, c1); tft.setTextColor(TFT_WHITE, c1); tft.setTextSize(1); tft.setCursor(176, 84); tft.print(startupMorse ? "ON" : "OFF"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 108); tft.print("PADDLE REV"); tft.setFont(&fonts::Font0); uint16_t c2 = paddleRev ? TFT_DARKGREEN : TFT_RED; tft.fillRoundRect(160, 106, 70, 26, 6, c2); tft.setTextColor(TFT_WHITE, c2); tft.setTextSize(1); tft.setCursor(176, 114); tft.print(paddleRev ? "ON" : "OFF"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 138); tft.print("DASH RATIO"); tft.setCursor(106, 138); tft.print(String(dashRatio, 1)); tft.setFont(&fonts::Font0); tft.fillRoundRect(6, 158, 30, 26, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(16, 164); tft.print("-"); tft.fillRoundRect(204, 158, 30, 26, 6, TFT_DARKGREY); tft.setCursor(214, 164); tft.print("+"); tft.fillRoundRect(6, 188, 228, 14, 3, TFT_DARKGREY); int dashFillW = (int)((dashRatio - 2.5) / 2.5 * 228 + 0.5); if (dashFillW > 0) { tft.fillRoundRect(6, 188, dashFillW, 14, 3, TFT_GREEN); } tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(150, 138); tft.print("2.5-5.0"); tft.setCursor(6, 218); tft.print("NATTO"); tft.setCursor(70, 218); tft.print(String(nattoFactor, 1) + "x"); tft.setFont(&fonts::Font0); tft.fillRoundRect(140, 216, 30, 26, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(150, 222); tft.print("-"); tft.fillRoundRect(204, 216, 30, 26, 6, TFT_DARKGREY); tft.setCursor(214, 222); tft.print("+"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 248); tft.print("@ SPEED"); tft.setCursor(78, 248); tft.print(String(atSpeed, 1) + "x"); tft.setFont(&fonts::Font0); tft.fillRoundRect(140, 246, 30, 26, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(150, 252); tft.print("-"); tft.fillRoundRect(204, 246, 30, 26, 6, TFT_DARKGREY); tft.setCursor(214, 252); tft.print("+"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 282); tft.print("@ = SLOW PART"); }
void drawSettingsScreen3() { tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("SET4/10"); tft.fillRoundRect(104, 1, 80, 20, 4, TFT_YELLOW); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_YELLOW); tft.setTextSize(1); tft.setCursor(112, 3); tft.print("NEXT >"); tft.setFont(&fonts::Font0); tft.fillRect(188, 1, 50, 20, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(200, 4); tft.print("OK"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 28); tft.print("BACKLIGHT"); tft.setCursor(140, 28); tft.print("50-255"); tft.setFont(&fonts::Font0); tft.fillRoundRect(6, 48, 30, 28, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(16, 54); tft.print("-"); tft.fillRoundRect(204, 48, 30, 28, 6, TFT_DARKGREY); tft.setCursor(214, 54); tft.print("+"); String blStr; if (backlight <= 50) blStr = "50 min"; else if (backlight >= 255) blStr = "255 max"; else blStr = String(backlight); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(2); int tw = tft.textWidth(blStr); tft.setCursor(120 - tw / 2, 54); tft.print(blStr); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 88); tft.print("10 STEP"); tft.setCursor(6, 108); tft.print("- + = CHANGE 10"); tft.setCursor(6, 128); tft.print("50 = min 255 = max"); tft.setCursor(6, 148); tft.print("OK = BACK"); tft.setCursor(6, 178); tft.print("LATCH"); tft.setCursor(90, 178); tft.print(String(latchMs) + "ms"); tft.setFont(&fonts::Font0); tft.fillRoundRect(6, 198, 30, 26, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(16, 204); tft.print("-"); tft.fillRoundRect(204, 198, 30, 26, 6, TFT_DARKGREY); tft.setCursor(214, 204); tft.print("+"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(50, 204); tft.print("0 to +50 5step"); }
void drawSettingsScreen4() { tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("SET5/10"); tft.fillRoundRect(104, 1, 80, 20, 4, TFT_YELLOW); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_YELLOW); tft.setTextSize(1); tft.setCursor(112, 3); tft.print("NEXT >"); tft.setFont(&fonts::Font0); tft.fillRect(188, 1, 50, 20, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(200, 4); tft.print("OK"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 28); tft.print("YURAGI"); tft.setFont(&fonts::Font0); uint16_t yCol = yuragiOn ? TFT_DARKGREEN : TFT_RED; tft.fillRoundRect(160, 26, 70, 26, 6, yCol); tft.setTextColor(TFT_WHITE, yCol); tft.setTextSize(1); tft.setCursor(176, 34); tft.print(yuragiOn ? "ON" : "OFF"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 58); tft.print("YURAGI %"); tft.setCursor(90, 58); tft.print(String(yuragiPct, 1) + "%"); tft.setFont(&fonts::Font0); tft.fillRoundRect(6, 78, 30, 26, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(16, 84); tft.print("-"); tft.fillRoundRect(204, 78, 30, 26, 6, TFT_DARKGREY); tft.setCursor(214, 84); tft.print("+"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(50, 84); tft.print("0-25% 0.5 STEP"); tft.fillRoundRect(6, 110, 228, 14, 3, TFT_DARKGREY); int yFillW = (int)(yuragiPct / 25.0 * 228 + 0.5); if (yFillW > 0) { tft.fillRoundRect(6, 110, yFillW, 14, 3, TFT_GREEN); } tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 130); tft.print("MEMORY-YURAGI"); tft.setFont(&fonts::Font0); uint16_t mCol = yuragiMemory ? TFT_DARKGREEN : TFT_RED; tft.fillRoundRect(160, 128, 70, 26, 6, mCol); tft.setTextColor(TFT_WHITE, mCol); tft.setTextSize(1); tft.setCursor(176, 136); tft.print(yuragiMemory ? "ON" : "OFF"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 160); tft.print("PADDLE-YURAGI"); tft.setFont(&fonts::Font0); uint16_t pCol = yuragiPaddle ? TFT_DARKGREEN : TFT_RED; tft.fillRoundRect(160, 158, 70, 26, 6, pCol); tft.setTextColor(TFT_WHITE, pCol); tft.setTextSize(1); tft.setCursor(176, 166); tft.print(yuragiPaddle ? "ON" : "OFF"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 190); tft.print("CLAMP"); tft.setCursor(90, 190); tft.print(String(yuragiClamp, 1)); float lo = 1.0 - yuragiClamp; float hi = 1.0 + yuragiClamp; tft.setCursor(130, 190); tft.print(String(lo, 1) + "-" + String(hi, 1) + "x"); tft.setFont(&fonts::Font0); tft.fillRoundRect(6, 210, 30, 26, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(16, 216); tft.print("-"); tft.fillRoundRect(204, 210, 30, 26, 6, TFT_DARKGREY); tft.setCursor(214, 216); tft.print("+"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(50, 216); tft.print("0.1 STEP 0.1-0.9"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 244); tft.print("ON = RANDOM / FLUCT"); tft.setCursor(6, 264); tft.print("0.5 = 0.5-1.5x RANGE"); tft.setCursor(6, 284); tft.print("OK = BACK"); }
void drawInputModeButtons() { tft.fillRect(0, 188, 240, 76, TFT_BLACK); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 190); tft.print("INPUT"); uint16_t ic0 = (inputMode == 0) ? TFT_BLUE : TFT_DARKGREY; uint16_t ic1 = (inputMode == 1) ? TFT_BLUE : TFT_DARKGREY; tft.setFont(&fonts::Font0); tft.fillRoundRect(6, 210, 110, 48, 6, ic0); tft.setTextColor(TFT_WHITE, ic0); tft.setTextSize(2); tft.setCursor(25, 226); tft.print("PICKER"); tft.fillRoundRect(124, 210, 110, 48, 6, ic1); tft.setTextColor(TFT_WHITE, ic1); tft.setCursor(143, 226); tft.print("QWERTY"); }
void drawQwertyOverlay() { const char* rows[4] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL/", "ZXCVBNM?=@ "}; tft.fillRect(0, 98, 240, 164, TFT_BLACK); tft.setFont(&fonts::Font0); tft.setTextSize(2); for (int row = 0; row < 4; row++) { for (int col = 0; col < 10; col++) { int x = 1 + col * 24; int y = 100 + row * 32; tft.fillRoundRect(x, y, 22, 30, 4, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setCursor(x + 5, y + 7); tft.print(rows[row][col]); } } const char* r5 = "<>()"; for (int col = 0; col < 4; col++) { int x = 1 + col * 24; tft.fillRoundRect(x, 228, 22, 30, 4, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setCursor(x + 5, 235); tft.print(r5[col]); } tft.fillRoundRect(97, 228, 78, 30, 4, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setCursor(106, 235); tft.print("SPACE"); tft.fillRoundRect(177, 228, 30, 30, 4, TFT_ORANGE); tft.fillTriangle(183, 243, 192, 235, 192, 251, TFT_BLACK); tft.fillRect(192, 240, 9, 6, TFT_BLACK); tft.fillRoundRect(209, 228, 30, 30, 4, TFT_ORANGE); tft.fillRect(215, 240, 9, 6, TFT_BLACK); tft.fillTriangle(233, 243, 224, 235, 224, 251, TFT_BLACK); tft.fillRoundRect(2, 268, 76, 30, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setCursor(22, 274); tft.print("DEL"); }
void drawSettingsScreen5() { tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("SET6/10"); tft.fillRoundRect(104, 1, 80, 20, 4, TFT_YELLOW); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_YELLOW); tft.setTextSize(1); tft.setCursor(112, 3); tft.print("NEXT >"); tft.setFont(&fonts::Font0); tft.fillRect(188, 1, 50, 20, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(200, 4); tft.print("OK"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 28); tft.print("KEY MODE"); uint16_t pc = (keyMode == 0) ? TFT_BLUE : TFT_DARKGREY; uint16_t sc = (keyMode == 1) ? TFT_BLUE : TFT_DARKGREY; tft.fillRoundRect(6, 60, 110, 120, 6, pc); tft.setTextColor(TFT_WHITE, pc); tft.setTextSize(1); tft.setCursor(37, 110); tft.print("PADDLE"); tft.fillRoundRect(124, 60, 110, 120, 6, sc); tft.setTextColor(TFT_WHITE, sc); tft.setCursor(147, 110); tft.print("STRAIGHT"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1);  drawInputModeButtons(); }
void drawSettingsScreen6() {
  tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY);
  tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("SET7/10");
  tft.fillRoundRect(104, 1, 80, 20, 4, TFT_YELLOW); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_YELLOW); tft.setTextSize(1); tft.setCursor(112, 3); tft.print("NEXT");
  tft.setFont(&fonts::Font0); tft.fillRect(188, 1, 50, 20, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(200, 4); tft.print("OK");
  tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 42); tft.print("IDLE SAVE");
  uint16_t c1 = idleSaveOn ? TFT_DARKGREEN : TFT_RED; tft.fillRoundRect(160, 38, 70, 26, 6, c1); tft.setFont(&fonts::Font0); tft.setTextColor(TFT_WHITE, c1); tft.setTextSize(1); tft.setCursor(176, 46); tft.print(idleSaveOn ? "ON" : "OFF");
  tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 82); tft.print("TIME");
  tft.setFont(&fonts::Font0); tft.fillRoundRect(6, 98, 30, 28, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(16, 104); tft.print("-");
  tft.fillRoundRect(204, 98, 30, 28, 6, TFT_DARKGREY); tft.setCursor(214, 104); tft.print("+");
  String ts = String(idleSaveSec) + "s"; tft.setTextColor(TFT_WHITE, TFT_BLACK); int tw = tft.textWidth(ts); tft.setCursor(120 - tw / 2, 104); tft.print(ts);
  tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(6, 148); tft.print("MEMORY DIM");
  uint16_t c2 = memoryDimOn ? TFT_DARKGREEN : TFT_RED; tft.fillRoundRect(160, 144, 70, 26, 6, c2); tft.setFont(&fonts::Font0); tft.setTextColor(TFT_WHITE, c2); tft.setTextSize(1); tft.setCursor(176, 152); tft.print(memoryDimOn ? "ON" : "OFF");
  tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1);
  tft.setCursor(6, 190); tft.print("IDLE = TOP ONLY");
  tft.setCursor(6, 212); tft.print("IDLE OFF = BLACK");
  tft.setCursor(6, 234); tft.print("MEMORY = DIM TX");
  tft.setCursor(6, 256); tft.print("OK = BACK");
}
void drawSettingsScreen7() {
  tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY);
  tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("SET8/10");
  tft.fillRoundRect(104, 1, 80, 20, 4, TFT_YELLOW); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_YELLOW); tft.setTextSize(1); tft.setCursor(112, 3); tft.print("NEXT");
  tft.setFont(&fonts::Font0); tft.fillRect(188, 1, 50, 20, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(200, 4); tft.print("OK");
  tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1);
  tft.setCursor(6, 34); tft.print(wifiConnected ? "WIFI OK" : wifiStatus);
  uint16_t wifiBtnCol = wifiOn ? TFT_DARKGREEN : TFT_RED; tft.fillRoundRect(160, 26, 70, 26, 6, wifiBtnCol); tft.setFont(&fonts::Font0); tft.setTextColor(TFT_WHITE, wifiBtnCol); tft.setTextSize(1); tft.setCursor(176, 35); tft.print(wifiOn ? "ON" : "OFF"); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1);
  String ss = wifiSsidCur;
  if (ss.length() == 0) ss = "-";
  if (ss.length() > 30) ss = ss.substring(0, 30);
  tft.setCursor(6, 56); tft.print(ss);
  if (wifiConnected && wifiIpStr.length() > 0) {
    tft.fillRect(28, 74, 184, 184, TFT_WHITE);
    String url = "http://" + wifiIpStr + "/";
    tft.qrcode(url.c_str(), 32, 78, 176, 3);
    tft.setFont(&fonts::Font0); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(2);
    int tw = tft.textWidth(wifiIpStr); tft.setCursor(120 - tw / 2, 268); tft.print(wifiIpStr);
    tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextSize(1);
    tft.setCursor(6, 292); tft.print("カメラで読んでください");
  } else {
    tft.setCursor(6, 130); tft.print("つながると");
    tft.setCursor(6, 154); tft.print("QRコードが出ます");
    if (!wifiOn) { tft.setCursor(6, 196); tft.print("WIFI OFF"); } else if (wifiStatus.indexOf("NO") >= 0) { tft.setCursor(6, 196); tft.print("SDのwifi.txtを確認"); }
    else { tft.setCursor(6, 196); tft.print("しばらく待ってください"); }
    tft.setCursor(6, 256); tft.print("OK = BACK");
  }
}
void drawSettingsScreen8() {
  tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY);
  tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("SET9/10");
  tft.fillRoundRect(104, 1, 80, 20, 4, TFT_YELLOW); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_YELLOW); tft.setTextSize(1); tft.setCursor(112, 3); tft.print("NEXT");
  tft.setFont(&fonts::Font0); tft.fillRect(188, 1, 50, 20, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(200, 4); tft.print("OK");
  tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1);
  tft.setCursor(6, 46); tft.print("COLOR");
  tft.fillRoundRect(70, 38, 160, 30, 6, TFT_BLUE); tft.setFont(&fonts::Font0); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2);
  int tw = tft.textWidth(colorThemeNames[colorThemeIdx]); tft.setCursor(70 + (160 - tw) / 2, 46); tft.print(colorThemeNames[colorThemeIdx]);
  tft.fillRect(6, 86, 228, 150, thBg);
  tft.fillRect(6, 86, 228, 18, thHeaderBg); tft.setTextColor(thHeaderText, thHeaderBg); tft.setTextSize(1); tft.setCursor(10, 91); tft.print("MAIN  SET  HLP");
  tft.fillRoundRect(10, 110, 140, 52, 6, thMsgBg);
  tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(thMsgText, thMsgBg); tft.setTextSize(1);
  tft.setCursor(14, 114); tft.print("CQ DE JS6UWQ");
  tft.setCursor(14, 134); tft.print("JCC4713 PSE K");
  tft.fillRoundRect(154, 110, 76, 52, 6, thPlayBg);
  tft.setFont(&fonts::Font0); tft.setTextColor(thBtnText, thPlayBg); tft.setTextSize(2);
  tw = tft.textWidth("M1"); tft.setCursor(154 + (76 - tw) / 2, 116); tft.print("M1");
  tw = tft.textWidth("PLAY"); tft.setCursor(154 + (76 - tw) / 2, 138); tft.print("PLAY");
  const char* labs[3] = {"LOW", "MID", "HIGH"};
  for (int k = 0; k < 3; k++) {
    uint16_t col = (k == 1) ? thSpeedSelBg : thSpeedBg;
    int bx = 10 + k * 76;
    tft.fillRoundRect(bx, 168, 72, 44, 6, col);
    tft.setTextColor(thBtnText, col); tft.setTextSize(2);
    tw = tft.textWidth(labs[k]); tft.setCursor(bx + (72 - tw) / 2, 180); tft.print(labs[k]);
  }
  tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1);
  tft.setCursor(6, 252); tft.print("MAIN SCREEN COLOR");
  tft.setCursor(6, 274); tft.print("TAP COLOR TO CHANGE");
}
void drawSettingsScreen9() {
  tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY);
  tft.setFont(&fonts::Font0); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("SET10/10");
  tft.fillRoundRect(104, 1, 80, 20, 4, TFT_YELLOW); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_YELLOW); tft.setTextSize(1); tft.setCursor(112, 3); tft.print("NEXT");
  tft.setFont(&fonts::Font0); tft.fillRect(188, 1, 50, 20, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(200, 4); tft.print("OK");
  tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(2); tft.setCursor(6, 30); tft.print("BT");
  uint16_t btCol = btOn ? TFT_DARKGREEN : TFT_DARKGREY;
  tft.fillRoundRect(160, 26, 70, 26, 6, btCol); tft.setTextColor(TFT_WHITE, btCol); tft.setTextSize(2);
  int tw = tft.textWidth(btOn ? "ON" : "OFF"); tft.setCursor(160 + (70 - tw) / 2, 32); tft.print(btOn ? "ON" : "OFF");
  tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(2); tft.setCursor(6, 70); tft.print(btStatus);
  tft.setTextSize(1);
  tft.setCursor(6, 110); tft.print("TAP ON/OFF TO CHANGE");
  tft.setCursor(6, 130); tft.print("WIFI AND BT CAN BOTH ON");
  tft.setCursor(6, 150); tft.print("TOP SHOWS BT WHEN CONNECTED"); tft.setCursor(6, 180); tft.print("HEAP FREE " + String(ESP.getFreeHeap())); tft.setCursor(6, 200); tft.print("HEAP MAX  " + String(ESP.getMaxAllocHeap())); tft.setCursor(6, 220); tft.print(sdMounted ? "SD MOUNTED" : "SD NOT MOUNTED");
}
void drawSettingsScreen() { if (settingsPage == 0) drawSettingsScreen0(); else if (settingsPage == 1) drawSettingsScreen1(); else if (settingsPage == 2) drawSettingsScreen2(); else if (settingsPage == 3) drawSettingsScreen3(); else if (settingsPage == 4) drawSettingsScreen4(); else if (settingsPage == 5) drawSettingsScreen5(); else if (settingsPage == 6) drawSettingsScreen6(); else if (settingsPage == 7) drawSettingsScreen7(); else if (settingsPage == 8) drawSettingsScreen8(); else drawSettingsScreen9(); }
bool scanSlotList() { slotListCount = 0; sdErr = 0; if (!sdReinit()) { sdRestoreTouch(); return false; } File dir = SD.open("/0001_morsekeyer/slots"); if (!dir) { SD.mkdir("/0001_morsekeyer"); SD.mkdir("/0001_morsekeyer/slots"); dir = SD.open("/0001_morsekeyer/slots"); } if (!dir) { if (!sdForceRemount()) { sdRestoreTouch(); return false; } dir = SD.open("/0001_morsekeyer/slots"); if (!dir) { sdErr = 2; sdRestoreTouch(); return false; } } while (true) { File f = dir.openNextFile(); if (!f) break; String nm = String(f.name()); int p = nm.indexOf("slot"); if (p >= 0 && nm.length() >= p + 7) { int num = nm.substring(p + 4, p + 7).toInt(); if (num >= 0 && num < 1000 && slotListCount < 1000) { slotListIdx[slotListCount++] = num; } } f.close(); } dir.close(); for (int i = 0; i < slotListCount; i++) for (int j = i + 1; j < slotListCount; j++) if (slotListIdx[j] < slotListIdx[i]) { int t = slotListIdx[i]; slotListIdx[i] = slotListIdx[j]; slotListIdx[j] = t; } sdRestoreTouch(); return true; }
String slotTitleOf(int idx) {
  String title = "";
  if (!sdReinit()) { sdRestoreTouch(); return title; }
  if (!SD.exists(slotPath(idx))) { sdRestoreTouch(); return title; }
  File f = SD.open(slotPath(idx), FILE_READ);
  if (!f) { sdRestoreTouch(); return title; }
  while (f.available()) {
    String line = f.readStringUntil('\n'); line.trim();
    if (line.length() == 0 || line[0] == '#') continue;
    int eq = line.indexOf('='); if (eq < 0) continue;
    String k = line.substring(0, eq); String v = line.substring(eq + 1);
    if (k == "TITLE") title = unescStr(v);
    else if (k == "M1") slotDetailMsgs[0] = unescStr(v);
    else if (k == "M2") slotDetailMsgs[1] = unescStr(v);
    else if (k == "M3") slotDetailMsgs[2] = unescStr(v);
    else if (k == "M4") { }
  }
  f.close(); sdRestoreTouch(); return title;
}
bool deleteSlotSD(int idx) {
  if (!sdReinit()) { sdRestoreTouch(); return false; }
  if (!SD.exists(slotPath(idx))) { sdRestoreTouch(); return false; }
  SD.remove(slotPath(idx)); sdRestoreTouch(); return true;
}
void drawSlotDetailScreen() {
  tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK);
  tft.drawRoundRect(2, 40, 236, 52, 6, TFT_WHITE); tft.drawRoundRect(2, 92, 236, 52, 6, TFT_WHITE); tft.drawRoundRect(2, 144, 236, 52, 6, TFT_WHITE);
  tft.fillRect(0, 0, W, 22, TFT_NAVY); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2);
  tft.setCursor(4, 3); tft.print("DETAIL");
  tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1);
  tft.setCursor(6, 28); tft.print("SLOT " + fmt3(slotDetailIdx) + " " + slotDetailTitle);
  for (int i = 0; i < 3; i++) {
    String s = slotDetailMsgs[i]; int perLine = 18;
    tft.setCursor(6, 48 + i * 52); tft.print("M" + String(i+1));
    for (int line = 0; line < 3; line++) {
      int st = line * perLine; if (st >= (int)s.length()) break;
      String part = s.substring(st, min(st + perLine, (int)s.length()));
      for (int k = 0; k < (int)part.length(); k++) if (part[k]==' ') part[k]='_';
      tft.setCursor(6, 64 + i * 52 + line * 16); tft.print(part);
    }
  }
  tft.setFont(&fonts::Font0);
  
  tft.fillRoundRect(82, 222, 76, 30, 6, TFT_RED); tft.setTextColor(TFT_WHITE, TFT_RED); tft.setCursor(98, 232); tft.print("DELETE");
  tft.fillRoundRect(162, 222, 76, 30, 6, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setCursor(178, 232); tft.print("LOAD");
  tft.fillRoundRect(2, 268, 236, 30, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(1); tft.setCursor(90, 278); tft.print("BACK");
}
void drawSlotDeleteScreen() {
  tft.fillRoundRect(10, 110, 220, 120, 8, TFT_WHITE);
  tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_WHITE); tft.setTextSize(1);
  tft.setCursor(20, 130); tft.print("DELETE SLOT ?");
  tft.setCursor(20, 150); tft.print("SLOT " + fmt3(slotDetailIdx) + " " + slotDetailTitle);
  tft.fillRoundRect(20, 180, 90, 30, 6, TFT_RED); tft.setTextColor(TFT_WHITE, TFT_RED); tft.setCursor(38, 188); tft.print("YES");
  tft.fillRoundRect(130, 180, 90, 30, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setCursor(148, 188); tft.print("NO");
}
void drawSlotListScreen() { tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); tft.print("LIST"); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(1); tft.setCursor(180, 8); int totalPages = (slotListCount + 9) / 10; if (totalPages < 1) totalPages = 1; tft.printf("%d/%d", slotListPage + 1, totalPages); tft.setFont(&fonts::Font0); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(2); if (slotListCount == 0) { tft.setCursor(6, 28); tft.print("NO FILE"); } else { for (int r = 0; r < 10; r++) { int idx = slotListPage * 10 + r; if (idx >= slotListCount) break; String fn = "slot" + fmt3(slotListIdx[idx]) + ".txt"; tft.setCursor(6, 28 + r * 22); tft.print(fn); } } tft.setFont(&fonts::Font0); uint16_t prevCol = (slotListPage == 0) ? TFT_DARKGREY : TFT_BLUE; tft.fillRoundRect(2, 268, 76, 30, 6, prevCol); tft.setTextColor(TFT_WHITE, prevCol); tft.setTextSize(1); tft.setCursor(14, 278); tft.print("PREV"); tft.fillRoundRect(82, 268, 76, 30, 6, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setTextSize(2); tft.setCursor(100, 274); tft.print("OK"); uint16_t nextCol = (slotListPage + 1 >= totalPages) ? TFT_DARKGREY : TFT_BLUE; tft.fillRoundRect(162, 268, 76, 30, 6, nextCol); tft.setTextColor(TFT_WHITE, nextCol); tft.setTextSize(1); tft.setCursor(174, 278); tft.print("NEXT"); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(2, 302); tft.print("TAP=DETAIL  OK=BACK"); }
void drawSlotConfirmDialog(int mode) { tft.fillRoundRect(10, 110, 220, 120, 8, TFT_WHITE); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_BLACK, TFT_WHITE); tft.setTextSize(1); tft.setCursor(20, 130); if (mode == 1) tft.print("SAVE SLOT ?"); else tft.print("LOAD SLOT ?"); tft.setCursor(20, 150); tft.print("SLOT " + fmt3(curSlot) + " " + slotTitleCur); tft.fillRoundRect(20, 180, 90, 30, 6, TFT_DARKGREEN); tft.setTextColor(TFT_WHITE, TFT_DARKGREEN); tft.setCursor(38, 188); tft.print("OK"); tft.fillRoundRect(130, 180, 90, 30, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setCursor(148, 188); tft.print("CANCEL"); }
String slotPath(int idx) { char b[48]; sprintf(b, "/0001_morsekeyer/slots/slot%03d.txt", idx); return String(b); }
bool sdReinit() { spiSD.end(); delay(5); spiSD.begin(18, 19, 23, 5); pinMode(5, OUTPUT); digitalWrite(5, HIGH); if (sdMounted) { sdOk = true; return true; } sdOk = SD.begin(5, spiSD, 1000000); sdMounted = sdOk; if (!sdOk) sdErr = 1; return sdOk; } bool sdForceRemount() { SD.end(); sdMounted = false; sdOk = false; return sdReinit(); }
void sdEnsureFolder() { if (!sdOk) { if (!sdReinit()) return; } if (!SD.exists("/0001_morsekeyer")) SD.mkdir("/0001_morsekeyer"); if (!SD.exists("/0001_morsekeyer/slots")) SD.mkdir("/0001_morsekeyer/slots"); }
/* V1.167: keep SD mounted. SD.end() frees FatFs buffers and SD.begin() can fail after BT/WiFi heap use. */ void sdRestoreTouch() { digitalWrite(5, HIGH); spiSD.end(); delay(5); tft.init(); tft.setBrightness(backlight); tft.setRotation(5); sdOk = false; }
String escStr(String s) { s.replace("\\", "\\\\"); s.replace("\n", "\\n"); return s; }
String unescStr(String s) { s.replace("\\n", "\n"); s.replace("\\\\", "\\"); return s; }
bool saveSlotSD(int idx) {
  sdErr = 0;
  if (!sdReinit()) { sdRestoreTouch(); return false; }
  sdEnsureFolder();
  SD.remove(slotPath(idx));
  File f = SD.open(slotPath(idx), FILE_WRITE);
  if (!f) { sdErr = 2; sdRestoreTouch(); return false; }
  f.println("# MorseKeyer V1.167 slot file");
  f.println("# This file can be edited by hand. Lines starting with # are comments.");
  f.println("# SLOT= slot number 0-999");
  f.print("SLOT="); f.println(idx);
  f.println("# TITLE= slot title");
  f.print("TITLE="); f.println(escStr(slotTitleCur));
  f.println("# M1= M2= M3= message text");
  f.print("M1="); f.println(escStr(msgs[0]));
  f.print("M2="); f.println(escStr(msgs[1]));
  f.print("M3="); f.println(escStr(msgs[2]));
  // V1.132: M4 not saved
  f.println("# CALL= callsign, used for <CALL>");
  f.print("CALL="); f.println(escStr(callsign));
  f.println("# WPM= speed 5-50");
  f.print("WPM="); f.println(wpm);
  f.println("# LOW= LOW button speed 5-50");
  f.print("LOW="); f.println(lowWpm);
  f.println("# MID= MID button speed 5-50");
  f.print("MID="); f.println(midWpm);
  f.println("# HIGH= HIGH button speed 5-50");
  f.print("HIGH="); f.println(highWpm);
  f.println("# VOL= volume 0-10, 0=mute");
  f.print("VOL="); f.println(volume);
  f.println("# SPK= speaker 0=OFF 1=ON");
  f.print("SPK="); f.println(spkOn ? 1 : 0);
  f.println("# TONE= tone 400-1000Hz step 50");
  f.print("TONE="); f.println(toneHz);
  f.println("# RPT= repeat interval 1-10 sec");
  f.print("RPT="); f.println(repeatSec);
  f.println("# DASH= dash ratio 2.5-5.0 step 0.1");
  f.print("DASH="); f.println(String(dashRatio, 1));
  f.println("# NATTO= natto 1.0-10.0 step 0.1");
  f.print("NATTO="); f.println(String(nattoFactor, 1));
  f.println("# ATSPEED= @ speed factor 0.1-3.0 step 0.1");
  f.print("ATSPEED="); f.println(String(atSpeed, 1));
  f.println("# REV= paddle reverse 0=normal 1=reverse");
  f.print("REV="); f.println(paddleRev ? 1 : 0);
  f.println("# STARTUP= startup morse 0=OFF 1=ON");
  f.print("STARTUP="); f.println(startupMorse ? 1 : 0);
  f.println("# JCC= used for <JCCG> <JCC>");
  f.print("JCC="); f.println(escStr(jccCode));
  f.println("# POTA= used for <POTA>");
  f.print("POTA="); f.println(escStr(potaCode));
  f.println("# BL= backlight 50-255 step 10");
  f.print("BL="); f.println(backlight);
  f.println("# YURAGI= yuragi 0=OFF 1=ON");
  f.print("YURAGI="); f.println(yuragiOn ? 1 : 0);
  f.println("# YPCT= yuragi percent 0-25% step 0.5");
  f.print("YPCT="); f.println(String(yuragiPct, 1));
  f.println("# YMEM= yuragi memory 0=OFF 1=ON");
  f.print("YMEM="); f.println(yuragiMemory ? 1 : 0);
  f.println("# YPAD= yuragi paddle 0=OFF 1=ON");
  f.print("YPAD="); f.println(yuragiPaddle ? 1 : 0);
  f.println("# YCLAMP= yuragi clamp 0.1-0.9 step 0.1, 0.5=0.5-1.5x");
  f.print("YCLAMP="); f.println(String(yuragiClamp, 1));
  f.println("# KEYMODE= key mode 0=PADDLE 1=STRAIGHT");
  f.print("KEYMODE="); f.println(keyMode);
  f.println("# BEEP= touch BEEP 0=OFF 1=ON");
  f.print("BEEP="); f.println(beepOn ? 1 : 0);
  f.println("# LATCH= latch ms 0 to +50 5step step 10");
  f.print("LATCH="); f.println(latchMs);
  f.println("# Guide: A-Z 0-9 and / ? = < > ( ) @ can be used");
  f.println("# Guide: Other chars . , - ; : ! ' # $ % & * + _ are saved but not sent as Morse");
  f.println("# _ = space in display");
  f.println("# @ = slow part, ex. 599@4713@");
  f.println("# ( ) = natto part, ex. (599)");
  f.println("# <CALL> <JCCG> <POTA> = replace, <VA> <BT> = prosign");
  f.close();
  sdRestoreTouch();
  prefs.putString("slotTitleCur", slotTitleCur);
  prefs.putInt("curSlot", curSlot);
  prefs.putFloat("atSpeed", atSpeed);
  prefs.putBool("beep", beepOn);
  prefs.putInt("latchMs", latchMs);
  return true;
}
bool loadSlotSD(int idx) { sdErr = 0; if (!sdReinit()) { sdRestoreTouch(); return false; } if (!SD.exists(slotPath(idx))) { sdErr = 3; sdRestoreTouch(); return false; } File f = SD.open(slotPath(idx), FILE_READ); if (!f) { sdErr = 2; sdRestoreTouch(); return false; } while (f.available()) { String line = f.readStringUntil('\n'); line.trim(); if (line.length() == 0 || line[0] == '#') continue; int eq = line.indexOf('='); if (eq < 0) continue; String k = line.substring(0, eq); String v = line.substring(eq + 1); if (k == "TITLE") slotTitleCur = unescStr(v); else if (k == "M1") msgs[0] = unescStr(v); else if (k == "M2") msgs[1] = unescStr(v); else if (k == "M3") msgs[2] = unescStr(v); else if (k == "M4") { /* V1.132 ignore M4 */ } else if (k == "CALL") callsign = unescStr(v); else if (k == "WPM") wpm = v.toInt(); else if (k == "LOW") lowWpm = v.toInt(); else if (k == "MID") midWpm = v.toInt(); else if (k == "HIGH") highWpm = v.toInt(); else if (k == "VOL") volume = v.toInt(); else if (k == "SPK") spkOn = (v.toInt() != 0); else if (k == "TONE") toneHz = v.toInt(); else if (k == "RPT") repeatSec = v.toInt(); else if (k == "DASH") dashRatio = v.toFloat(); else if (k == "NATTO") nattoFactor = v.toFloat(); else if (k == "ATSPEED") atSpeed = v.toFloat(); else if (k == "REV") paddleRev = (v.toInt() != 0); else if (k == "STARTUP") startupMorse = (v.toInt() != 0); else if (k == "JCC") jccCode = unescStr(v); else if (k == "POTA") potaCode = unescStr(v); else if (k == "BL") backlight = v.toInt(); else if (k == "YURAGI") yuragiOn = (v.toInt() != 0); else if (k == "YPCT") yuragiPct = v.toFloat(); else if (k == "YMEM") yuragiMemory = (v.toInt() != 0); else if (k == "YPAD") yuragiPaddle = (v.toInt() != 0); else if (k == "YCLAMP") yuragiClamp = v.toFloat(); else if (k == "KEYMODE") keyMode = v.toInt(); else if (k == "BEEP") beepOn = (v.toInt() != 0); else if (k == "LATCH") latchMs = v.toInt(); else { } } f.close(); if (dashRatio < 2.5) dashRatio = 2.5; if (dashRatio > 5.0) dashRatio = 5.0; if (atSpeed < 0.1) atSpeed = 0.1; if (atSpeed > 3.0) atSpeed = 3.0; if (backlight < 50) backlight = 50; if (backlight > 255) backlight = 255; tft.setBrightness(backlight); if (yuragiPct < 0) yuragiPct = 0; if (yuragiPct > 25) yuragiPct = 25; if (yuragiClamp < 0.1) yuragiClamp = 0.1; if (yuragiClamp > 0.9) yuragiClamp = 0.9; if (keyMode != 0 && keyMode != 1) keyMode = 0; if (latchMs < 0) latchMs = 0; if (latchMs > 50) latchMs = 50; latchMs = (latchMs / 5) * 5; for (int i = 0; i < 3; i++) prefs.putString(("m" + String(i)).c_str(), msgs[i]); prefs.putString("callsign", callsign); prefs.putInt("wpm", wpm); prefs.putInt("lowWpm", lowWpm); prefs.putInt("midWpm", midWpm); prefs.putInt("highWpm", highWpm); prefs.putBool("spkOn", spkOn); prefs.putInt("vol", volume); prefs.putInt("rptSec", repeatSec); prefs.putInt("toneHz", toneHz); prefs.putBool("paddleRev", paddleRev); prefs.putBool("startupMorse", startupMorse); prefs.putString("jcc", jccCode); prefs.putString("pota", potaCode); prefs.putFloat("natto", nattoFactor); prefs.putFloat("dash", dashRatio); prefs.putInt("backlight", backlight); prefs.putBool("yuragiOn", yuragiOn); prefs.putFloat("yuragiPct", yuragiPct); prefs.putBool("yuragiMem", yuragiMemory); prefs.putBool("yuragiPad", yuragiPaddle); prefs.putFloat("yuragiClamp", yuragiClamp); prefs.putInt("keyMode", keyMode); prefs.putFloat("atSpeed", atSpeed); prefs.putBool("beep", beepOn); prefs.putString("slotTitleCur", slotTitleCur); prefs.putInt("curSlot", curSlot); prefs.putInt("latchMs", latchMs); sdRestoreTouch(); return true; }
bool saveSlotMsgOnly(int idx, int msgIdx, String newMsg) {
  if (!sdReinit()) { sdRestoreTouch(); return false; }
  if (!SD.exists(slotPath(idx))) { sdRestoreTouch(); return false; }
  File f = SD.open(slotPath(idx), FILE_READ);
  if (!f) { sdRestoreTouch(); return false; }
  String out = "";
  String key = "M" + String(msgIdx + 1) + "=";
  bool found = false;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    String chk = line; chk.trim();
    if (chk.startsWith(key)) { out += key; out += escStr(newMsg); out += "\n"; found = true; }
    else { out += line; out += "\n"; }
  }
  f.close();
  if (!found) { out += key; out += escStr(newMsg); out += "\n"; }
  SD.remove(slotPath(idx));
  File w = SD.open(slotPath(idx), FILE_WRITE);
  if (!w) { sdRestoreTouch(); return false; }
  w.print(out);
  w.close();
  sdRestoreTouch();
  return true;
}
bool saveSlot(int idx) { return saveSlotSD(idx); }
bool loadSlot(int idx) { return loadSlotSD(idx); }
void drawEditTextOnly() { int W = tft.width(); tft.setFont(&fonts::Font0); tft.fillRoundRect(2, 24, W - 4, 70, 6, TFT_WHITE); tft.setTextSize(2); int perLine = 18; for (int i = 0; i <= (int)editMsg.length(); i++) { int line = i / perLine; int col = i % perLine; if (line >= 3) break; int x = 6 + col * 12; int y = 28 + line * 16; char c = (i < (int)editMsg.length()) ? editMsg[i] : ' '; if (i < (int)editMsg.length() && c == ' ') c = '_'; if (i == editPos) { tft.setTextColor(TFT_WHITE, TFT_BLACK); } else { tft.setTextColor(TFT_BLACK, TFT_WHITE); } tft.setCursor(x, y); tft.print(c); } }
void drawPickerCharOnly() { tft.setFont(&fonts::Font0); tft.fillRoundRect(60, 143, 120, 42, 6, TFT_WHITE); tft.setTextColor(TFT_BLACK, TFT_WHITE); tft.setTextSize(4); char dc = (pickerIdx == 0 ? '_' : CHAR_ORDER[pickerIdx]); tft.setCursor(108, 150); tft.print(dc); tft.setTextColor(TFT_BLACK, TFT_WHITE); tft.setTextSize(1); tft.setCursor(70, 148); tft.print("SEL"); }
void drawEditModeOnly() { int W = tft.width(); tft.setFont(&fonts::Font0); tft.fillRect(W / 2 - 10, 0, 36, 22, TFT_NAVY); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(W / 2 - 10, 3); tft.print(insertMode ? "INS" : "OVR"); }
void drawInsButtonOnly() { tft.setFont(&fonts::Font0); tft.fillRoundRect(2, 232, 116, 30, 6, TFT_DARKGREEN); tft.setTextColor(TFT_WHITE, TFT_DARKGREEN); tft.setTextSize(1); tft.setCursor(42, 242); tft.print(insertMode ? "INS" : "OVR"); }
void drawEditScreen() { tft.setFont(&fonts::Font0); int W = tft.width(); tft.fillScreen(TFT_BLACK); tft.fillRect(0, 0, W, 22, TFT_NAVY); tft.setTextColor(TFT_WHITE, TFT_NAVY); tft.setTextSize(2); tft.setCursor(4, 3); if (editTarget == 1) tft.print("EDIT CALL"); else if (editTarget == 2) tft.printf("EDIT TITLE %d", curSlot); else tft.printf("EDIT M%d", editIdx + 1); tft.setCursor(W / 2 - 10, 3); tft.print(insertMode ? "INS" : "OVR"); tft.fillRect(W - 52, 1, 50, 20, TFT_YELLOW); tft.setTextColor(TFT_BLACK, TFT_YELLOW); tft.setTextSize(2); tft.setCursor(W - 46, 4); tft.print("CAN"); tft.fillRoundRect(2, 24, W - 4, 70, 6, TFT_WHITE); tft.setTextSize(2); int perLine = 18; for (int i = 0; i <= (int)editMsg.length(); i++) { int line = i / perLine; int col = i % perLine; if (line >= 3) break; int x = 6 + col * 12; int y = 28 + line * 16; char c = (i < (int)editMsg.length()) ? editMsg[i] : ' '; if (i < (int)editMsg.length() && c == ' ') c = '_'; if (i == editPos) { tft.setTextColor(TFT_WHITE, TFT_BLACK); } else { tft.setTextColor(TFT_BLACK, TFT_WHITE); } tft.setCursor(x, y); tft.print(c); } tft.fillRoundRect(60, 100, 120, 38, 6, TFT_DARKGREY); tft.fillTriangle(120, 107, 100, 132, 140, 132, TFT_WHITE); tft.fillRoundRect(2, 143, 56, 42, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(22, 155); tft.print("<"); tft.fillRoundRect(60, 143, 120, 42, 6, TFT_WHITE); tft.setTextColor(TFT_BLACK, TFT_WHITE); tft.setTextSize(4); char dc = (pickerIdx == 0 ? '_' : CHAR_ORDER[pickerIdx]); tft.setCursor(108, 150); tft.print(dc); tft.setTextColor(TFT_BLACK, TFT_WHITE); tft.setTextSize(1); tft.setCursor(70, 148); tft.print("SEL"); tft.fillRoundRect(182, 143, 56, 42, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setTextSize(2); tft.setCursor(202, 155); tft.print(">"); tft.fillRoundRect(60, 190, 120, 38, 6, TFT_DARKGREY); tft.fillTriangle(120, 221, 100, 196, 140, 196, TFT_WHITE); tft.fillRoundRect(2, 232, 116, 30, 6, TFT_DARKGREEN); tft.setTextColor(TFT_WHITE, TFT_DARKGREEN); tft.setTextSize(1); tft.setCursor(42, 242); tft.print(insertMode ? "INS" : "OVR"); tft.fillRoundRect(122, 232, 116, 30, 6, TFT_DARKGREY); tft.setTextColor(TFT_WHITE, TFT_DARKGREY); tft.setCursor(168, 242); tft.print("DEL"); tft.fillRoundRect(2, 268, 76, 30, 6, TFT_DARKGREEN); tft.setTextColor(TFT_WHITE, TFT_DARKGREEN); tft.setTextSize(2); tft.setCursor(14, 274); tft.print("ADD"); tft.fillRoundRect(82, 268, 76, 30, 6, TFT_BLUE); tft.setTextColor(TFT_WHITE, TFT_BLUE); tft.setCursor(100, 274); tft.print("OK"); tft.fillRoundRect(162, 268, 76, 30, 6, TFT_RED); tft.setTextColor(TFT_WHITE, TFT_RED); tft.setTextSize(2); tft.setCursor(170, 274); tft.print("A_CLR"); tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1); tft.setCursor(2, 302); if (editTarget == 2) tft.print("TITLE MAX10  OK=SAVE"); else if (editTarget == 1) tft.print("CALLSIGN  OK=SAVE"); else tft.print("A_CLR=THIS M ALL CLR  OK=SAVE");  if (inputMode == 1) drawQwertyOverlay(); }
void enterEdit(int idx) { editing = true; editTarget = 0; editIdx = idx; editMsg = msgs[idx]; editPos = 0; if (editMsg.length() > 0) pickerIdx = charToIdx(editMsg[0]); else pickerIdx = 0; insertMode = true; drawEditScreen(); }
void enterEditCallsign() { stopTuningTone(); editing = true; editTarget = 1; editMsg = callsign; editPos = 0; if (editMsg.length() > 0) pickerIdx = charToIdx(editMsg[0]); else pickerIdx = 0; insertMode = true; drawEditScreen(); }
void enterEditSlotTitle() { stopTuningTone(); editing = true; editTarget = 2; editMsg = slotTitleCur; editPos = 0; if (editMsg.length() > 0) pickerIdx = charToIdx(editMsg[0]); else pickerIdx = 0; insertMode = true; drawEditScreen(); }
void handleSettingsTouch(uint16_t tx, uint16_t ty) {
  if (settingsPage == 9 && !showingSlotList && !showingSlotDetail && !showingSlotConfirm && !showingSlotDelete) {
    if (ty >= 26 && ty <= 52 && tx >= 160 && tx <= 230) { btOn = !btOn; prefs.putBool("btOn", btOn); if (btOn) btKbStart(); else btKbStop(); drawSettingsScreen(); playBeep(); return; }
  }
  if (settingsPage == 8 && !showingSlotList && !showingSlotDetail && !showingSlotConfirm && !showingSlotDelete) {
    if ((ty >= 38 && ty <= 68 && tx >= 70 && tx <= 230) || (ty >= 86 && ty <= 236 && tx >= 6 && tx <= 234)) { colorThemeIdx = (colorThemeIdx + 1) % 6; prefs.putInt("colorTheme", colorThemeIdx); applyColorTheme(); drawSettingsScreen(); playBeep(); return; }
  } if (settingsPage == 5 && ty >= 210 && ty <= 258) { if (tx >= 6 && tx <= 116) inputMode = 0; else if (tx >= 124 && tx <= 234) inputMode = 1; else return; prefs.putInt("inputMode", inputMode); drawSettingsScreen(); playBeep(); return; }
  if (settingsPage == 7 && !showingSlotList && !showingSlotDetail && !showingSlotConfirm && !showingSlotDelete) {
    if (ty >= 26 && ty <= 52 && tx >= 160 && tx <= 230) { wifiOn = !wifiOn; prefs.putBool("wifiOn", wifiOn); if (wifiOn) wifiStart(); else wifiStop(); drawSettingsScreen(); playBeep(); return; }
  }
  if (settingsPage == 6) {
    if (ty >= 38 && ty <= 64 && tx >= 160 && tx <= 230) { idleSaveOn = !idleSaveOn; prefs.putBool("idleSave", idleSaveOn); psResetIdle(); drawSettingsScreen(); playBeep(); return; }
    if (ty >= 98 && ty <= 126 && tx >= 6 && tx <= 36) { if (idleSaveSec > 10) { idleSaveSec -= 10; prefs.putInt("idleSec", idleSaveSec); drawSettingsScreen(); } playBeep(); return; }
    if (ty >= 98 && ty <= 126 && tx >= 204 && tx <= 234) { if (idleSaveSec < 180) { idleSaveSec += 10; prefs.putInt("idleSec", idleSaveSec); drawSettingsScreen(); } playBeep(); return; }
    if (ty >= 144 && ty <= 170 && tx >= 160 && tx <= 230) { memoryDimOn = !memoryDimOn; prefs.putBool("memDim", memoryDimOn); drawSettingsScreen(); playBeep(); return; }
  } if (showingSlotDelete) { if (ty >= 180 && ty <= 210) { if (tx >= 20 && tx <= 110) { bool ok = deleteSlotSD(slotDetailIdx); showingSlotDelete = false; showingSlotDetail = false; if (scanSlotList()) { slotListPage = 0; showingSlotList = true; drawSlotListScreen(); } else { drawSettingsScreen(); } tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_YELLOW, TFT_BLACK); tft.setCursor(2, 282); tft.print(ok ? "DELETE DONE" : "DELETE NG"); playBeep(); return; } if (tx >= 130 && tx <= 220) { showingSlotDelete = false; drawSlotDetailScreen(); playBeep(); return; } } return; } if (showingSlotDetail) {
  // V1.132 DETAIL row tap M1/M2/M3
  if (ty < 220) { int rIdx = -1; if (ty >= 40 && ty < 110) rIdx = 0; else if (ty >= 110 && ty < 165) rIdx = 1; else if (ty >= 165 && ty < 220) rIdx = 2; if (rIdx >= 0) { curSlot = slotDetailIdx; msgs[0] = slotDetailMsgs[0]; msgs[1] = slotDetailMsgs[1]; msgs[2] = slotDetailMsgs[2]; editing = true; editTarget = 0; editIdx = rIdx; editFromDetail = true; editMsg = msgs[rIdx]; editPos = 0; if (editMsg.length() > 0) pickerIdx = charToIdx(editMsg[0]); else pickerIdx = 0; insertMode = true; drawEditScreen(); playBeep(); return; } }
 if (ty >= 222 && ty <= 252) { if (tx >= 82 && tx <= 158) { showingSlotDelete = true; drawSlotDeleteScreen(); playBeep(); return; } if (tx >= 162 && tx <= 238) { curSlot = slotDetailIdx; bool ok = loadSlot(curSlot); showingSlotDetail = false; drawSettingsScreen(); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_YELLOW, TFT_BLACK); tft.setCursor(2, 282); tft.print(ok ? "LOAD DONE" : "LOAD NG"); playBeep(); return; } } if (ty >= 268 && ty <= 298) { showingSlotDetail = false; if (scanSlotList()) { showingSlotList = true; drawSlotListScreen(); } else { drawSettingsScreen(); } playBeep(); return; } return; } if (showingSlotList) { if (ty >= 268 && ty <= 298) { if (tx >= 2 && tx <= 78) { if (slotListPage > 0) { slotListPage--; drawSlotListScreen(); } playBeep(); } else if (tx >= 82 && tx <= 158) { showingSlotList = false; drawSettingsScreen(); playBeep(); } else if (tx >= 162 && tx <= 238) { int totalPages = (slotListCount + 9) / 10; if (totalPages < 1) totalPages = 1; if (slotListPage + 1 < totalPages) { slotListPage++; drawSlotListScreen(); } playBeep(); } } else if (ty >= 28 && ty < 248) { int r = (ty - 28) / 22; int idx = slotListPage * 10 + r; if (idx < slotListCount) { slotDetailIdx = slotListIdx[idx]; slotDetailMsgs[0]=""; slotDetailMsgs[1]=""; slotDetailMsgs[2]=""; slotDetailTitle = slotTitleOf(slotDetailIdx); slotDetailHasFile = true; showingSlotList = false; showingSlotDetail = true; drawSlotDetailScreen(); playBeep(); } } return; } if (showingSlotConfirm) { if (ty >= 180 && ty <= 210) { if (tx >= 20 && tx <= 110) { int mode = slotConfirmMode; showingSlotConfirm = false; slotConfirmMode = 0; if (mode == 1) { bool ok = saveSlot(curSlot); drawSettingsScreen(); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_YELLOW, TFT_BLACK); tft.setCursor(2, 282); if (ok) tft.print("SAVE DONE"); else if (sdErr == 1) tft.print("SAVE NG SD BEGIN NG"); else if (sdErr == 2) tft.print("SAVE NG SD OPEN NG"); else tft.print("SAVE NG CHECK SD"); } else if (mode == 2) { bool ok = loadSlot(curSlot); drawSettingsScreen(); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_YELLOW, TFT_BLACK); tft.setCursor(2, 282); if (ok) tft.print("LOAD DONE"); else if (sdErr == 1) tft.print("LOAD NG SD BEGIN NG"); else if (sdErr == 3) tft.print("NO FILE"); else tft.print("LOAD NG CHECK SD"); } playBeep(); return; } if (tx >= 130 && tx <= 220) { showingSlotConfirm = false; slotConfirmMode = 0; drawSettingsScreen(); playBeep(); return; } } return; } if (ty < 22 && tx >= 80 && tx < 188) { settingsPage = (settingsPage + 1) % 10; drawSettingsScreen(); playBeep(); return; } if (ty < 22 && tx >= 188) { if (tuningOn) { tuningOn = false; stopTuningTone(); keyOff(); } prefs.putFloat("atSpeed", atSpeed); prefs.putBool("beep", beepOn); prefs.putString("slotTitleCur", slotTitleCur); prefs.putInt("curSlot", curSlot); prefs.putInt("latchMs", latchMs); showingSettings = false; drawScreen(); playBeep(); return; } if (settingsPage == 0) { if (ty >= 44 && ty <= 70 && tx >= 98 && tx <= 236) { enterEditSlotTitle(); playBeep(); return; } if (ty >= 88 && ty <= 114 && tx >= 2 && tx <= 38) { curSlot = (curSlot + 1000 - 100) % 1000; drawSettingsScreen(); playBeep(); return; } if (ty >= 88 && ty <= 114 && tx >= 42 && tx <= 78) { curSlot = (curSlot + 1000 - 10) % 1000; drawSettingsScreen(); playBeep(); return; } if (ty >= 88 && ty <= 114 && tx >= 82 && tx <= 118) { curSlot = (curSlot + 1000 - 1) % 1000; drawSettingsScreen(); playBeep(); return; } if (ty >= 88 && ty <= 114 && tx >= 122 && tx <= 158) { curSlot = (curSlot + 1) % 1000; drawSettingsScreen(); playBeep(); return; } if (ty >= 88 && ty <= 114 && tx >= 162 && tx <= 198) { curSlot = (curSlot + 10) % 1000; drawSettingsScreen(); playBeep(); return; } if (ty >= 88 && ty <= 114 && tx >= 202 && tx <= 238) { curSlot = (curSlot + 100) % 1000; drawSettingsScreen(); playBeep(); return; } if (ty >= 128 && ty <= 154 && tx >= 2 && tx <= 118) { showingSlotConfirm = true; slotConfirmMode = 1; drawSlotConfirmDialog(1); playBeep(); return; } if (ty >= 128 && ty <= 154 && tx >= 122 && tx <= 238) { showingSlotConfirm = true; slotConfirmMode = 2; drawSlotConfirmDialog(2); playBeep(); return; } if (ty >= 160 && ty <= 186 && tx >= 2 && tx <= 238) { if (scanSlotList()) { slotListPage = 0; showingSlotList = true; drawSlotListScreen(); } else { drawSettingsScreen(); tft.setFont(&fonts::lgfxJapanGothicP_16); tft.setTextColor(TFT_YELLOW, TFT_BLACK); tft.setCursor(2, 282); tft.print("LIST NG" + String(sdErr) + " F" + String(ESP.getFreeHeap()) + " M" + String(ESP.getMaxAllocHeap())); } playBeep(); return; } if (ty >= 198 && ty <= 224 && tx >= 160 && tx <= 230) { beepOn = !beepOn; prefs.putBool("beep", beepOn); drawSettingsScreen(); return; } if (ty >= 240 && ty <= 270 && tx >= 2 && tx <= 238) { tuningOn = !tuningOn; if (!tuningOn) { stopTuningTone(); keyOff(); } else { tuningToneOn = false; keyOff(); } drawSettingsScreen(); playBeep(); return; } } else if (settingsPage == 1) { if (ty >= 26 && ty <= 52 && tx >= 60 && tx <= 90) { if (lowWpm > 5) { lowWpm--; prefs.putInt("lowWpm", lowWpm); drawSettingsScreen(); } playBeep(); return; } if (ty >= 26 && ty <= 52 && tx >= 170 && tx <= 200) { if (lowWpm < 50) { lowWpm++; prefs.putInt("lowWpm", lowWpm); drawSettingsScreen(); } playBeep(); return; } if (ty >= 56 && ty <= 82 && tx >= 60 && tx <= 90) { if (midWpm > 5) { midWpm--; prefs.putInt("midWpm", midWpm); drawSettingsScreen(); } playBeep(); return; } if (ty >= 56 && ty <= 82 && tx >= 170 && tx <= 200) { if (midWpm < 50) { midWpm++; prefs.putInt("midWpm", midWpm); drawSettingsScreen(); } playBeep(); return; } if (ty >= 86 && ty <= 112 && tx >= 60 && tx <= 90) { if (highWpm > 5) { highWpm--; prefs.putInt("highWpm", highWpm); drawSettingsScreen(); } playBeep(); return; } if (ty >= 86 && ty <= 112 && tx >= 170 && tx <= 200) { if (highWpm < 50) { highWpm++; prefs.putInt("highWpm", highWpm); drawSettingsScreen(); } playBeep(); return; } if (ty >= 116 && ty <= 142 && tx >= 60 && tx <= 90) { if (repeatSec > 1) { repeatSec--; prefs.putInt("rptSec", repeatSec); drawSettingsScreen(); } playBeep(); return; } if (ty >= 116 && ty <= 142 && tx >= 170 && tx <= 200) { if (repeatSec < 10) { repeatSec++; prefs.putInt("rptSec", repeatSec); drawSettingsScreen(); } playBeep(); return; } if (ty >= 198 && ty <= 224 && tx >= 6 && tx <= 36) { if (toneHz > 400) { toneHz -= 50; prefs.putInt("toneHz", toneHz); drawSettingsScreen(); } playBeep(); return; } if (ty >= 198 && ty <= 224 && tx >= 204 && tx <= 234) { if (toneHz < 1000) { toneHz += 50; prefs.putInt("toneHz", toneHz); drawSettingsScreen(); } playBeep(); return; } if (ty >= 248 && ty <= 274 && tx >= 6 && tx <= 36) { if (spkOn && volume > 0) { volume--; prefs.putInt("vol", volume); drawSettingsScreen(); } playBeep(); return; } if (ty >= 248 && ty <= 274 && tx >= 204 && tx <= 234) { if (spkOn && volume < 10) { volume++; prefs.putInt("vol", volume); drawSettingsScreen(); } playBeep(); return; } if (ty >= 280 && ty <= 306 && tx >= 160 && tx <= 230) { spkOn = !spkOn; prefs.putBool("spkOn", spkOn); drawSettingsScreen(); playBeep(); return; } } else if (settingsPage == 2) { if (ty >= 44 && ty <= 70 && tx >= 160 && tx <= 230) { enterEditCallsign(); playBeep(); return; } if (ty >= 76 && ty <= 102 && tx >= 160 && tx <= 230) { startupMorse = !startupMorse; prefs.putBool("startupMorse", startupMorse); drawSettingsScreen(); playBeep(); return; } if (ty >= 106 && ty <= 132 && tx >= 160 && tx <= 230) { paddleRev = !paddleRev; prefs.putBool("paddleRev", paddleRev); drawSettingsScreen(); playBeep(); return; } if (ty >= 158 && ty <= 184 && tx >= 6 && tx <= 36) { if (dashRatio > 2.5) { dashRatio = (float)((int)(dashRatio * 10 + 0.5) - 1) / 10.0f; if (dashRatio < 2.5) dashRatio = 2.5; prefs.putFloat("dash", dashRatio); drawSettingsScreen(); } playBeep(); return; } if (ty >= 158 && ty <= 184 && tx >= 204 && tx <= 234) { if (dashRatio < 5.0) { dashRatio = (float)((int)(dashRatio * 10 + 0.5) + 1) / 10.0f; if (dashRatio > 5.0) dashRatio = 5.0; prefs.putFloat("dash", dashRatio); drawSettingsScreen(); } playBeep(); return; } if (ty >= 188 && ty <= 202 && tx >= 6 && tx <= 234) { int v10 = (tx - 6) * 25 / 228 + 25; if (v10 < 25) v10 = 25; if (v10 > 50) v10 = 50; dashRatio = v10 / 10.0f; prefs.putFloat("dash", dashRatio); drawSettingsScreen(); playBeep(); return; } if (ty >= 216 && ty <= 242 && tx >= 140 && tx <= 170) { if (nattoFactor > 1.0) { nattoFactor = (float)((int)(nattoFactor * 10 + 0.5) - 1) / 10.0f; if (nattoFactor < 1.0) nattoFactor = 1.0; prefs.putFloat("natto", nattoFactor); drawSettingsScreen(); } playBeep(); return; } if (ty >= 216 && ty <= 242 && tx >= 204 && tx <= 234) { if (nattoFactor < 10.0) { nattoFactor = (float)((int)(nattoFactor * 10 + 0.5) + 1) / 10.0f; if (nattoFactor > 10.0) nattoFactor = 10.0; prefs.putFloat("natto", nattoFactor); drawSettingsScreen(); } playBeep(); return; } if (ty >= 246 && ty <= 272 && tx >= 140 && tx <= 170) { if (atSpeed > 0.1) { atSpeed = (float)((int)(atSpeed * 10 + 0.5) - 1) / 10.0f; if (atSpeed < 0.1) atSpeed = 0.1; prefs.putFloat("atSpeed", atSpeed); drawSettingsScreen(); } playBeep(); return; } if (ty >= 246 && ty <= 272 && tx >= 204 && tx <= 234) { if (atSpeed < 3.0) { atSpeed = (float)((int)(atSpeed * 10 + 0.5) + 1) / 10.0f; if (atSpeed > 3.0) atSpeed = 3.0; prefs.putFloat("atSpeed", atSpeed); drawSettingsScreen(); } playBeep(); return; } } else if (settingsPage == 3) { if (ty >= 48 && ty <= 76 && tx >= 6 && tx <= 36) { if (backlight > 50) { if (backlight == 255) backlight = 250; else { backlight -= 5; if (backlight < 50) backlight = 50; } prefs.putInt("backlight", backlight); tft.setBrightness(backlight); drawSettingsScreen(); } playBeep(); return; } if (ty >= 48 && ty <= 76 && tx >= 204 && tx <= 234) { if (backlight < 255) { if (backlight == 250) backlight = 255; else { backlight += 5; if (backlight > 255) backlight = 255; } prefs.putInt("backlight", backlight); tft.setBrightness(backlight); drawSettingsScreen(); } playBeep(); return; } if (ty >= 198 && ty <= 224 && tx >= 6 && tx <= 36) { if (latchMs > 0) { latchMs -= 5; if (latchMs < 0) latchMs = 0; prefs.putInt("latchMs", latchMs); drawSettingsScreen(); } playBeep(); return; } if (ty >= 198 && ty <= 224 && tx >= 204 && tx <= 234) { if (latchMs < 50) { latchMs += 5; if (latchMs > 50) latchMs = 50; prefs.putInt("latchMs", latchMs); drawSettingsScreen(); } playBeep(); return; } } else if (settingsPage == 4) { if (ty >= 26 && ty <= 52 && tx >= 160 && tx <= 230) { yuragiOn = !yuragiOn; prefs.putBool("yuragiOn", yuragiOn); drawSettingsScreen(); playBeep(); return; } if (ty >= 78 && ty <= 104 && tx >= 6 && tx <= 36) { if (yuragiPct > 0) { yuragiPct = (float)((int)(yuragiPct * 10 + 0.5) - 5) / 10.0f; if (yuragiPct < 0) yuragiPct = 0; prefs.putFloat("yuragiPct", yuragiPct); drawSettingsScreen(); } playBeep(); return; } if (ty >= 78 && ty <= 104 && tx >= 204 && tx <= 234) { if (yuragiPct < 25) { yuragiPct = (float)((int)(yuragiPct * 10 + 0.5) + 5) / 10.0f; if (yuragiPct > 25) yuragiPct = 25; prefs.putFloat("yuragiPct", yuragiPct); drawSettingsScreen(); } playBeep(); return; } if (ty >= 110 && ty <= 124 && tx >= 6 && tx <= 234) { int steps = (tx - 6) * 50 / 228; if (steps < 0) steps = 0; if (steps > 50) steps = 50; yuragiPct = steps * 0.5f; prefs.putFloat("yuragiPct", yuragiPct); drawSettingsScreen(); playBeep(); return; } if (ty >= 128 && ty <= 154 && tx >= 160 && tx <= 230) { yuragiMemory = !yuragiMemory; prefs.putBool("yuragiMem", yuragiMemory); drawSettingsScreen(); playBeep(); return; } if (ty >= 158 && ty <= 184 && tx >= 160 && tx <= 230) { yuragiPaddle = !yuragiPaddle; prefs.putBool("yuragiPad", yuragiPaddle); drawSettingsScreen(); playBeep(); return; } if (ty >= 210 && ty <= 236 && tx >= 6 && tx <= 36) { if (yuragiClamp > 0.1) { yuragiClamp = (float)((int)(yuragiClamp * 10 + 0.5) - 1) / 10.0f; if (yuragiClamp < 0.1) yuragiClamp = 0.1; prefs.putFloat("yuragiClamp", yuragiClamp); drawSettingsScreen(); } playBeep(); return; } if (ty >= 210 && ty <= 236 && tx >= 204 && tx <= 234) { if (yuragiClamp < 0.9) { yuragiClamp = (float)((int)(yuragiClamp * 10 + 0.5) + 1) / 10.0f; if (yuragiClamp > 0.9) yuragiClamp = 0.9; prefs.putFloat("yuragiClamp", yuragiClamp); drawSettingsScreen(); } playBeep(); return; } } else if (settingsPage == 5) { if (ty >= 60 && ty <= 180 && tx >= 6 && tx <= 116) { keyMode = 0; prefs.putInt("keyMode", keyMode); if (straightWasOn) { keyOff(); straightWasOn = false; } paddleState = P_IDLE; drawSettingsScreen(); playBeep(); return; } if (ty >= 60 && ty <= 180 && tx >= 124 && tx <= 234) { keyMode = 1; prefs.putInt("keyMode", keyMode); if (straightWasOn) { keyOff(); straightWasOn = false; } paddleState = P_IDLE; drawSettingsScreen(); playBeep(); return; } } }
void handleEditTouch(uint16_t tx, uint16_t ty) { if (inputMode == 1) { if (ty < 22 && tx >= 100 && tx < 155) { insertMode = !insertMode; drawEditModeOnly(); playBeep(); return; } if (ty >= 24 && ty < 94) { int col = ((int)tx - 6) / 12; if (col < 0) col = 0; if (col > 17) col = 17; int line = ((int)ty - 28) / 16; if (line < 0) line = 0; if (line > 2) line = 2; int pos = line * 18 + col; if (pos > (int)editMsg.length()) pos = editMsg.length(); editPos = pos; if (editPos < (int)editMsg.length()) pickerIdx = charToIdx(editMsg[editPos]); drawEditTextOnly(); playBeep(); return; } if (ty >= 100 && ty < 260) { int row = ((int)ty - 100) / 32; if (row > 4) row = 4; int col = (int)tx / 24; if (col > 9) col = 9; if (row == 4 && tx >= 177) { if (tx < 209) { if (editPos > 0) editPos--; } else { if (editPos < (int)editMsg.length()) editPos++; } if (editPos < (int)editMsg.length()) pickerIdx = charToIdx(editMsg[editPos]); drawEditTextOnly(); playBeep(); return; } char c; if (row < 4) { const char* rows[4] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL/", "ZXCVBNM?=@ "}; c = rows[row][col]; } else if (col < 4) { c = "<>()"[col]; } else { c = ' '; } if (editTarget == 2 && editMsg.length() >= 10) { playBeep(); return; } if (insertMode) { editMsg = editMsg.substring(0, editPos) + String(c) + editMsg.substring(editPos); editPos++; } else { if (editPos < (int)editMsg.length()) { editMsg.setCharAt(editPos, c); editPos++; } else { editMsg += String(c); editPos++; } } drawEditTextOnly(); playBeep(); return; } if (ty >= 268 && ty <= 298 && tx >= 2 && tx <= 78) { if (editMsg.length() > 0) { if (editPos < (int)editMsg.length()) { editMsg.remove(editPos, 1); } else { editMsg.remove(editPos - 1, 1); editPos--; if (editPos < 0) editPos = 0; } } drawEditTextOnly(); playBeep(); return; } } if (ty < 22 && tx >= 188) { if (editing && editTarget == 1) { editing = false; showingSettings = true; drawSettingsScreen(); playBeep(); return; } if (editing && editTarget == 2) { editing = false; showingSettings = true; drawSettingsScreen(); playBeep(); return; } editing = false; if (editFromDetail) { editFromDetail = false; showingSlotDetail = false; showingSlotList = true; drawSlotListScreen(); } else { showingSettings = false; drawScreen(); } playBeep(); return; } if (tx >= 60 && tx <= 180 && ty >= 100 && ty <= 138) { pickerIdx = (pickerIdx + 1) % 45; drawPickerCharOnly(); playBeep(); return; } if (tx >= 60 && tx <= 180 && ty >= 190 && ty <= 228) { pickerIdx = (pickerIdx + 44) % 45; drawPickerCharOnly(); playBeep(); return; } if (tx >= 2 && tx <= 58 && ty >= 143 && ty <= 185) { if (editPos > 0) editPos--; if (editPos < (int)editMsg.length()) pickerIdx = charToIdx(editMsg[editPos]); drawEditTextOnly(); drawPickerCharOnly(); playBeep(); return; } if (tx >= 182 && tx <= 238 && ty >= 143 && ty <= 185) { if (editPos < (int)editMsg.length()) { editPos++; if (editPos < (int)editMsg.length()) pickerIdx = charToIdx(editMsg[editPos]); } else { editMsg += " "; editPos++; pickerIdx = 0; } drawEditTextOnly(); drawPickerCharOnly(); playBeep(); return; } if (ty >= 232 && ty <= 262 && tx >= 2 && tx <= 118) { insertMode = !insertMode; drawEditModeOnly(); drawInsButtonOnly(); playBeep(); return; } if (ty >= 232 && ty <= 262 && tx >= 122 && tx <= 238) { if (editMsg.length() > 0) { if (editPos < (int)editMsg.length()) { editMsg.remove(editPos, 1); } else { editMsg.remove(editPos - 1, 1); editPos--; if (editPos < 0) editPos = 0; } } drawEditTextOnly(); playBeep(); return; } if (ty >= 268 && ty <= 298 && tx >= 2 && tx <= 78) { char c = (pickerIdx == 0 ? ' ' : CHAR_ORDER[pickerIdx]); if (editTarget == 2 && editMsg.length() >= 10) { playBeep(); return; } if (insertMode) { editMsg = editMsg.substring(0, editPos) + String(c) + editMsg.substring(editPos); editPos++; } else { if (editPos < (int)editMsg.length()) { editMsg.setCharAt(editPos, c); editPos++; } else { editMsg += String(c); editPos++; } } drawEditTextOnly(); playBeep(); return; } if (ty >= 268 && ty <= 298 && tx >= 82 && tx <= 158) { String toSave = editMsg; while (toSave.length() > 0 && toSave[toSave.length() - 1] == ' ') { toSave.remove(toSave.length() - 1); } if (editTarget == 1) { callsign = toSave; prefs.putString("callsign", callsign); editing = false; showingSettings = true; drawSettingsScreen(); playBeep(); return; } else if (editTarget == 2) { if (toSave.length() > 10) toSave = toSave.substring(0, 10); slotTitleCur = toSave; prefs.putString("slotTitleCur", slotTitleCur); editing = false; showingSettings = true; drawSettingsScreen(); playBeep(); return; } else { msgs[editIdx] = toSave; prefs.putString(("m" + String(editIdx)).c_str(), toSave); editing = false; if (editFromDetail) { saveSlotMsgOnly(curSlot, editIdx, toSave); editFromDetail = false; showingSlotDetail = false; showingSlotList = true; drawSlotListScreen(); } else { showingSettings = false; drawScreen(); } playBeep(); return; } } if (ty >= 268 && ty <= 298 && tx >= 162 && tx <= 238) { editMsg = ""; editPos = 0; pickerIdx = 0; drawEditTextOnly(); if (inputMode != 1) drawPickerCharOnly(); playBeep(); return; } }
void setBootToBootloader() { const esp_partition_t* f = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL); if (f) { esp_ota_set_boot_partition(f); } }
void showOpening() {
  int W = tft.width();
  int H = tft.height();
  tft.fillScreen(TFT_BLACK);
  playingIdx = -1;
  keyOutputOff = true;
  inNatto = false;
  halfSpeed = false;
  String full = "DE " + callsign;
  String shown = "";
  int ts = (full.length() <= 8) ? 3 : 2;
  for (unsigned int i = 0; i < full.length(); i++) {
    shown += full[i];
    tft.fillScreen(TFT_BLACK);
    tft.setFont(&fonts::Font0);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextSize(ts);
    int tw = tft.textWidth(shown);
    tft.setCursor((W - tw) / 2, H / 2 - 20);
    tft.print(shown);
    String one = String(full[i]);
    sendText(one);
  }
  keyOff();
  tft.setFont(&fonts::Font0);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setTextSize(2);
  String ver = "MORSE KEYER V1.167";
  int tw2 = tft.textWidth(ver);
  tft.setCursor((W - tw2) / 2, H / 2 + 30);
  tft.print(ver);
  delay(2500);
  keyOutputOff = false;
  keyOff();
  halfSpeed = false;
}
void setup() { Serial.begin(115200); pinMode(PIN_DOT, INPUT); pinMode(PIN_DASH, INPUT_PULLUP); digitalWrite(PIN_KEY, HIGH); pinMode(PIN_KEY, OUTPUT); digitalWrite(PIN_KEY, HIGH); ledcAttach(PIN_TONE, 700, 8); ledcWriteTone(PIN_TONE, 0); toneIsOn = false; lastToneHz = -1; prefs.begin("keyer", false); idleSaveOn = prefs.getBool("idleSave", false); idleSaveSec = prefs.getInt("idleSec", 60); if (idleSaveSec < 10) idleSaveSec = 10; if (idleSaveSec > 180) idleSaveSec = 180; idleSaveSec = ((idleSaveSec + 5) / 10) * 10; if (idleSaveSec < 10) idleSaveSec = 10; if (idleSaveSec > 180) idleSaveSec = 180; memoryDimOn = prefs.getBool("memDim", false); lowWpm = prefs.getInt("lowWpm", 12); midWpm = prefs.getInt("midWpm", 20); highWpm = prefs.getInt("highWpm", 28); wpm = prefs.getInt("wpm", midWpm); spkOn = prefs.getBool("spkOn", true); volume = prefs.getInt("vol", 7); repeatSec = prefs.getInt("rptSec", 3); callsign = prefs.getString("callsign", "JS6UWQ"); startupMorse = prefs.getBool("startupMorse", true); toneHz = prefs.getInt("toneHz", 700); paddleRev = prefs.getBool("paddleRev", false); jccCode = prefs.getString("jcc", "JCC4713"); potaCode = prefs.getString("pota", "JP1234"); nattoFactor = prefs.getFloat("natto", 1.0); dashRatio = prefs.getFloat("dash", 3.0); if (dashRatio < 2.5) dashRatio = 2.5; if (dashRatio > 5.0) dashRatio = 5.0; backlight = prefs.getInt("backlight", 50); if (backlight < 50) backlight = 50; if (backlight > 255) backlight = 255; if (backlight != 255) { backlight = ((backlight + 5) / 5) * 5; if (backlight < 50) backlight = 50; if (backlight > 250) backlight = 250; } yuragiOn = prefs.getBool("yuragiOn", false); yuragiPct = prefs.getFloat("yuragiPct", 10.0); if (yuragiPct < 0) yuragiPct = 0; if (yuragiPct > 25) yuragiPct = 25; yuragiMemory = prefs.getBool("yuragiMem", true); yuragiPaddle = prefs.getBool("yuragiPad", false); yuragiClamp = prefs.getFloat("yuragiClamp", 0.5); if (yuragiClamp < 0.1) yuragiClamp = 0.1; if (yuragiClamp > 0.9) yuragiClamp = 0.9; keyMode = prefs.getInt("keyMode", 0); inputMode = prefs.getInt("inputMode", 0); if (inputMode != 0 && inputMode != 1) inputMode = 0; if (keyMode != 0 && keyMode != 1) keyMode = 0; atSpeed = prefs.getFloat("atSpeed", 2.0); if (atSpeed < 0.1) atSpeed = 0.1; if (atSpeed > 3.0) atSpeed = 3.0; beepOn = prefs.getBool("beep", true); wifiOn = prefs.getBool("wifiOn", true);
  btOn = prefs.getBool("btOn", !wifiOn);
  colorThemeIdx = prefs.getInt("colorTheme", 0); if (colorThemeIdx < 0 || colorThemeIdx > 5) colorThemeIdx = 0; applyColorTheme(); if (!wifiOn) wifiStatus = "WIFI OFF"; latchMs = prefs.getInt("latchMs", 0); if (latchMs < 0) latchMs = 0; if (latchMs > 50) latchMs = 50; latchMs = (latchMs / 5) * 5; slotTitleCur = prefs.getString("slotTitleCur", "SLOT000"); curSlot = prefs.getInt("curSlot", 0); if (curSlot < 0) curSlot = 0; if (curSlot > 999) curSlot = 999; int ver = prefs.getInt("ver", 0); if (ver < 2) { wpm = midWpm; prefs.putInt("wpm", wpm); msgs[0] = "CQ DE <CALL> <JCCG> <POTA> K"; msgs[1] = "UR RST 599 5NN BK"; msgs[2] = "73 TU E E"; msgs[3] = "TU E E"; for (int i = 0; i < 3; i++) prefs.putString(("m" + String(i)).c_str(), msgs[i]); prefs.putInt("ver", 2); } else { for (int i = 0; i < 3; i++) { String k = "m" + String(i); String v = prefs.getString(k.c_str(), ""); if (v.length()) msgs[i] = v; } msgs[3] = ""; } if (ver < 3) { prefs.putInt("ver", 3); } tuningOn = false; tuningToneOn = false; halfSpeed = false; spiSD.begin(18, 19, 23, 5); sdOk = SD.begin(5, spiSD, 1000000); sdMounted = sdOk; sdEnsureFolder(); tft.init(); setBootToBootloader(); tft.setBrightness(backlight); tft.setRotation(5); Serial.printf("W=%d H=%d ROT5 Touch OFFS=3 V1.167\n", tft.width(), tft.height()); lastBeaconTime = millis(); if (startupMorse && callsign.length() > 0) { showOpening(); } drawScreen(); if (btOn) btKbStart(); if (wifiOn && btOn && btKbStarted) { wifiBootPending = true; wifiBootPendingSince = millis(); wifiStatus = "WIFI WAIT BT"; } else if (wifiOn) wifiStart(); }
void loop() { if (wifiLoop()) return; btLoop(); bool paddleNow = isPaddlePressed(); bool inNormalScreen = (!isPlaying && !editing && !showingHelp && !showingSettings); if (psLoopGate(inNormalScreen, isPaddlePressed())) return; if (keyMode == 1 && inNormalScreen) { handleStraightKey(); if (paddleNow) return; } else if (keyMode == 0) { if (paddleNow && inNormalScreen) { handlePaddle(); return; } if (paddleState != P_IDLE && inNormalScreen) { handlePaddle(); return; } } if (!inNormalScreen) { if (straightWasOn) { keyOff(); straightWasOn = false; } } uint16_t tx, ty; if (tft.getTouch(&tx, &ty) && millis() - lastTouch > 300) { lastTouch = millis(); if (editing) { handleEditTouch(tx, ty); return; } if (showingSettings) { handleSettingsTouch(tx, ty); return; } if (showingHelp) { if (ty >= 268 && ty <= 298) { if (tx >= 2 && tx <= 78) {  playBeep(); } else if (tx >= 82 && tx <= 158) { showingHelp = false; drawScreen(); playBeep(); } else if (tx >= 162 && tx <= 238) {  playBeep(); } } return; } Serial.printf("TOUCH x=%d y=%d\n", tx, ty); tft.fillCircle(tx, ty, 4, TFT_WHITE); int W = tft.width(); int H = tft.height(); if (ty < 22) { if (tx >= 140 && tx <= 184) { showingSettings = true; settingsPage = 0; drawSettingsScreen(); playBeep(); } if (tx >= 188 && tx <= 238) { showingHelp = true; helpPage = 0; drawHelpScreen(); playBeep(); } } else { int y0 = 24; int bh = (H - y0 - 4) / 4 - 2; for (int i = 0; i < 3; i++) { int y = y0 + i * (bh + 2); if (ty >= y && ty < y + bh) { if (tx > W - 84) { unsigned long start = millis(); bool held = true; bool beeped800 = false; while (millis() - start < 1000) { uint16_t hx, hy; if (!tft.getTouch(&hx, &hy)) { held = false; break; } if (!beeped800 && millis() - start >= 800) { beeped800 = true; playBeep(); } delay(10); } if (held) { ignoreStopUntilRelease = true; sendMsg(i, true); while (tft.getTouch(&tx, &ty)) delay(10); } else { ignoreStopUntilRelease = true; sendMsg(i, false); while (tft.getTouch(&tx, &ty)) delay(10); } lastTouch = millis(); } else { tft.setTextColor(TFT_YELLOW, TFT_BLACK); tft.setTextSize(1); tft.setCursor(2, H - 10); tft.print("HOLD 1s FOR EDIT..."); unsigned long start = millis(); bool held = true; bool beeped800 = false; while (millis() - start < 1000) { uint16_t hx, hy; if (!tft.getTouch(&hx, &hy)) { held = false; break; } if (!beeped800 && millis() - start >= 800) { beeped800 = true; playBeep(); } delay(10); } if (held) { enterEdit(i); while (tft.getTouch(&tx, &ty)) delay(10); } else { drawScreen(); while (tft.getTouch(&tx, &ty)) delay(10); if (!beeped800) playBeep(); } lastTouch = millis(); } break; } } int py = y0 + 3 * (bh + 2); if (ty >= py && ty < py + bh) { if (tx >= 2 && tx < 78) { wpm = lowWpm; prefs.putInt("wpm", wpm); drawScreen(); playBeep(); } else if (tx >= 82 && tx < 158) { wpm = midWpm; prefs.putInt("wpm", wpm); drawScreen(); playBeep(); } else if (tx >= 162 && tx < 238) { wpm = highWpm; prefs.putInt("wpm", wpm); drawScreen(); playBeep(); } } } return; } if (tuningOn) { if (isPlaying || editing || showingHelp) { stopTuningTone(); if (paddleState != P_IDLE) { keyOff(); paddleState = P_IDLE; dotLatch = false; dashLatch = false; } } else if (!showingSettings) { tuningOn = false; stopTuningTone(); keyOff(); drawScreen(); } else { if (isPaddlePressed()) { handleTuningPaddle(); } else { stopTuningTone(); keyOff(); } } } else { tuningToneOn = false; if (!isPlaying && !editing && !showingHelp && !showingSettings) { if (keyMode == 1) handleStraightKey(); else handlePaddle(); } else { if (paddleState != P_IDLE) { keyOff(); paddleState = P_IDLE; dotLatch = false; dashLatch = false; } } } }