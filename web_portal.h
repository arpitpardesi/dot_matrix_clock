#pragma once
#include <ArduinoJson.h>
#include <DNSServer.h>
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include "config.h"
#include "event_log.h"
#include "portal_ui_gz.h"
#if ENABLE_WEB_UPDATE
#include <ESP8266HTTPUpdateServer.h>
#endif

// Hooks implemented in dot_matrix_clock.ino
extern AppConfig cfg;
extern byte scr[];
extern uint8_t lastSentBrightness;
extern bool unreadAlert;
extern float weatherTemp;
extern float weatherFeelsLike;
extern int weatherHumidity;
extern float weatherWind;
extern char weatherCond[32];
extern bool weatherAvailable;
extern float forecastMin;
extern float forecastMax;
extern bool forecastRainSoon;
extern bool forecastAvailable;
extern time_t weatherSunrise;
extern time_t weatherSunset;
extern bool timeSynced;
extern bool apModeActive;
extern uint8_t timerState;
extern unsigned long timerRemainingMs;
extern unsigned long stopwatchElapsedMs;
extern unsigned long timerTargetMs;
extern unsigned long stopwatchStartMs;
extern uint16_t perfLoopHz;
extern uint32_t minFreeHeap;
extern uint16_t wifiDropCount;
extern bool pixelArtActive;
extern char bootResetReason[32];
extern bool inDeepSleepWindow();
extern void showPixelArt(const uint8_t *buf, uint16_t holdSec);
extern void clearPixelArt();

extern void applyConfigChanges(bool wifiChanged, bool ntpChanged,
                               bool weatherChanged, bool mqttChanged,
                               bool alexaChanged);
extern void markConfigDirty();
extern void setSleepMode(bool sleep);
extern void setBrightnessLevel(uint8_t level, bool persist);
extern void switchMode(int newMode);
extern void enqueueMessage(const char *msg, uint8_t repeatCount,
                           uint8_t priority);
extern void playWelcomeMessage();
extern void enqueueScrollInfo();
extern void dismissMessagesAndAlerts();
extern void triggerWeatherRefresh();
extern void triggerChime();
extern void scheduleRestart();
extern void notifyStateChanged();
extern void timerStartCountdown(uint16_t minutes);
extern void timerPauseResume();
extern void timerStop();
extern void stopwatchStartPause();
extern void stopwatchReset();

static ESP8266WebServer webServer(80);
static DNSServer captiveDns;
#if ENABLE_WEB_UPDATE
static ESP8266HTTPUpdateServer httpUpdater;
#endif
static bool webStarted = false;
static bool dnsStarted = false;

#if ENABLE_ALEXA
static WiFiUDP ssdpUdp;
static bool ssdpStarted = false;
static char alexaBridgeId[17] = "001788FFFE000000";
static char alexaMac12[13] = "000000000000";
static char alexaMacColon[18] = "00:17:88:00:00:00";
static char alexaUniqueId[28] = "00:17:88:01:00:00:00:01-0b";
static unsigned long alexaLastReplyMs = 0;

