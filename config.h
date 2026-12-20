#pragma once
#include <Arduino.h>
#include <EEPROM.h>
#include "secrets.h"

// Feature flags (set to 0 to disable a module at compile time)
#ifndef ENABLE_OTA
#define ENABLE_OTA 1
#endif
#ifndef ENABLE_ALEXA
#define ENABLE_ALEXA 1
#endif
#ifndef ENABLE_MQTT
#define ENABLE_MQTT 1
#endif

#ifndef ENABLE_WEB_UPDATE
#define ENABLE_WEB_UPDATE 1
#endif
#ifndef ENABLE_MDNS
#define ENABLE_MDNS 1
#endif

#define EEPROM_SIZE 768
#define CFG_MAGIC 0x434C4B32UL // "CLK2"
#define CFG_VERSION 8
#define NUM_ALARMS 3

struct AlarmEntry {
  uint8_t enabled;   // 0 or 1
  uint8_t hour;      // 0..23
  uint8_t minute;    // 0..59
  uint8_t daysMask;  // bit 0=Sun .. bit 6=Sat (0x7F = every day)
  char label[12];    // short matrix text e.g. "WAKE UP"
};

struct AppConfig {
  uint32_t magic;
  uint8_t version;

  // WiFi
  char wifiSsid[33];
  char wifiPass[65];

  // Weather
  char owmApiKey[40];
  char owmCity[40];
  char owmUnits[10]; // "metric" or "imperial"

  // Clock / Display
  float utcOffset;
  char tzString[48];        // POSIX TZ string (e.g. "IST-5:30", "EST5EDT,M3.2.0,M11.1.0")
  uint8_t mode;             // 0..19
  uint8_t transitionStyle;  // 0=Slide, 1=Wipe, 2=Matrix, 3=Curtain, 4=Dissolve, 5=Checker, 6=SlideUp
  uint8_t brightness;       // 0..15 day brightness
  uint8_t nightBrightness;  // 0..15 night brightness
  uint8_t nightEnabled;     // 0 or 1
  uint8_t sunAutoDim;       // 1 = use real sunrise/sunset from OWM
  uint8_t nightStartHour;   // 0..23
  uint8_t nightEndHour;     // 0..23
  uint8_t deepSleepEnabled; // 0 or 1 (screen completely off during window)
  uint8_t deepSleepStartHour;
  uint8_t deepSleepEndHour;
  uint8_t deepSleepWakeSec; // brief wake duration on tap (5..60s)
  uint8_t use24h;           // 0 = 12h, 1 = 24h
  uint8_t hourlyChime;      // 0 or 1
  uint8_t pixelShift;       // 0 or 1
  uint8_t sleepMode;        // 0 = awake, 1 = screen off

  // Special occasion countdown
  uint8_t eventMonth;       // 1..12
  uint8_t eventDay;         // 1..31
  char eventLabel[10];      // e.g. "NYE", "BDAY"

  // Boot welcome message & message display options
  uint8_t welcomeEnabled;   // 0 or 1
  char welcomeMsg[40];      // e.g. "WELCOME"
  uint8_t welcomeAnim;      // 0=Scroll, 1=Bounce, 2=Typewriter, 3=SlideUp, 4=Static/Blink, 5=Sparkle
  uint8_t welcomeSize;      // 0=Auto, 1=Single, 2=TwoLine, 3=Big2x
  uint8_t welcomeSpeed;     // 0=Slow, 1=Normal, 2=Fast
  uint8_t welcomeAlign;     // 0=Left, 1=Center, 2=Right
  uint8_t msgAnim;          // 0=Scroll, 1=Bounce, 2=Typewriter, 3=SlideUp, 4=Static/Blink, 5=Sparkle
  uint8_t msgSize;          // 0=Auto, 1=Single(Centered), 2=TwoLine, 3=Big2x
  uint8_t msgSpeed;         // 0=Slow, 1=Normal, 2=Fast
  uint8_t msgAlign;         // 0=Left, 1=Center, 2=Right

  // Web portal optional PIN (blank = no auth)
  char webPin[16];

  // OTA & Alexa
  uint8_t otaEnabled;
  char otaHostname[24];
  uint8_t alexaEnabled;
  char alexaName[24];

  // MQTT / Home Assistant
  uint8_t mqttEnabled;
  char mqttHost[48];
  uint16_t mqttPort;
  char mqttUser[32];
  char mqttPass[48];
  char mqttPrefix[24];

