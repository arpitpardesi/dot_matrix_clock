#include <ArduinoJson.h>
#include <EEPROM.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WiFi.h>
#include <time.h>

#define NUM_MAX 8
#define LINE_WIDTH 32
#define ROTATE 90
#define SCR_BYTES (NUM_MAX * 8)
#define NUM_PAGES (SCR_BYTES / LINE_WIDTH)

// NodeMCU / Wemos D1 Mini pin mapping
#define DIN_PIN 13 // D7 (MOSI)
#define CS_PIN 12  // D6 (MISO)
#define CLK_PIN 14 // D5 (SCK)

#define DEBUG_ENABLED 0
#if DEBUG_ENABLED
#define DPRINT(x) x
#else
#define DPRINT(x)
#endif

#include "config.h"
#include "event_log.h"
#include "fonts.h"
#include "max7219.h"

#if ENABLE_OTA
#include <ArduinoOTA.h>
#endif
#if ENABLE_MDNS
#include <ESP8266mDNS.h>
#endif

#include "mqtt_ha.h"
#include "web_portal.h"

const int TOUCH_PIN = 5; // D1
const bool TOUCH_ACTIVE_HIGH = true;
const unsigned long TOUCH_DEBOUNCE_MS = 40;
const unsigned long LONG_PRESS_MS = 700;
const unsigned long BRIGHT_STEP_MS = 300;
const unsigned long MULTI_TAP_MS = 360;
const unsigned long EEPROM_SAVE_DELAY_MS = 5000;

const unsigned long WEATHER_UPDATE_MS = 10UL * 60UL * 1000UL;
const unsigned long WEATHER_RETRY_MS = 60UL * 1000UL;
const unsigned long WEATHER_STALE_MS = 30UL * 60UL * 1000UL;
const unsigned long FORECAST_UPDATE_MS = 60UL * 60UL * 1000UL;
const unsigned long FADE_STEP_MS = 45;

const unsigned long TRANSITION_STEP_MS = 16;
const unsigned long MARQUEE_STEP_MS = 38;
const unsigned long COND_SCROLL_STEP_MS = 65;
const unsigned long CHIME_STEP_MS = 140;
const unsigned long PIXEL_SHIFT_MS = 60UL * 1000UL;

// Persistent configuration (defined as extern in web_portal.h / mqtt_ha.h)
AppConfig cfg;
bool apModeActive = false;
bool wasWifiConnected = false;
unsigned long lastWifiRetryMs = 0;
const unsigned long WIFI_RETRY_MS = 30000UL;

// Weather state
float weatherTemp = NAN;
float weatherFeelsLike = NAN;
int weatherHumidity = -1;
float weatherWind = NAN;
char weatherCond[32] = "N/A";
unsigned long lastWeatherAttemptMillis = 0;
unsigned long lastWeatherOkMillis = 0;
time_t weatherSunrise = 0;
time_t weatherSunset = 0;

// Forecast state (Hi/Lo + rain warning from OWM /forecast)
float forecastMin = NAN;
float forecastMax = NAN;
bool forecastRainSoon = false;
bool forecastAvailable = false;
bool forecastAttempted = false;
unsigned long lastForecastAttemptMillis = 0;

// Timer / Pomodoro / Stopwatch state
// 0=idle, 1=cd_run, 2=cd_pause, 3=cd_done, 4=sw_run, 5=sw_pause
uint8_t timerState = 0;
unsigned long timerTargetMs = 0;
unsigned long timerRemainingMs = 25UL * 60UL * 1000UL;
unsigned long stopwatchStartMs = 0;
unsigned long stopwatchElapsedMs = 0;

// Unread urgent alert indicator & smooth brightness fading
bool unreadAlert = false;
bool deepSleepTempWake = false;
unsigned long deepSleepWakeUntilMs = 0;
unsigned long lastFadeStepMs = 0;
uint8_t fadeCurrent = 8;
uint8_t ambientFrame = 0;
unsigned long lastAmbientStepMs = 0;
uint16_t perfLoopHz = 0;
uint32_t minFreeHeap = 0xFFFFFFFFUL;
uint16_t wifiDropCount = 0;
char bootResetReason[32] = "Unknown";
static uint16_t perfLoopAccum = 0;
static unsigned long perfLoopWindowMs = 0;

// Auto-cycle playlist, recurring alarms & live pixel art
static unsigned long lastCycleMs = 0;
static int lastAlarmFiredKey = -1;
static uint8_t pixelArtBuf[SCR_BYTES];
bool pixelArtActive = false;
static unsigned long pixelArtUntilMs = 0;
bool weatherAttempted = false;
bool weatherAvailable = false;
bool lastWeatherOk = false;
uint32_t weatherVersion = 0;

// Framebuffers
static uint8_t tbufA[SCR_BYTES];
static uint8_t tbufB[SCR_BYTES];
static uint8_t prevScr[SCR_BYTES];
static bool prevScrValid = false;

// Transition state
bool transitionActive = false;
int transitionShift = 0;
unsigned long lastTransitionStep = 0;

// Message queue / priority alert state (non-blocking)
#define MSG_QUEUE_SIZE 4
struct QueuedMsg {
  char text[96];
  uint8_t repeats;
  uint8_t priority; // 0 = normal, 1 = urgent alert (preempts & blinks)
  int8_t animOverride;
  int8_t sizeOverride;
  int8_t speedOverride;
  int8_t alignOverride;
};
QueuedMsg msgQueue[MSG_QUEUE_SIZE];
uint8_t msgQHead = 0, msgQTail = 0, msgQCount = 0;

bool marqueeActive = false;
char marqueeBuf[96];
char marqueeLine0[24];
char marqueeLine1[24];
uint8_t marqueePriority = 0;
uint8_t marqueeAnimUsed = 0;
uint8_t marqueeSizeUsed = 1; // resolved: 1=Single, 2=TwoLine, 3=Big2x
uint8_t marqueeSpeedUsed = 1;
uint8_t marqueeAlignUsed = 1; // 0=Left, 1=Center, 2=Right
int marqueeWidth = 0;
int marqueeX = LINE_WIDTH;
int marqueeDir = -1;
int marqueePhase = 0; // 0=in, 1=hold, 2=out
int marqueeStep = 0;
unsigned long marqueeHoldStart = 0;
uint8_t marqueeRepeatsLeft = 0;
unsigned long lastMarqueeStep = 0;
static uint8_t msgBuf[SCR_BYTES];

// Weather condition scroll & icon animation state
int condScrollX = 0;
unsigned long lastCondScrollStep = 0;
uint8_t lastWeatherSubPhase = 255;
uint8_t weatherIconFrame = 0;
unsigned long lastIconStep = 0;
const unsigned long ICON_STEP_MS = 320;

// Pending remote restart (allows network reply to flush before reboot)
bool pendingRestart = false;
unsigned long restartAtMs = 0;

// Hourly chime state
bool chimeActive = false;
uint8_t chimeStep = 0;
unsigned long lastChimeStep = 0;
int lastChimeHour = -1;

// Pixel-shift burn-in protection state
int8_t pixelShiftOffset = 0;
uint8_t pixelShiftIdx = 0;
unsigned long lastPixelShiftMs = 0;

// Runtime clock & display state
uint8_t currentBrightness = 8;
uint8_t lastSentBrightness = 255;
bool lastShutdownState = true; // matches initMAX7219() leaving CMD_SHUTDOWN=0

bool configDirty = false;
unsigned long configDirtySince = 0;

int h = 0, m = 0, s = 0, day = 0, month = 0, year = 0, dayOfWeek = 0;
int h24 = 0;
bool isPM = false;
bool timeSynced = false;

int xPos = 0, yPos = 0;
unsigned long curTime = 0;
int dots = 0;

// Touch / gesture state
unsigned long lastTouchMillis = 0;
unsigned long touchPressStart = 0;
bool touchWasDown = false;
bool touchWokeFromSleep = false;
bool inBrightnessAdjust = false;
unsigned long lastBrightStep = 0;
uint8_t pendingTaps = 0;
unsigned long lastTapReleaseMs = 0;

// Flash feedback state
unsigned long fbStart = 0;
uint8_t fbLevel = 0;
unsigned long fbDuration = 0;
bool fbActive = false;

static const char *const monthNames[12] = {"JAN", "FEB", "MAR", "APR",
                                           "MAY", "JUN", "JUL", "AUG",
                                           "SEP", "OCT", "NOV", "DEC"};
static const char *const dayNames[7] = {"SUN", "MON", "TUE", "WED",
                                        "THU", "FRI", "SAT"};
char txt[40];

// Forward declarations
void drawTime0();
void drawTime1();
void drawTime2();
void drawTempFace();
void drawBrightnessFace();
void drawTimerFace();
void drawBinaryFace();
void drawBarsFace();
void drawEventFace();
void drawMatrixFace();
void drawAnalogFace();
void drawStackedFace();
void drawBounceFace();
void drawSkylineFace();
void drawEcgFace();
void drawPacmanFace();
void drawHourglassFace();
void drawPongFace();
void drawWaveFace();
void drawStarfieldFace();
void timerStartCountdown(uint16_t minutes);
void timerPauseResume();
void timerStop();
void stopwatchStartPause();
void stopwatchReset();
void updateForecast();
void startMdns();
void startSlideTransition(void (*oldFace)(), void (*newFace)());
bool stepTransition();
bool stepMarquee();
void stepChime();
void applySafePixelShift();
void refreshIfChanged();
bool shouldRedraw();
void updateWeather();
void updateTime();
void scrollMessageBlocking(const char *msg, int stepDelayMs);
void enqueueScrollInfo();
void enqueueMessage(const char *msg, uint8_t repeatCount, uint8_t priority);
void enqueueMessageStyled(const char *msg, uint8_t repeatCount,
                          uint8_t priority, int8_t animOverride,
                          int8_t sizeOverride, int8_t speedOverride,
                          int8_t alignOverride = -1);
void playWelcomeMessage();
void startNextQueuedMessage();
void dismissMessagesAndAlerts();
void triggerWeatherRefresh();
void triggerChime();
void scheduleRestart();
void drawWeatherIcon(int x, uint8_t frame);
int charWidth(unsigned char c, const uint8_t *font);
int stringWidth(const char *s, const uint8_t *font);
int printCharX(unsigned char ch, const uint8_t *font, int x);
void printChar(unsigned char c, const uint8_t *font);
void printString(const char *s, const uint8_t *font);

static void (*const faces[])() = {
    drawTime0,          drawTime1,       drawTime2,      drawTempFace,
    drawBrightnessFace, drawTimerFace,   drawBinaryFace, drawBarsFace,
    drawEventFace,      drawMatrixFace,  drawAnalogFace, drawStackedFace,
    drawBounceFace,     drawSkylineFace, drawEcgFace,    drawPacmanFace,
    drawHourglassFace,  drawPongFace,    drawWaveFace,   drawStarfieldFace};
const int NUM_FACES = sizeof(faces) / sizeof(faces[0]);

// === Config & state helpers ===

void markConfigDirty() {
  configDirty = true;
  configDirtySince = millis();
}

void flushConfigIfNeeded() {
  if (!configDirty || (millis() - configDirtySince) < EEPROM_SAVE_DELAY_MS)
    return;
  saveConfigNow(cfg);
  configDirty = false;
  DPRINT(Serial.println(F("Config committed to EEPROM"));)
}

void notifyStateChanged() {
  notifyMqttStateDirty();
  prevScrValid = false; // ensure redraw picks up format/mode/sleep changes
}

void refreshIfChanged() {
  if (!prevScrValid || memcmp(scr, prevScr, SCR_BYTES) != 0) {
    refreshAll();
    memcpy(prevScr, scr, SCR_BYTES);
    prevScrValid = true;
  }
}

void setDisplayPower(bool awake) {
  bool wantShutdown = !awake;
  if (wantShutdown != lastShutdownState) {
    sendCmdAll(CMD_SHUTDOWN, awake ? 1 : 0);
    lastShutdownState = wantShutdown;
  }
}

void setDisplayIntensity(uint8_t level) {
  level &= 0x0F;
  if (level != lastSentBrightness) {
    sendCmdAll(CMD_INTENSITY, level);
    lastSentBrightness = level;
  }
}

void setSleepMode(bool sleep) {
  uint8_t v = sleep ? 1 : 0;
  if (cfg.sleepMode != v) {
    cfg.sleepMode = v;
    markConfigDirty();
    notifyStateChanged();
  }
  setDisplayPower(!sleep);
  if (!sleep)
    prevScrValid = false;
}

void setBrightnessLevel(uint8_t level, bool persist) {
  if (level > 15)
    level = 15;
  cfg.brightness = level;
  currentBrightness = level;
  setDisplayIntensity(level);
  if (persist)
    markConfigDirty();
  notifyMqttStateDirty();
}

void switchMode(int newMode) {
  if (newMode < 0 || newMode >= NUM_FACES)
    newMode = 0;
  int oldMode = cfg.mode;
  cfg.mode = (uint8_t)newMode;
  if (oldMode != cfg.mode) {
    marqueeActive = false;
    marqueePriority = 0;
    pixelArtActive = false;
    lastSentBrightness = 255;
    lastCycleMs = millis();
    if (cfg.sleepMode)
      setSleepMode(false);
    startSlideTransition(faces[oldMode], faces[cfg.mode]);
    markConfigDirty();
    notifyMqttStateDirty();
  }
}

bool isNightNow() {
  if (!cfg.nightEnabled || !timeSynced)
    return false;
  if (cfg.sunAutoDim && weatherSunrise > 0 && weatherSunset > 0) {
    time_t now = time(nullptr);
    if (now >= 1700000000)
      return (now < weatherSunrise || now >= weatherSunset);
  }
  if (cfg.nightStartHour > cfg.nightEndHour)
    return (h24 >= cfg.nightStartHour || h24 < cfg.nightEndHour);
  return (h24 >= cfg.nightStartHour && h24 < cfg.nightEndHour);
}

bool inDeepSleepWindow() {
  if (!cfg.deepSleepEnabled || !timeSynced)
    return false;
  if (cfg.deepSleepStartHour > cfg.deepSleepEndHour)
    return (h24 >= cfg.deepSleepStartHour || h24 < cfg.deepSleepEndHour);
  return (h24 >= cfg.deepSleepStartHour && h24 < cfg.deepSleepEndHour);
}

void timerStartCountdown(uint16_t minutes) {
  if (minutes < 1)
    minutes = 1;
  if (minutes > 99)
    minutes = 99;
  timerRemainingMs = (unsigned long)minutes * 60UL * 1000UL;
  timerTargetMs = millis() + timerRemainingMs;
  timerState = 1;
  if (cfg.sleepMode)
    setSleepMode(false);
  switchMode(5);
  logEventF("Timer started: %um", minutes);
}

