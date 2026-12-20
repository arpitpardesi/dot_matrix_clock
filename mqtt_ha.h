#pragma once
#include "config.h"

#if ENABLE_MQTT
#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include <PubSubClient.h>

// Hooks implemented in dot_matrix_clock.ino
extern AppConfig cfg;
extern bool apModeActive;
extern float weatherTemp;
extern float weatherFeelsLike;
extern int weatherHumidity;
extern float weatherWind;
extern char weatherCond[32];
extern bool weatherAvailable;

extern void setSleepMode(bool sleep);
extern void setBrightnessLevel(uint8_t level, bool persist);
extern void switchMode(int newMode);
extern void markConfigDirty();
extern void notifyStateChanged();
extern void enqueueMessage(const char *msg, uint8_t repeatCount,
                           uint8_t priority);
extern void playWelcomeMessage();
extern void enqueueScrollInfo();
extern void dismissMessagesAndAlerts();
extern void triggerWeatherRefresh();
extern void triggerChime();
extern void scheduleRestart();
extern void timerStartCountdown(uint16_t minutes);
extern void timerPauseResume();
extern void timerStop();
extern void stopwatchStartPause();
extern void stopwatchReset();

static WiFiClient mqttNetClient;
static PubSubClient mqttClient(mqttNetClient);
static unsigned long lastMqttAttemptMs = 0;
static unsigned long lastMqttDiagMs = 0;
static const unsigned long MQTT_RETRY_MS = 15000;
static const unsigned long MQTT_DIAG_MS = 60000;
static bool mqttStateDirty = true;
static char mqttNodeId[20] = "dotclock";

static const char *const MODE_LABELS[20] = {
    "Big Time", "Time+Sec", "Date",      "Weather",   "Brightness",
    "Timer",    "Binary",   "Bars",      "Event",     "Matrix",
    "Analog",   "Stacked",  "Bounce",    "Skyline",   "ECG",
    "Pac-Man",  "Hourglass","Pong",      "Wave",      "Starfield"};
static const char *const TRANS_LABELS[7] = {
    "Slide", "Wipe", "Matrix Rain", "Curtain", "Dissolve", "Checker", "Slide Up"};
static const char *const MSG_ANIM_LABELS[6] = {
    "Scroll", "Bounce", "Typewriter", "Slide Up", "Static", "Sparkle"};
static const char *const MSG_SIZE_LABELS[4] = {
    "Auto", "Single", "Two Line", "Big 2x"};
static const char *const ALIGN_LABELS[3] = {"Left", "Center", "Right"};

static int labelToIndex(const char *label, const char *const *labels,
                        int count) {
  if (!label)
    return -1;
  for (int i = 0; i < count; ++i) {
    if (strcasecmp(label, labels[i]) == 0)
      return i;
  }
  char *endp = nullptr;
  long idx = strtol(label, &endp, 10);
  if (endp != label && idx >= 0 && idx < count)
    return (int)idx;
  return -1;
}

static int modeIndexFromLabel(const char *label) {
  return labelToIndex(label, MODE_LABELS, 20);
}

static int transIndexFromLabel(const char *label) {
  return labelToIndex(label, TRANS_LABELS, 7);
}

static int msgAnimIndexFromLabel(const char *label) {
  return labelToIndex(label, MSG_ANIM_LABELS, 6);
}

static int msgSizeIndexFromLabel(const char *label) {
  return labelToIndex(label, MSG_SIZE_LABELS, 4);
}

static int alignIndexFromLabel(const char *label) {
  return labelToIndex(label, ALIGN_LABELS, 3);
}

static bool parseBoolPayload(const char *msg) {
  return (strcasecmp(msg, "ON") == 0 || strcasecmp(msg, "true") == 0 ||
          strcmp(msg, "1") == 0);
}

static void mqttTopic(char *out, size_t outSize, const char *suffix) {
  snprintf(out, outSize, "%s/%s", cfg.mqttPrefix, suffix);
}