  // Auto-cycle face playlist
  uint8_t cycleEnabled;   // 0 or 1
  uint16_t cycleSec;      // 10..600 seconds per face
  uint32_t cycleMask;     // bitmask for modes 0..19

  // Daily recurring visual alarms
  AlarmEntry alarms[NUM_ALARMS];

  uint16_t checksum;
};

// Exact v7 prefix layout for lossless EEPROM migration (v7 -> v8)
struct AppConfigV7 {
  uint32_t magic;
  uint8_t version;
  char wifiSsid[33];
  char wifiPass[65];
  char owmApiKey[40];
  char owmCity[40];
  char owmUnits[10];
  float utcOffset;
  char tzString[48];
  uint8_t mode;
  uint8_t transitionStyle;
  uint8_t brightness;
  uint8_t nightBrightness;
  uint8_t nightEnabled;
  uint8_t sunAutoDim;
  uint8_t nightStartHour;
  uint8_t nightEndHour;
  uint8_t deepSleepEnabled;
  uint8_t deepSleepStartHour;
  uint8_t deepSleepEndHour;
  uint8_t deepSleepWakeSec;
  uint8_t use24h;
  uint8_t hourlyChime;
  uint8_t pixelShift;
  uint8_t sleepMode;
  uint8_t eventMonth;
  uint8_t eventDay;
  char eventLabel[10];
  uint8_t welcomeEnabled;
  char welcomeMsg[40];
  uint8_t welcomeAnim;
  uint8_t welcomeSize;
  uint8_t welcomeSpeed;
  uint8_t welcomeAlign;
  uint8_t msgAnim;
  uint8_t msgSize;
  uint8_t msgSpeed;
  uint8_t msgAlign;
  char webPin[16];
  uint8_t otaEnabled;
  char otaHostname[24];
  uint8_t alexaEnabled;
  char alexaName[24];
  uint8_t mqttEnabled;
  char mqttHost[48];
  uint16_t mqttPort;
  char mqttUser[32];
  char mqttPass[48];
  char mqttPrefix[24];
  uint16_t checksum;
};

static uint16_t computeConfigChecksum(const AppConfig &c) {
  const uint8_t *p = reinterpret_cast<const uint8_t *>(&c);
  size_t len = offsetof(AppConfig, checksum);
  uint16_t sum = 0x5A3C;
  for (size_t i = 0; i < len; ++i) {
    sum = (uint16_t)((sum * 33) ^ p[i]);
  }
  return sum;
}

static void copyStr(char *dst, size_t dstSize, const char *src) {
  if (!dst || dstSize == 0)
    return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  strncpy(dst, src, dstSize - 1);
  dst[dstSize - 1] = '\0';
}

static_assert(sizeof(AppConfig) <= EEPROM_SIZE, "AppConfig exceeds EEPROM_SIZE");

static void setAlarmSlot(AlarmEntry &a, uint8_t en, uint8_t h, uint8_t m,
                         uint8_t days, const char *lbl) {
  a.enabled = en;
  a.hour = h;
  a.minute = m;
  a.daysMask = days;
  copyStr(a.label, sizeof(a.label), lbl);
}

static void setNewFeatureDefaults(AppConfig &c) {
  c.cycleEnabled = 0;
  c.cycleSec = 30;
  c.cycleMask = 0x000F8E0FUL; // curated bold faces + weather
  setAlarmSlot(c.alarms[0], 0, 7, 0, 0x3E, "WAKE UP");
  setAlarmSlot(c.alarms[1], 0, 13, 0, 0x7F, "LUNCH");
  setAlarmSlot(c.alarms[2], 0, 22, 30, 0x7F, "SLEEP");
}