void timerPauseResume() {
  unsigned long now = millis();
  if (timerState == 1) {
    timerRemainingMs =
        (long)(timerTargetMs - now) > 0 ? (timerTargetMs - now) : 0;
    timerState = 2;
    logEvent("Timer paused");
  } else if (timerState == 2) {
    timerTargetMs = now + timerRemainingMs;
    timerState = 1;
    logEvent("Timer resumed");
  } else if (timerState == 3) {
    timerState = 0;
    timerRemainingMs = 25UL * 60UL * 1000UL;
    lastSentBrightness = 255;
    logEvent("Timer alarm dismissed");
  } else if (timerState == 4 || timerState == 5) {
    stopwatchStartPause();
  }
  prevScrValid = false;
}

void timerStop() {
  timerState = 0;
  timerRemainingMs = 25UL * 60UL * 1000UL;
  stopwatchElapsedMs = 0;
  lastSentBrightness = 255;
  prevScrValid = false;
  logEvent("Timer stopped");
}

void stopwatchStartPause() {
  unsigned long now = millis();
  if (timerState == 4) {
    stopwatchElapsedMs += (now - stopwatchStartMs);
    timerState = 5;
    logEvent("Stopwatch paused");
  } else {
    if (timerState != 5)
      stopwatchElapsedMs = 0;
    stopwatchStartMs = now;
    timerState = 4;
    if (cfg.sleepMode)
      setSleepMode(false);
    switchMode(5);
    logEvent("Stopwatch started");
  }
  prevScrValid = false;
}

void stopwatchReset() {
  stopwatchElapsedMs = 0;
  stopwatchStartMs = millis();
  if (timerState == 5)
    timerState = 0;
  prevScrValid = false;
}

void startMdns() {
#if ENABLE_MDNS
  if (!apModeActive && WiFi.status() == WL_CONNECTED) {
    MDNS.end();
    if (MDNS.begin(cfg.otaHostname)) {
      MDNS.addService("http", "tcp", 80);
      logEventF("mDNS: http://%s.local", cfg.otaHostname);
    }
  }
#endif
}

void configureNtp() {
  if (cfg.tzString[0] != '\0') {
    configTime(cfg.tzString, "pool.ntp.org", "time.nist.gov",
               "time.google.com");
  } else {
    long gmtOffsetSec = (long)roundf(cfg.utcOffset * 3600.0f);
    configTime(gmtOffsetSec, 0, "pool.ntp.org", "time.nist.gov",
               "time.google.com");
  }
}

void normalizeMarqueeText(char *dst, size_t dstSize, const char *src) {
  size_t out = 0;
  for (size_t i = 0; src[i] != '\0' && out + 1 < dstSize; ++i) {
    unsigned char ch = (unsigned char)src[i];
    // Convert UTF-8 degree sign (C2 B0) to '*' degree glyph in font3x7
    if (ch == 0xC2 && (unsigned char)src[i + 1] == 0xB0) {
      dst[out++] = '*';
      ++i;
      continue;
    }
    if (ch >= 'a' && ch <= 'z')
      ch = ch - 'a' + 'A';
    // Replace unsupported separators with space for readability
    if (ch == '|' || ch == ':' || ch == '/' || ch == ',')
      ch = ' ';
    dst[out++] = (char)ch;
  }
  dst[out] = '\0';
}

static uint8_t resolveMessageSize(const char *clean, uint8_t req, char *outL0,
                                  size_t s0, char *outL1, size_t s1) {
  outL0[0] = '\0';
  outL1[0] = '\0';
  int w = stringWidth(clean, font3x7);

  if (req == 3) // Big 2x (scrolls if wider than LINE_WIDTH)
    return 3;
  if (req == 1) // Single Centered
    return 1;

  // Try clean 2-line word wrap when req==2 or req==0 (Auto)
  if (req == 2 || (req == 0 && w > LINE_WIDTH)) {
    int len = (int)strlen(clean);
    int bestSplit = -1;
    for (int i = 0; i < len; ++i) {
      if (clean[i] == ' ') {
        char tmp[24];
        int n = (i < (int)sizeof(tmp) - 1) ? i : ((int)sizeof(tmp) - 1);
        memcpy(tmp, clean, n);
        tmp[n] = '\0';
        if (stringWidth(tmp, font3x7) <= LINE_WIDTH)
          bestSplit = i;
        else
          break;
      }
    }
    if (bestSplit > 0) {
      int n0 = (bestSplit < (int)s0 - 1) ? bestSplit : ((int)s0 - 1);
      memcpy(outL0, clean, n0);
      outL0[n0] = '\0';
      const char *rest = clean + bestSplit + 1;
      while (*rest == ' ')
        ++rest;
      copyStr(outL1, s1, rest);
      if (stringWidth(outL1, font3x7) <= LINE_WIDTH)
        return 2;
    } else if (req == 2) {
      // No space: split mid-word cleanly to fit row 0
      int cut = 0;
      char tmp[24];
      while (cut < len && cut < (int)s0 - 1) {
        tmp[cut] = clean[cut];
        tmp[cut + 1] = '\0';
        if (stringWidth(tmp, font3x7) > LINE_WIDTH)
          break;
        ++cut;
      }
      if (cut == 0)
        cut = 1;
      memcpy(outL0, clean, cut);
      outL0[cut] = '\0';
      copyStr(outL1, s1, clean + cut);
      return 2;
    }
  }

  // Auto-fit: use Big 2x for short crisp words that fit on screen!
  if (req == 0 && w <= LINE_WIDTH)
    return 3;

  return 1;
}

static void renderTextRow0ToScr(const char *s, int startX, bool big2x) {
  clr();
  yPos = 0;
  int cx = startX;
  for (const char *p = s; *p; ++p) {
    int cw = printCharX((unsigned char)*p, font3x7, cx);
    cx += cw + 1;
    if (cx >= LINE_WIDTH)
      break;
  }
  if (big2x) {
    for (int x = 0; x < LINE_WIDTH; ++x) {
      uint8_t b = scr[x];
      uint16_t tall = 0;
      for (int r = 0; r < 7; ++r) {
        if (b & (1U << r))
          tall |= (uint16_t)(0x03U << (r * 2 + 1));
      }
      scr[x] = (uint8_t)(tall & 0xFF);
      scr[LINE_WIDTH + x] = (uint8_t)((tall >> 8) & 0xFF);
    }
  } else {
    for (int x = 0; x < LINE_WIDTH; ++x) {
      uint8_t b = scr[x];
      scr[x] = (uint8_t)(b << 4);
      scr[LINE_WIDTH + x] = (uint8_t)(b >> 4);
    }
  }
}

static int alignedX(int textW, uint8_t align) {
  if (textW >= LINE_WIDTH)
    return 0;
  if (align == 0)
    return 0;
  if (align == 2)
    return LINE_WIDTH - textW;
  return (LINE_WIDTH - textW) / 2;
}

static void renderMessageToBuf(uint8_t *dst) {
  clr();
  if (marqueeSizeUsed == 2) {
    yPos = 0;
    xPos = alignedX(stringWidth(marqueeLine0, font3x7), marqueeAlignUsed);
    printString(marqueeLine0, font3x7);
    yPos = 1;
    xPos = alignedX(stringWidth(marqueeLine1, font3x7), marqueeAlignUsed);
    printString(marqueeLine1, font3x7);
  } else {
    int sx = alignedX(marqueeWidth, marqueeAlignUsed);
    renderTextRow0ToScr(marqueeBuf, sx, marqueeSizeUsed == 3);
  }
  memcpy(dst, scr, SCR_BYTES);
}

void startMarqueeNow(const char *clean, uint8_t repeats, uint8_t priority,
                     int8_t animOverride, int8_t sizeOverride,
                     int8_t speedOverride, int8_t alignOverride) {
  copyStr(marqueeBuf, sizeof(marqueeBuf), clean);
  marqueeWidth = stringWidth(marqueeBuf, font3x7);
  if (marqueeWidth <= 0) {
    marqueeActive = false;
    return;
  }
  uint8_t reqSize = (sizeOverride >= 0 && sizeOverride <= 3)
                        ? (uint8_t)sizeOverride
                        : cfg.msgSize;
  uint8_t reqAnim = (animOverride >= 0 && animOverride <= 5)
                        ? (uint8_t)animOverride
                        : cfg.msgAnim;
  marqueeSpeedUsed = (speedOverride >= 0 && speedOverride <= 2)
                         ? (uint8_t)speedOverride
                         : cfg.msgSpeed;
  marqueeAlignUsed = (alignOverride >= 0 && alignOverride <= 2)
                         ? (uint8_t)alignOverride
                         : cfg.msgAlign;

  marqueeSizeUsed = resolveMessageSize(marqueeBuf, reqSize, marqueeLine0,
                                       sizeof(marqueeLine0), marqueeLine1,
                                       sizeof(marqueeLine1));
  marqueeAnimUsed = reqAnim;
  bool fits = (marqueeSizeUsed == 2) || (marqueeWidth <= LINE_WIDTH);
  if (!fits && (marqueeAnimUsed == 2 || marqueeAnimUsed == 3 ||
                marqueeAnimUsed == 4 || marqueeAnimUsed == 5)) {
    marqueeAnimUsed = 0;
  }

  marqueePriority = priority;
  marqueeRepeatsLeft = (repeats == 0) ? 1 : repeats;
  marqueePhase = 0;
  marqueeStep = 0;
  marqueeHoldStart = millis();
  marqueeDir = -1;
  if (marqueeAnimUsed == 1) {
    marqueeX = 0;
    marqueeDir = (marqueeWidth <= LINE_WIDTH) ? 1 : -1;
  } else {
    marqueeX = LINE_WIDTH;
  }
  renderMessageToBuf(msgBuf);
  lastMarqueeStep = millis();
  marqueeActive = true;
}

void startNextQueuedMessage() {
  if (msgQCount == 0)
    return;
  QueuedMsg &slot = msgQueue[msgQHead];
  startMarqueeNow(slot.text, slot.repeats, slot.priority, slot.animOverride,
                  slot.sizeOverride, slot.speedOverride, slot.alignOverride);
  msgQHead = (msgQHead + 1) % MSG_QUEUE_SIZE;
  msgQCount--;
}

void enqueueMessageStyled(const char *msg, uint8_t repeatCount,
                          uint8_t priority, int8_t animOverride,
                          int8_t sizeOverride, int8_t speedOverride,
                          int8_t alignOverride) {
  if (!msg || msg[0] == '\0')
    return;
  char clean[96];
  normalizeMarqueeText(clean, sizeof(clean), msg);
  if (stringWidth(clean, font3x7) <= 0)
    return;
  uint8_t reps = (repeatCount == 0) ? 1 : repeatCount;

  if (priority > 0) {
    if (marqueeActive && marqueePriority == 0 && msgQCount < MSG_QUEUE_SIZE) {
      msgQHead = (msgQHead + MSG_QUEUE_SIZE - 1) % MSG_QUEUE_SIZE;
      copyStr(msgQueue[msgQHead].text, sizeof(msgQueue[msgQHead].text),
              marqueeBuf);
      msgQueue[msgQHead].repeats = 1;
      msgQueue[msgQHead].priority = 0;
      msgQueue[msgQHead].animOverride = (int8_t)marqueeAnimUsed;
      msgQueue[msgQHead].sizeOverride = (int8_t)marqueeSizeUsed;
      msgQueue[msgQHead].speedOverride = (int8_t)marqueeSpeedUsed;
      msgQueue[msgQHead].alignOverride = (int8_t)marqueeAlignUsed;
      msgQCount++;
    }
    startMarqueeNow(clean, reps, 1, animOverride, sizeOverride, speedOverride,
                    alignOverride);
    return;
  }

  if (!marqueeActive) {
    startMarqueeNow(clean, reps, 0, animOverride, sizeOverride, speedOverride,
                    alignOverride);
    return;
  }

  if (msgQCount < MSG_QUEUE_SIZE) {
    copyStr(msgQueue[msgQTail].text, sizeof(msgQueue[msgQTail].text), clean);
    msgQueue[msgQTail].repeats = reps;
    msgQueue[msgQTail].priority = 0;
    msgQueue[msgQTail].animOverride = animOverride;
    msgQueue[msgQTail].sizeOverride = sizeOverride;
    msgQueue[msgQTail].speedOverride = speedOverride;
    msgQueue[msgQTail].alignOverride = alignOverride;
    msgQTail = (msgQTail + 1) % MSG_QUEUE_SIZE;
    msgQCount++;
  }
}

void enqueueMessage(const char *msg, uint8_t repeatCount, uint8_t priority) {
  enqueueMessageStyled(msg, repeatCount, priority, -1, -1, -1, -1);
}

void playWelcomeMessage() {
  if (cfg.sleepMode)
    setSleepMode(false);
  const char *txtMsg = cfg.welcomeMsg[0] ? cfg.welcomeMsg : "WELCOME";
  logEventF("Welcome: %s (a=%u s=%u al=%u)", txtMsg, cfg.welcomeAnim,
            cfg.welcomeSize, cfg.welcomeAlign);
  enqueueMessageStyled(txtMsg, 1, 0, (int8_t)cfg.welcomeAnim,
                       (int8_t)cfg.welcomeSize, (int8_t)cfg.welcomeSpeed,
                       (int8_t)cfg.welcomeAlign);
}

void dismissMessagesAndAlerts() {
  marqueeActive = false;
  marqueePriority = 0;
  pixelArtActive = false;
  unreadAlert = false;
  msgQHead = 0;
  msgQTail = 0;
  msgQCount = 0;
  lastSentBrightness = 255;
  prevScrValid = false;
  logEvent("Alerts dismissed");
}

void showPixelArt(const uint8_t *buf, uint16_t holdSec) {
  if (!buf)
    return;
  memcpy(pixelArtBuf, buf, SCR_BYTES);
  pixelArtActive = true;
  pixelArtUntilMs = (holdSec > 0) ? (millis() + (unsigned long)holdSec * 1000UL) : 0;
  marqueeActive = false;
  marqueePriority = 0;
  if (cfg.sleepMode)
    setSleepMode(false);
  prevScrValid = false;
  logEventF("Pixel art (%us)", holdSec);
}

void clearPixelArt() {
  if (pixelArtActive) {
    pixelArtActive = false;
    prevScrValid = false;
  }
}

static int nextCycleMode(int current) {
  uint32_t mask = cfg.cycleMask & 0x000FFFFFUL;
  if (mask == 0)
    return current;
  for (int step = 1; step <= NUM_FACES; ++step) {
    int cand = (current + step) % NUM_FACES;
    if (mask & (1UL << cand))
      return cand;
  }
  return current;
}

void triggerWeatherRefresh() {
  weatherAttempted = false;
  lastWeatherOk = false;
  forecastAttempted = false;
  logEvent("Weather refresh requested");
}

void triggerChime() {
  if (cfg.sleepMode)
    setSleepMode(false);
  chimeActive = true;
  chimeStep = 0;
  lastChimeStep = millis();
}

void scheduleRestart() {
  pendingRestart = true;
  restartAtMs = millis() + 250;
}