static void initAlexaIds() {
  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(alexaMac12, sizeof(alexaMac12), "%02x%02x%02x%02x%02x%02x",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  snprintf(alexaMacColon, sizeof(alexaMacColon),
           "%02x:%02x:%02x:%02x:%02x:%02x",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  snprintf(alexaBridgeId, sizeof(alexaBridgeId), "%02X%02X%02XFFFE%02X%02X%02X",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  snprintf(alexaUniqueId, sizeof(alexaUniqueId),
           "00:17:88:01:00:%02x:%02x:%02x-0b",
           mac[3], mac[4], mac[5]);
}

static void startAlexaSsdp() {
  if (!cfg.alexaEnabled || apModeActive || WiFi.status() != WL_CONNECTED)
    return;
  if (ssdpStarted)
    return;
  initAlexaIds();
  // Prevent modem sleep from dropping UDP multicast M-SEARCH packets
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  if (ssdpUdp.beginMulticast(WiFi.localIP(), IPAddress(239, 255, 255, 250),
                             1900)) {
    ssdpStarted = true;
    logEvent("Alexa SSDP started (239.255.255.250:1900)");
  } else {
    logEvent("Alexa SSDP beginMulticast FAILED");
  }
}

static void stopAlexaSsdp() {
  if (ssdpStarted) {
    ssdpUdp.stop();
    ssdpStarted = false;
  }
}

static void sendHueDescription() {
  static char xml[1024];
  IPAddress ip = WiFi.localIP();
  int n = snprintf_P(
      xml, sizeof(xml),
      PSTR("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
           "<root xmlns=\"urn:schemas-upnp-org:device-1-0\">"
           "<specVersion><major>1</major><minor>0</minor></specVersion>"
           "<URLBase>http://%u.%u.%u.%u:80/</URLBase>"
           "<device>"
           "<deviceType>urn:schemas-upnp-org:device:Basic:1</deviceType>"
           "<friendlyName>Philips hue (%u.%u.%u.%u)</friendlyName>"
           "<manufacturer>Royal Philips Electronics</manufacturer>"
           "<manufacturerURL>http://www.philips.com</manufacturerURL>"
           "<modelDescription>Philips hue Personal Wireless Lighting</modelDescription>"
           "<modelName>Philips hue bridge 2012</modelName>"
           "<modelNumber>929000226503</modelNumber>"
           "<modelURL>http://www.meethue.com</modelURL>"
           "<serialNumber>%s</serialNumber>"
           "<UDN>uuid:2f402f80-da50-11e1-9b23-%s</UDN>"
           "<presentationURL>index.html</presentationURL>"
           "<serviceList></serviceList>"
           "<deviceList></deviceList>"
           "</device></root>"),
      ip[0], ip[1], ip[2], ip[3], ip[0], ip[1], ip[2], ip[3], alexaMac12,
      alexaMac12);
  logEventF("Alexa /description.xml (%d B) from %s", n,
            webServer.client().remoteIP().toString().c_str());
  webServer.sendHeader("Cache-Control", "no-cache");
  webServer.send(200, "application/xml", xml);
}

static void sendHueBridgeConfig() {
  static char buf[384];
  IPAddress ip = WiFi.localIP();
  snprintf(buf, sizeof(buf),
           "{\"name\":\"Philips hue\",\"datastoreversion\":\"70\","
           "\"swversion\":\"1941132080\",\"apiversion\":\"1.16.0\","
           "\"mac\":\"%s\",\"bridgeid\":\"%s\",\"factorynew\":false,"
           "\"replacesbridgeid\":null,\"modelid\":\"BSB002\","
           "\"linkbutton\":true,\"ipaddress\":\"%u.%u.%u.%u\"}",
           alexaMacColon, alexaBridgeId, ip[0], ip[1], ip[2], ip[3]);
  webServer.send(200, "application/json", buf);
}

static void buildHueLightJson(char *out, size_t outSize) {
  int bri = (cfg.brightness * 254) / 15;
  if (bri < 1)
    bri = 1;
  bool isOn = (cfg.sleepMode == 0);
  snprintf(
      out, outSize,
      "{\"state\":{\"on\":%s,\"bri\":%d,\"alert\":\"none\",\"mode\":\"homeautomation\",\"reachable\":true},"
      "\"swupdate\":{\"state\":\"noupdates\",\"lastinstall\":\"2020-01-01T00:00:00\"},"
      "\"type\":\"Dimmable light\","
      "\"name\":\"%s\","
      "\"modelid\":\"LWB010\","
      "\"manufacturername\":\"Signify Netherlands B.V.\","
      "\"productname\":\"Hue white lamp\","
      "\"capabilities\":{\"certified\":true,\"control\":{\"mindimlevel\":1}},"
      "\"uniqueid\":\"%s\","
      "\"swversion\":\"1.50.2_r30933\"}",
      isOn ? "true" : "false", bri, cfg.alexaName, alexaUniqueId);
}

static void handleAlexaLightStatePut() {
  StaticJsonDocument<192> doc;
  DeserializationError err = deserializeJson(doc, webServer.arg("plain"));
  if (err) {
    webServer.send(400, "application/json", "[]");
    return;
  }

  String resp = "[";
  bool first = true;

  if (!doc["on"].isNull()) {
    bool wantOn = doc["on"].as<bool>();
    setSleepMode(!wantOn);
    logEventF("Alexa: %s", wantOn ? "ON" : "OFF");
    resp += "{\"success\":{\"/lights/1/state/on\":";
    resp += wantOn ? "true" : "false";
    resp += "}}";
    first = false;
  }

  if (!doc["bri"].isNull()) {
    int bri = doc["bri"].as<int>();
    if (bri < 0)
      bri = 0;
    if (bri > 254)
      bri = 254;
    uint8_t lvl = (uint8_t)((bri * 15 + 127) / 254);
    if (lvl > 15)
      lvl = 15;
    setBrightnessLevel(lvl, true);
    if (cfg.sleepMode && bri > 0)
      setSleepMode(false);
    logEventF("Alexa bri: %d -> %u/15", bri, lvl);
    if (!first)
      resp += ',';
    resp += "{\"success\":{\"/lights/1/state/bri\":";
    resp += String(bri);
    resp += "}}";
  }

  resp += ']';
  notifyStateChanged();
  webServer.send(200, "application/json", resp);
}

static void handleAlexaApi() {
  String uri = webServer.uri();
  HTTPMethod method = webServer.method();
  logEventF("Alexa %s %s", method == HTTP_PUT ? "PUT" : (method == HTTP_POST ? "POST" : "GET"),
            uri.c_str());

  if ((uri == "/api" || uri == "/api/") && method == HTTP_POST) {
    webServer.send(200, "application/json",
                   "[{\"success\":{\"username\":\"dotclock\"}}]");
    return;
  }

  if (uri == "/api/config" || uri.endsWith("/config")) {
    sendHueBridgeConfig();
    return;
  }

  if (uri.endsWith("/lights/1/state") && method == HTTP_PUT) {
    handleAlexaLightStatePut();
    return;
  }

  static char lightJson[560];
  buildHueLightJson(lightJson, sizeof(lightJson));

  if (uri.endsWith("/lights/1")) {
    webServer.send(200, "application/json", lightJson);
    return;
  }
  if (uri.endsWith("/lights") || uri.endsWith("/lights/")) {
    String resp = String("{\"1\":") + lightJson + '}';
    webServer.send(200, "application/json", resp);
    return;
  }
  if (uri.endsWith("/groups") || uri.endsWith("/scenes") ||
      uri.endsWith("/schedules") || uri.endsWith("/rules") ||
      uri.endsWith("/sensors")) {
    webServer.send(200, "application/json", "{}");
    return;
  }
  // GET /api/<username>
  String resp = String("{\"lights\":{\"1\":") + lightJson + "},\"groups\":{}}";
  webServer.send(200, "application/json", resp);
}

static void sendSsdpResponse(IPAddress remoteIp, uint16_t remotePort,
                             const char *st, const char *usn) {
  IPAddress ip = WiFi.localIP();
  char reply[480];
  snprintf(reply, sizeof(reply),
           "HTTP/1.1 200 OK\r\n"
           "EXT:\r\n"
           "CACHE-CONTROL: max-age=100\r\n"
           "LOCATION: http://%u.%u.%u.%u:80/description.xml\r\n"
           "SERVER: Linux/3.14.0 UPnP/1.0 IpBridge/1.20.0\r\n"
           "hue-bridgeid: %s\r\n"
           "ST: %s\r\n"
           "USN: %s\r\n\r\n",
           ip[0], ip[1], ip[2], ip[3], alexaBridgeId, st, usn);
  ssdpUdp.beginPacket(remoteIp, remotePort);
  ssdpUdp.write(reinterpret_cast<const uint8_t *>(reply), strlen(reply));
  ssdpUdp.endPacket();
}

static void handleAlexaSsdpLoop() {
  if (!cfg.alexaEnabled || !ssdpStarted)
    return;
  int packetSize = ssdpUdp.parsePacket();
  if (packetSize <= 0)
    return;

  char pkt[360];
  int len = ssdpUdp.read(pkt, sizeof(pkt) - 1);
  if (len <= 0)
    return;
  pkt[len] = '\0';

  if (strcasestr(pkt, "M-SEARCH") == nullptr)
    return;
  if (strcasestr(pkt, "ssdp:all") == nullptr &&
      strcasestr(pkt, "upnp:rootdevice") == nullptr &&
      strcasestr(pkt, "device:basic:1") == nullptr &&
      strcasestr(pkt, "2f402f80-da50-11e1-9b23") == nullptr) {
    return;
  }

  unsigned long now = millis();
  static IPAddress lastRip;
  IPAddress rip = ssdpUdp.remoteIP();
  if (rip == lastRip && (now - alexaLastReplyMs) < 100)
    return;
  lastRip = rip;
  alexaLastReplyMs = now;
  uint16_t rport = ssdpUdp.remotePort();
  static unsigned long lastSsdpLogMs = 0;
  if (now - lastSsdpLogMs >= 10000) {
    lastSsdpLogMs = now;
    logEventF("Alexa M-SEARCH from %u.%u.%u.%u", rip[0], rip[1], rip[2], rip[3]);
  }

  char uuid[64];
  char usnBasic[96];
  char usnRoot[96];
  snprintf(uuid, sizeof(uuid), "uuid:2f402f80-da50-11e1-9b23-%s", alexaMac12);
  snprintf(usnBasic, sizeof(usnBasic),
           "%s::urn:schemas-upnp-org:device:basic:1", uuid);
  snprintf(usnRoot, sizeof(usnRoot), "%s::upnp:rootdevice", uuid);

  sendSsdpResponse(rip, rport, "upnp:rootdevice", usnRoot);
  sendSsdpResponse(rip, rport, uuid, uuid);
  sendSsdpResponse(rip, rport, "urn:schemas-upnp-org:device:basic:1", usnBasic);
}
#endif

static const char MANIFEST_JSON[] PROGMEM =
    "{\"name\":\"Dot Matrix Clock\",\"short_name\":\"DotClock\","
    "\"start_url\":\"/\",\"display\":\"standalone\","
    "\"background_color\":\"#0b0e14\",\"theme_color\":\"#0b0e14\"}";

static const char LOGS_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#0b0e14">
<title>Clock Logs</title>
<style>
:root{color-scheme:dark;--bg:#0b0e14;--card:#131822;--b:#232c3d;--fg:#eef2f7;--mut:#8d9ab0;--acc:#ff4040}
*{box-sizing:border-box}
body{margin:0;min-block-size:100dvb;padding:clamp(10px,2vw,20px);font-family:ui-monospace,SFMono-Regular,Menlo,monospace;background:var(--bg);color:var(--fg);display:flex;flex-direction:column;gap:12px}
.bar{display:flex;flex-wrap:wrap;gap:8px;align-items:center}
h1{font:700 clamp(1rem,1.4vw,1.2rem)/1.2 system-ui,sans-serif;margin:0;margin-inline-end:auto}
a,button{color:var(--fg);background:var(--card);border:1px solid var(--b);padding:8px 14px;border-radius:8px;text-decoration:none;cursor:pointer;font:600 .85rem system-ui,sans-serif}
a:hover,button:hover{border-color:var(--acc);color:#fff}
a:focus-visible,button:focus-visible{outline:2px solid var(--acc);outline-offset:2px}
pre{flex:1;margin:0;background:#07090e;border:1px solid var(--b);border-radius:12px;padding:14px;overflow:auto;font-size:.82rem;line-height:1.5;white-space:pre-wrap;word-break:break-word}
</style></head>
<body>
<div class="bar"><h1>Live Logs</h1><a href="/">← Portal</a><button onclick="load()">Refresh</button></div>
<pre id="out">Loading...</pre>
<script>async function load(){const r=await fetch('/api/logs');const a=await r.json();document.getElementById('out').textContent=a.join('\n')||'(no logs yet)';}load();setInterval(load,2500);</script>
</body></html>)rawliteral";

static bool requireWebAuth() {
  if (cfg.webPin[0] == '\0')
    return true;
  if (webServer.authenticate("admin", cfg.webPin))
    return true;
  webServer.requestAuthentication(BASIC_AUTH, "Dot Matrix Clock");
  return false;
}

// Portal HTML source lives in portal_ui.html and is pre-compressed into portal_ui_gz.h
static void handleRoot() {
  webServer.sendHeader("Content-Encoding", "gzip");
  webServer.sendHeader("Cache-Control", "no-cache");
  webServer.send_P(200, "text/html",
                   reinterpret_cast<const char *>(PORTAL_HTML_GZ),
                   PORTAL_HTML_GZ_LEN);
}

static void handleManifest() {
  webServer.send_P(200, "application/manifest+json", MANIFEST_JSON);
}

static void handleLogsPage() {
  if (!requireWebAuth())
    return;
  webServer.send_P(200, "text/html", LOGS_HTML);
}

static void handleApiLogs() {
  if (!requireWebAuth())
    return;
  String out;
  writeLogsJson(out);
  webServer.sendHeader("Cache-Control", "no-store");
  webServer.send(200, "application/json", out);
}

static void handleApiTimer() {
  if (!requireWebAuth())
    return;
  StaticJsonDocument<128> doc;
  deserializeJson(doc, webServer.arg("plain"));
  const char *cmd = doc["cmd"] | "";
  uint16_t minutes = (uint16_t)constrain(doc["minutes"] | 25, 1, 99);
  if (strcmp(cmd, "start") == 0)
    timerStartCountdown(minutes);
  else if (strcmp(cmd, "pause") == 0)
    timerPauseResume();
  else if (strcmp(cmd, "stop") == 0 || strcmp(cmd, "reset") == 0)
    timerStop();
  else if (strcmp(cmd, "sw_start") == 0 || strcmp(cmd, "sw_pause") == 0)
    stopwatchStartPause();
  else if (strcmp(cmd, "sw_reset") == 0)
    stopwatchReset();
  webServer.send(200, "application/json", "{\"ok\":true}");
}

static void handleApiState() {
  StaticJsonDocument<2048> doc;
  doc["mode"] = cfg.mode;
  doc["brightness"] = cfg.brightness;
  doc["sleep"] = (bool)cfg.sleepMode;
  doc["deepSleep"] = inDeepSleepWindow();
  doc["unreadAlert"] = unreadAlert;
  doc["timerState"] = timerState;
  unsigned long showMs = timerRemainingMs;
  if (timerState == 1) {
    long rem = (long)(timerTargetMs - millis());
    showMs = (rem > 0) ? (unsigned long)rem : 0;
  } else if (timerState == 3) {
    showMs = 0;
  } else if (timerState == 4) {
    showMs = stopwatchElapsedMs + (millis() - stopwatchStartMs);
  } else if (timerState == 5) {
    showMs = stopwatchElapsedMs;
  }
  doc["timerSec"] = showMs / 1000UL;
  doc["timeSynced"] = timeSynced;
  doc["apMode"] = apModeActive;
  doc["wifiConnected"] = (!apModeActive && WiFi.status() == WL_CONNECTED);
  doc["ip"] = apModeActive ? WiFi.softAPIP().toString()
                           : WiFi.localIP().toString();
  doc["uptime"] = millis() / 1000UL;
  doc["freeHeap"] = ESP.getFreeHeap();
  doc["minFreeHeap"] = minFreeHeap;
  doc["wifiDropCount"] = wifiDropCount;
  doc["pixelArtActive"] = pixelArtActive;
  doc["heapFrag"] = ESP.getHeapFragmentation();
  doc["maxFreeBlock"] = ESP.getMaxFreeBlockSize();
  doc["cpuMhz"] = ESP.getCpuFreqMHz();
  doc["sketchUsed"] = ESP.getSketchSize();
  doc["sketchFree"] = ESP.getFreeSketchSpace();
  doc["resetReason"] = bootResetReason;
  doc["loopHz"] = perfLoopHz;
  doc["hostname"] = cfg.otaHostname;
  if (!apModeActive && WiFi.status() == WL_CONNECTED)
    doc["rssi"] = WiFi.RSSI();
  doc["mqttConnected"] = isMqttConnected();

  doc["weatherOk"] = weatherAvailable && !isnan(weatherTemp);
  if (weatherAvailable && !isnan(weatherTemp)) {
    doc["temp"] = roundf(weatherTemp * 10.0f) / 10.0f;
    doc["feelsLike"] = roundf(weatherFeelsLike * 10.0f) / 10.0f;
    doc["humidity"] = weatherHumidity;
    doc["wind"] = roundf(weatherWind * 10.0f) / 10.0f;
    doc["cond"] = weatherCond;
  }
  doc["forecastOk"] = forecastAvailable;
  if (forecastAvailable) {
    doc["fcMin"] = (int)roundf(forecastMin);
    doc["fcMax"] = (int)roundf(forecastMax);
    doc["rainSoon"] = forecastRainSoon;
  }
  if (weatherSunrise > 0 && timeSynced) {
    struct tm *lt = localtime(&weatherSunrise);
    if (lt) {
      char tb[8];
      snprintf(tb, sizeof(tb), "%02d:%02d", lt->tm_hour, lt->tm_min);
      doc["sunrise"] = tb;
    }
  }
  if (weatherSunset > 0 && timeSynced) {
    struct tm *lt = localtime(&weatherSunset);
    if (lt) {
      char tb[8];
      snprintf(tb, sizeof(tb), "%02d:%02d", lt->tm_hour, lt->tm_min);
      doc["sunset"] = tb;
    }
  }
  doc["units"] = cfg.owmUnits;

  doc["wifiSsid"] = cfg.wifiSsid;
  doc["owmCity"] = cfg.owmCity;
  doc["owmUnits"] = cfg.owmUnits;
  doc["tzString"] = cfg.tzString;
  doc["utcOffset"] = cfg.utcOffset;
  doc["transitionStyle"] = cfg.transitionStyle;
  doc["nightEnabled"] = (bool)cfg.nightEnabled;
  doc["sunAutoDim"] = (bool)cfg.sunAutoDim;
  doc["nightStartHour"] = cfg.nightStartHour;
  doc["nightEndHour"] = cfg.nightEndHour;
  doc["nightBrightness"] = cfg.nightBrightness;
  doc["deepSleepEnabled"] = (bool)cfg.deepSleepEnabled;
  doc["deepSleepStartHour"] = cfg.deepSleepStartHour;
  doc["deepSleepEndHour"] = cfg.deepSleepEndHour;
  doc["deepSleepWakeSec"] = cfg.deepSleepWakeSec;
  doc["eventLabel"] = cfg.eventLabel;
  doc["eventMonth"] = cfg.eventMonth;
  doc["eventDay"] = cfg.eventDay;
  doc["welcomeEnabled"] = (bool)cfg.welcomeEnabled;
  doc["welcomeMsg"] = cfg.welcomeMsg;
  doc["welcomeAnim"] = cfg.welcomeAnim;
  doc["welcomeSize"] = cfg.welcomeSize;
  doc["welcomeSpeed"] = cfg.welcomeSpeed;
  doc["welcomeAlign"] = cfg.welcomeAlign;
  doc["msgAnim"] = cfg.msgAnim;
  doc["msgSize"] = cfg.msgSize;
  doc["msgSpeed"] = cfg.msgSpeed;
  doc["msgAlign"] = cfg.msgAlign;
  doc["use24h"] = (bool)cfg.use24h;
  doc["hourlyChime"] = (bool)cfg.hourlyChime;
  doc["pixelShift"] = (bool)cfg.pixelShift;
  doc["alexaEnabled"] = (bool)cfg.alexaEnabled;
  doc["alexaName"] = cfg.alexaName;
  doc["otaEnabled"] = (bool)cfg.otaEnabled;
  doc["otaHostname"] = cfg.otaHostname;
  doc["mqttEnabled"] = (bool)cfg.mqttEnabled;
  doc["mqttHost"] = cfg.mqttHost;
  doc["mqttPort"] = cfg.mqttPort;
  doc["mqttUser"] = cfg.mqttUser;
  doc["mqttPrefix"] = cfg.mqttPrefix;
  doc["cycleEnabled"] = (bool)cfg.cycleEnabled;
  doc["cycleSec"] = cfg.cycleSec;
  doc["cycleMask"] = cfg.cycleMask;
  JsonArray alArr = doc.createNestedArray("alarms");
  for (int i = 0; i < NUM_ALARMS; ++i) {
    JsonObject a = alArr.createNestedObject();
    a["en"] = (bool)cfg.alarms[i].enabled;
    a["h"] = cfg.alarms[i].hour;
    a["m"] = cfg.alarms[i].minute;
    a["d"] = cfg.alarms[i].daysMask;
    a["lbl"] = cfg.alarms[i].label;
  }

  String out;
  out.reserve(1600);
  serializeJson(doc, out);
  webServer.sendHeader("Cache-Control", "no-store");
  webServer.send(200, "application/json", out);
}

static void handleApiFramebuffer() {
  uint8_t bri = (lastSentBrightness <= 15) ? lastSentBrightness : cfg.brightness;
  webServer.sendHeader("Cache-Control", "no-store");
  if (cfg.sleepMode) {
    char resp[72];
    snprintf(resp, sizeof(resp),
             "{\"w\":%d,\"h\":%d,\"bri\":%u,\"sleeping\":true,\"hex\":\"\"}",
             LINE_WIDTH, NUM_PAGES * 8, bri);
    webServer.send(200, "application/json", resp);
    return;
  }
  static const char hexDigits[] = "0123456789abcdef";
  char hex[SCR_BYTES * 2 + 1];
  for (int i = 0; i < SCR_BYTES; ++i) {
    hex[i * 2] = hexDigits[(scr[i] >> 4) & 0x0F];
    hex[i * 2 + 1] = hexDigits[scr[i] & 0x0F];
  }
  hex[SCR_BYTES * 2] = '\0';
  char resp[SCR_BYTES * 2 + 96];
  snprintf(resp, sizeof(resp),
           "{\"w\":%d,\"h\":%d,\"bri\":%u,\"sleeping\":false,\"hex\":\"%s\"}",
           LINE_WIDTH, NUM_PAGES * 8, bri, hex);
  webServer.send(200, "application/json", resp);
}

static void handleApiExport() {
  if (!requireWebAuth())
    return;
  bool includeSecrets = (webServer.arg("includeSecrets") == "1");
  StaticJsonDocument<1536> doc;
  doc["version"] = CFG_VERSION;
  doc["wifiSsid"] = cfg.wifiSsid;
  doc["owmCity"] = cfg.owmCity;
  doc["owmUnits"] = cfg.owmUnits;
  doc["tzString"] = cfg.tzString;
  doc["utcOffset"] = cfg.utcOffset;
  doc["mode"] = cfg.mode;
  doc["transitionStyle"] = cfg.transitionStyle;
  doc["brightness"] = cfg.brightness;
  doc["nightEnabled"] = (bool)cfg.nightEnabled;
  doc["sunAutoDim"] = (bool)cfg.sunAutoDim;
  doc["nightStartHour"] = cfg.nightStartHour;
  doc["nightEndHour"] = cfg.nightEndHour;
  doc["nightBrightness"] = cfg.nightBrightness;
  doc["deepSleepEnabled"] = (bool)cfg.deepSleepEnabled;
  doc["deepSleepStartHour"] = cfg.deepSleepStartHour;
  doc["deepSleepEndHour"] = cfg.deepSleepEndHour;
  doc["deepSleepWakeSec"] = cfg.deepSleepWakeSec;
  doc["eventLabel"] = cfg.eventLabel;
  doc["eventMonth"] = cfg.eventMonth;
  doc["eventDay"] = cfg.eventDay;
  doc["welcomeEnabled"] = (bool)cfg.welcomeEnabled;
  doc["welcomeMsg"] = cfg.welcomeMsg;
  doc["welcomeAnim"] = cfg.welcomeAnim;
  doc["welcomeSize"] = cfg.welcomeSize;
  doc["welcomeSpeed"] = cfg.welcomeSpeed;
  doc["welcomeAlign"] = cfg.welcomeAlign;
  doc["msgAnim"] = cfg.msgAnim;
  doc["msgSize"] = cfg.msgSize;
  doc["msgSpeed"] = cfg.msgSpeed;
  doc["msgAlign"] = cfg.msgAlign;
  doc["use24h"] = (bool)cfg.use24h;
  doc["hourlyChime"] = (bool)cfg.hourlyChime;
  doc["pixelShift"] = (bool)cfg.pixelShift;
  doc["alexaEnabled"] = (bool)cfg.alexaEnabled;
  doc["alexaName"] = cfg.alexaName;
  doc["otaEnabled"] = (bool)cfg.otaEnabled;
  doc["otaHostname"] = cfg.otaHostname;
  doc["mqttEnabled"] = (bool)cfg.mqttEnabled;
  doc["mqttHost"] = cfg.mqttHost;
  doc["mqttPort"] = cfg.mqttPort;
  doc["mqttUser"] = cfg.mqttUser;
  doc["mqttPrefix"] = cfg.mqttPrefix;
  doc["cycleEnabled"] = (bool)cfg.cycleEnabled;
  doc["cycleSec"] = cfg.cycleSec;
  doc["cycleMask"] = cfg.cycleMask;
  if (includeSecrets) {
    doc["wifiPass"] = cfg.wifiPass;
    doc["owmApiKey"] = cfg.owmApiKey;
    doc["mqttPass"] = cfg.mqttPass;
  }
  String out;
  out.reserve(1280);
  serializeJsonPretty(doc, out);
  webServer.sendHeader("Content-Disposition",
                       "attachment; filename=\"dotclock-config.json\"");
  webServer.send(200, "application/json", out);
}

static void handleApiImport() {
  if (!requireWebAuth())
    return;
  StaticJsonDocument<1536> doc;
  if (deserializeJson(doc, webServer.arg("plain")) || doc.overflowed()) {
    webServer.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  bool wifiChanged = false, ntpChanged = false, weatherChanged = false,
       mqttChanged = false, alexaChanged = false;

  if (doc["wifiSsid"].is<const char *>()) {
    const char *v = doc["wifiSsid"];
    if (strcmp(cfg.wifiSsid, v) != 0) {
      copyStr(cfg.wifiSsid, sizeof(cfg.wifiSsid), v);
      wifiChanged = true;
    }
  }
  if (doc["wifiPass"].is<const char *>() &&
      strlen(doc["wifiPass"].as<const char *>()) > 0) {
    copyStr(cfg.wifiPass, sizeof(cfg.wifiPass), doc["wifiPass"]);
    wifiChanged = true;
  }
  if (doc["owmCity"].is<const char *>()) {
    copyStr(cfg.owmCity, sizeof(cfg.owmCity), doc["owmCity"]);
    weatherChanged = true;
  }
  if (doc["owmUnits"].is<const char *>()) {
    copyStr(cfg.owmUnits, sizeof(cfg.owmUnits), doc["owmUnits"]);
    weatherChanged = true;
  }
  if (doc["owmApiKey"].is<const char *>() &&
      strlen(doc["owmApiKey"].as<const char *>()) > 0) {
    copyStr(cfg.owmApiKey, sizeof(cfg.owmApiKey), doc["owmApiKey"]);
    weatherChanged = true;
  }
  if (doc["tzString"].is<const char *>()) {
    copyStr(cfg.tzString, sizeof(cfg.tzString), doc["tzString"]);
    ntpChanged = true;
  }
  if (!doc["utcOffset"].isNull()) {
    cfg.utcOffset = doc["utcOffset"].as<float>();
    ntpChanged = true;
  }
  if (!doc["mode"].isNull())
    cfg.mode = (uint8_t)constrain(doc["mode"].as<int>(), 0, 19);
  if (!doc["transitionStyle"].isNull())
    cfg.transitionStyle =
        (uint8_t)constrain(doc["transitionStyle"].as<int>(), 0, 6);
  if (!doc["brightness"].isNull())
    cfg.brightness = (uint8_t)constrain(doc["brightness"].as<int>(), 0, 15);
  if (!doc["nightEnabled"].isNull())
    cfg.nightEnabled = doc["nightEnabled"].as<bool>() ? 1 : 0;
  if (!doc["sunAutoDim"].isNull())
    cfg.sunAutoDim = doc["sunAutoDim"].as<bool>() ? 1 : 0;
  if (!doc["deepSleepEnabled"].isNull())
    cfg.deepSleepEnabled = doc["deepSleepEnabled"].as<bool>() ? 1 : 0;
  if (!doc["deepSleepStartHour"].isNull())
    cfg.deepSleepStartHour =
        (uint8_t)constrain(doc["deepSleepStartHour"].as<int>(), 0, 23);
  if (!doc["deepSleepEndHour"].isNull())
    cfg.deepSleepEndHour =
        (uint8_t)constrain(doc["deepSleepEndHour"].as<int>(), 0, 23);
  if (!doc["deepSleepWakeSec"].isNull())
    cfg.deepSleepWakeSec =
        (uint8_t)constrain(doc["deepSleepWakeSec"].as<int>(), 3, 120);
  if (doc["eventLabel"].is<const char *>())
    copyStr(cfg.eventLabel, sizeof(cfg.eventLabel), doc["eventLabel"]);
  if (!doc["eventMonth"].isNull())
    cfg.eventMonth = (uint8_t)constrain(doc["eventMonth"].as<int>(), 1, 12);
  if (!doc["eventDay"].isNull())
    cfg.eventDay = (uint8_t)constrain(doc["eventDay"].as<int>(), 1, 31);
  if (!doc["welcomeEnabled"].isNull())
    cfg.welcomeEnabled = doc["welcomeEnabled"].as<bool>() ? 1 : 0;
  if (doc["welcomeMsg"].is<const char *>())
    copyStr(cfg.welcomeMsg, sizeof(cfg.welcomeMsg), doc["welcomeMsg"]);
  if (!doc["welcomeAnim"].isNull())
    cfg.welcomeAnim = (uint8_t)constrain(doc["welcomeAnim"].as<int>(), 0, 5);
  if (!doc["welcomeSize"].isNull())
    cfg.welcomeSize = (uint8_t)constrain(doc["welcomeSize"].as<int>(), 0, 3);
  if (!doc["welcomeSpeed"].isNull())
    cfg.welcomeSpeed = (uint8_t)constrain(doc["welcomeSpeed"].as<int>(), 0, 2);
  if (!doc["welcomeAlign"].isNull())
    cfg.welcomeAlign = (uint8_t)constrain(doc["welcomeAlign"].as<int>(), 0, 2);
  if (!doc["msgAnim"].isNull())
    cfg.msgAnim = (uint8_t)constrain(doc["msgAnim"].as<int>(), 0, 5);
  if (!doc["msgSize"].isNull())
    cfg.msgSize = (uint8_t)constrain(doc["msgSize"].as<int>(), 0, 3);
  if (!doc["msgSpeed"].isNull())
    cfg.msgSpeed = (uint8_t)constrain(doc["msgSpeed"].as<int>(), 0, 2);
  if (!doc["msgAlign"].isNull())
    cfg.msgAlign = (uint8_t)constrain(doc["msgAlign"].as<int>(), 0, 2);
  if (!doc["nightStartHour"].isNull())
    cfg.nightStartHour =
        (uint8_t)constrain(doc["nightStartHour"].as<int>(), 0, 23);
  if (!doc["nightEndHour"].isNull())
    cfg.nightEndHour = (uint8_t)constrain(doc["nightEndHour"].as<int>(), 0, 23);
  if (!doc["nightBrightness"].isNull())
    cfg.nightBrightness =
        (uint8_t)constrain(doc["nightBrightness"].as<int>(), 0, 15);
  if (!doc["use24h"].isNull())
    cfg.use24h = doc["use24h"].as<bool>() ? 1 : 0;
  if (!doc["hourlyChime"].isNull())
    cfg.hourlyChime = doc["hourlyChime"].as<bool>() ? 1 : 0;
  if (!doc["pixelShift"].isNull())
    cfg.pixelShift = doc["pixelShift"].as<bool>() ? 1 : 0;
  if (!doc["alexaEnabled"].isNull()) {
    cfg.alexaEnabled = doc["alexaEnabled"].as<bool>() ? 1 : 0;
    alexaChanged = true;
  }
  if (doc["alexaName"].is<const char *>()) {
    copyStr(cfg.alexaName, sizeof(cfg.alexaName), doc["alexaName"]);
    alexaChanged = true;
  }
  if (!doc["otaEnabled"].isNull())
    cfg.otaEnabled = doc["otaEnabled"].as<bool>() ? 1 : 0;
  if (doc["otaHostname"].is<const char *>())
    copyStr(cfg.otaHostname, sizeof(cfg.otaHostname), doc["otaHostname"]);
  if (!doc["mqttEnabled"].isNull()) {
    cfg.mqttEnabled = doc["mqttEnabled"].as<bool>() ? 1 : 0;
    mqttChanged = true;
  }
  if (doc["mqttHost"].is<const char *>()) {
    copyStr(cfg.mqttHost, sizeof(cfg.mqttHost), doc["mqttHost"]);
    mqttChanged = true;
  }
  if (!doc["mqttPort"].isNull()) {
    cfg.mqttPort = (uint16_t)constrain(doc["mqttPort"].as<int>(), 1, 65535);
    mqttChanged = true;
  }
  if (doc["mqttUser"].is<const char *>()) {
    copyStr(cfg.mqttUser, sizeof(cfg.mqttUser), doc["mqttUser"]);
    mqttChanged = true;
  }
  if (doc["mqttPass"].is<const char *>() &&
      strlen(doc["mqttPass"].as<const char *>()) > 0) {
    copyStr(cfg.mqttPass, sizeof(cfg.mqttPass), doc["mqttPass"]);
    mqttChanged = true;
  }
  if (doc["mqttPrefix"].is<const char *>()) {
    copyStr(cfg.mqttPrefix, sizeof(cfg.mqttPrefix), doc["mqttPrefix"]);
    mqttChanged = true;
  }
  if (!doc["cycleEnabled"].isNull())
    cfg.cycleEnabled = doc["cycleEnabled"].as<bool>() ? 1 : 0;
  if (!doc["cycleSec"].isNull())
    cfg.cycleSec = (uint16_t)constrain(doc["cycleSec"].as<int>(), 5, 600);
  if (!doc["cycleMask"].isNull())
    cfg.cycleMask = doc["cycleMask"].as<uint32_t>() & 0x000FFFFFUL;

  saveConfigNow(cfg);
  webServer.send(200, "application/json", "{\"ok\":true}");
  if (wifiChanged) {
    yield();
    delay(80);
  }
  applyConfigChanges(wifiChanged, ntpChanged, weatherChanged, mqttChanged,
                     alexaChanged);
}

static void handleApiControl() {
  if (!requireWebAuth())
    return;
  StaticJsonDocument<256> doc;
  if (deserializeJson(doc, webServer.arg("plain"))) {
    webServer.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  if (!doc["mode"].isNull())
    switchMode(doc["mode"].as<int>());
  if (!doc["transitionStyle"].isNull()) {
    cfg.transitionStyle =
        (uint8_t)constrain(doc["transitionStyle"].as<int>(), 0, 6);
    markConfigDirty();
  }
  if (!doc["welcomeEnabled"].isNull()) {
    cfg.welcomeEnabled = doc["welcomeEnabled"].as<bool>() ? 1 : 0;
    markConfigDirty();
  }
  if (doc["welcomeMsg"].is<const char *>()) {
    const char *v = doc["welcomeMsg"];
    if (strlen(v) > 0) {
      copyStr(cfg.welcomeMsg, sizeof(cfg.welcomeMsg), v);
      markConfigDirty();
    }
  }
  if (!doc["welcomeAnim"].isNull()) {
    cfg.welcomeAnim = (uint8_t)constrain(doc["welcomeAnim"].as<int>(), 0, 5);
    markConfigDirty();
  }
  if (!doc["welcomeSize"].isNull()) {
    cfg.welcomeSize = (uint8_t)constrain(doc["welcomeSize"].as<int>(), 0, 3);
    markConfigDirty();
  }
  if (!doc["welcomeSpeed"].isNull()) {
    cfg.welcomeSpeed = (uint8_t)constrain(doc["welcomeSpeed"].as<int>(), 0, 2);
    markConfigDirty();
  }
  if (!doc["welcomeAlign"].isNull()) {
    cfg.welcomeAlign = (uint8_t)constrain(doc["welcomeAlign"].as<int>(), 0, 2);
    markConfigDirty();
  }
  if (!doc["msgAnim"].isNull()) {
    cfg.msgAnim = (uint8_t)constrain(doc["msgAnim"].as<int>(), 0, 5);
    markConfigDirty();
  }
  if (!doc["msgSize"].isNull()) {
    cfg.msgSize = (uint8_t)constrain(doc["msgSize"].as<int>(), 0, 3);
    markConfigDirty();
  }
  if (!doc["msgSpeed"].isNull()) {
    cfg.msgSpeed = (uint8_t)constrain(doc["msgSpeed"].as<int>(), 0, 2);
    markConfigDirty();
  }
  if (!doc["msgAlign"].isNull()) {
    cfg.msgAlign = (uint8_t)constrain(doc["msgAlign"].as<int>(), 0, 2);
    markConfigDirty();
  }
  if (!doc["brightness"].isNull())
    setBrightnessLevel((uint8_t)constrain(doc["brightness"].as<int>(), 0, 15),
                       true);
  if (!doc["sleep"].isNull())
    setSleepMode(doc["sleep"].as<bool>());
  if (!doc["use24h"].isNull()) {
    cfg.use24h = doc["use24h"].as<bool>() ? 1 : 0;
    markConfigDirty();
  }
  if (!doc["hourlyChime"].isNull()) {
    cfg.hourlyChime = doc["hourlyChime"].as<bool>() ? 1 : 0;
    markConfigDirty();
  }
  if (!doc["pixelShift"].isNull()) {
    cfg.pixelShift = doc["pixelShift"].as<bool>() ? 1 : 0;
    markConfigDirty();
  }
  if (!doc["cycleEnabled"].isNull()) {
    cfg.cycleEnabled = doc["cycleEnabled"].as<bool>() ? 1 : 0;
    markConfigDirty();
  }
  if (!doc["cycleSec"].isNull()) {
    cfg.cycleSec = (uint16_t)constrain(doc["cycleSec"].as<int>(), 5, 600);
    markConfigDirty();
  }
  if (!doc["cycleMask"].isNull()) {
    cfg.cycleMask = doc["cycleMask"].as<uint32_t>() & 0x000FFFFFUL;
    if (cfg.cycleMask == 0)
      cfg.cycleMask = 1;
    markConfigDirty();
  }
  notifyStateChanged();
  webServer.send(200, "application/json", "{\"ok\":true}");
}

static void handleApiAction() {
  if (!requireWebAuth())
    return;
  StaticJsonDocument<128> doc;
  String action;
  if (!deserializeJson(doc, webServer.arg("plain")) &&
      doc["action"].is<const char *>()) {
    action = doc["action"].as<const char *>();
  } else {
    action = webServer.arg("action");
  }
  action.trim();

  if (action == "dismiss") {
    dismissMessagesAndAlerts();
  } else if (action == "info") {
    if (cfg.sleepMode)
      setSleepMode(false);
    enqueueScrollInfo();
  } else if (action == "refresh_weather") {
    triggerWeatherRefresh();
  } else if (action == "test_chime") {
    triggerChime();
  } else if (action == "welcome") {
    playWelcomeMessage();
  } else if (action == "toggle_24h") {
    cfg.use24h = cfg.use24h ? 0 : 1;
    markConfigDirty();
    notifyStateChanged();
  } else if (action == "restart") {
    webServer.send(200, "application/json", "{\"ok\":true}");
    scheduleRestart();
    return;
  } else {
    webServer.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  webServer.send(200, "application/json", "{\"ok\":true}");
}

static void handleApiMessage() {
  if (!requireWebAuth())
    return;
  String text;
  uint8_t repeats = 1;
  uint8_t priority = 0;

  if (webServer.hasArg("text")) {
    text = webServer.arg("text");
    if (webServer.hasArg("repeats"))
      repeats = (uint8_t)constrain(webServer.arg("repeats").toInt(), 1, 5);
    if (webServer.hasArg("priority"))
      priority = webServer.arg("priority").toInt() ? 1 : 0;
  } else {
    String plain = webServer.arg("plain");
    StaticJsonDocument<256> doc;
    if (!deserializeJson(doc, plain) && doc["text"].is<const char *>()) {
      text = doc["text"].as<const char *>();
      repeats = (uint8_t)constrain(doc["repeats"] | 1, 1, 5);
      priority = (doc["priority"] | 0) ? 1 : 0;
    } else {
      text = plain;
    }
  }
  text.trim();
  if (text.length() == 0) {
    webServer.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  if (cfg.sleepMode)
    setSleepMode(false);
  enqueueMessage(text.c_str(), repeats, priority);
  webServer.send(200, "application/json", "{\"ok\":true}");
}

static void handleSave() {
  if (!requireWebAuth())
    return;
  bool wifiChanged = false;
  bool ntpChanged = false;
  bool weatherChanged = false;
  bool mqttChanged = false;
  bool alexaChanged = false;

  if (webServer.hasArg("wifiSsid")) {
    String v = webServer.arg("wifiSsid");
    v.trim();
    if (strcmp(cfg.wifiSsid, v.c_str()) != 0) {
      copyStr(cfg.wifiSsid, sizeof(cfg.wifiSsid), v.c_str());
      wifiChanged = true;
    }
  }
  if (webServer.hasArg("wifiPass") && webServer.arg("wifiPass").length() > 0) {
    copyStr(cfg.wifiPass, sizeof(cfg.wifiPass),
            webServer.arg("wifiPass").c_str());
    wifiChanged = true;
  }
  if (webServer.hasArg("owmCity")) {
    String v = webServer.arg("owmCity");
    v.trim();
    if (strcmp(cfg.owmCity, v.c_str()) != 0) {
      copyStr(cfg.owmCity, sizeof(cfg.owmCity), v.c_str());
      weatherChanged = true;
    }
  }
  if (webServer.hasArg("owmUnits")) {
    String v = webServer.arg("owmUnits");
    if (strcmp(cfg.owmUnits, v.c_str()) != 0) {
      copyStr(cfg.owmUnits, sizeof(cfg.owmUnits), v.c_str());
      weatherChanged = true;
    }
  }
  if (webServer.hasArg("owmApiKey") &&
      webServer.arg("owmApiKey").length() > 0) {
    copyStr(cfg.owmApiKey, sizeof(cfg.owmApiKey),
            webServer.arg("owmApiKey").c_str());
    weatherChanged = true;
  }
  if (webServer.hasArg("tzString")) {
    String v = webServer.arg("tzString");
    v.trim();
    if (strcmp(cfg.tzString, v.c_str()) != 0) {
      copyStr(cfg.tzString, sizeof(cfg.tzString), v.c_str());
      ntpChanged = true;
    }
  }
  if (webServer.hasArg("utcOffset")) {
    float off = webServer.arg("utcOffset").toFloat();
    if (fabsf(off - cfg.utcOffset) > 0.01f) {
      cfg.utcOffset = off;
      ntpChanged = true;
    }
  }
  if (webServer.hasArg("transitionStyle")) {
    cfg.transitionStyle =
        (uint8_t)constrain(webServer.arg("transitionStyle").toInt(), 0, 6);
  }
  cfg.sunAutoDim = webServer.hasArg("sunAutoDim") ? 1 : 0;
  cfg.deepSleepEnabled = webServer.hasArg("deepSleepEnabled") ? 1 : 0;
  if (webServer.hasArg("deepSleepStartHour"))
    cfg.deepSleepStartHour =
        (uint8_t)constrain(webServer.arg("deepSleepStartHour").toInt(), 0, 23);
  if (webServer.hasArg("deepSleepEndHour"))
    cfg.deepSleepEndHour =
        (uint8_t)constrain(webServer.arg("deepSleepEndHour").toInt(), 0, 23);
  if (webServer.hasArg("deepSleepWakeSec"))
    cfg.deepSleepWakeSec =
        (uint8_t)constrain(webServer.arg("deepSleepWakeSec").toInt(), 3, 120);
  if (webServer.hasArg("eventLabel")) {
    String v = webServer.arg("eventLabel");
    v.trim();
    if (v.length() > 0)
      copyStr(cfg.eventLabel, sizeof(cfg.eventLabel), v.c_str());
  }
  if (webServer.hasArg("eventMonth"))
    cfg.eventMonth =
        (uint8_t)constrain(webServer.arg("eventMonth").toInt(), 1, 12);
  if (webServer.hasArg("eventDay"))
    cfg.eventDay = (uint8_t)constrain(webServer.arg("eventDay").toInt(), 1, 31);
  if (webServer.hasArg("clearWebPin")) {
    if (cfg.webPin[0] != '\0')
      logEvent("Web PIN cleared (reboot for /update)");
    cfg.webPin[0] = '\0';
  } else if (webServer.hasArg("webPin") && webServer.arg("webPin").length() > 0) {
    copyStr(cfg.webPin, sizeof(cfg.webPin), webServer.arg("webPin").c_str());
    logEvent("Web PIN updated (reboot for /update)");
  }
  if (webServer.hasArg("nightBrightness"))
    cfg.nightBrightness =
        (uint8_t)constrain(webServer.arg("nightBrightness").toInt(), 0, 15);
  if (webServer.hasArg("nightStartHour"))
    cfg.nightStartHour =
        (uint8_t)(constrain(webServer.arg("nightStartHour").toInt(), 0, 23));
  if (webServer.hasArg("nightEndHour"))
    cfg.nightEndHour =
        (uint8_t)(constrain(webServer.arg("nightEndHour").toInt(), 0, 23));

  cfg.nightEnabled = webServer.hasArg("nightEnabled") ? 1 : 0;
  cfg.use24h = webServer.hasArg("use24h") ? 1 : 0;
  cfg.hourlyChime = webServer.hasArg("hourlyChime") ? 1 : 0;
  cfg.pixelShift = webServer.hasArg("pixelShift") ? 1 : 0;

  uint8_t newAlexa = webServer.hasArg("alexaEnabled") ? 1 : 0;
  if (newAlexa != cfg.alexaEnabled) {
    cfg.alexaEnabled = newAlexa;
    alexaChanged = true;
  }
  if (webServer.hasArg("alexaName")) {
    String v = webServer.arg("alexaName");
    v.trim();
    if (v.length() > 0 && strcmp(cfg.alexaName, v.c_str()) != 0) {
      copyStr(cfg.alexaName, sizeof(cfg.alexaName), v.c_str());
      alexaChanged = true;
    }
  }

  cfg.otaEnabled = webServer.hasArg("otaEnabled") ? 1 : 0;
  if (webServer.hasArg("otaHostname")) {
    String v = webServer.arg("otaHostname");
    v.trim();
    if (v.length() > 0)
      copyStr(cfg.otaHostname, sizeof(cfg.otaHostname), v.c_str());
  }

  uint8_t newMqtt = webServer.hasArg("mqttEnabled") ? 1 : 0;
  if (newMqtt != cfg.mqttEnabled) {
    cfg.mqttEnabled = newMqtt;
    mqttChanged = true;
  }
  if (webServer.hasArg("mqttHost")) {
    String v = webServer.arg("mqttHost");
    v.trim();
    if (strcmp(cfg.mqttHost, v.c_str()) != 0) {
      copyStr(cfg.mqttHost, sizeof(cfg.mqttHost), v.c_str());
      mqttChanged = true;
    }
  }
  if (webServer.hasArg("mqttPort")) {
    uint16_t p = (uint16_t)constrain(webServer.arg("mqttPort").toInt(), 1, 65535);
    if (p != cfg.mqttPort) {
      cfg.mqttPort = p;
      mqttChanged = true;
    }
  }
  if (webServer.hasArg("mqttUser")) {
    String v = webServer.arg("mqttUser");
    if (strcmp(cfg.mqttUser, v.c_str()) != 0) {
      copyStr(cfg.mqttUser, sizeof(cfg.mqttUser), v.c_str());
      mqttChanged = true;
    }
  }
  if (webServer.hasArg("mqttPass") && webServer.arg("mqttPass").length() > 0) {
    copyStr(cfg.mqttPass, sizeof(cfg.mqttPass),
            webServer.arg("mqttPass").c_str());
    mqttChanged = true;
  }
  if (webServer.hasArg("mqttPrefix")) {
    String v = webServer.arg("mqttPrefix");
    v.trim();
    if (v.length() > 0 && strcmp(cfg.mqttPrefix, v.c_str()) != 0) {
      copyStr(cfg.mqttPrefix, sizeof(cfg.mqttPrefix), v.c_str());
      mqttChanged = true;
    }
  }

  saveConfigNow(cfg);

  webServer.sendHeader("Location", "/");
  webServer.send(303, "text/plain", "Saved");
  if (wifiChanged) {
    yield();
    delay(80); // let HTTP 303 flush before reconnecting WiFi
  }

  applyConfigChanges(wifiChanged, ntpChanged, weatherChanged, mqttChanged,
                     alexaChanged);
}

static void handleNotFound() {
#if ENABLE_ALEXA
  String uri = webServer.uri();
  if (uri == "/api" || uri.startsWith("/api/")) {
    handleAlexaApi();
    return;
  }
#endif
  if (apModeActive) {
    webServer.sendHeader("Location", String("http://") +
                                         WiFi.softAPIP().toString() + "/",
                         true);
    webServer.send(302, "text/plain", "");
    return;
  }
  webServer.send(404, "text/plain", "Not found");
}

static int hexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static void handleApiAlarms() {
  if (!requireWebAuth())
    return;
  StaticJsonDocument<512> doc;
  if (deserializeJson(doc, webServer.arg("plain")) ||
      !doc["alarms"].is<JsonArray>()) {
    webServer.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  JsonArray arr = doc["alarms"].as<JsonArray>();
  int i = 0;
  for (JsonObject a : arr) {
    if (i >= NUM_ALARMS)
      break;
    cfg.alarms[i].enabled = a["en"].as<bool>() ? 1 : 0;
    cfg.alarms[i].hour = (uint8_t)constrain(a["h"] | 7, 0, 23);
    cfg.alarms[i].minute = (uint8_t)constrain(a["m"] | 0, 0, 59);
    uint8_t dm = (uint8_t)((a["d"] | 0x7F) & 0x7F);
    cfg.alarms[i].daysMask = dm ? dm : 0x7F;
    if (a["lbl"].is<const char *>()) {
      const char *lbl = a["lbl"];
      copyStr(cfg.alarms[i].label, sizeof(cfg.alarms[i].label),
              lbl[0] ? lbl : "ALARM");
    }
    i++;
  }
  markConfigDirty();
  notifyStateChanged();
  logEvent("Alarms updated");
  webServer.send(200, "application/json", "{\"ok\":true}");
}

static void handleApiPixelArt() {
  if (!requireWebAuth())
    return;
  StaticJsonDocument<320> doc;
  if (deserializeJson(doc, webServer.arg("plain"))) {
    webServer.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  if (doc["clear"].as<bool>()) {
    clearPixelArt();
    webServer.send(200, "application/json", "{\"ok\":true}");
    return;
  }
  const char *hex = doc["hex"] | "";
  if (strlen(hex) < SCR_BYTES * 2) {
    webServer.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  uint8_t buf[SCR_BYTES];
  for (int i = 0; i < SCR_BYTES; ++i) {
    int hi = hexNibble(hex[i * 2]);
    int lo = hexNibble(hex[i * 2 + 1]);
    if (hi < 0 || lo < 0) {
      webServer.send(400, "application/json", "{\"ok\":false}");
      return;
    }
    buf[i] = (uint8_t)((hi << 4) | lo);
  }
  uint16_t holdSec = (uint16_t)constrain(doc["sec"] | 30, 0, 300);
  showPixelArt(buf, holdSec);
  webServer.send(200, "application/json", "{\"ok\":true}");
}

static void startWebPortal() {
  if (!webStarted) {
    webServer.on("/", HTTP_GET, handleRoot);
    webServer.on("/manifest.json", HTTP_GET, handleManifest);
    webServer.on("/logs", HTTP_GET, handleLogsPage);
    webServer.on("/api/logs", HTTP_GET, handleApiLogs);
    webServer.on("/api/state", HTTP_GET, handleApiState);
    webServer.on("/api/framebuffer", HTTP_GET, handleApiFramebuffer);
    webServer.on("/api/export", HTTP_GET, handleApiExport);
    webServer.on("/api/import", HTTP_POST, handleApiImport);
    webServer.on("/api/control", HTTP_POST, handleApiControl);
    webServer.on("/api/action", HTTP_POST, handleApiAction);
    webServer.on("/api/timer", HTTP_POST, handleApiTimer);
    webServer.on("/api/alarms", HTTP_POST, handleApiAlarms);
    webServer.on("/api/pixelart", HTTP_POST, handleApiPixelArt);
    webServer.on("/api/message", HTTP_POST, handleApiMessage);
    webServer.on("/save", HTTP_POST, handleSave);
#if ENABLE_WEB_UPDATE
    if (cfg.webPin[0] != '\0')
      httpUpdater.setup(&webServer, "/update", "admin", cfg.webPin);
    else
      httpUpdater.setup(&webServer, "/update");
#endif
#if ENABLE_ALEXA
    webServer.on("/description.xml", HTTP_GET, sendHueDescription);
    webServer.on("/api/description.xml", HTTP_GET, sendHueDescription);
    webServer.on("/api", HTTP_POST, handleAlexaApi);
#endif
    webServer.onNotFound(handleNotFound);
    webServer.begin();
    webStarted = true;
    Serial.println(F("Web portal started on port 80"));
  }

  if (apModeActive && !dnsStarted) {
    captiveDns.start(53, "*", WiFi.softAPIP());
    dnsStarted = true;
    Serial.println(F("Captive DNS started"));
  } else if (!apModeActive && dnsStarted) {
    captiveDns.stop();
    dnsStarted = false;
  }

#if ENABLE_ALEXA
  initAlexaIds();
  if (cfg.alexaEnabled && !apModeActive)
    startAlexaSsdp();
  else
    stopAlexaSsdp();
#endif
}

static void handleWebPortalLoop() {
  if (dnsStarted)
    captiveDns.processNextRequest();
  if (webStarted)
    webServer.handleClient();
#if ENABLE_ALEXA
  handleAlexaSsdpLoop();
#endif
}