static void setConfigDefaults(AppConfig &c) {
  memset(&c, 0, sizeof(c));
  c.magic = CFG_MAGIC;
  c.version = CFG_VERSION;

  copyStr(c.wifiSsid, sizeof(c.wifiSsid), ssid);
  copyStr(c.wifiPass, sizeof(c.wifiPass), password);
  copyStr(c.owmApiKey, sizeof(c.owmApiKey), OWM_API_KEY);
  copyStr(c.owmCity, sizeof(c.owmCity), "Mhow,IN");
  copyStr(c.owmUnits, sizeof(c.owmUnits), "metric");

  c.utcOffset = 5.50f;
  copyStr(c.tzString, sizeof(c.tzString), "IST-5:30");
  c.mode = 0;
  c.transitionStyle = 0;
  c.brightness = 8;
  c.nightBrightness = 5;
  c.nightEnabled = 1;
  c.sunAutoDim = 0;
  c.nightStartHour = 18; // 18:00 (adjust via web UI or change to 22)
  c.nightEndHour = 6;    // 06:00
  c.deepSleepEnabled = 0;
  c.deepSleepStartHour = 0;
  c.deepSleepEndHour = 6;
  c.deepSleepWakeSec = 10;
  c.use24h = 0;
  c.hourlyChime = 1;
  c.pixelShift = 1;
  c.sleepMode = 0;
  c.eventMonth = 12;
  c.eventDay = 31;
  copyStr(c.eventLabel, sizeof(c.eventLabel), "NYE");
  c.welcomeEnabled = 1;
  copyStr(c.welcomeMsg, sizeof(c.welcomeMsg), "WELCOME");
  c.welcomeAnim = 3;  // Slide Up looks crisp on boot
  c.welcomeSize = 0;  // Auto-Fit (Big 2x for short words)
  c.welcomeSpeed = 1; // Normal
  c.welcomeAlign = 1; // Center
  c.msgAnim = 0;
  c.msgSize = 0;
  c.msgSpeed = 1;
  c.msgAlign = 1; // Center
  copyStr(c.webPin, sizeof(c.webPin), "");

  c.otaEnabled = 1;
  copyStr(c.otaHostname, sizeof(c.otaHostname), "dot-matrix-clock");
  c.alexaEnabled = 1;
  copyStr(c.alexaName, sizeof(c.alexaName), "Clock");

  c.mqttEnabled = 0;
  copyStr(c.mqttHost, sizeof(c.mqttHost), "");
  c.mqttPort = 1883;
  copyStr(c.mqttUser, sizeof(c.mqttUser), "");
  copyStr(c.mqttPass, sizeof(c.mqttPass), "");
  copyStr(c.mqttPrefix, sizeof(c.mqttPrefix), "dotclock");

  setNewFeatureDefaults(c);

  c.checksum = computeConfigChecksum(c);
}