void enqueueScrollInfo() {
  char info[96];
  char ipStr[20];
  IPAddress ip = apModeActive ? WiFi.softAPIP() : WiFi.localIP();
  snprintf(ipStr, sizeof(ipStr), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);

  if (weatherAvailable && !isnan(weatherTemp)) {
    const char *u = (strcmp(cfg.owmUnits, "metric") == 0) ? "*C" : "*F";
    if (timeSynced && month >= 1 && month <= 12) {
      snprintf(info, sizeof(info), "%s  %s %d %s  %d%s RH %d %s", ipStr,
               dayNames[dayOfWeek % 7], day, monthNames[month - 1],
               (int)roundf(weatherTemp), u, weatherHumidity, weatherCond);
    } else {
      snprintf(info, sizeof(info), "%s  %d%s RH %d %s", ipStr,
               (int)roundf(weatherTemp), u, weatherHumidity, weatherCond);
    }
  } else if (timeSynced && month >= 1 && month <= 12) {
    snprintf(info, sizeof(info), "%s  %s %d %s %d", ipStr,
             dayNames[dayOfWeek % 7], day, monthNames[month - 1], year);
  } else {
    snprintf(info, sizeof(info), "%s", ipStr);
  }
  enqueueMessage(info, 1, 0);
}

#if ENABLE_OTA
static bool otaStarted = false;

void initOta() {
  if (!cfg.otaEnabled || apModeActive || WiFi.status() != WL_CONNECTED)
    return;
  if (otaStarted)
    return;

  ArduinoOTA.setHostname(cfg.otaHostname);
  ArduinoOTA.onStart([]() {
    setDisplayPower(true);
    setDisplayIntensity(cfg.brightness);
    clr();
    yPos = 0;
    xPos = (LINE_WIDTH - stringWidth("OTA", font3x7)) / 2;
    printString("OTA", font3x7);
    refreshAll();
  });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    int bar = (total > 0) ? (int)((progress * LINE_WIDTH) / total) : 0;
    if (bar > LINE_WIDTH)
      bar = LINE_WIDTH;
    for (int col = 0; col < LINE_WIDTH; ++col) {
      scr[LINE_WIDTH + col] = (col < bar) ? 0x3C : 0x00;
    }
    refreshAll();
  });
  ArduinoOTA.onEnd([]() {
    clr();
    yPos = 0;
    xPos = (LINE_WIDTH - stringWidth("DONE", font3x7)) / 2;
    printString("DONE", font3x7);
    refreshAll();
  });
  ArduinoOTA.onError([](ota_error_t) {
    clr();
    yPos = 0;
    xPos = (LINE_WIDTH - stringWidth("ERR", font3x7)) / 2;
    printString("ERR", font3x7);
    refreshAll();
  });
  ArduinoOTA.begin();
  otaStarted = true;
  Serial.println(F("OTA ready"));
}
#else
void initOta() {}
#endif

void connectWifiOrStartAp() {
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);

  bool hasSsid = (cfg.wifiSsid[0] != '\0');
  bool connected = false;

  if (hasSsid) {
    WiFi.mode(WIFI_STA);
    Serial.print(F("Connecting to WiFi "));
    Serial.println(cfg.wifiSsid);
    WiFi.begin(cfg.wifiSsid, cfg.wifiPass);

    clr();
    yPos = 0;
    xPos = (LINE_WIDTH - stringWidth("WIFI", font3x7)) / 2;
    printString("WIFI", font3x7);
    yPos = 1;
    xPos = (LINE_WIDTH - stringWidth("WAIT", font3x7)) / 2;
    printString("WAIT", font3x7);
    refreshAll();

    unsigned long wifiStart = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 15000) {
      delay(400);
      Serial.print('.');
    }
    Serial.println();
    connected = (WiFi.status() == WL_CONNECTED);
  }

  if (connected) {
    apModeActive = false;
    wasWifiConnected = true;
    Serial.print(F("MyIP: "));
    Serial.println(WiFi.localIP());
    configureNtp();
    scrollMessageBlocking(WiFi.localIP().toString().c_str(), 28);

    // Wait briefly for initial NTP sync
    clr();
    yPos = 0;
    xPos = (LINE_WIDTH - stringWidth("SYNC", font3x7)) / 2;
    printString("SYNC", font3x7);
    refreshAll();
    unsigned long ntpStart = millis();
    while (time(nullptr) < 1700000000 && millis() - ntpStart < 4000) {
      delay(200);
    }
  } else {
    apModeActive = true;
    wasWifiConnected = false;
    lastWifiRetryMs = millis();
    // Use AP+STA when credentials exist so we keep retrying while router boots
    WiFi.mode(hasSsid ? WIFI_AP_STA : WIFI_AP);
    WiFi.softAP("DotMatrixClock-Setup");
    if (hasSsid)
      WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
    Serial.print(F("Setup AP IP: "));
    Serial.println(WiFi.softAPIP());
    scrollMessageBlocking(
        hasSsid ? "RETRY WIFI AP 192.168.4.1" : "SETUP AP 192.168.4.1", 28);
  }

  startWebPortal();
  startMdns();
  initOta();
  initMqtt();
  logEventF("Net up (%s)",
            apModeActive ? "AP" : WiFi.localIP().toString().c_str());
  prevScrValid = false;
}

void handleWifiRecovery() {
  if (cfg.wifiSsid[0] == '\0')
    return;

  bool connectedNow = (WiFi.status() == WL_CONNECTED);

  if (apModeActive) {
    if (connectedNow) {
      // Router came up after boot (e.g. post power cut) — switch cleanly to
      // STA!
      apModeActive = false;
      wasWifiConnected = true;
      WiFi.softAPdisconnect(true);
      WiFi.mode(WIFI_STA);
      startWebPortal();
      configureNtp();
      startMdns();
      initOta();
      resetMqtt();
      triggerWeatherRefresh();
      prevScrValid = false;
      logEventF("WiFi recovered: %s", WiFi.localIP().toString().c_str());
      if (cfg.welcomeEnabled && cfg.welcomeMsg[0] != '\0' && !cfg.sleepMode)
        playWelcomeMessage();
    } else if ((curTime - lastWifiRetryMs) >= WIFI_RETRY_MS) {
      lastWifiRetryMs = curTime;
      WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
      logEvent("Retrying WiFi in background...");
    }
    return;
  }

  if (connectedNow && !wasWifiConnected) {
    wasWifiConnected = true;
    configureNtp();
    startMdns();
#if ENABLE_ALEXA
    if (cfg.alexaEnabled) {
      stopAlexaSsdp();
      startAlexaSsdp();
    }
#endif
    resetMqtt();
    triggerWeatherRefresh();
    prevScrValid = false;
    logEventF("WiFi reconnected: %s", WiFi.localIP().toString().c_str());
  } else if (!connectedNow && wasWifiConnected) {
    wasWifiConnected = false;
    wifiDropCount++;
    lastWifiRetryMs = curTime;
    prevScrValid = false;
    logEvent("WiFi dropped (auto-reconnecting)");
  } else if (!connectedNow && (curTime - lastWifiRetryMs) >= WIFI_RETRY_MS) {
    lastWifiRetryMs = curTime;
    WiFi.reconnect();
  }
}

void applyConfigChanges(bool wifiChanged, bool ntpChanged, bool weatherChanged,
                        bool mqttChanged, bool alexaChanged) {
  if (wifiChanged) {
#if ENABLE_OTA
    otaStarted = false;
#endif
    connectWifiOrStartAp();
  }
  if (ntpChanged && !apModeActive) {
    configureNtp();
  }
  if (weatherChanged) {
    weatherAttempted = false;
    lastWeatherOk = false;
  }
  if (mqttChanged) {
    resetMqtt();
  }
#if ENABLE_ALEXA
  if (alexaChanged) {
    stopAlexaSsdp();
    if (cfg.alexaEnabled && !apModeActive)
      startAlexaSsdp();
  }
#else
  (void)alexaChanged;
#endif
  notifyStateChanged();
}

// === Setup ===

void setup() {
  Serial.begin(115200);
  delay(50);
  Serial.println();
  Serial.println(F("=== BOOT: Dot Matrix Clock ==="));

  initMAX7219();
  lastShutdownState = true;
  lastSentBrightness = 255;
  loadConfig(cfg);

  currentBrightness = cfg.brightness;
  fadeCurrent = cfg.brightness;
  setDisplayIntensity(currentBrightness);
  // Explicitly send shutdown register state on boot
  sendCmdAll(CMD_SHUTDOWN, cfg.sleepMode ? 0 : 1);
  lastShutdownState = (cfg.sleepMode != 0);

  pinMode(TOUCH_PIN, INPUT);
  copyStr(bootResetReason, sizeof(bootResetReason),
          ESP.getResetReason().c_str());
  minFreeHeap = ESP.getFreeHeap();
  lastCycleMs = millis();
  logEvent("Boot: Dot Matrix Clock");

  connectWifiOrStartAp();
  updateTime();
  updateWeather();
  if (cfg.welcomeEnabled && cfg.welcomeMsg[0] != '\0' && !cfg.sleepMode) {
    playWelcomeMessage();
  }
  // Stagger initial forecast fetch by 30s so boot doesn't stall back-to-back
  forecastAttempted = true;
  lastForecastAttemptMillis = millis() - (WEATHER_RETRY_MS * 5UL - 30000UL);
}

// === Feedback ===

void doFlashFeedback(uint8_t level, unsigned long duration) {
  fbLevel = level & 0x0F;
  fbDuration = duration;
  fbStart = millis();
  fbActive = true;
  setDisplayIntensity(fbLevel);
}

void flashHandler() {
  if (!fbActive)
    return;
  if (millis() - fbStart >= fbDuration) {
    fbActive = false;
    lastSentBrightness = 255; // force restore
  }
}

void handleCompletedTaps(uint8_t taps) {
  if (taps == 0)
    return;

  if (cfg.mode == 4) {
    if (taps == 1) {
      setBrightnessLevel((cfg.brightness + 1) & 0x0F, true);
      doFlashFeedback(15, 60);
      DPRINT({
        Serial.print(F("Brightness stepped: "));
        Serial.println(cfg.brightness);
      })
    } else if (taps == 2) {
      switchMode((cfg.mode + 1) % NUM_FACES);
      Serial.println(F("Double-tap: exited brightness face"));
    } else {
      cfg.use24h = cfg.use24h ? 0 : 1;
      markConfigDirty();
      notifyStateChanged();
      enqueueMessage(cfg.use24h ? "24H" : "12H", 1, 0);
      Serial.println(cfg.use24h ? F("Format: 24H") : F("Format: 12H"));
    }
  } else {
    if (taps == 1) {
      switchMode((cfg.mode + 1) % NUM_FACES);
      DPRINT({
        Serial.print(F("Mode cycled to "));
        Serial.println(cfg.mode);
      })
    } else if (taps == 2) {
      setSleepMode(true);
      Serial.println(F("Double-tap: quiet sleep ON"));
    } else {
      enqueueScrollInfo();
      Serial.println(F("Triple-tap: scrolling status info"));
    }
  }
}

// === Main Loop ===