static void mqttPublishState() {
  if (!mqttClient.connected())
    return;
  char topic[64];
  char payload[160];

  // Light state (power + brightness 0..255)
  mqttTopic(topic, sizeof(topic), "state/light");
  int bri255 = (cfg.brightness * 255) / 15;
  snprintf(payload, sizeof(payload), "{\"state\":\"%s\",\"brightness\":%d}",
           cfg.sleepMode ? "OFF" : "ON", bri255);
  mqttClient.publish(topic, payload, true);

  // Mode & Transition selects
  mqttTopic(topic, sizeof(topic), "state/mode");
  mqttClient.publish(topic, MODE_LABELS[cfg.mode % 20], true);
  mqttTopic(topic, sizeof(topic), "state/transition");
  mqttClient.publish(topic, TRANS_LABELS[cfg.transitionStyle % 7], true);
  mqttTopic(topic, sizeof(topic), "state/msg_anim");
  mqttClient.publish(topic, MSG_ANIM_LABELS[cfg.msgAnim % 6], true);
  mqttTopic(topic, sizeof(topic), "state/msg_size");
  mqttClient.publish(topic, MSG_SIZE_LABELS[cfg.msgSize % 4], true);
  mqttTopic(topic, sizeof(topic), "state/welcome_anim");
  mqttClient.publish(topic, MSG_ANIM_LABELS[cfg.welcomeAnim % 6], true);
  mqttTopic(topic, sizeof(topic), "state/welcome_size");
  mqttClient.publish(topic, MSG_SIZE_LABELS[cfg.welcomeSize % 4], true);
  mqttTopic(topic, sizeof(topic), "state/welcome_align");
  mqttClient.publish(topic, ALIGN_LABELS[cfg.welcomeAlign % 3], true);
  mqttTopic(topic, sizeof(topic), "state/msg_align");
  mqttClient.publish(topic, ALIGN_LABELS[cfg.msgAlign % 3], true);

  // Switches
  mqttTopic(topic, sizeof(topic), "state/24h");
  mqttClient.publish(topic, cfg.use24h ? "ON" : "OFF", true);
  mqttTopic(topic, sizeof(topic), "state/chime");
  mqttClient.publish(topic, cfg.hourlyChime ? "ON" : "OFF", true);
  mqttTopic(topic, sizeof(topic), "state/pixelshift");
  mqttClient.publish(topic, cfg.pixelShift ? "ON" : "OFF", true);
  mqttTopic(topic, sizeof(topic), "state/night");
  mqttClient.publish(topic, cfg.nightEnabled ? "ON" : "OFF", true);

  // Night dim numbers
  mqttTopic(topic, sizeof(topic), "state/night_brightness");
  snprintf(payload, sizeof(payload), "%u", cfg.nightBrightness);
  mqttClient.publish(topic, payload, true);
  mqttTopic(topic, sizeof(topic), "state/night_start");
  snprintf(payload, sizeof(payload), "%u", cfg.nightStartHour);
  mqttClient.publish(topic, payload, true);
  mqttTopic(topic, sizeof(topic), "state/night_end");
  snprintf(payload, sizeof(payload), "%u", cfg.nightEndHour);
  mqttClient.publish(topic, payload, true);

  // Weather sensors
  if (weatherAvailable && !isnan(weatherTemp)) {
    mqttTopic(topic, sizeof(topic), "state/temp");
    snprintf(payload, sizeof(payload), "%.1f", weatherTemp);
    mqttClient.publish(topic, payload, true);

    if (!isnan(weatherFeelsLike)) {
      mqttTopic(topic, sizeof(topic), "state/feels_like");
      snprintf(payload, sizeof(payload), "%.1f", weatherFeelsLike);
      mqttClient.publish(topic, payload, true);
    }

    mqttTopic(topic, sizeof(topic), "state/humidity");
    snprintf(payload, sizeof(payload), "%d", weatherHumidity);
    mqttClient.publish(topic, payload, true);

    if (!isnan(weatherWind)) {
      mqttTopic(topic, sizeof(topic), "state/wind");
      snprintf(payload, sizeof(payload), "%.1f", weatherWind);
      mqttClient.publish(topic, payload, true);
    }

    mqttTopic(topic, sizeof(topic), "state/condition");
    mqttClient.publish(topic, weatherCond, true);
  }

  mqttStateDirty = false;
}