static void sanitizeConfig(AppConfig &c) {
  c.wifiSsid[sizeof(c.wifiSsid) - 1] = '\0';
  c.wifiPass[sizeof(c.wifiPass) - 1] = '\0';
  c.owmApiKey[sizeof(c.owmApiKey) - 1] = '\0';
  c.owmCity[sizeof(c.owmCity) - 1] = '\0';
  if (strcmp(c.owmUnits, "imperial") != 0)
    copyStr(c.owmUnits, sizeof(c.owmUnits), "metric");

  if (c.utcOffset < -12.0f || c.utcOffset > 14.0f || isnan(c.utcOffset))
    c.utcOffset = 5.50f;
  c.tzString[sizeof(c.tzString) - 1] = '\0';
  if (c.mode > 19)
    c.mode = 0;
  if (c.transitionStyle > 6)
    c.transitionStyle = 0;
  if (c.brightness > 15)
    c.brightness = 8;
  if (c.nightBrightness > 15)
    c.nightBrightness = 5;
  c.nightEnabled = c.nightEnabled ? 1 : 0;
  c.sunAutoDim = c.sunAutoDim ? 1 : 0;
  c.nightStartHour %= 24;
  c.nightEndHour %= 24;
  c.deepSleepEnabled = c.deepSleepEnabled ? 1 : 0;
  c.deepSleepStartHour %= 24;
  c.deepSleepEndHour %= 24;
  if (c.deepSleepWakeSec < 3 || c.deepSleepWakeSec > 120)
    c.deepSleepWakeSec = 10;
  c.use24h = c.use24h ? 1 : 0;
  c.hourlyChime = c.hourlyChime ? 1 : 0;
  c.pixelShift = c.pixelShift ? 1 : 0;
  c.sleepMode = c.sleepMode ? 1 : 0;
  if (c.eventMonth < 1 || c.eventMonth > 12)
    c.eventMonth = 12;
  if (c.eventDay < 1 || c.eventDay > 31)
    c.eventDay = 31;
  c.eventLabel[sizeof(c.eventLabel) - 1] = '\0';
  if (c.eventLabel[0] == '\0')
    copyStr(c.eventLabel, sizeof(c.eventLabel), "NYE");
  c.welcomeEnabled = c.welcomeEnabled ? 1 : 0;
  c.welcomeMsg[sizeof(c.welcomeMsg) - 1] = '\0';
  if (c.welcomeMsg[0] == '\0')
    copyStr(c.welcomeMsg, sizeof(c.welcomeMsg), "WELCOME");
  if (c.welcomeAnim > 5)
    c.welcomeAnim = 3;
  if (c.welcomeSize > 3)
    c.welcomeSize = 0;
  if (c.welcomeSpeed > 2)
    c.welcomeSpeed = 1;
  if (c.welcomeAlign > 2)
    c.welcomeAlign = 1;
  if (c.msgAnim > 5)
    c.msgAnim = 0;
  if (c.msgSize > 3)
    c.msgSize = 0;
  if (c.msgSpeed > 2)
    c.msgSpeed = 1;
  if (c.msgAlign > 2)
    c.msgAlign = 1;
  c.webPin[sizeof(c.webPin) - 1] = '\0';

  c.otaEnabled = c.otaEnabled ? 1 : 0;
  c.otaHostname[sizeof(c.otaHostname) - 1] = '\0';
  if (c.otaHostname[0] == '\0')
    copyStr(c.otaHostname, sizeof(c.otaHostname), "dot-matrix-clock");
  c.alexaEnabled = c.alexaEnabled ? 1 : 0;
  c.alexaName[sizeof(c.alexaName) - 1] = '\0';
  if (c.alexaName[0] == '\0')
    copyStr(c.alexaName, sizeof(c.alexaName), "Clock");

  c.mqttEnabled = c.mqttEnabled ? 1 : 0;
  c.mqttHost[sizeof(c.mqttHost) - 1] = '\0';
  if (c.mqttPort == 0)
    c.mqttPort = 1883;
  c.mqttUser[sizeof(c.mqttUser) - 1] = '\0';
  c.mqttPass[sizeof(c.mqttPass) - 1] = '\0';
  c.mqttPrefix[sizeof(c.mqttPrefix) - 1] = '\0';
  size_t plen = strlen(c.mqttPrefix);
  while (plen > 0 && c.mqttPrefix[plen - 1] == '/') {
    c.mqttPrefix[--plen] = '\0';
  }
  if (c.mqttPrefix[0] == '\0')
    copyStr(c.mqttPrefix, sizeof(c.mqttPrefix), "dotclock");

  c.cycleEnabled = c.cycleEnabled ? 1 : 0;
  if (c.cycleSec < 5 || c.cycleSec > 600)
    c.cycleSec = 30;
  c.cycleMask &= 0x000FFFFFUL;
  if (c.cycleMask == 0)
    c.cycleMask = 0x00000001UL; // keep at least Big Time
  for (int i = 0; i < NUM_ALARMS; ++i) {
    c.alarms[i].enabled = c.alarms[i].enabled ? 1 : 0;
    c.alarms[i].hour %= 24;
    c.alarms[i].minute %= 60;
    c.alarms[i].daysMask &= 0x7F;
    if (c.alarms[i].daysMask == 0)
      c.alarms[i].daysMask = 0x7F;
    c.alarms[i].label[sizeof(c.alarms[i].label) - 1] = '\0';
    if (c.alarms[i].label[0] == '\0')
      copyStr(c.alarms[i].label, sizeof(c.alarms[i].label), "ALARM");
  }
}

static bool saveConfigNow(AppConfig &c) {
  sanitizeConfig(c);
  c.magic = CFG_MAGIC;
  c.version = CFG_VERSION;
  c.checksum = computeConfigChecksum(c);
  EEPROM.put(0, c);
  return EEPROM.commit();
}

static uint16_t computeV7Checksum(const AppConfigV7 &c) {
  const uint8_t *p = reinterpret_cast<const uint8_t *>(&c);
  size_t len = offsetof(AppConfigV7, checksum);
  uint16_t sum = 0x5A3C;
  for (size_t i = 0; i < len; ++i)
    sum = (uint16_t)((sum * 33) ^ p[i]);
  return sum;
}

static void loadConfig(AppConfig &c) {
  EEPROM.begin(EEPROM_SIZE);
  EEPROM.get(0, c);
  if (c.magic == CFG_MAGIC && c.version == CFG_VERSION &&
      c.checksum == computeConfigChecksum(c)) {
    sanitizeConfig(c);
    return;
  }
  // Attempt lossless migration from v7 (keeps WiFi, API key, MQTT, Alexa, etc.)
  AppConfigV7 old;
  EEPROM.get(0, old);
  if (old.magic == CFG_MAGIC && old.version == 7 &&
      old.checksum == computeV7Checksum(old)) {
    memset(&c, 0, sizeof(c));
    memcpy(&c, &old, offsetof(AppConfigV7, checksum));
    c.version = CFG_VERSION;
    setNewFeatureDefaults(c);
    saveConfigNow(c);
    return;
  }
  setConfigDefaults(c);
  saveConfigNow(c);
}