void loop() {
  curTime = millis();
  dots = (curTime % 1000) < 500;
  perfLoopAccum++;
  if ((curTime - perfLoopWindowMs) >= 1000) {
    perfLoopHz = perfLoopAccum;
    perfLoopAccum = 0;
    perfLoopWindowMs = curTime;
    uint32_t fh = ESP.getFreeHeap();
    if (fh < minFreeHeap)
      minFreeHeap = fh;
  }

  // Web portal, captive DNS, Alexa SSDP responder, and WiFi auto-recovery
  handleWifiRecovery();
  handleWebPortalLoop();

#if ENABLE_OTA
  if (otaStarted && cfg.otaEnabled && !apModeActive)
    ArduinoOTA.handle();
#endif
#if ENABLE_MDNS
  if (!apModeActive && WiFi.status() == WL_CONNECTED)
    MDNS.update();
#endif

  // Timer countdown completion check
  if (timerState == 1 && (long)(curTime - timerTargetMs) >= 0) {
    timerRemainingMs = 0;
    timerState = 3;
    if (cfg.sleepMode)
      setSleepMode(false);
    if (cfg.mode != 5)
      switchMode(5);
    logEvent("Timer finished!");
  }

  // Deep sleep window auto-timeout after brief tap-wake
  if (deepSleepTempWake && (long)(curTime - deepSleepWakeUntilMs) >= 0) {
    deepSleepTempWake = false;
  }

  // Touch input & gesture engine
  int raw = digitalRead(TOUCH_PIN);
  bool touched = TOUCH_ACTIVE_HIGH ? (raw == HIGH) : (raw == LOW);

  if (touched != touchWasDown &&
      (curTime - lastTouchMillis) < TOUCH_DEBOUNCE_MS) {
    // ignore bounce
  } else {
    if (touched && !touchWasDown) {
      touchPressStart = curTime;
      lastTouchMillis = curTime;
      touchWasDown = true;
      if (timerState == 3) {
        touchWokeFromSleep = true;
        pendingTaps = 0;
        timerStop();
      } else if (cfg.sleepMode || (inDeepSleepWindow() && !deepSleepTempWake)) {
        touchWokeFromSleep = true;
        pendingTaps = 0;
        if (cfg.sleepMode)
          setSleepMode(false);
        if (inDeepSleepWindow()) {
          deepSleepTempWake = true;
          deepSleepWakeUntilMs =
              curTime + (unsigned long)cfg.deepSleepWakeSec * 1000UL;
        }
        logEvent("Touch wake");
      } else if (pixelArtActive) {
        touchWokeFromSleep = true;
        pendingTaps = 0;
        clearPixelArt();
        logEvent("Pixel art dismissed by touch");
      } else if (marqueeActive && marqueePriority > 0) {
        touchWokeFromSleep = true;
        pendingTaps = 0;
        marqueeActive = false;
        marqueePriority = 0;
        unreadAlert = false;
        prevScrValid = false;
        lastSentBrightness = 255;
        logEvent("Alert dismissed by touch");
        if (msgQCount > 0)
          startNextQueuedMessage();
      } else if (unreadAlert) {
        // Acknowledge persistent unread dot cleanly
        unreadAlert = false;
        prevScrValid = false;
        touchWokeFromSleep = false;
        logEvent("Unread alert acknowledged");
      } else {
        touchWokeFromSleep = false;
      }
    } else if (!touched && touchWasDown) {
      unsigned long pressDuration = curTime - touchPressStart;
      touchWasDown = false;
      lastTouchMillis = curTime;

      if (touchWokeFromSleep) {
        touchWokeFromSleep = false;
      } else if (inBrightnessAdjust) {
        inBrightnessAdjust = false;
        setBrightnessLevel(currentBrightness, true);
        Serial.print(F("Brightness saved: "));
        Serial.println(cfg.brightness);
        doFlashFeedback(15, 80);
      } else if (pressDuration < LONG_PRESS_MS) {
        if (pendingTaps < 3)
          pendingTaps++;
        lastTapReleaseMs = curTime;
      } else {
        pendingTaps = 0;
        if (cfg.mode != 4) {
          currentBrightness = cfg.brightness;
          switchMode(4);
          Serial.println(F("Long-press: jumped to brightness face"));
        }
      }
    } else if (touched && touchWasDown && !touchWokeFromSleep) {
      unsigned long held = curTime - touchPressStart;
      if (!inBrightnessAdjust && held >= LONG_PRESS_MS && cfg.mode == 4) {
        inBrightnessAdjust = true;
        pendingTaps = 0;
        currentBrightness = cfg.brightness;
        lastBrightStep = curTime;
        Serial.println(F("Entered brightness adjust (hold)"));
      }
      if (inBrightnessAdjust && (curTime - lastBrightStep) >= BRIGHT_STEP_MS) {
        lastBrightStep = curTime;
        currentBrightness = (currentBrightness + 1) & 0x0F;
        setDisplayIntensity(currentBrightness);
      }
    }
  }

  // Resolve pending multi-tap sequence once window expires (or immediately on 3
  // taps)
  if (pendingTaps > 0 &&
      (pendingTaps >= 3 || (curTime - lastTapReleaseMs) > MULTI_TAP_MS)) {
    uint8_t taps = pendingTaps;
    pendingTaps = 0;
    handleCompletedTaps(taps);
  }

  // Timers & persistence
  flashHandler();
  flushConfigIfNeeded();
  updateTime();

  // Hourly visual chime (skipped while asleep or during night hours)
  bool isNight = isNightNow();
  if (cfg.hourlyChime && !cfg.sleepMode && !isNight && timeSynced && m == 0 &&
      s == 0 && h24 != lastChimeHour) {
    lastChimeHour = h24;
    chimeActive = true;
    chimeStep = 0;
    lastChimeStep = curTime;
  }
  stepChime();

  // Brightness & power management (with smooth fading & scheduled deep sleep)
  bool deepSleeping = inDeepSleepWindow() && !deepSleepTempWake &&
                      timerState != 3 &&
                      !(marqueeActive && marqueePriority > 0);
  bool displayOff = cfg.sleepMode || deepSleeping;
  bool overrideNight = inBrightnessAdjust || (cfg.mode == 4);
  uint8_t targetBrightness =
      (!overrideNight && isNight) ? cfg.nightBrightness : cfg.brightness;
  if (inBrightnessAdjust)
    targetBrightness = currentBrightness;

  setDisplayPower(!displayOff);
  if ((marqueeActive && marqueePriority > 0) || timerState == 3) {
    if (!displayOff) {
      uint8_t pulse = ((curTime / 250UL) & 1) ? 15 : 4;
      setDisplayIntensity(pulse);
      fadeCurrent = pulse;
    }
  } else if (!displayOff && !fbActive && !chimeActive) {
    if (inBrightnessAdjust || cfg.mode == 4) {
      fadeCurrent = targetBrightness;
      setDisplayIntensity(targetBrightness);
    } else if (fadeCurrent != targetBrightness &&
               (curTime - lastFadeStepMs) >= FADE_STEP_MS) {
      lastFadeStepMs = curTime;
      if (fadeCurrent < targetBrightness)
        fadeCurrent++;
      else
        fadeCurrent--;
      setDisplayIntensity(fadeCurrent);
    } else if (lastSentBrightness == 255) {
      fadeCurrent = targetBrightness;
      setDisplayIntensity(targetBrightness);
    }
  }

  // Periodic pixel-shift offset (-1, 0, +1, 0) for burn-in care
  if (cfg.pixelShift && !displayOff &&
      (curTime - lastPixelShiftMs) >= PIXEL_SHIFT_MS) {
    static const int8_t shiftPattern[4] = {0, 1, 0, -1};
    lastPixelShiftMs = curTime;
    pixelShiftIdx = (pixelShiftIdx + 1) & 0x03;
    pixelShiftOffset = shiftPattern[pixelShiftIdx];
    prevScrValid = false; // trigger safe redraw
  }

  // Daily recurring visual alarms (checked once per minute)
  if (timeSynced && s == 0) {
    int minuteKey = (day * 1440) + (h24 * 60) + m;
    if (minuteKey != lastAlarmFiredKey) {
      for (int i = 0; i < NUM_ALARMS; ++i) {
        const AlarmEntry &al = cfg.alarms[i];
        if (!al.enabled || al.hour != h24 || al.minute != m)
          continue;
        if ((al.daysMask & (1U << (dayOfWeek % 7))) == 0)
          continue;
        lastAlarmFiredKey = minuteKey;
        pixelArtActive = false;
        if (cfg.sleepMode)
          setSleepMode(false);
        if (inDeepSleepWindow()) {
          deepSleepTempWake = true;
          deepSleepWakeUntilMs = curTime + 90000UL;
        }
        enqueueMessage(al.label, 4, 1);
        logEventF("Alarm %d: %s", i + 1, al.label);
        break;
      }
    }
  }

  // Pixel art auto-expiry
  if (pixelArtActive && pixelArtUntilMs != 0 &&
      (long)(curTime - pixelArtUntilMs) >= 0) {
    clearPixelArt();
  }

  // Defer blocking network calls while user is interacting or animating
  bool busyUi = touchWasDown || inBrightnessAdjust || pendingTaps > 0 ||
                transitionActive || marqueeActive || chimeActive ||
                timerState == 3;
  if (!busyUi) {
    updateWeather();
    updateForecast();
  }
  handleMqttLoop(!busyUi);

  // Auto-cycle favorite faces when idle & awake
  if (cfg.cycleEnabled && !displayOff && !busyUi && !pixelArtActive &&
      cfg.mode != 4 && timerState != 1 && timerState != 4) {
    if ((curTime - lastCycleMs) >= (unsigned long)cfg.cycleSec * 1000UL) {
      lastCycleMs = curTime;
      int nxt = nextCycleMode(cfg.mode);
      if (nxt != cfg.mode)
        switchMode(nxt);
    }
  }

  // Display pipeline (skipped when sleeping)
  if (!displayOff) {
    if (marqueeActive) {
      stepMarquee();
    } else if (pixelArtActive) {
      memcpy(scr, pixelArtBuf, SCR_BYTES);
      refreshIfChanged();
    } else if (!stepTransition() && shouldRedraw()) {
      faces[cfg.mode]();
      if (cfg.pixelShift && cfg.mode != 4 && cfg.mode != 6 && cfg.mode < 9 &&
          pixelShiftOffset != 0)
        applySafePixelShift();
      // Subtle persistent corner dot for unread urgent alert (stays pinned)
      if (unreadAlert && ((curTime / 500UL) & 1))
        scr[SCR_BYTES - 1] |= 0x80;
      refreshIfChanged();
    }
  }

  // Non-blocking remote restart (after flushing MQTT/HTTP responses)
  if (pendingRestart && (long)(curTime - restartAtMs) >= 0) {
    saveConfigNow(cfg);
    ESP.restart();
  }

  delay(2);
}

// === Drawing & Animation Helpers ===

void scrollMessageBlocking(const char *msg, int stepDelayMs) {
  char clean[64];
  normalizeMarqueeText(clean, sizeof(clean), msg);
  int w = stringWidth(clean, font3x7);
  if (w <= LINE_WIDTH) {
    clr();
    yPos = 0;
    xPos = (LINE_WIDTH - w) / 2;
    printString(clean, font3x7);
    // Vertically center row-0 text across the 16px display
    for (int x = 0; x < LINE_WIDTH; ++x) {
      uint8_t b = scr[x];
      scr[x] = (uint8_t)(b << 4);
      scr[LINE_WIDTH + x] = (uint8_t)(b >> 4);
    }
    refreshAll();
    delay(1100);
    return;
  }
  for (int startX = LINE_WIDTH; startX >= -w; startX--) {
    clr();
    yPos = 0;
    int cx = startX;
    for (const char *p = clean; *p; ++p) {
      int cw = printCharX((unsigned char)*p, font3x7, cx);
      cx += cw + 1;
      if (cx >= LINE_WIDTH)
        break;
    }
    for (int x = 0; x < LINE_WIDTH; ++x) {
      uint8_t b = scr[x];
      scr[x] = (uint8_t)(b << 4);
      scr[LINE_WIDTH + x] = (uint8_t)(b >> 4);
    }
    refreshAll();
    delay(stepDelayMs);
  }
  memcpy(prevScr, scr, SCR_BYTES);
  prevScrValid = true;
}

static unsigned long getMsgStepMs() {
  if (marqueeSpeedUsed == 0)
    return 60;
  if (marqueeSpeedUsed == 2)
    return 22;
  return 38;
}

static void finishOrRepeatMarquee() {
  if (marqueeRepeatsLeft > 1) {
    marqueeRepeatsLeft--;
    marqueePhase = 0;
    marqueeStep = 0;
    marqueeHoldStart = curTime;
    marqueeX = (marqueeAnimUsed == 1) ? 0 : LINE_WIDTH;
    marqueeDir = (marqueeWidth <= LINE_WIDTH) ? 1 : -1;
    return;
  }
  if (marqueePriority > 0)
    unreadAlert = true;
  marqueeActive = false;
  marqueePriority = 0;
  lastSentBrightness = 255;
  prevScrValid = false;
  if (msgQCount > 0)
    startNextQueuedMessage();
}

bool stepMarquee() {
  if (!marqueeActive)
    return false;
  unsigned long stepMs = getMsgStepMs();
  if ((curTime - lastMarqueeStep) < stepMs)
    return true;
  lastMarqueeStep = curTime;

  bool big2x = (marqueeSizeUsed == 3);
  bool done = false;

  if (marqueeAnimUsed == 0) {
    // 0: Classic Scroll Left
    renderTextRow0ToScr(marqueeBuf, marqueeX, big2x);
    marqueeX--;
    if (marqueeX < -marqueeWidth)
      done = true;
  } else if (marqueeAnimUsed == 1) {
    // 1: Bounce left <-> right (guarantee visible duration even for wide words)
    renderTextRow0ToScr(marqueeBuf, marqueeX, big2x);
    int minX = (marqueeWidth <= LINE_WIDTH) ? 0 : (LINE_WIDTH - marqueeWidth);
    int maxX = (marqueeWidth <= LINE_WIDTH) ? (LINE_WIDTH - marqueeWidth) : 0;
    if (minX == maxX) {
      if (marqueePhase == 0) {
        marqueePhase = 1;
        marqueeHoldStart = curTime;
      } else if ((curTime - marqueeHoldStart) >= 2400UL) {
        done = true;
      }
    } else {
      marqueeX += marqueeDir;
      if (marqueeX >= maxX) {
        marqueeX = maxX;
        marqueeDir = -1;
        marqueeStep++;
      } else if (marqueeX <= minX) {
        marqueeX = minX;
        marqueeDir = 1;
        marqueeStep++;
      }
      int needBounces = (maxX - minX < 10) ? 6 : 3;
      if (marqueeStep >= needBounces)
        done = true;
    }
  } else if (marqueeAnimUsed == 2) {
    // 2: Typewriter reveal (works for Single, TwoLine, and Big2x)
    int len = (int)strlen(marqueeBuf);
    if (marqueePhase == 0) {
      if ((marqueeStep & 1) == 0) {
        int chars = (marqueeStep / 2) + 1;
        if (chars > len)
          chars = len;
        if (marqueeSizeUsed == 2) {
          clr();
          int n0 = (int)strlen(marqueeLine0);
          char t0[24], t1[24];
          int c0 = (chars < n0) ? chars : n0;
          memcpy(t0, marqueeLine0, c0);
          t0[c0] = '\0';
          yPos = 0;
          xPos = alignedX(stringWidth(marqueeLine0, font3x7), marqueeAlignUsed);
          printString(t0, font3x7);
          if (chars > n0) {
            int c1 = chars - n0;
            int n1 = (int)strlen(marqueeLine1);
            if (c1 > n1)
              c1 = n1;
            memcpy(t1, marqueeLine1, c1);
            t1[c1] = '\0';
            yPos = 1;
            xPos =
                alignedX(stringWidth(marqueeLine1, font3x7), marqueeAlignUsed);
            printString(t1, font3x7);
          }
        } else {
          char partial[sizeof(marqueeBuf)];
          int p = (chars < (int)sizeof(partial) - 1)
                      ? chars
                      : ((int)sizeof(partial) - 1);
          memcpy(partial, marqueeBuf, p);
          partial[p] = '\0';
          int sx = alignedX(marqueeWidth, marqueeAlignUsed);
          renderTextRow0ToScr(partial, sx, big2x);
        }
        if (chars >= len) {
          marqueePhase = 1;
          marqueeHoldStart = curTime;
        }
      }
      marqueeStep++;
    } else {
      memcpy(scr, msgBuf, SCR_BYTES);
      if ((curTime - marqueeHoldStart) >= 2000UL)
        done = true;
    }
  } else if (marqueeAnimUsed == 3) {
    // 3: Slide Up (enter -> hold -> exit) with safe shift bounds
    const int H = NUM_PAGES * 8;
    if (marqueePhase == 0) {
      int dy = H - marqueeStep;
      if (dy <= 0) {
        dy = 0;
        marqueePhase = 1;
        marqueeHoldStart = curTime;
        marqueeStep = 0;
      } else {
        marqueeStep++;
      }
      for (int x = 0; x < LINE_WIDTH; ++x) {
        uint16_t col =
            (uint16_t)msgBuf[x] | ((uint16_t)msgBuf[LINE_WIDTH + x] << 8);
        col = (dy >= 16) ? 0 : (uint16_t)(col << dy);
        scr[x] = (uint8_t)(col & 0xFF);
        scr[LINE_WIDTH + x] = (uint8_t)((col >> 8) & 0xFF);
      }
    } else if (marqueePhase == 1) {
      memcpy(scr, msgBuf, SCR_BYTES);
      if ((curTime - marqueeHoldStart) >= 2000UL) {
        marqueePhase = 2;
        marqueeStep = 1;
      }
    } else {
      int dy = marqueeStep;
      for (int x = 0; x < LINE_WIDTH; ++x) {
        uint16_t col =
            (uint16_t)msgBuf[x] | ((uint16_t)msgBuf[LINE_WIDTH + x] << 8);
        col = (dy >= 16) ? 0 : (uint16_t)(col >> dy);
        scr[x] = (uint8_t)(col & 0xFF);
        scr[LINE_WIDTH + x] = (uint8_t)((col >> 8) & 0xFF);
      }
      marqueeStep++;
      if (marqueeStep > H)
        done = true;
    }
  } else if (marqueeAnimUsed == 4) {
    // 4: Static / gentle blink hold (start hold timer on first rendered frame)
    if (marqueePhase == 0) {
      marqueePhase = 1;
      marqueeHoldStart = curTime;
    }
    if (((curTime / 320UL) & 1) == 0)
      memcpy(scr, msgBuf, SCR_BYTES);
    else
      clr();
    if ((curTime - marqueeHoldStart) >= 2400UL)
      done = true;
  } else {
    // 5: Sparkle pixel dissolve in -> hold -> out
    if (marqueePhase == 0 || marqueePhase == 2) {
      int thresh =
          (marqueePhase == 0) ? (marqueeStep * 2) : (32 - marqueeStep * 2);
      for (int page = 0; page < NUM_PAGES; ++page) {
        int base = page * LINE_WIDTH;
        for (int x = 0; x < LINE_WIDTH; ++x) {
          uint8_t out = 0;
          for (int b = 0; b < 8; ++b) {
            int y = page * 8 + b;
            int r = (x * 37 + y * 17 + 11) & 31;
            if (r < thresh)
              out |= (uint8_t)(msgBuf[base + x] & (1U << b));
          }
          scr[base + x] = out;
        }
      }
      marqueeStep++;
      if (marqueeStep >= 17) {
        if (marqueePhase == 0) {
          marqueePhase = 1;
          marqueeHoldStart = curTime;
          marqueeStep = 0;
        } else {
          done = true;
        }
      }
    } else {
      memcpy(scr, msgBuf, SCR_BYTES);
      if ((curTime - marqueeHoldStart) >= 2000UL) {
        marqueePhase = 2;
        marqueeStep = 0;
      }
    }
  }

  if (marqueePriority > 0 && ((curTime / 200UL) & 1)) {
    for (int x = 0; x < LINE_WIDTH; x += 2) {
      scr[x] |= 0x01;
      scr[LINE_WIDTH + x] |= 0x80;
    }
  }
  refreshIfChanged();

  if (done)
    finishOrRepeatMarquee();
  return marqueeActive;
}