static void mqttPublishDiagnostics() {
  if (!mqttClient.connected())
    return;
  char topic[64];
  char payload[32];

  mqttTopic(topic, sizeof(topic), "state/ip");
  IPAddress ip = WiFi.localIP();
  snprintf(payload, sizeof(payload), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
  mqttClient.publish(topic, payload, true);

  mqttTopic(topic, sizeof(topic), "state/rssi");
  snprintf(payload, sizeof(payload), "%d", WiFi.RSSI());
  mqttClient.publish(topic, payload, false);

  mqttTopic(topic, sizeof(topic), "state/free_heap");
  snprintf(payload, sizeof(payload), "%u", ESP.getFreeHeap());
  mqttClient.publish(topic, payload, false);

  mqttTopic(topic, sizeof(topic), "state/uptime");
  snprintf(payload, sizeof(payload), "%lu", millis() / 1000UL);
  mqttClient.publish(topic, payload, false);

  lastMqttDiagMs = millis();
}

static void publishHaDiscovery() {
  char topic[96];
  char payload[560];
  char avail[64];
  mqttTopic(avail, sizeof(avail), "status");

  // Device snippet reused across discovery entities
  char dev[128];
  snprintf(dev, sizeof(dev),
           "\"dev\":{\"ids\":[\"%s\"],\"name\":\"Dot Matrix Clock\",\"mdl\":\"ESP8266 MAX7219\",\"mf\":\"DIY\"}",
           mqttNodeId);

  // 1. Light (power + brightness)
  snprintf(topic, sizeof(topic), "homeassistant/light/%s/display/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Display\",\"uniq_id\":\"%s_display\",\"schema\":\"json\","
           "\"stat_t\":\"%s/state/light\",\"cmd_t\":\"%s/cmd/light\","
           "\"avty_t\":\"%s\",\"bri\":true,%s}",
           mqttNodeId, cfg.mqttPrefix, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);

  // 2. Selects (Mode, Transition Style)
  snprintf(topic, sizeof(topic), "homeassistant/select/%s/mode/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Mode\",\"uniq_id\":\"%s_mode\","
           "\"stat_t\":\"%s/state/mode\",\"cmd_t\":\"%s/cmd/mode\","
           "\"ops\":[\"Big Time\",\"Time+Sec\",\"Date\",\"Weather\",\"Brightness\",\"Timer\",\"Binary\",\"Bars\",\"Event\",\"Matrix\",\"Analog\",\"Stacked\",\"Bounce\",\"Skyline\",\"ECG\",\"Pac-Man\",\"Hourglass\",\"Pong\",\"Wave\",\"Starfield\"],"
           "\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);

  snprintf(topic, sizeof(topic), "homeassistant/select/%s/transition/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Transition\",\"uniq_id\":\"%s_transition\","
           "\"stat_t\":\"%s/state/transition\",\"cmd_t\":\"%s/cmd/transition\","
           "\"ops\":[\"Slide\",\"Wipe\",\"Matrix Rain\",\"Curtain\",\"Dissolve\",\"Checker\",\"Slide Up\"],"
           "\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);

  snprintf(topic, sizeof(topic), "homeassistant/select/%s/msg_anim/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Msg Animation\",\"uniq_id\":\"%s_msg_anim\","
           "\"stat_t\":\"%s/state/msg_anim\",\"cmd_t\":\"%s/cmd/msg_anim\","
           "\"ops\":[\"Scroll\",\"Bounce\",\"Typewriter\",\"Slide Up\",\"Static\",\"Sparkle\"],"
           "\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);

  snprintf(topic, sizeof(topic), "homeassistant/select/%s/msg_size/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Msg Size\",\"uniq_id\":\"%s_msg_size\","
           "\"stat_t\":\"%s/state/msg_size\",\"cmd_t\":\"%s/cmd/msg_size\","
           "\"ops\":[\"Auto\",\"Single\",\"Two Line\",\"Big 2x\"],"
           "\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);

  // 3. Switches (24h, chime, pixel shift, night auto-dim)
  const char *swKeys[4] = {"24h", "chime", "pixelshift", "night"};
  const char *swNames[4] = {"24H Format", "Hourly Chime", "Pixel Shift",
                            "Night Auto-Dim"};
  for (int i = 0; i < 4; ++i) {
    snprintf(topic, sizeof(topic), "homeassistant/switch/%s/%s/config",
             mqttNodeId, swKeys[i]);
    snprintf(payload, sizeof(payload),
             "{\"name\":\"%s\",\"uniq_id\":\"%s_%s\","
             "\"stat_t\":\"%s/state/%s\",\"cmd_t\":\"%s/cmd/%s\","
             "\"avty_t\":\"%s\",%s}",
             swNames[i], mqttNodeId, swKeys[i], cfg.mqttPrefix, swKeys[i],
             cfg.mqttPrefix, swKeys[i], avail, dev);
    mqttClient.publish(topic, payload, true);
  }

  // 4. Number controls (night brightness & schedule)
  struct NumEnt {
    const char *key;
    const char *name;
    int maxVal;
  };
  static const NumEnt numEnts[3] = {
      {"night_brightness", "Night Brightness", 15},
      {"night_start", "Night Start Hour", 23},
      {"night_end", "Night End Hour", 23}};
  for (int i = 0; i < 3; ++i) {
    snprintf(topic, sizeof(topic), "homeassistant/number/%s/%s/config",
             mqttNodeId, numEnts[i].key);
    snprintf(payload, sizeof(payload),
             "{\"name\":\"%s\",\"uniq_id\":\"%s_%s\","
             "\"stat_t\":\"%s/state/%s\",\"cmd_t\":\"%s/cmd/%s\","
             "\"min\":0,\"max\":%d,\"step\":1,\"avty_t\":\"%s\",%s}",
             numEnts[i].name, mqttNodeId, numEnts[i].key, cfg.mqttPrefix,
             numEnts[i].key, cfg.mqttPrefix, numEnts[i].key, numEnts[i].maxVal,
             avail, dev);
    mqttClient.publish(topic, payload, true);
  }

  // 5. Action buttons
  const char *btnKeys[6] = {"dismiss", "info", "refresh_weather", "test_chime",
                            "welcome", "restart"};
  const char *btnNames[6] = {"Dismiss Alert", "Show Info", "Refresh Weather",
                             "Test Chime", "Play Welcome", "Restart"};
  for (int i = 0; i < 6; ++i) {
    snprintf(topic, sizeof(topic), "homeassistant/button/%s/%s/config",
             mqttNodeId, btnKeys[i]);
    snprintf(payload, sizeof(payload),
             "{\"name\":\"%s\",\"uniq_id\":\"%s_%s\","
             "\"cmd_t\":\"%s/cmd/%s\",\"avty_t\":\"%s\",%s}",
             btnNames[i], mqttNodeId, btnKeys[i], cfg.mqttPrefix, btnKeys[i],
             avail, dev);
    mqttClient.publish(topic, payload, true);
  }

  // 6. Quick message text input entity
  snprintf(topic, sizeof(topic), "homeassistant/text/%s/message/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Send Message\",\"uniq_id\":\"%s_message\","
           "\"cmd_t\":\"%s/cmd/message\",\"max\":95,\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);

  // 7. Weather sensors
  bool isMetric = (strcmp(cfg.owmUnits, "metric") == 0);
  const char *unitT = isMetric ? "°C" : "°F";
  const char *unitW = isMetric ? "m/s" : "mph";

  snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/temp/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Temperature\",\"uniq_id\":\"%s_temp\","
           "\"stat_t\":\"%s/state/temp\",\"unit_of_meas\":\"%s\","
           "\"dev_cla\":\"temperature\",\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, unitT, avail, dev);
  mqttClient.publish(topic, payload, true);

  snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/feels_like/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Feels Like\",\"uniq_id\":\"%s_feels_like\","
           "\"stat_t\":\"%s/state/feels_like\",\"unit_of_meas\":\"%s\","
           "\"dev_cla\":\"temperature\",\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, unitT, avail, dev);
  mqttClient.publish(topic, payload, true);

  snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/humidity/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Humidity\",\"uniq_id\":\"%s_hum\","
           "\"stat_t\":\"%s/state/humidity\",\"unit_of_meas\":\"%%\","
           "\"dev_cla\":\"humidity\",\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);

  snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/wind/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Wind Speed\",\"uniq_id\":\"%s_wind\","
           "\"stat_t\":\"%s/state/wind\",\"unit_of_meas\":\"%s\","
           "\"dev_cla\":\"wind_speed\",\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, unitW, avail, dev);
  mqttClient.publish(topic, payload, true);

  snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/cond/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Weather\",\"uniq_id\":\"%s_cond\","
           "\"stat_t\":\"%s/state/condition\",\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);

  // 8. Diagnostic sensors
  snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/ip/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"IP Address\",\"uniq_id\":\"%s_ip\","
           "\"stat_t\":\"%s/state/ip\",\"ent_cat\":\"diagnostic\","
           "\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);

  snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/rssi/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"WiFi Signal\",\"uniq_id\":\"%s_rssi\","
           "\"stat_t\":\"%s/state/rssi\",\"unit_of_meas\":\"dBm\","
           "\"dev_cla\":\"signal_strength\",\"ent_cat\":\"diagnostic\","
           "\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);

  snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/free_heap/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Free Heap\",\"uniq_id\":\"%s_free_heap\","
           "\"stat_t\":\"%s/state/free_heap\",\"unit_of_meas\":\"B\","
           "\"ent_cat\":\"diagnostic\",\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);

  snprintf(topic, sizeof(topic), "homeassistant/sensor/%s/uptime/config",
           mqttNodeId);
  snprintf(payload, sizeof(payload),
           "{\"name\":\"Uptime\",\"uniq_id\":\"%s_uptime\","
           "\"stat_t\":\"%s/state/uptime\",\"unit_of_meas\":\"s\","
           "\"dev_cla\":\"duration\",\"ent_cat\":\"diagnostic\","
           "\"avty_t\":\"%s\",%s}",
           mqttNodeId, cfg.mqttPrefix, avail, dev);
  mqttClient.publish(topic, payload, true);
}

static void onMqttMessage(char *topic, uint8_t *payload, unsigned int length) {
  char msg[160];
  unsigned int n = (length < sizeof(msg) - 1) ? length : (sizeof(msg) - 1);
  memcpy(msg, payload, n);
  msg[n] = '\0';

  const size_t prefixLen = strlen(cfg.mqttPrefix);
  if (strncmp(topic, cfg.mqttPrefix, prefixLen) != 0 ||
      topic[prefixLen] != '/') {
    return;
  }
  const char *sub = topic + prefixLen + 1;

  if (strcmp(sub, "cmd/light") == 0) {
    StaticJsonDocument<160> doc;
    if (!deserializeJson(doc, msg)) {
      if (!doc["brightness"].isNull()) {
        int b = constrain(doc["brightness"].as<int>(), 0, 255);
        setBrightnessLevel((uint8_t)((b * 15 + 127) / 255), true);
        if (b > 0 && cfg.sleepMode && doc["state"].isNull())
          setSleepMode(false);
      }
      if (!doc["state"].isNull()) {
        const char *st = doc["state"];
        setSleepMode(strcasecmp(st, "OFF") == 0);
      }
    }
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/power") == 0) {
    setSleepMode(!parseBoolPayload(msg));
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/brightness") == 0) {
    int b = constrain(atoi(msg), 0, 15);
    setBrightnessLevel((uint8_t)b, true);
    if (b > 0 && cfg.sleepMode)
      setSleepMode(false);
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/mode") == 0) {
    int idx = modeIndexFromLabel(msg);
    if (idx >= 0)
      switchMode(idx);
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/transition") == 0) {
    int idx = transIndexFromLabel(msg);
    if (idx >= 0) {
      cfg.transitionStyle = (uint8_t)idx;
      markConfigDirty();
    }
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/msg_anim") == 0) {
    int idx = msgAnimIndexFromLabel(msg);
    if (idx >= 0) {
      cfg.msgAnim = (uint8_t)idx;
      markConfigDirty();
    }
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/msg_size") == 0) {
    int idx = msgSizeIndexFromLabel(msg);
    if (idx >= 0) {
      cfg.msgSize = (uint8_t)idx;
      markConfigDirty();
    }
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/welcome_anim") == 0) {
    int idx = msgAnimIndexFromLabel(msg);
    if (idx >= 0) {
      cfg.welcomeAnim = (uint8_t)idx;
      markConfigDirty();
    }
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/welcome_size") == 0) {
    int idx = msgSizeIndexFromLabel(msg);
    if (idx >= 0) {
      cfg.welcomeSize = (uint8_t)idx;
      markConfigDirty();
    }
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/welcome_align") == 0) {
    int idx = alignIndexFromLabel(msg);
    if (idx >= 0) {
      cfg.welcomeAlign = (uint8_t)idx;
      markConfigDirty();
    }
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/msg_align") == 0) {
    int idx = alignIndexFromLabel(msg);
    if (idx >= 0) {
      cfg.msgAlign = (uint8_t)idx;
      markConfigDirty();
    }
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/24h") == 0) {
    cfg.use24h = parseBoolPayload(msg) ? 1 : 0;
    markConfigDirty();
    notifyStateChanged();
  } else if (strcmp(sub, "cmd/chime") == 0) {
    cfg.hourlyChime = parseBoolPayload(msg) ? 1 : 0;
    markConfigDirty();
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/pixelshift") == 0) {
    cfg.pixelShift = parseBoolPayload(msg) ? 1 : 0;
    markConfigDirty();
    notifyStateChanged();
  } else if (strcmp(sub, "cmd/night") == 0) {
    cfg.nightEnabled = parseBoolPayload(msg) ? 1 : 0;
    markConfigDirty();
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/night_brightness") == 0) {
    cfg.nightBrightness = (uint8_t)constrain(atoi(msg), 0, 15);
    markConfigDirty();
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/night_start") == 0) {
    cfg.nightStartHour = (uint8_t)constrain(atoi(msg), 0, 23);
    markConfigDirty();
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/night_end") == 0) {
    cfg.nightEndHour = (uint8_t)constrain(atoi(msg), 0, 23);
    markConfigDirty();
    mqttStateDirty = true;
  } else if (strcmp(sub, "cmd/dismiss") == 0) {
    dismissMessagesAndAlerts();
  } else if (strcmp(sub, "cmd/info") == 0) {
    if (cfg.sleepMode)
      setSleepMode(false);
    enqueueScrollInfo();
  } else if (strcmp(sub, "cmd/refresh_weather") == 0) {
    triggerWeatherRefresh();
  } else if (strcmp(sub, "cmd/test_chime") == 0) {
    triggerChime();
  } else if (strcmp(sub, "cmd/welcome") == 0) {
    playWelcomeMessage();
  } else if (strcmp(sub, "cmd/restart") == 0) {
    scheduleRestart();
  } else if (strcmp(sub, "cmd/timer") == 0) {
    StaticJsonDocument<128> doc;
    if (!deserializeJson(doc, msg)) {
      const char *cmd = doc["cmd"] | "";
      uint16_t mins = (uint16_t)constrain(doc["minutes"] | 25, 1, 99);
      if (strcmp(cmd, "start") == 0)
        timerStartCountdown(mins);
      else if (strcmp(cmd, "pause") == 0)
        timerPauseResume();
      else if (strcmp(cmd, "stop") == 0)
        timerStop();
      else if (strcmp(cmd, "sw_start") == 0 || strcmp(cmd, "sw_pause") == 0)
        stopwatchStartPause();
      else if (strcmp(cmd, "sw_reset") == 0)
        stopwatchReset();
    } else if (strcasecmp(msg, "stop") == 0) {
      timerStop();
    } else if (strcasecmp(msg, "pause") == 0) {
      timerPauseResume();
    } else if (atoi(msg) > 0) {
      timerStartCountdown((uint16_t)constrain(atoi(msg), 1, 99));
    }
  } else if (strcmp(sub, "cmd/message") == 0) {
    if (msg[0] != '\0') {
      if (cfg.sleepMode)
        setSleepMode(false);
      StaticJsonDocument<192> doc;
      if (!deserializeJson(doc, msg) && doc["text"].is<const char *>()) {
        uint8_t rep = (uint8_t)constrain(doc["repeats"] | 1, 1, 5);
        enqueueMessage(doc["text"].as<const char *>(), rep, 0);
      } else {
        enqueueMessage(msg, 1, 0);
      }
    }
  } else if (strcmp(sub, "cmd/alert") == 0) {
    if (msg[0] != '\0') {
      if (cfg.sleepMode)
        setSleepMode(false);
      StaticJsonDocument<192> doc;
      if (!deserializeJson(doc, msg) && doc["text"].is<const char *>()) {
        uint8_t rep = (uint8_t)constrain(doc["repeats"] | 2, 1, 5);
        enqueueMessage(doc["text"].as<const char *>(), rep, 1);
      } else {
        enqueueMessage(msg, 2, 1);
      }
    }
  }
}

static void initMqtt() {
  snprintf(mqttNodeId, sizeof(mqttNodeId), "dotclock_%06x", ESP.getChipId());
  mqttClient.setBufferSize(680);
  mqttClient.setSocketTimeout(1);
  mqttClient.setCallback(onMqttMessage);
  if (cfg.mqttHost[0] != '\0')
    mqttClient.setServer(cfg.mqttHost, cfg.mqttPort);
  lastMqttAttemptMs = 0;
  lastMqttDiagMs = 0;
}

static void resetMqtt() {
  if (mqttClient.connected())
    mqttClient.disconnect();
  if (cfg.mqttHost[0] != '\0')
    mqttClient.setServer(cfg.mqttHost, cfg.mqttPort);
  lastMqttAttemptMs = 0;
  mqttStateDirty = true;
}

static void notifyMqttStateDirty() { mqttStateDirty = true; }
static bool isMqttConnected() { return mqttClient.connected(); }

static void handleMqttLoop(bool allowConnect) {
  if (!cfg.mqttEnabled || cfg.mqttHost[0] == '\0' || apModeActive ||
      WiFi.status() != WL_CONNECTED) {
    return;
  }

  if (mqttClient.connected()) {
    mqttClient.loop();
    if (mqttStateDirty)
      mqttPublishState();
    unsigned long now = millis();
    if (lastMqttDiagMs == 0 || (now - lastMqttDiagMs) >= MQTT_DIAG_MS)
      mqttPublishDiagnostics();
    return;
  }

  if (!allowConnect)
    return;

  unsigned long now = millis();
  if (lastMqttAttemptMs != 0 && (now - lastMqttAttemptMs) < MQTT_RETRY_MS)
    return;
  lastMqttAttemptMs = now;

  char avail[64];
  mqttTopic(avail, sizeof(avail), "status");

  bool ok;
  if (cfg.mqttUser[0] != '\0') {
    ok = mqttClient.connect(mqttNodeId, cfg.mqttUser, cfg.mqttPass, avail, 0,
                            true, "offline");
  } else {
    ok = mqttClient.connect(mqttNodeId, avail, 0, true, "offline");
  }

  if (ok) {
    Serial.println(F("MQTT connected"));
    mqttClient.publish(avail, "online", true);

    char sub[64];
    mqttTopic(sub, sizeof(sub), "cmd/#");
    mqttClient.subscribe(sub);

    publishHaDiscovery();
    mqttStateDirty = true;
    lastMqttDiagMs = 0;
  }
}

#else
static void initMqtt() {}
static void resetMqtt() {}
static void notifyMqttStateDirty() {}
static bool isMqttConnected() { return false; }
static void handleMqttLoop(bool) {}
#endif