void stepChime() {
  if (!chimeActive)
    return;
  if ((curTime - lastChimeStep) < CHIME_STEP_MS)
    return;
  lastChimeStep = curTime;

  // Gentle 3-pulse brightness wave
  static const uint8_t pattern[6] = {15, 3, 15, 3, 12, 0};
  if (chimeStep < 5) {
    setDisplayIntensity(pattern[chimeStep]);
    chimeStep++;
  } else {
    chimeActive = false;
    lastSentBrightness = 255; // restore normal brightness
  }
}

void applySafePixelShift() {
  if (pixelShiftOffset == 0)
    return;
  // Measure actual horizontal margins so shifting never pushes time off-center
  int leftM = 0;
  while (leftM < LINE_WIDTH && scr[leftM] == 0 &&
         scr[LINE_WIDTH + leftM] == 0)
    leftM++;
  if (leftM >= LINE_WIDTH)
    return; // blank screen
  int rightM = 0;
  while (rightM < LINE_WIDTH && scr[LINE_WIDTH - 1 - rightM] == 0 &&
         scr[SCR_BYTES - 1 - rightM] == 0)
    rightM++;

  if (pixelShiftOffset > 0) {
    // Only shift right when it keeps |left - right| <= 1 (e.g. 3/4 -> 4/3)
    if (rightM < 1 || leftM >= rightM)
      return;
    for (int page = 0; page < NUM_PAGES; ++page) {
      int base = page * LINE_WIDTH;
      memmove(scr + base + 1, scr + base, LINE_WIDTH - 1);
      scr[base] = 0;
    }
  } else {
    // Only shift left when it keeps |left - right| <= 1 (never 3/4 -> 2/5)
    if (leftM < 1 || rightM >= leftM)
      return;
    for (int page = 0; page < NUM_PAGES; ++page) {
      int base = page * LINE_WIDTH;
      memmove(scr + base, scr + base + 1, LINE_WIDTH - 1);
      scr[base + LINE_WIDTH - 1] = 0;
    }
  }
}

bool shouldRedraw() {
  static int pMode = -1, pDots = -1, pH = -1, pM = -1, pS = -1;
  static int pDay = -1, pMonth = -1, pYear = -1, pDow = -1;
  static bool pSynced = false, pIsPM = false, pUse24h = false;
  static uint32_t pWeatherVer = UINT32_MAX;
  static uint8_t pShownBright = 255, pWeatherSub = 255, pDateSub = 255;
  static int8_t pShift = 0;
  static int pCondScrollX = 0;
  static uint8_t pIconFrame = 255;
  static uint8_t pAmbientFrame = 255;
  static bool pStale = false;
  static bool pUnreadBlink = false;

  uint8_t shownBright = inBrightnessAdjust ? currentBrightness : cfg.brightness;
  uint8_t weatherSub = (uint8_t)((curTime / 4000UL) % 3);
  uint8_t dateSub = (uint8_t)((curTime / 4000UL) % 2);
  bool unreadBlink = unreadAlert && ((curTime / 500UL) & 1);
  bool isStale = (WiFi.status() != WL_CONNECTED) ||
                 (lastWeatherOkMillis > 0 &&
                  (curTime - lastWeatherOkMillis) > WEATHER_STALE_MS);

  // Advance scrolling condition & animated weather icon on weather face
  if (cfg.mode == 3 && weatherAvailable) {
    if ((curTime - lastIconStep) >= ICON_STEP_MS) {
      lastIconStep = curTime;
      weatherIconFrame = (weatherIconFrame + 1) & 0x03;
    }
    if (weatherSub == 0) {
      if (weatherSub != lastWeatherSubPhase) {
        condScrollX = 0;
        lastCondScrollStep = curTime;
      } else if ((curTime - lastCondScrollStep) >= COND_SCROLL_STEP_MS) {
        lastCondScrollStep = curTime;
        condScrollX++;
      }
    }
  }
  lastWeatherSubPhase = weatherSub;

  // Advance ambient animation frame only for animated modes (~8 fps vs 200
  // fps!)
  bool isAnimMode =
      (cfg.mode == 8 || cfg.mode == 9 || cfg.mode == 12 || cfg.mode == 13 ||
       cfg.mode >= 14 || timerState == 1 || timerState == 4 || timerState == 3);
  if (isAnimMode && (curTime - lastAmbientStepMs) >= 120) {
    lastAmbientStepMs = curTime;
    ambientFrame++;
  }

  bool dirty = !prevScrValid || cfg.mode != pMode || timeSynced != pSynced ||
               dots != pDots || h != pH || m != pM || s != pS || day != pDay ||
               month != pMonth || year != pYear || dayOfWeek != pDow ||
               isPM != pIsPM || (bool)cfg.use24h != pUse24h ||
               weatherVersion != pWeatherVer || shownBright != pShownBright ||
               weatherSub != pWeatherSub || dateSub != pDateSub ||
               pixelShiftOffset != pShift || condScrollX != pCondScrollX ||
               (cfg.mode == 3 && weatherIconFrame != pIconFrame) ||
               (isAnimMode && ambientFrame != pAmbientFrame) ||
               unreadBlink != pUnreadBlink || isStale != pStale;
  if (!dirty)
    return false;

  pMode = cfg.mode;
  pSynced = timeSynced;
  pDots = dots;
  pH = h;
  pM = m;
  pS = s;
  pDay = day;
  pMonth = month;
  pYear = year;
  pDow = dayOfWeek;
  pIsPM = isPM;
  pUse24h = (bool)cfg.use24h;
  pWeatherVer = weatherVersion;
  pShownBright = shownBright;
  pWeatherSub = weatherSub;
  pDateSub = dateSub;
  pShift = pixelShiftOffset;
  pCondScrollX = condScrollX;
  pIconFrame = weatherIconFrame;
  pAmbientFrame = ambientFrame;
  pUnreadBlink = unreadBlink;
  pStale = isStale;
  return true;
}

void startSlideTransition(void (*oldFace)(), void (*newFace)()) {
  if (transitionActive) {
    memcpy(tbufA, scr, SCR_BYTES);
  } else {
    clr();
    oldFace();
    memcpy(tbufA, scr, SCR_BYTES);
  }
  clr();
  newFace();
  memcpy(tbufB, scr, SCR_BYTES);

  memcpy(scr, tbufA, SCR_BYTES);
  transitionShift = 1;
  lastTransitionStep = millis();
  transitionActive = true;
}

bool stepTransition() {
  if (!transitionActive)
    return false;
  if ((curTime - lastTransitionStep) >= TRANSITION_STEP_MS) {
    lastTransitionStep = curTime;
    const int cols = LINE_WIDTH;
    const int rows = NUM_PAGES;

    if (transitionShift >= cols) {
      memcpy(scr, tbufB, SCR_BYTES);
      refreshIfChanged();
      transitionActive = false;
      return false;
    }

    int shift = transitionShift;
    if (cfg.transitionStyle == 4) {
      // Dissolve / pseudo-random pixel scatter
      for (int page = 0; page < rows; ++page) {
        int base = page * cols;
        for (int x = 0; x < cols; ++x) {
          uint8_t out = 0;
          for (int b = 0; b < 8; ++b) {
            int y = page * 8 + b;
            int thresh = ((x * 37 + y * 17 + 13) % cols);
            uint8_t bit = (uint8_t)(1U << b);
            out |= (shift >= thresh) ? (tbufB[base + x] & bit)
                                     : (tbufA[base + x] & bit);
          }
          scr[base + x] = out;
        }
      }
    } else if (cfg.transitionStyle == 5) {
      // Checkerboard 2x2 tile flip
      int phase = (shift * 3) / cols; // 0, 1, 2
      for (int page = 0; page < rows; ++page) {
        int base = page * cols;
        for (int x = 0; x < cols; ++x) {
          uint8_t out = 0;
          for (int b = 0; b < 8; ++b) {
            int y = page * 8 + b;
            int tile = (((x >> 1) + (y >> 1)) & 1);
            bool useB = (phase >= 2) || (phase == 1 && tile == 0);
            uint8_t bit = (uint8_t)(1U << b);
            out |= useB ? (tbufB[base + x] & bit) : (tbufA[base + x] & bit);
          }
          scr[base + x] = out;
        }
      }
    } else if (cfg.transitionStyle == 6) {
      // Vertical Slide Up (16 rows over cols ticks)
      int vShift = (shift * 16) / cols;
      for (int x = 0; x < cols; ++x) {
        uint16_t colA = (uint16_t)tbufA[x] | ((uint16_t)tbufA[cols + x] << 8);
        uint16_t colB = (uint16_t)tbufB[x] | ((uint16_t)tbufB[cols + x] << 8);
        uint16_t out = (uint16_t)((colA >> vShift) | (colB << (16 - vShift)));
        scr[x] = (uint8_t)(out & 0xFF);
        scr[cols + x] = (uint8_t)((out >> 8) & 0xFF);
      }
    } else if (cfg.transitionStyle == 3) {
      // Curtain / split-reveal from center outward
      int half = (shift * (cols / 2)) / cols;
      int mid = cols / 2;
      int left = mid - half;
      int right = mid + half;
      for (int page = 0; page < rows; ++page) {
        int base = page * cols;
        for (int x = 0; x < cols; ++x) {
          if (x >= left && x < right)
            scr[base + x] = tbufB[base + x];
          else
            scr[base + x] = tbufA[base + x];
        }
        if (left >= 0 && left < cols)
          scr[base + left] = 0xFF;
        if (right >= 0 && right < cols)
          scr[base + right] = 0xFF;
      }
    } else if (cfg.transitionStyle == 1) {
      for (int page = 0; page < rows; ++page) {
        int base = page * cols;
        memcpy(scr + base, tbufB + base, shift);
        if (shift < cols)
          scr[base + shift] = 0xFF;
        if (shift + 1 < cols)
          memcpy(scr + base + shift + 1, tbufA + base + shift + 1,
                 cols - shift - 1);
      }
    } else if (cfg.transitionStyle == 2) {
      for (int x = 0; x < cols; ++x) {
        int colStart = ((x * 7 + 3) % 13);
        int progress = shift - colStart;
        if (progress <= 0) {
          scr[x] = tbufA[x];
          scr[cols + x] = tbufA[cols + x];
        } else if (progress >= 16) {
          scr[x] = tbufB[x];
          scr[cols + x] = tbufB[cols + x];
        } else {
          uint16_t maskB = (uint16_t)((1UL << progress) - 1);
          uint16_t maskA = (uint16_t)(~maskB);
          uint16_t drop = (uint16_t)(1U << (progress - 1));
          uint16_t colA = (uint16_t)tbufA[x] | ((uint16_t)tbufA[cols + x] << 8);
          uint16_t colB = (uint16_t)tbufB[x] | ((uint16_t)tbufB[cols + x] << 8);
          uint16_t out = (colA & maskA) | (colB & maskB) | drop;
          scr[x] = (uint8_t)(out & 0xFF);
          scr[cols + x] = (uint8_t)((out >> 8) & 0xFF);
        }
      }
    } else {
      int copyA = cols - shift;
      for (int page = 0; page < rows; ++page) {
        int base = page * cols;
        if (copyA > 0)
          memcpy(scr + base, tbufA + base + shift, copyA);
        if (shift > 0)
          memcpy(scr + base + copyA, tbufB + base, shift);
      }
    }
    refreshIfChanged();
    transitionShift++;
  }
  return true;
}

// === Faces ===

void drawNoSyncFace() {
  clr();
  yPos = 0;
  xPos = (LINE_WIDTH - stringWidth("--", digits5x8rn)) / 2;
  printString("--", digits5x8rn);
  yPos = 1;
  const char *label = apModeActive ? "AP" : "SYNC";
  xPos = (LINE_WIDTH - stringWidth(label, font3x7)) / 2;
  printString(label, font3x7);
}

void drawTime0() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();
  yPos = 0;

  char hBuf[4], mBuf[4];
  if (cfg.use24h)
    snprintf(hBuf, sizeof(hBuf), "%02d", h24);
  else
    snprintf(hBuf, sizeof(hBuf), "%d", h);
  snprintf(mBuf, sizeof(mBuf), "%02d", m);

  // Use digits7x16 when it fits inside LINE_WIDTH; fall back to digits5x16rn
  // for wide 24h hours (e.g. 00:00, 23:59) so nothing ever clips.
  const uint8_t *numFont = digits7x16;
  int colonW = charWidth(':', digits5x16rn);
  int wH = stringWidth(hBuf, numFont);
  int wM = stringWidth(mBuf, numFont);
  int totalW = wH + 1 + colonW + 1 + wM;
  if (totalW > LINE_WIDTH) {
    numFont = digits5x16rn;
    wH = stringWidth(hBuf, numFont);
    wM = stringWidth(mBuf, numFont);
    totalW = wH + 1 + colonW + 1 + wM;
  }

  xPos = (LINE_WIDTH - totalW) / 2;
  if (xPos < 0)
    xPos = 0;
  printString(hBuf, numFont);

  if (dots)
    printCharX(':', digits5x16rn, xPos);
  xPos += colonW + 1;

  printString(mBuf, numFont);
}

void drawTime1() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();
  yPos = 0;

  char hBuf[4], mBuf[4], sBuf[4];
  if (cfg.use24h)
    snprintf(hBuf, sizeof(hBuf), "%02d", h24);
  else
    snprintf(hBuf, sizeof(hBuf), "%d", h);
  snprintf(mBuf, sizeof(mBuf), "%02d", m);
  snprintf(sBuf, sizeof(sBuf), "%02d", s);

  int colonW = charWidth(':', digits5x16rn);
  int wH = stringWidth(hBuf, digits5x16rn);
  int wM = stringWidth(mBuf, digits5x16rn);
  int wS = stringWidth("00", font3x7);

  // Use 1px spacing around colon when it fits; tighten to 0px for wide 24h
  // hours
  int colonPad = 1;
  int totalW = wH + colonPad + colonW + colonPad + wM + 1 + wS;
  if (totalW > LINE_WIDTH) {
    colonPad = 0;
    totalW = wH + colonPad + colonW + colonPad + wM + 1 + wS;
  }

  xPos = (LINE_WIDTH - totalW) / 2;
  if (xPos < 0)
    xPos = 0;
  printString(hBuf, digits5x16rn);
  if (colonPad == 0)
    xPos -= 1; // remove trailing space added by printString
  if (dots)
    printCharX(':', digits5x16rn, xPos);
  xPos += colonW + colonPad;

  printString(mBuf, digits5x16rn);

  int secX = xPos;
  printString(sBuf, font3x7);

  if (!cfg.use24h) {
    const char *ap = isPM ? "P" : "A";
    int apW = stringWidth(ap, font3x7);
    yPos = 1;
    xPos = secX + (wS - apW) / 2;
    printString(ap, font3x7);
  }
}

void drawTime2() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();
  yPos = 0;
  if (cfg.use24h) {
    snprintf(txt, sizeof(txt), "%02d", h24);
    xPos = 0;
  } else {
    snprintf(txt, sizeof(txt), "%d", h);
    xPos = (h > 9) ? 0 : 2;
  }
  printString(txt, digits5x8rn);
  if (dots)
    printCharX(':', digits5x8rn, xPos);
  xPos += (cfg.use24h || h > 9) ? 1 : 2;
  snprintf(txt, sizeof(txt), "%02d", m);
  printString(txt, digits5x8rn);
  snprintf(txt, sizeof(txt), "%02d", s);
  printString(txt, digits3x5);

  yPos = 1;
  if (month >= 1 && month <= 12) {
    bool showWeekday = (((curTime / 4000UL) % 2) == 1);
    if (showWeekday) {
      snprintf(txt, sizeof(txt), "%s %d", dayNames[dayOfWeek % 7], day);
    } else {
      snprintf(txt, sizeof(txt), "%d&%s&%d", day, monthNames[month - 1],
               year - 2000);
    }
    xPos = (LINE_WIDTH - stringWidth(txt, font3x7)) / 2;
    if (xPos < 0)
      xPos = 0;
    printString(txt, font3x7);
  } else {
    xPos = (LINE_WIDTH - stringWidth("NO DATE", font3x7)) / 2;
    printString("NO DATE", font3x7);
  }
  for (int i = 0; i < LINE_WIDTH; i++)
    scr[LINE_WIDTH + i] <<= 1;
}

void drawWeatherIcon(int x, uint8_t frame) {
  uint8_t icon[8] = {0};

  if (strcasestr(weatherCond, "THUNDER") != nullptr) {
    static const uint8_t base[8] = {0x0C, 0x1E, 0x1F, 0x1F,
                                    0x1E, 0x1E, 0x0C, 0x00};
    memcpy(icon, base, 8);
    if ((frame & 1) == 0) {
      icon[2] |= 0x40;
      icon[3] |= 0xA0;
      icon[4] |= 0x20;
    }
  } else if (strcasestr(weatherCond, "RAIN") != nullptr ||
             strcasestr(weatherCond, "DRIZZLE") != nullptr) {
    static const uint8_t cloud[8] = {0x0C, 0x1E, 0x1F, 0x1F,
                                     0x1E, 0x1E, 0x0C, 0x00};
    memcpy(icon, cloud, 8);
    uint8_t dropBit = (uint8_t)(0x20 << (frame & 1));
    icon[1] |= dropBit;
    icon[3] |= (uint8_t)(0x20 << ((frame + 1) & 1));
    icon[5] |= dropBit;
  } else if (strcasestr(weatherCond, "SNOW") != nullptr) {
    static const uint8_t cloud[8] = {0x0C, 0x1E, 0x1F, 0x1F,
                                     0x1E, 0x1E, 0x0C, 0x00};
    memcpy(icon, cloud, 8);
    uint8_t shift = frame & 1;
    icon[1 + shift] |= 0x40;
    icon[4 - shift] |= 0x80;
  } else if (strcasestr(weatherCond, "CLOUD") != nullptr ||
             strcasestr(weatherCond, "HAZE") != nullptr ||
             strcasestr(weatherCond, "MIST") != nullptr ||
             strcasestr(weatherCond, "FOG") != nullptr ||
             strcasestr(weatherCond, "SMOKE") != nullptr) {
    static const uint8_t c0[8] = {0x30, 0x78, 0x7C, 0x7E,
                                  0x7E, 0x7C, 0x38, 0x00};
    static const uint8_t c1[8] = {0x00, 0x30, 0x78, 0x7C,
                                  0x7E, 0x7E, 0x7C, 0x38};
    memcpy(icon, (frame & 1) ? c1 : c0, 8);
  } else {
    static const uint8_t s0[8] = {0x08, 0x00, 0x1C, 0x7F,
                                  0x3E, 0x1C, 0x00, 0x08};
    static const uint8_t s1[8] = {0x22, 0x00, 0x1C, 0x3E,
                                  0x3E, 0x1C, 0x00, 0x22};
    memcpy(icon, (frame & 1) ? s1 : s0, 8);
  }

  for (int i = 0; i < 8; ++i) {
    int col = x + i;
    if (col >= 0 && col < LINE_WIDTH)
      scr[col] = icon[i];
  }
}

void drawTempFace() {
  clr();

  if (!weatherAvailable || isnan(weatherTemp)) {
    yPos = 0;
    xPos = (LINE_WIDTH - stringWidth("--", digits5x8rn)) / 2;
    printString("--", digits5x8rn);
    yPos = 1;
    xPos = (LINE_WIDTH - stringWidth("WAIT", font3x7)) / 2;
    printString("WAIT", font3x7);
    return;
  }

  int t = (int)roundf(weatherTemp);
  char numOnly[8];
  snprintf(numOnly, sizeof(numOnly), "%d", t);

  const char *unit = (strcmp(cfg.owmUnits, "metric") == 0) ? "*C" : "*F";
  int wNum = stringWidth(numOnly, digits5x8rn);
  int wUnit = stringWidth(unit, font3x7);
  int spacer = 1;
  int tempW = wNum + spacer + wUnit;

  const int iconW = 8;
  const int iconGap = 2;
  bool showIcon = (iconW + iconGap + tempW) <= LINE_WIDTH;
  int totalW = showIcon ? (iconW + iconGap + tempW) : tempW;

  int startX = (LINE_WIDTH - totalW) / 2;
  if (startX < 0)
    startX = 0;
  yPos = 0;
  if (showIcon) {
    drawWeatherIcon(startX, weatherIconFrame);
    startX += iconW + iconGap;
  }
  xPos = startX;
  printString(numOnly, digits5x8rn);
  xPos = startX + wNum + spacer;
  printString(unit, font3x7);

  // Row 1 cycles every 4s: condition, humidity, feels-like, Hi/Lo (+ rain
  // alert)
  uint8_t phases = forecastAvailable ? (forecastRainSoon ? 5 : 4) : 3;
  uint8_t sub = (uint8_t)((curTime / 4000UL) % phases);
  char line2[32];
  if (sub == 0) {
    normalizeMarqueeText(line2, sizeof(line2), weatherCond);
  } else if (sub == 1 && weatherHumidity >= 0) {
    snprintf(line2, sizeof(line2), "RH %d", weatherHumidity);
  } else if (sub == 2 && !isnan(weatherFeelsLike)) {
    snprintf(line2, sizeof(line2), "FL %d%s", (int)roundf(weatherFeelsLike),
             unit);
  } else if (sub == 3 && forecastAvailable) {
    snprintf(line2, sizeof(line2), "H%d L%d", (int)roundf(forecastMax),
             (int)roundf(forecastMin));
  } else if (sub == 4 && forecastRainSoon) {
    snprintf(line2, sizeof(line2), "RAIN 12H");
  } else {
    normalizeMarqueeText(line2, sizeof(line2), weatherCond);
  }

  yPos = 1;
  int wLine = stringWidth(line2, font3x7);
  if (wLine <= LINE_WIDTH) {
    xPos = (LINE_WIDTH - wLine) / 2;
    printString(line2, font3x7);
  } else {
    // Smooth scrolling for long conditions (e.g. THUNDERSTORM)
    int span = wLine + LINE_WIDTH;
    int offset = condScrollX % span;
    int cx = LINE_WIDTH - offset;
    for (const char *p = line2; *p; ++p) {
      int cw = printCharX((unsigned char)*p, font3x7, cx);
      cx += cw + 1;
      if (cx >= LINE_WIDTH)
        break;
    }
  }

  // Subtle top-right stale/offline pixel indicator & top-left raindrop alert
  bool isStale = (WiFi.status() != WL_CONNECTED) ||
                 (lastWeatherOkMillis > 0 &&
                  (curTime - lastWeatherOkMillis) > WEATHER_STALE_MS);
  if (isStale)
    scr[LINE_WIDTH - 1] |= 0x01;
  if (forecastRainSoon && ((curTime / 700UL) & 1))
    scr[0] |= 0x01;
}

void drawTimerFace() {
  clr();
  unsigned long showMs = timerRemainingMs;
  const char *label = "READY";
  if (timerState == 1) {
    long rem = (long)(timerTargetMs - curTime);
    showMs = (rem > 0) ? (unsigned long)rem : 0;
    label = "RUN";
  } else if (timerState == 2) {
    label = "PAUSE";
  } else if (timerState == 3) {
    showMs = 0;
    label = ((curTime / 250UL) & 1) ? "DONE" : "TAP";
  } else if (timerState == 4) {
    showMs = stopwatchElapsedMs + (curTime - stopwatchStartMs);
    label = "SW";
  } else if (timerState == 5) {
    showMs = stopwatchElapsedMs;
    label = "STOP";
  }

  unsigned long totalSec = showMs / 1000UL;
  int mm = (int)(totalSec / 60UL);
  int ss = (int)(totalSec % 60UL);
  if (mm > 99)
    mm = 99;

  snprintf(txt, sizeof(txt), "%02d:%02d", mm, ss);
  int wTime =
      stringWidth("00", digits5x8rn) * 2 + 1 + charWidth(':', digits5x8rn) + 1;
  int colonW = charWidth(':', digits5x8rn);
  yPos = 0;
  xPos = (LINE_WIDTH - wTime) / 2;
  if (xPos < 0)
    xPos = 0;
  char mb[4], sb[4];
  snprintf(mb, sizeof(mb), "%02d", mm);
  snprintf(sb, sizeof(sb), "%02d", ss);
  printString(mb, digits5x8rn);
  if (dots || timerState != 1)
    printCharX(':', digits5x8rn, xPos);
  xPos += colonW + 1;
  printString(sb, digits5x8rn);

  yPos = 1;
  xPos = (LINE_WIDTH - stringWidth(label, font3x7)) / 2;
  if (xPos < 0)
    xPos = 0;
  printString(label, font3x7);
}

void drawBinaryFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();
  int digits[6] = {h24 / 10, h24 % 10, m / 10, m % 10, s / 10, s % 10};
  static const uint8_t colX[6] = {2, 6, 12, 16, 22, 26};
  // 4 BCD rows (bits 3,2,1,0 = values 8,4,2,1) rendered as crisp 2x2 blocks
  for (int i = 0; i < 6; ++i) {
    int d = digits[i];
    int x = colX[i];
    uint8_t p0 = 0, p1 = 0;
    if (d & 8)
      p0 |= 0x06; // rows 1..2
    if (d & 4)
      p0 |= 0x60; // rows 5..6
    if (d & 2)
      p1 |= 0x06; // rows 9..10
    if (d & 1)
      p1 |= 0x60; // rows 13..14
    scr[x] |= p0;
    scr[x + 1] |= p0;
    scr[LINE_WIDTH + x] |= p1;
    scr[LINE_WIDTH + x + 1] |= p1;
  }
}

void drawBarsFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();
  drawBold5x10TimeRow0();

  // 3 cleanly separated full-width progress bars below bold 5x10 time
  int dayBar = ((h24 * 60 + m) * LINE_WIDTH) / 1440;
  int hrBar = ((m * 60 + s) * LINE_WIDTH) / 3600;
  int secBar = (s * LINE_WIDTH) / 60;
  for (int x = 0; x < LINE_WIDTH; ++x) {
    if (x < dayBar || (x == 0 && dayBar == 0))
      setPx(x, 11);
    if (x < hrBar || (x == 0 && hrBar == 0))
      setPx(x, 13);
    if (x < secBar)
      setPx(x, 15);
  }
  // Pulsing live head pixel on the seconds bar
  if (dots && secBar < LINE_WIDTH)
    setPx(secBar, 15);
  // Subtle right-end anchor ticks on empty bars
  setPx(LINE_WIDTH - 1, 11);
  setPx(LINE_WIDTH - 1, 13);
}

int daysUntilEvent() {
  if (!timeSynced)
    return -1;
  time_t now = time(nullptr);
  struct tm *lt = localtime(&now);
  if (!lt)
    return -1;
  struct tm cur = *lt;
  cur.tm_hour = 0;
  cur.tm_min = 0;
  cur.tm_sec = 0;
  cur.tm_isdst = -1;
  time_t today0 = mktime(&cur);

  struct tm ev = cur;
  ev.tm_mon = cfg.eventMonth - 1;
  ev.tm_mday = cfg.eventDay;
  ev.tm_year = cur.tm_year;
  ev.tm_isdst = -1;
  time_t evTime = mktime(&ev);
  if (evTime < today0) {
    ev.tm_year += 1;
    evTime = mktime(&ev);
  }
  long diff = (long)(evTime - today0);
  return (int)((diff + 43200L) / 86400L);
}

void drawEventFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();
  int days = daysUntilEvent();

  char lbl[12];
  normalizeMarqueeText(lbl, sizeof(lbl), cfg.eventLabel);
  yPos = 0;
  xPos = (LINE_WIDTH - stringWidth(lbl, font3x7)) / 2;
  if (xPos < 0)
    xPos = 0;
  printString(lbl, font3x7);

  char sub[12];
  if (days == 0) {
    snprintf(sub, sizeof(sub), "TODAY");
    // Animated fireworks pixel sparkles around edges
    for (int i = 0; i < 6; ++i) {
      int fx = (ambientFrame * 5 + i * 7) % LINE_WIDTH;
      int fy = (ambientFrame * 3 + i * 5) % 16;
      if (fx < 3 || fx >= LINE_WIDTH - 3)
        scr[(fy >> 3) * LINE_WIDTH + fx] |= (uint8_t)(1U << (fy & 7));
    }
  } else if (days > 0) {
    snprintf(sub, sizeof(sub), "%d D", days);
  } else {
    snprintf(sub, sizeof(sub), "--");
  }
  yPos = 1;
  xPos = (LINE_WIDTH - stringWidth(sub, font3x7)) / 2;
  if (xPos < 0)
    xPos = 0;
  printString(sub, font3x7);
}

void drawMatrixFace() {
  clr();
  // Richer multi-speed falling digital rain across full width
  for (int x = 0; x < LINE_WIDTH; ++x) {
    if ((x & 1) == 1 && (x % 3) != 0)
      continue; // balanced density so rain reads clearly
    uint8_t speed = (uint8_t)(1 + ((x * 5 + 3) % 3));
    uint8_t head = (uint8_t)((ambientFrame * speed + (x * 7)) % 22);
    int tail = (x % 4 == 0) ? 5 : 3;
    for (int t = 0; t < tail; ++t) {
      int y = (int)head - t;
      if (y >= 0 && y < 16) {
        // Dotted flicker in tail for authentic falling stream feel
        if (t == 0 || ((y + ambientFrame + x) & 1) == 0 || t == 1)
          setPx(x, y);
      }
    }
  }
  // Full-height 16px bold HH:MM punching through with 1px dark halo
  overlayBigTime16Cutout();
}

void setPx(int x, int y) {
  if (x >= 0 && x < LINE_WIDTH && y >= 0 && y < (NUM_PAGES * 8))
    scr[(y >> 3) * LINE_WIDTH + x] |= (uint8_t)(1U << (y & 7));
}

void clrPx(int x, int y) {
  if (x >= 0 && x < LINE_WIDTH && y >= 0 && y < (NUM_PAGES * 8))
    scr[(y >> 3) * LINE_WIDTH + x] &= (uint8_t)~(1U << (y & 7));
}

void togPx(int x, int y) {
  if (x >= 0 && x < LINE_WIDTH && y >= 0 && y < (NUM_PAGES * 8))
    scr[(y >> 3) * LINE_WIDTH + x] ^= (uint8_t)(1U << (y & 7));
}

static bool getBufPx(const byte *buf, int x, int y) {
  if (x < 0 || x >= LINE_WIDTH || y < 0 || y >= (NUM_PAGES * 8))
    return false;
  return (buf[(y >> 3) * LINE_WIDTH + x] & (uint8_t)(1U << (y & 7))) != 0;
}

static void drawBold5x10TimeRow0() {
  yPos = 0;
  char hb[4], mb[4];
  if (cfg.use24h)
    snprintf(hb, sizeof(hb), "%02d", h24);
  else
    snprintf(hb, sizeof(hb), "%d", h);
  snprintf(mb, sizeof(mb), "%02d", m);

  int colonW = charWidth(':', digits5x10);
  int wH = stringWidth(hb, digits5x10);
  int wM = stringWidth(mb, digits5x10);
  int totalW = wH + 1 + colonW + 1 + wM;
  xPos = (LINE_WIDTH - totalW) / 2;
  if (xPos < 0)
    xPos = 0;
  printString(hb, digits5x10);
  if (dots)
    printCharX(':', digits5x10, xPos);
  xPos += colonW + 1;
  printString(mb, digits5x10);
}

static void overlayTextShifted(const char *str, const uint8_t *font, int sx,
                               int sy) {
  byte saved[SCR_BYTES];
  memcpy(saved, scr, SCR_BYTES);
  memset(scr, 0, SCR_BYTES);
  yPos = 0;
  xPos = sx;
  printString(str, font);
  byte tmp[SCR_BYTES];
  memcpy(tmp, scr, SCR_BYTES);
  memcpy(scr, saved, SCR_BYTES);
  for (int x = 0; x < LINE_WIDTH; ++x) {
    uint16_t col = (uint16_t)tmp[x] | ((uint16_t)tmp[LINE_WIDTH + x] << 8);
    if (sy > 0)
      col <<= sy;
    else if (sy < 0)
      col >>= (-sy);
    scr[x] |= (uint8_t)(col & 0xFF);
    scr[LINE_WIDTH + x] |= (uint8_t)((col >> 8) & 0xFF);
  }
}

// Overlay full-height 16px bold HH:MM with a 1px dark halo cutout
static void overlayBigTime16Cutout() {
  if (!timeSynced)
    return;
  byte bg[SCR_BYTES];
  memcpy(bg, scr, SCR_BYTES);
  memset(scr, 0, SCR_BYTES);

  char hb[4], mb[4];
  if (cfg.use24h)
    snprintf(hb, sizeof(hb), "%02d", h24);
  else
    snprintf(hb, sizeof(hb), "%d", h);
  snprintf(mb, sizeof(mb), "%02d", m);

  int colonW = charWidth(':', digits5x16rn);
  int wH = stringWidth(hb, digits5x16rn);
  int wM = stringWidth(mb, digits5x16rn);
  int totalW = wH + 1 + colonW + 1 + wM;
  int sx = (LINE_WIDTH - totalW) / 2;
  if (sx < 0)
    sx = 0;
  yPos = 0;
  xPos = sx;
  printString(hb, digits5x16rn);
  if (dots)
    printCharX(':', digits5x16rn, xPos);
  xPos += colonW + 1;
  printString(mb, digits5x16rn);

  byte fg[SCR_BYTES];
  memcpy(fg, scr, SCR_BYTES);
  memcpy(scr, bg, SCR_BYTES);

  // Carve 1px dark halo around every lit digit pixel so background never bleeds
  for (int y = 0; y < 16; ++y) {
    for (int x = 0; x < LINE_WIDTH; ++x) {
      if (getBufPx(fg, x, y)) {
        for (int dy = -1; dy <= 1; ++dy) {
          for (int dx = -1; dx <= 1; ++dx)
            clrPx(x + dx, y + dy);
        }
      }
    }
  }
  for (int i = 0; i < SCR_BYTES; ++i)
    scr[i] |= fg[i];
}

void drawLinePx(int x0, int y0, int x1, int y1) {
  int dx = abs(x1 - x0), sx = (x0 < x1) ? 1 : -1;
  int dy = -abs(y1 - y0), sy = (y0 < y1) ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    setPx(x0, y0);
    if (x0 == x1 && y0 == y1)
      break;
    int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
}

void drawAnalogFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();

  // Crisp 15x15 analog dial centered at (7, 7)
  const int cx = 7, cy = 7;
  static const int8_t dialPts[][2] = {{7, 0},   {4, 1},  {10, 1},  {1, 4},
                                      {13, 4},  {0, 7},  {14, 7},  {1, 10},
                                      {13, 10}, {4, 13}, {10, 13}, {7, 14},
                                      {2, 2},   {12, 2}, {2, 12},  {12, 12}};
  for (size_t i = 0; i < sizeof(dialPts) / sizeof(dialPts[0]); ++i)
    setPx(dialPts[i][0], dialPts[i][1]);

  // Hour hand (length 3.2) and Minute hand (length 5.3)
  float hAng = ((float)(h24 % 12) + (float)m / 60.0f) * (2.0f * PI / 12.0f) -
               (PI / 2.0f);
  float mAng =
      ((float)m + (float)s / 60.0f) * (2.0f * PI / 60.0f) - (PI / 2.0f);
  float sAng = (float)s * (2.0f * PI / 60.0f) - (PI / 2.0f);
  drawLinePx(cx, cy, cx + (int)roundf(cosf(hAng) * 3.1f),
             cy + (int)roundf(sinf(hAng) * 3.1f));
  drawLinePx(cx, cy, cx + (int)roundf(cosf(mAng) * 5.2f),
             cy + (int)roundf(sinf(mAng) * 5.2f));
  // Orbiting second pip just inside rim
  if (dots)
    setPx(cx + (int)roundf(cosf(sAng) * 6.0f),
          cy + (int)roundf(sinf(sAng) * 6.0f));
  setPx(cx, cy);

  // Bold stacked HH (rows 0..6) and MM (rows 9..15) using digits6x7 on right
  char hb[4], mb[4];
  if (cfg.use24h)
    snprintf(hb, sizeof(hb), "%02d", h24);
  else
    snprintf(hb, sizeof(hb), "%02d", h);
  snprintf(mb, sizeof(mb), "%02d", m);

  overlayTextShifted(hb, digits6x7, 18, 0);
  overlayTextShifted(mb, digits6x7, 18, 9);

  if (dots) {
    setPx(16, 7);
    setPx(16, 8);
  }
}

void drawStackedFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();

  char hb[4], mb[4], sb[4];
  if (cfg.use24h)
    snprintf(hb, sizeof(hb), "%02d", h24);
  else
    snprintf(hb, sizeof(hb), "%02d", h);
  snprintf(mb, sizeof(mb), "%02d", m);
  snprintf(sb, sizeof(sb), "%02d", s);

  // Bold stacked HH (rows 0..6) & MM (rows 9..15) on left (x = 1..13)
  overlayTextShifted(hb, digits6x7, 1, 0);
  overlayTextShifted(mb, digits6x7, 1, 9);

  // Ticking vertical divider between HH/MM and big SS
  if (dots) {
    setPx(15, 5);
    setPx(15, 10);
  }
  setPx(15, 7);
  setPx(15, 8);

  // Big 5x10 seconds on right (x = 18..28, centered y = 2..11)
  overlayTextShifted(sb, digits5x10, 18, 2);

  // Live seconds bar directly beneath SS (x = 18..28, row 14..15)
  int barW = (s * 11) / 59;
  for (int i = 0; i <= barW && i < 11; ++i)
    setPx(18 + i, 14);
  // Subtle baseline track
  setPx(18, 15);
  setPx(23, 15);
  setPx(28, 15);

  // Tiny PM indicator in upper-right corner (12h mode)
  if (!cfg.use24h && isPM) {
    setPx(30, 0);
    setPx(31, 0);
    setPx(31, 1);
  }
}

void drawBounceFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();
  char hb[4], mb[4];
  if (cfg.use24h)
    snprintf(hb, sizeof(hb), "%02d", h24);
  else
    snprintf(hb, sizeof(hb), "%d", h);
  snprintf(mb, sizeof(mb), "%02d", m);

  int colonW = charWidth(':', digits5x10);
  int wH = stringWidth(hb, digits5x10);
  int wM = stringWidth(mb, digits5x10);
  int totalW = wH + 1 + colonW + 1 + wM;
  int maxX = LINE_WIDTH - totalW;
  if (maxX < 0)
    maxX = 0;
  const int maxY = 6; // 16 - 10

  // Smooth triangle-wave bounce across full 32x16 matrix (bold 5x10 time!)
  int step = (int)(ambientFrame / 2);
  int px = (maxX > 0) ? (step % (maxX * 2)) : 0;
  if (px > maxX)
    px = maxX * 2 - px;
  int py = (step + 2) % (maxY * 2);
  if (py > maxY)
    py = maxY * 2 - py;

  yPos = 0;
  xPos = px;
  printString(hb, digits5x10);
  if (dots)
    printCharX(':', digits5x10, xPos);
  xPos += colonW + 1;
  printString(mb, digits5x10);

  if (py > 0) {
    for (int x = 0; x < LINE_WIDTH; ++x) {
      uint16_t col = (uint16_t)scr[x] | ((uint16_t)scr[LINE_WIDTH + x] << 8);
      col <<= py;
      scr[x] = (uint8_t)(col & 0xFF);
      scr[LINE_WIDTH + x] = (uint8_t)((col >> 8) & 0xFF);
    }
  }
  // Wall-bounce impact spark pixels
  if (px == 0)
    setPx(0, py + 4);
  if (px == maxX && maxX > 0)
    setPx(LINE_WIDTH - 1, py + 4);
  if (py == 0)
    setPx(px + totalW / 2, 0);
  if (py == maxY)
    setPx(px + totalW / 2, 15);
}

void drawSkylineFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();
  drawBold5x10TimeRow0();

  // 10 lively 5-row equalizer columns (y = 11..15) with peak-hold dots
  for (int i = 0; i < 10; ++i) {
    int bx = 1 + i * 3;
    uint8_t v = (uint8_t)((ambientFrame * 3 + i * 7 + s * 2) % 10);
    int barH = (v < 5) ? (v + 1) : (9 - v); // 1..4..5 px
    if (barH > 4)
      barH = 4;
    for (int r = 0; r < barH; ++r) {
      setPx(bx, 15 - r);
      setPx(bx + 1, 15 - r);
    }
    // Floating peak-hold dot hovering 1px above bar
    int peakY = 15 - barH - ((ambientFrame + i) & 1);
    if (peakY < 11)
      peakY = 11;
    setPx(bx, peakY);
    setPx(bx + 1, peakY);
  }
}

void drawEcgFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();
  drawBold5x10TimeRow0();

  // Hospital-monitor ECG sweep across y = 11..15 (baseline = 14) with erase gap
  static const int8_t ecgWave[16] = {0,  0, -1, 0, 1, -3, 1, 0,
                                     -1, 0, 0,  0, 0, 0,  0, 0};
  int headX = (int)(ambientFrame % LINE_WIDTH);
  int prevY = 14;
  for (int x = 0; x < LINE_WIDTH; ++x) {
    // 3px dark sweep gap right ahead of moving phosphor head
    int ahead = (x - headX + LINE_WIDTH) % LINE_WIDTH;
    int y = 14 + ecgWave[x & 0x0F];
    if (y < 11)
      y = 11;
    if (y > 15)
      y = 15;
    if (ahead >= 1 && ahead <= 3) {
      prevY = y;
      continue;
    }
    if (x == 0 || ahead == 4)
      setPx(x, y);
    else
      drawLinePx(x - 1, prevY, x, y);
    prevY = y;
  }
  // Extra-bright double-pixel sweep cursor
  int hy = 14 + ecgWave[headX & 0x0F];
  if (hy < 11)
    hy = 11;
  if (hy > 15)
    hy = 15;
  setPx(headX, hy);
  if (hy > 11)
    setPx(headX, hy - 1);
}

void drawPacmanFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();
  drawBold5x10TimeRow0();

  // 5x5 Pac-Man + chasing 5x5 Ghost eating pellets across y = 11..15
  int pacX = (int)(ambientFrame % (LINE_WIDTH + 16)) - 6;
  int ghostX = pacX - 8;

  // Power pellets ahead of Pac-Man
  for (int x = 2; x < LINE_WIDTH; x += 4) {
    if (x > pacX + 3)
      setPx(x, 13);
  }
  // 5x5 chomping Pac-Man
  static const uint8_t openM[5] = {0x0E, 0x1F, 0x1B, 0x11, 0x00};
  static const uint8_t shutM[5] = {0x0E, 0x1F, 0x1F, 0x1F, 0x0E};
  const uint8_t *spr = (ambientFrame & 1) ? openM : shutM;
  for (int i = 0; i < 5; ++i) {
    int cx = pacX + i;
    if (cx >= 0 && cx < LINE_WIDTH)
      scr[LINE_WIDTH + cx] |= (uint8_t)(spr[i] << 3); // rows 11..15
  }
  // 5x5 Ghost with animated wavy feet chasing behind
  static const uint8_t ghostA[5] = {0x1E, 0x0D, 0x1F, 0x0D, 0x1E};
  static const uint8_t ghostB[5] = {0x0E, 0x1D, 0x0F, 0x1D, 0x0E};
  const uint8_t *gs = (ambientFrame & 1) ? ghostA : ghostB;
  for (int i = 0; i < 5; ++i) {
    int cx = ghostX + i;
    if (cx >= 0 && cx < LINE_WIDTH)
      scr[LINE_WIDTH + cx] |= (uint8_t)(gs[i] << 3); // rows 11..15
  }
}

void drawHourglassFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();

  // Crisp 11px-wide hourglass outline on left (x = 1..11, y = 0..15)
  for (int x = 1; x <= 11; ++x) {
    setPx(x, 0);
    setPx(x, 15);
  }
  drawLinePx(1, 1, 6, 7);
  drawLinePx(11, 1, 6, 7);
  drawLinePx(6, 8, 1, 14);
  drawLinePx(6, 8, 11, 14);

  // Sand level drains top -> bottom across the minute (s = 0..59)
  int fillRows = (s * 5) / 60; // 0..4 rows filled in bottom bulb
  for (int row = 0; row < (5 - fillRows); ++row) {
    int y = 6 - row;
    int half = row;
    for (int dx = -half; dx <= half; ++dx)
      setPx(6 + dx, y);
  }
  for (int row = 0; row <= fillRows; ++row) {
    int y = 14 - row;
    int half = 4 - row;
    if (half < 0)
      half = 0;
    for (int dx = -half; dx <= half; ++dx)
      setPx(6 + dx, y);
  }
  // Animated falling sand grain stream in neck
  setPx(6, 8 + (ambientFrame & 1));
  if (dots && fillRows < 4)
    setPx(6, 10 + (ambientFrame & 1));

  // Bold stacked HH (rows 0..6) and MM (rows 9..15) using digits6x7 on right
  char hb[4], mb[4];
  if (cfg.use24h)
    snprintf(hb, sizeof(hb), "%02d", h24);
  else
    snprintf(hb, sizeof(hb), "%02d", h);
  snprintf(mb, sizeof(mb), "%02d", m);
  overlayTextShifted(hb, digits6x7, 17, 0);
  overlayTextShifted(mb, digits6x7, 17, 9);
}

void drawPongFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();

  // Dashed full-height center net
  for (int y = 0; y < 16; y += 2)
    setPx(15, y);

  // BIG bold 5x10 scores: HH on left (x = 2..12) and MM on right (x = 18..28)
  char hb[4], mb[4];
  if (cfg.use24h)
    snprintf(hb, sizeof(hb), "%02d", h24);
  else
    snprintf(hb, sizeof(hb), "%02d", h);
  snprintf(mb, sizeof(mb), "%02d", m);
  overlayTextShifted(hb, digits5x10, 2, 3);
  overlayTextShifted(mb, digits5x10, 18, 3);

  // Full-court bouncing ball (x = 1..30, y = 0..15)
  int spanX = 29;
  int bx = (int)(ambientFrame % (spanX * 2));
  if (bx > spanX)
    bx = spanX * 2 - bx;
  bx += 1;
  int spanY = 15;
  int by = (int)((ambientFrame + 5) % (spanY * 2));
  if (by > spanY)
    by = spanY * 2 - by;

  // XOR ball so it stays unmistakable crossing dark space OR bright digits
  togPx(bx, by);

  // Auto-tracking 4px paddles at x = 0 & x = 31 spanning full 16px court
  int ly = constrain((bx < 16 ? by - 1 : 6), 0, 12);
  int ry = constrain((bx >= 16 ? by - 1 : 6), 0, 12);
  for (int i = 0; i < 4; ++i) {
    setPx(0, ly + i);
    setPx(LINE_WIDTH - 1, ry + i);
  }
}

void drawWaveFace() {
  if (!timeSynced) {
    drawNoSyncFace();
    return;
  }
  clr();
  drawBold5x10TimeRow0();

  // Rolling sine ocean wave across y = 11..15 with sparkling foam crests
  float speed = (!isnan(weatherWind) && weatherWind > 5.0f) ? 0.9f : 0.48f;
  float phase = (float)ambientFrame * speed;
  for (int x = 0; x < LINE_WIDTH; ++x) {
    int y = 13 + (int)roundf(sinf((float)x * 0.42f + phase) * 1.6f);
    if (y < 11)
      y = 11;
    if (y > 15)
      y = 15;
    for (int fy = y; fy < 16; ++fy) {
      // Subtle shimmer holes in deep water so wave motion pops
      if (fy == y || ((x + fy + ambientFrame) & 3) != 0)
        setPx(x, fy);
    }
  }
}

void drawStarfieldFace() {
  clr();
  // 16-ray 3D warp starfield radiating from center (16, 8) with outer streaks
  for (int i = 0; i < 16; ++i) {
    float ang = (float)i * (2.0f * PI / 16.0f);
    float dist = (float)((ambientFrame * 2 + i * 3) % 18);
    int sx = 16 + (int)roundf(cosf(ang) * dist);
    int sy = 8 + (int)roundf(sinf(ang) * (dist * 0.55f));
    setPx(sx, sy);
    if (dist > 9.0f) {
      int sx2 = 16 + (int)roundf(cosf(ang) * (dist - 1.5f));
      int sy2 = 8 + (int)roundf(sinf(ang) * ((dist - 1.5f) * 0.55f));
      setPx(sx2, sy2);
    }
  }
  // Full-height 16px bold HH:MM floating with crisp 1px halo cutout
  overlayBigTime16Cutout();
}

void drawBrightnessFace() {
  clr();
  uint8_t shownBright = inBrightnessAdjust ? currentBrightness : cfg.brightness;

  char label[12];
  snprintf(label, sizeof(label), "BRI %d", shownBright);
  yPos = 0;
  xPos = (LINE_WIDTH - stringWidth(label, font3x7)) / 2;
  if (xPos < 0)
    xPos = 0;
  printString(label, font3x7);

  int barWidth =
      constrain(map(shownBright, 0, 15, 0, LINE_WIDTH), 0, LINE_WIDTH);
  for (int col = 0; col < LINE_WIDTH; ++col) {
    scr[LINE_WIDTH + col] = (col < barWidth) ? 0x3C : 0x00;
  }
}

// === Font helpers (4-byte header: fwd, fht, offs, last; stride = 1 + fht8 *
// fwd) ===

int charWidth(unsigned char c, const uint8_t *font) {
  int fwd = pgm_read_byte(font);
  int fht = pgm_read_byte(font + 1);
  int offs = pgm_read_byte(font + 2);
  int last = pgm_read_byte(font + 3);
  if (c < offs || c > last)
    return 0;
  c -= offs;
  int fht8 = (fht + 7) / 8;
  return pgm_read_byte(font + 4 + c * (fht8 * fwd + 1));
}

int stringWidth(const char *s, const uint8_t *font) {
  int wd = 0;
  while (*s)
    wd += 1 + charWidth((unsigned char)*s++, font);
  return wd > 0 ? wd - 1 : 0;
}

int printCharX(unsigned char ch, const uint8_t *font, int x) {
  int fwd = pgm_read_byte(font);
  int fht = pgm_read_byte(font + 1);
  int offs = pgm_read_byte(font + 2);
  int last = pgm_read_byte(font + 3);
  if (ch < offs || ch > last)
    return 0;
  ch -= offs;
  int fht8 = (fht + 7) / 8;
  font += 4 + ch * (fht8 * fwd + 1);
  int w = pgm_read_byte(font);
  for (int j = 0; j < fht8; j++) {
    int page = j + yPos;
    if (page < 0 || page >= NUM_PAGES)
      continue;
    int rowBase = LINE_WIDTH * page;
    for (int i = 0; i < w; i++) {
      int col = x + i;
      if (col >= 0 && col < LINE_WIDTH)
        scr[rowBase + col] = pgm_read_byte(font + 1 + fht8 * i + j);
    }
    int gapCol = x + w;
    if (gapCol >= 0 && gapCol < LINE_WIDTH)
      scr[rowBase + gapCol] = 0;
  }
  return w;
}

void printChar(unsigned char c, const uint8_t *font) {
  if (xPos >= LINE_WIDTH)
    return;
  int w = printCharX(c, font, xPos);
  xPos += w + 1;
}

void printString(const char *s, const uint8_t *font) {
  while (*s)
    printChar((unsigned char)*s++, font);
}

// === Time & Weather ===

void updateTime() {
  static time_t lastEpoch = 0;
  time_t now = time(nullptr);
  if (now < 1700000000) {
    timeSynced = false;
    lastEpoch = 0;
    return;
  }
  if (now == lastEpoch)
    return;

  struct tm *ti = localtime(&now);
  if (!ti) {
    timeSynced = false;
    lastEpoch = 0;
    return;
  }

  lastEpoch = now;
  timeSynced = true;
  h24 = ti->tm_hour;
  m = ti->tm_min;
  s = ti->tm_sec;
  day = ti->tm_mday;
  month = ti->tm_mon + 1;
  year = ti->tm_year + 1900;
  dayOfWeek = ti->tm_wday;

  isPM = (h24 >= 12);
  int displayHour = h24 % 12;
  if (displayHour == 0)
    displayHour = 12;
  h = displayHour;
}

static void urlEncodeParam(char *dst, size_t dstSize, const char *src) {
  static const char hex[] = "0123456789ABCDEF";
  size_t j = 0;
  for (size_t i = 0; src[i] != '\0' && j + 1 < dstSize; ++i) {
    unsigned char c = (unsigned char)src[i];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
        c == '~' || c == ',') {
      dst[j++] = (char)c;
    } else if (j + 4 <= dstSize) {
      dst[j++] = '%';
      dst[j++] = hex[(c >> 4) & 0x0F];
      dst[j++] = hex[c & 0x0F];
    } else {
      break;
    }
  }
  dst[j] = '\0';
}

void updateWeather() {
  if (apModeActive || WiFi.status() != WL_CONNECTED || cfg.owmApiKey[0] == '\0')
    return;

  unsigned long now = millis();
  if (weatherAttempted) {
    unsigned long waitMs = lastWeatherOk ? WEATHER_UPDATE_MS : WEATHER_RETRY_MS;
    if ((now - lastWeatherAttemptMillis) < waitMs)
      return;
  }

  weatherAttempted = true;
  lastWeatherAttemptMillis = now;
  lastWeatherOk = false;

  WiFiClient client;
  HTTPClient http;
  http.setTimeout(3000);
  http.setReuse(false);
  http.useHTTP10(true);

  char encCity[96];
  urlEncodeParam(encCity, sizeof(encCity), cfg.owmCity);
  char url[256];
  snprintf_P(url, sizeof(url),
             PSTR("http://api.openweathermap.org/data/2.5/"
                  "weather?q=%s&units=%s&appid=%s"),
             encCity, cfg.owmUnits, cfg.owmApiKey);

  if (!http.begin(client, url)) {
    DPRINT(Serial.println(F("Weather: http.begin failed"));)
    return;
  }

  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK) {
    static StaticJsonDocument<160> filter;
    static bool filterInit = false;
    if (!filterInit) {
      filter["main"]["temp"] = true;
      filter["main"]["feels_like"] = true;
      filter["main"]["humidity"] = true;
      filter["wind"]["speed"] = true;
      filter["weather"][0]["main"] = true;
      filter["sys"]["sunrise"] = true;
      filter["sys"]["sunset"] = true;
      filterInit = true;
    }

    StaticJsonDocument<384> doc;
    DeserializationError err = deserializeJson(
        doc, http.getStream(), DeserializationOption::Filter(filter));
    if (!err && !doc.overflowed()) {
      JsonVariant tempVar = doc["main"]["temp"];
      if (!tempVar.isNull()) {
        weatherTemp = tempVar.as<float>();
        weatherFeelsLike = doc["main"]["feels_like"] | weatherTemp;
        weatherHumidity = doc["main"]["humidity"] | -1;
        weatherWind = doc["wind"]["speed"] | NAN;
        weatherSunrise = doc["sys"]["sunrise"] | (long)0;
        weatherSunset = doc["sys"]["sunset"] | (long)0;

        const char *c = doc["weather"][0]["main"] | "N/A";
        copyStr(weatherCond, sizeof(weatherCond), c);

        weatherAvailable = true;
        lastWeatherOk = true;
        lastWeatherOkMillis = now;
        weatherVersion++;
        notifyMqttStateDirty();
        logEventF("Weather: %.1f %s RH%d", weatherTemp, weatherCond,
                  weatherHumidity);
      }
    } else {
      logEventF("Weather JSON err: %s", err.c_str());
    }
  } else {
    logEventF("Weather HTTP err: %d", httpCode);
  }

  http.end();
}

void updateForecast() {
  if (apModeActive || WiFi.status() != WL_CONNECTED || cfg.owmApiKey[0] == '\0')
    return;

  unsigned long now = millis();
  if (forecastAttempted &&
      (now - lastForecastAttemptMillis) <
          (forecastAvailable ? FORECAST_UPDATE_MS : WEATHER_RETRY_MS * 5UL)) {
    return;
  }
  forecastAttempted = true;
  lastForecastAttemptMillis = now;

  WiFiClient client;
  HTTPClient http;
  http.setTimeout(3000);
  http.setReuse(false);
  http.useHTTP10(true);

  char encCity[96];
  urlEncodeParam(encCity, sizeof(encCity), cfg.owmCity);
  char url[264];
  snprintf_P(url, sizeof(url),
             PSTR("http://api.openweathermap.org/data/2.5/"
                  "forecast?q=%s&units=%s&cnt=4&appid=%s"),
             encCity, cfg.owmUnits, cfg.owmApiKey);

  if (!http.begin(client, url))
    return;

  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK) {
    static StaticJsonDocument<160> filter;
    static bool filterInit = false;
    if (!filterInit) {
      filter["list"][0]["main"]["temp_min"] = true;
      filter["list"][0]["main"]["temp_max"] = true;
      filter["list"][0]["weather"][0]["id"] = true;
      filterInit = true;
    }

    StaticJsonDocument<512> doc;
    DeserializationError err = deserializeJson(
        doc, http.getStream(), DeserializationOption::Filter(filter));
    if (!err && !doc.overflowed()) {
      JsonArray arr = doc["list"].as<JsonArray>();
      float lo = 999.0f, hi = -999.0f;
      bool rain = false;
      bool any = false;
      for (JsonObject item : arr) {
        if (!item["main"]["temp_min"].isNull()) {
          float v = item["main"]["temp_min"].as<float>();
          if (v < lo)
            lo = v;
          any = true;
        }
        if (!item["main"]["temp_max"].isNull()) {
          float v = item["main"]["temp_max"].as<float>();
          if (v > hi)
            hi = v;
          any = true;
        }
        int wid = item["weather"][0]["id"] | 800;
        if (wid >= 200 && wid < 600)
          rain = true;
      }
      if (any) {
        forecastMin = lo;
        forecastMax = hi;
        forecastRainSoon = rain;
        forecastAvailable = true;
        weatherVersion++;
        logEventF("Forecast: H%.0f L%.0f%s", hi, lo, rain ? " RAIN" : "");
      }
    } else {
      logEventF("Forecast JSON err: %s", err.c_str());
    }
  } else {
    logEventF("Forecast HTTP err: %d", httpCode);
  }
  http.end();
}
