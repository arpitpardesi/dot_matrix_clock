#pragma once
#include <ArduinoJson.h>
#include <DNSServer.h>
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include "config.h"
#include "event_log.h"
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
extern bool inDeepSleepWindow();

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

static const char PORTAL_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#0b0e14">
<link rel="manifest" href="/manifest.json">
<title>Dot Matrix Clock</title>
<style>
  :root{
    color-scheme:dark;
    --bg:#0b0e14;
    --card:#131822;
    --card2:#0d1119;
    --fg:#eef2f7;
    --mut:#8d9ab0;
    --acc:#ff3b3b;
    --acc2:#ff6b6b;
    --acc-bg:rgba(255,59,59,.14);
    --b:#232c3d;
    --b2:#2f3b52;
    --ok:#22c55e;
  }
  *{box-sizing:border-box}
  body{
    margin:0;
    min-block-size:100dvb;
    inline-size:100%;
    font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;
    background:radial-gradient(1200px 500px at 15% -10%,rgba(255,42,42,.08),transparent 60%),var(--bg);
    color:var(--fg);
    line-height:1.35;
  }
  .topbar{
    position:sticky;
    inset-block-start:0;
    z-index:20;
    display:flex;
    flex-wrap:wrap;
    align-items:center;
    gap:10px 14px;
    padding:10px clamp(12px,2vw,24px);
    background:rgba(11,14,20,.9);
    backdrop-filter:blur(10px);
    border-block-end:1px solid var(--b);
  }
  .brand{display:flex;align-items:center;gap:10px;min-inline-size:0}
  .dot{inline-size:10px;block-size:10px;border-radius:50%;background:var(--acc);box-shadow:0 0 10px var(--acc);flex:none}
  h1{font-size:clamp(1.05rem,1.5vw,1.35rem);margin:0;letter-spacing:-.01em;white-space:nowrap}
  .pill{
    font-size:clamp(.72rem,.9vw,.82rem);
    color:var(--mut);
    background:var(--card);
    border:1px solid var(--b);
    border-radius:999px;
    padding:4px 11px;
    min-inline-size:0;
    overflow:hidden;
    text-overflow:ellipsis;
    white-space:nowrap;
    flex:1 1 200px;
    max-inline-size:fit-content;
  }
  .top-actions{display:flex;align-items:center;gap:8px;margin-inline-start:auto;flex-wrap:wrap}
  .top-actions a,.top-actions button{inline-size:auto;margin:0;padding:7px 12px;font-size:.82rem}
  main{
    inline-size:100%;
    padding:clamp(10px,1.6vw,22px) clamp(12px,2vw,24px) clamp(18px,2.5vw,32px);
    display:grid;
    grid-template-columns:minmax(0,1fr);
    gap:clamp(10px,1.3vw,16px);
    align-items:stretch;
  }
  .card{
    background:var(--card);
    border:1px solid var(--b);
    border-radius:14px;
    padding:clamp(12px,1.4vw,18px);
    min-inline-size:0;
    display:flex;
    flex-direction:column;
    gap:10px;
  }
  .card-head{display:flex;align-items:center;justify-content:space-between;gap:8px;flex-wrap:wrap}
  h2{
    font-size:clamp(.82rem,1vw,.92rem);
    margin:0;
    color:#f8fafc;
    text-transform:uppercase;
    letter-spacing:.06em;
    font-weight:700;
  }
  h2.subh{color:var(--acc2);font-size:.78rem;margin-block-start:4px}
  .badge{font-size:.72rem;color:var(--mut);background:var(--card2);border:1px solid var(--b);border-radius:999px;padding:2px 8px}
  .preview-box{
    flex:1;
    display:flex;
    align-items:center;
    justify-content:center;
    background:#070404;
    border:1px solid #2c1717;
    border-radius:12px;
    padding:clamp(6px,1vw,12px);
    box-shadow:inset 0 0 28px rgba(255,30,30,.08);
    min-inline-size:0;
  }
  canvas{inline-size:100%;block-size:auto;aspect-ratio:2/1;display:block;border-radius:6px}
  label{display:block;font-size:.76rem;color:var(--mut);margin:0 0 4px}
  .field{min-inline-size:0}
  input,select,button,a.btn{
    inline-size:100%;
    padding:8px 10px;
    border-radius:8px;
    border:1px solid var(--b2);
    background:var(--card2);
    color:var(--fg);
    font:inherit;
    font-size:.88rem;
    min-inline-size:0;
  }
  input:focus-visible,select:focus-visible,button:focus-visible,a.btn:focus-visible{
    outline:2px solid var(--acc);
    outline-offset:1px;
    border-color:var(--acc);
  }
  input[type=checkbox]{inline-size:16px;block-size:16px;margin:0;accent-color:var(--acc);flex:none}
  input[type=range]{padding:0;background:transparent;border:none;accent-color:var(--acc);cursor:pointer;block-size:26px}
  .chk{display:flex;align-items:center;gap:8px;margin:0;font-size:.84rem;color:var(--fg);cursor:pointer}
  .row{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:8px}
  .row-3{display:grid;grid-template-columns:repeat(auto-fit,minmax(130px,1fr));gap:8px}
  .chk-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(190px,1fr));gap:8px 14px;padding-block:4px}
  .faces{display:grid;grid-template-columns:repeat(auto-fill,minmax(112px,1fr));gap:7px;flex:1;align-content:start}
  .btns{display:grid;grid-template-columns:repeat(auto-fit,minmax(108px,1fr));gap:7px}
  button,a.btn{
    background:var(--acc);
    color:#fff;
    font-weight:600;
    border:1px solid transparent;
    cursor:pointer;
    text-align:center;
    text-decoration:none;
    display:inline-flex;
    align-items:center;
    justify-content:center;
    transition:background .15s,border-color .15s,transform .06s;
  }
  button:hover,a.btn:hover{filter:brightness(1.08)}
  button:active,a.btn:active{transform:translateY(1px)}
  button.sec,a.btn.sec{background:#1c2433;border-color:var(--b2);color:var(--fg);font-weight:500}
  button.sec:hover,a.btn.sec:hover{background:#253044;border-color:#3d4d68}
  button.sec.active{background:var(--acc-bg);border-color:var(--acc);color:#fff;font-weight:600;box-shadow:0 0 0 1px rgba(255,59,59,.25) inset}
  button.danger{background:#5f1a1a;border-color:#8a2727;color:#ffe5e5}
  button.danger:hover{background:#7b2222}
  .bri-wrap{background:var(--card2);border:1px solid var(--b);border-radius:10px;padding:8px 11px}
  .bri-head{display:flex;justify-content:space-between;align-items:center;font-size:.8rem;color:var(--mut);margin-block-end:2px}
  .bri-head strong{color:var(--fg);font-variant-numeric:tabular-nums}
  .note{font-size:.79rem;color:var(--acc2);min-block-size:1.1em}
  .muted{font-size:.79rem;color:var(--mut)}
  .mt-auto{margin-block-start:auto}
  .sec-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(260px,1fr));gap:12px}
  .subbox{background:var(--card2);border:1px solid var(--b);border-radius:11px;padding:12px;display:flex;flex-direction:column;gap:9px;min-inline-size:0}
  .stats{display:flex;flex-wrap:wrap;gap:8px;align-items:center;align-content:flex-start}
  .chip{
    background:var(--card2);
    border:1px solid var(--b);
    border-radius:9px;
    padding:7px 11px;
    font-size:.8rem;
    color:var(--mut);
    font-variant-numeric:tabular-nums;
  }
  @media (min-width:720px){
    main{grid-template-columns:repeat(2,minmax(0,1fr))}
    .span-p,.span-cf,.span-set,.span-diag{grid-column:1 / -1}
  }
  @media (min-width:1120px){
    main{grid-template-columns:repeat(12,minmax(0,1fr))}
    .span-p{grid-column:span 7}
    .span-q{grid-column:span 5}
    .span-cf{grid-column:span 8}
    .span-of{grid-column:span 4}
    .span-w{grid-column:span 4}
    .span-m{grid-column:span 4}
    .span-t{grid-column:span 4}
    .span-set{grid-column:span 12}
    .span-bak{grid-column:span 4}
    .span-diag{grid-column:span 8}
  }
  @media (min-width:1540px){
    .span-p{grid-column:span 8}
    .span-q{grid-column:span 4}
    .span-cf{grid-column:span 9}
    .span-of{grid-column:span 3}
    .faces{grid-template-columns:repeat(auto-fill,minmax(126px,1fr))}
  }
</style>
</head>
<body>
<header class="topbar">
  <div class="brand"><span class="dot" aria-hidden="true"></span><h1>Dot Matrix Clock</h1></div>
  <div class="pill" id="statusLine">Loading status...</div>
  <nav class="top-actions" aria-label="Primary actions">
    <a class="btn sec" href="/logs">Logs</a>
    <a class="btn sec" href="/update">Update</a>
    <button class="sec" id="sleepBtn" onclick="ctl({sleep:!state.sleep})">Sleep</button>
  </nav>
</header>

<main>
  <section class="card span-p">
    <div class="card-head">
      <h2>Live Preview</h2>
      <div style="display:flex;align-items:center;gap:10px">
        <span class="badge" id="resBadge">32×16 Red LED</span>
        <label class="chk" style="font-size:.78rem"><input type="checkbox" id="livePrev" checked>Live</label>
      </div>
    </div>
    <div class="preview-box">
      <canvas id="ledCanvas" width="512" height="256"></canvas>
    </div>
  </section>

  <section class="card span-q">
    <div class="card-head"><h2>Quick Control</h2><span class="badge">Instant</span></div>
    <div class="bri-wrap">
      <div class="bri-head"><span>Day Brightness</span><strong id="briVal">8</strong></div>
      <input type="range" id="briRange" min="0" max="15" value="8" onchange="ctl({brightness:Number(this.value)})" oninput="document.getElementById('briVal').textContent=this.value">
    </div>
    <div class="btns">
      <button class="sec" onclick="act('dismiss')">Dismiss</button>
      <button class="sec" onclick="act('info')">Show Info</button>
      <button class="sec" onclick="act('refresh_weather')">Refresh Wx</button>
      <button class="sec" onclick="act('test_chime')">Test Chime</button>
      <button class="sec" onclick="act('welcome')">Welcome</button>
      <button class="sec" onclick="act('toggle_24h')">12H / 24H</button>
    </div>
    <button class="danger mt-auto" onclick="if(confirm('Restart clock?'))act('restart')">Restart Clock</button>
  </section>

  <section class="card span-cf">
    <div class="card-head"><h2>Clock Faces</h2><span class="badge">16 Styles</span></div>
    <div class="faces">
      <button class="sec" data-mode="0" onclick="ctl({mode:0})">Big Time</button>
      <button class="sec" data-mode="1" onclick="ctl({mode:1})">Time + Sec</button>
      <button class="sec" data-mode="2" onclick="ctl({mode:2})">Date &amp; Day</button>
      <button class="sec" data-mode="6" onclick="ctl({mode:6})">Binary BCD</button>
      <button class="sec" data-mode="7" onclick="ctl({mode:7})">Progress Bars</button>
      <button class="sec" data-mode="9" onclick="ctl({mode:9})">Matrix Rain</button>
      <button class="sec" data-mode="10" onclick="ctl({mode:10})">Analog + Dig</button>
      <button class="sec" data-mode="11" onclick="ctl({mode:11})">Stacked + Sec</button>
      <button class="sec" data-mode="12" onclick="ctl({mode:12})">Bounce</button>
      <button class="sec" data-mode="13" onclick="ctl({mode:13})">Skyline EQ</button>
      <button class="sec" data-mode="14" onclick="ctl({mode:14})">ECG Pulse</button>
      <button class="sec" data-mode="15" onclick="ctl({mode:15})">Pac-Man</button>
      <button class="sec" data-mode="16" onclick="ctl({mode:16})">Hourglass</button>
      <button class="sec" data-mode="17" onclick="ctl({mode:17})">Pong</button>
      <button class="sec" data-mode="18" onclick="ctl({mode:18})">Ocean Wave</button>
      <button class="sec" data-mode="19" onclick="ctl({mode:19})">Starfield</button>
    </div>
  </section>

  <section class="card span-of">
    <div class="card-head"><h2>Other Faces</h2><span class="badge">4 Modes</span></div>
    <div class="faces" style="grid-template-columns:repeat(2,minmax(0,1fr))">
      <button class="sec" data-mode="3" onclick="ctl({mode:3})">Weather</button>
      <button class="sec" data-mode="4" onclick="ctl({mode:4})">Brightness</button>
      <button class="sec" data-mode="5" onclick="ctl({mode:5})">Timer / SW</button>
      <button class="sec" data-mode="8" onclick="ctl({mode:8})">Event Count</button>
    </div>
  </section>

  <section class="card span-w">
    <div class="card-head"><h2>Welcome Message</h2><span class="badge">Boot</span></div>
    <label class="chk"><input type="checkbox" id="welcomeEnabled" onchange="ctl({welcomeEnabled:this.checked})">Show Welcome Message on Boot</label>
    <div class="field">
      <label for="welcomeMsg">Welcome Text</label>
      <input id="welcomeMsg" maxlength="39" placeholder="WELCOME" onchange="ctl({welcomeMsg:this.value})">
    </div>
    <div class="row">
      <div class="field"><label for="welcomeAnim">Animation</label>
        <select id="welcomeAnim" onchange="ctl({welcomeAnim:Number(this.value)})">
          <option value="0">Scroll Left</option>
          <option value="1">Bounce</option>
          <option value="2">Typewriter</option>
          <option value="3">Slide Up</option>
          <option value="4">Static / Blink</option>
          <option value="5">Sparkle Reveal</option>
        </select>
      </div>
      <div class="field"><label for="welcomeSize">Size / Layout</label>
        <select id="welcomeSize" onchange="ctl({welcomeSize:Number(this.value)})">
          <option value="0">Auto-Fit</option>
          <option value="1">Single Row</option>
          <option value="2">2-Line Wrap</option>
          <option value="3">Full-Height Big 2×</option>
        </select>
      </div>
    </div>
    <div class="row">
      <div class="field"><label for="welcomeSpeed">Speed</label>
        <select id="welcomeSpeed" onchange="ctl({welcomeSpeed:Number(this.value)})">
          <option value="0">Slow</option>
          <option value="1">Normal</option>
          <option value="2">Fast</option>
        </select>
      </div>
      <div class="field"><label for="welcomeAlign">Alignment</label>
        <select id="welcomeAlign" onchange="ctl({welcomeAlign:Number(this.value)})">
          <option value="0">Left</option>
          <option value="1">Center</option>
          <option value="2">Right</option>
        </select>
      </div>
    </div>
    <button class="mt-auto" onclick="previewWelcome()">Preview Welcome</button>
  </section>

  <section class="card span-m">
    <div class="card-head"><h2>Message Display</h2><span class="badge">Queue / Alert</span></div>
    <div class="row">
      <div class="field"><label for="msgAnim">Animation</label>
        <select id="msgAnim" onchange="ctl({msgAnim:Number(this.value)})">
          <option value="0">Scroll Left</option>
          <option value="1">Bounce</option>
          <option value="2">Typewriter</option>
          <option value="3">Slide Up</option>
          <option value="4">Static / Blink</option>
          <option value="5">Sparkle Reveal</option>
        </select>
      </div>
      <div class="field"><label for="msgSize">Size / Layout</label>
        <select id="msgSize" onchange="ctl({msgSize:Number(this.value)})">
          <option value="0">Auto-Fit</option>
          <option value="1">Single Row</option>
          <option value="2">2-Line Wrap</option>
          <option value="3">Full-Height Big 2×</option>
        </select>
      </div>
    </div>
    <div class="row">
      <div class="field"><label for="msgSpeed">Speed</label>
        <select id="msgSpeed" onchange="ctl({msgSpeed:Number(this.value)})">
          <option value="0">Slow</option>
          <option value="1">Normal</option>
          <option value="2">Fast</option>
        </select>
      </div>
      <div class="field"><label for="msgAlign">Alignment</label>
        <select id="msgAlign" onchange="ctl({msgAlign:Number(this.value)})">
          <option value="0">Left</option>
          <option value="1">Center</option>
          <option value="2">Right</option>
        </select>
      </div>
    </div>
    <div class="field">
      <label for="scrollTxt">Message / Priority Alert</label>
      <input id="scrollTxt" maxlength="95" placeholder="Hello or urgent alert!">
    </div>
    <div class="row" style="align-items:center">
      <select id="msgRep"><option value="1">Repeat 1×</option><option value="2">Repeat 2×</option><option value="3">Repeat 3×</option><option value="5">Repeat 5×</option></select>
      <label class="chk"><input type="checkbox" id="msgPri">Urgent Alert</label>
    </div>
    <button class="mt-auto" onclick="sendMsg()">Send Now</button>
    <div id="msgStatus" class="note"></div>
  </section>

  <section class="card span-t">
    <div class="card-head"><h2>Pomodoro / Timer &amp; Stopwatch</h2><span class="badge">Focus</span></div>
    <div class="row">
      <div class="field"><label for="tmMin">Minutes</label><input id="tmMin" type="number" min="1" max="99" value="25"></div>
      <div class="field" style="display:flex;align-items:flex-end"><button onclick="tmr('start')">Start Countdown</button></div>
    </div>
    <div class="row">
      <button class="sec" onclick="tmr('pause')">Pause / Resume</button>
      <button class="sec" onclick="tmr('stop')">Stop Countdown</button>
      <button class="sec" onclick="tmr('sw_start')">Stopwatch Start/Pause</button>
      <button class="sec" onclick="tmr('sw_reset')">Stopwatch Reset</button>
    </div>
    <div id="tmStatus" class="muted mt-auto"></div>
  </section>

  <form class="card span-set" method="POST" action="/save">
    <div class="card-head"><h2>Settings</h2><button type="submit" style="inline-size:auto;padding-inline:18px">Save &amp; Apply</button></div>
    <div class="sec-grid">
      <div class="subbox">
        <h2 class="subh">WiFi &amp; Weather</h2>
        <div class="row">
          <div class="field"><label for="wifiSsid">WiFi SSID</label><input name="wifiSsid" id="wifiSsid" maxlength="32"></div>
          <div class="field"><label for="wifiPass">WiFi Password (blank=keep)</label><input name="wifiPass" id="wifiPass" type="password" maxlength="64" placeholder="••••••••"></div>
        </div>
        <div class="row">
          <div class="field"><label for="owmCity">City (e.g. Mhow,IN)</label><input name="owmCity" id="owmCity" maxlength="39"></div>
          <div class="field"><label for="owmUnits">Units</label><select name="owmUnits" id="owmUnits"><option value="metric">Metric (°C)</option><option value="imperial">Imperial (°F)</option></select></div>
        </div>
        <div class="field"><label for="owmApiKey">OpenWeatherMap API Key (blank=keep)</label><input name="owmApiKey" id="owmApiKey" type="password" maxlength="39" placeholder="••••••••"></div>
      </div>

      <div class="subbox">
        <h2 class="subh">Time &amp; Transition</h2>
        <div class="field"><label for="tzPreset">Timezone Preset (Auto-DST)</label>
          <select id="tzPreset" onchange="if(this.value)document.getElementById('tzString').value=this.value">
            <option value="">— Custom —</option>
            <option value="IST-5:30">India (IST-5:30)</option>
            <option value="UTC0">UTC</option>
            <option value="GMT0BST,M3.5.0/1,M10.5.0">UK (GMT/BST)</option>
            <option value="CET-1CEST,M3.5.0,M10.5.0/3">Europe (CET/CEST)</option>
            <option value="EST5EDT,M3.2.0,M11.1.0">US Eastern (EST/EDT)</option>
            <option value="CST6CDT,M3.2.0,M11.1.0">US Central (CST/CDT)</option>
            <option value="PST8PDT,M3.2.0,M11.1.0">US Pacific (PST/PDT)</option>
            <option value="JST-9">Japan (JST-9)</option>
            <option value="AEST-10AEDT,M10.1.0,M4.1.0/3">Sydney (AEST/AEDT)</option>
          </select>
        </div>
        <div class="row">
          <div class="field"><label for="tzString">POSIX TZ String</label><input name="tzString" id="tzString" maxlength="47" placeholder="IST-5:30"></div>
          <div class="field"><label for="utcOffset">Fallback UTC Offset</label><input name="utcOffset" id="utcOffset" type="number" step="0.25" min="-12" max="14"></div>
        </div>
        <div class="field"><label for="transitionStyle">Transition Style</label>
          <select name="transitionStyle" id="transitionStyle"><option value="0">Slide</option><option value="1">Wipe</option><option value="2">Matrix Rain</option><option value="3">Curtain</option><option value="4">Dissolve</option><option value="5">Checkerboard</option><option value="6">Slide Up</option></select>
        </div>
      </div>

      <div class="subbox">
        <h2 class="subh">Night &amp; Deep Sleep</h2>
        <div class="row-3">
          <div class="field"><label for="nightBrightness">Night Bri (0-15)</label><input name="nightBrightness" id="nightBrightness" type="number" min="0" max="15"></div>
          <div class="field"><label for="nightStartHour">Night Start</label><input name="nightStartHour" id="nightStartHour" type="number" min="0" max="23"></div>
          <div class="field"><label for="nightEndHour">Night End</label><input name="nightEndHour" id="nightEndHour" type="number" min="0" max="23"></div>
        </div>
        <div class="row-3">
          <div class="field"><label for="deepSleepStartHour">Sleep Start</label><input name="deepSleepStartHour" id="deepSleepStartHour" type="number" min="0" max="23"></div>
          <div class="field"><label for="deepSleepEndHour">Sleep End</label><input name="deepSleepEndHour" id="deepSleepEndHour" type="number" min="0" max="23"></div>
          <div class="field"><label for="deepSleepWakeSec">Tap Wake (s)</label><input name="deepSleepWakeSec" id="deepSleepWakeSec" type="number" min="3" max="120"></div>
        </div>
        <div class="chk-grid" style="grid-template-columns:1fr">
          <label class="chk"><input type="checkbox" name="nightEnabled" id="nightEnabled" value="1">Night auto-dim</label>
          <label class="chk"><input type="checkbox" name="sunAutoDim" id="sunAutoDim" value="1">Use real Sunrise/Sunset for auto-dim</label>
          <label class="chk"><input type="checkbox" name="deepSleepEnabled" id="deepSleepEnabled" value="1">Scheduled Deep Sleep (screen off)</label>
        </div>
      </div>

      <div class="subbox">
        <h2 class="subh">Event &amp; Security</h2>
        <div class="row-3">
          <div class="field"><label for="eventLabel">Event Label (9)</label><input name="eventLabel" id="eventLabel" maxlength="9"></div>
          <div class="field"><label for="eventMonth">Month (1-12)</label><input name="eventMonth" id="eventMonth" type="number" min="1" max="12"></div>
          <div class="field"><label for="eventDay">Day (1-31)</label><input name="eventDay" id="eventDay" type="number" min="1" max="31"></div>
        </div>
        <div class="field"><label for="webPin">Web Portal PIN (user: admin, blank=keep)</label><input name="webPin" id="webPin" type="password" maxlength="15" placeholder="••••••••"></div>
        <label class="chk"><input type="checkbox" name="clearWebPin" value="1">Disable Web Portal PIN</label>
      </div>

      <div class="subbox">
        <h2 class="subh">Alexa &amp; OTA</h2>
        <div class="row">
          <div class="field"><label for="alexaName">Alexa Device Name</label><input name="alexaName" id="alexaName" maxlength="23"></div>
          <div class="field"><label for="otaHostname">OTA Hostname</label><input name="otaHostname" id="otaHostname" maxlength="23"></div>
        </div>
        <label class="chk"><input type="checkbox" name="alexaEnabled" id="alexaEnabled" value="1">Alexa (Hue discovery)</label>
        <label class="chk"><input type="checkbox" name="otaEnabled" id="otaEnabled" value="1">Enable ArduinoOTA</label>
      </div>

      <div class="subbox">
        <h2 class="subh">MQTT / Home Assistant</h2>
        <div class="row">
          <div class="field"><label for="mqttHost">Broker Host</label><input name="mqttHost" id="mqttHost" maxlength="47"></div>
          <div class="field"><label for="mqttPort">Port</label><input name="mqttPort" id="mqttPort" type="number" min="1" max="65535"></div>
        </div>
        <div class="row">
          <div class="field"><label for="mqttUser">MQTT User</label><input name="mqttUser" id="mqttUser" maxlength="31"></div>
          <div class="field"><label for="mqttPass">MQTT Pass (blank=keep)</label><input name="mqttPass" id="mqttPass" type="password" maxlength="47" placeholder="••••••••"></div>
        </div>
        <div class="row" style="align-items:end">
          <div class="field"><label for="mqttPrefix">Topic Prefix</label><input name="mqttPrefix" id="mqttPrefix" maxlength="23"></div>
          <label class="chk" style="padding-block:8px"><input type="checkbox" name="mqttEnabled" id="mqttEnabled" value="1">Enable MQTT</label>
        </div>
      </div>
    </div>

    <div class="chk-grid">
      <label class="chk"><input type="checkbox" name="use24h" id="use24h" value="1">24-hour clock format</label>
      <label class="chk"><input type="checkbox" name="hourlyChime" id="hourlyChime" value="1">Hourly visual chime</label>
      <label class="chk"><input type="checkbox" name="pixelShift" id="pixelShift" value="1">Pixel-shift burn-in protection</label>
    </div>
    <button type="submit">Save &amp; Apply All Settings</button>
  </form>

  <section class="card span-bak">
    <div class="card-head"><h2>Backup &amp; Firmware</h2></div>
    <label class="chk"><input type="checkbox" id="expSec">Include passwords/API key in export</label>
    <div class="row">
      <button class="sec" onclick="exportCfg()">Export Config</button>
      <button class="sec" onclick="document.getElementById('impFile').click()">Import Config</button>
    </div>
    <input type="file" id="impFile" accept=".json,application/json" style="display:none" onchange="importCfg(this.files[0])">
    <div class="row">
      <a class="btn sec" href="/update">Firmware Update</a>
      <a class="btn sec" href="/logs">Live Logs</a>
    </div>
    <div id="bakStatus" class="note"></div>
  </section>

  <section class="card span-diag">
    <div class="card-head"><h2>System Diagnostics</h2><span class="badge">Live Telemetry</span></div>
    <div class="stats" id="sysStat"></div>
  </section>
</main>

<script>
let state={};
async function loadState(){
  const r=await fetch('/api/state'); state=await r.json();
  document.getElementById('statusLine').textContent=
    (state.apMode?(state.wifiSsid?'AP (Retrying WiFi)':'Setup AP'):(state.wifiConnected?'WiFi: '+state.ip:'WiFi: Reconnecting'))+' • Mode '+state.mode+
    (state.sleep?' (Sleeping)':(state.deepSleep?' (Deep Sleep)':''))+(state.weatherOk?' • '+state.temp+(state.units==='metric'?'°C':'°F')+' '+state.cond:'');
  document.getElementById('sleepBtn').textContent=state.sleep?'Wake':'Sleep';
  document.getElementById('briRange').value=state.brightness;
  document.getElementById('briVal').textContent=state.brightness;
  for(const b of document.querySelectorAll('[data-mode]')){
    const on=Number(b.dataset.mode)===Number(state.mode);
    b.classList.toggle('active',on);
    b.setAttribute('aria-pressed',on?'true':'false');
  }
  for(const k of ['wifiSsid','owmCity','owmUnits','tzString','utcOffset','transitionStyle','welcomeMsg','welcomeAnim','welcomeSize','welcomeSpeed','welcomeAlign','msgAnim','msgSize','msgSpeed','msgAlign','nightBrightness','nightStartHour','nightEndHour','deepSleepStartHour','deepSleepEndHour','deepSleepWakeSec','eventLabel','eventMonth','eventDay','alexaName','otaHostname','mqttHost','mqttPort','mqttUser','mqttPrefix']){
    const el=document.getElementById(k); if(el && state[k]!==undefined) el.value=state[k];
  }
  for(const k of ['nightEnabled','sunAutoDim','deepSleepEnabled','use24h','hourlyChime','pixelShift','welcomeEnabled','alexaEnabled','otaEnabled','mqttEnabled']){
    const el=document.getElementById(k); if(el) el.checked=!!state[k];
  }
  const tNames=['Idle','Countdown running','Countdown paused','ALARM! Tap to dismiss','Stopwatch running','Stopwatch paused'];
  let tSec=state.timerSec||0;
  let tFmt=String(Math.floor(tSec/60)).padStart(2,'0')+':'+String(tSec%60).padStart(2,'0');
  document.getElementById('tmStatus').textContent=
    tNames[state.timerState||0]+((state.timerState||0)>0?' ('+tFmt+')':'')+
    (state.unreadAlert?' • Unread Alert':'');
  const chips=[
    'Heap: '+state.freeHeap+' B',
    'RSSI: '+(state.rssi!==undefined?state.rssi+' dBm':'—'),
    'Uptime: '+state.uptime+' s',
    'Time: '+(state.timeSynced?'Synced':'Waiting'),
    'MQTT: '+(state.mqttEnabled?(state.mqttConnected?'Connected':'Offline'):'Off')
  ];
  if(state.sunrise) chips.push('Rise: '+state.sunrise);
  if(state.sunset) chips.push('Set: '+state.sunset);
  if(state.weatherOk){
    chips.push('RH: '+state.humidity+'%');
    chips.push('FL: '+state.feelsLike+(state.units==='metric'?'°C':'°F'));
    chips.push('Wind: '+state.wind+(state.units==='metric'?' m/s':' mph'));
  }
  if(state.forecastOk) chips.push('Hi/Lo: '+state.fcMax+'/'+state.fcMin+(state.rainSoon?' (Rain)':''));
  document.getElementById('sysStat').innerHTML=chips.map(c=>'<span class="chip">'+c+'</span>').join('');
}
async function tmr(cmd){
  const min=Number(document.getElementById('tmMin').value)||25;
  await fetch('/api/timer',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({cmd:cmd,minutes:min})});
  loadState(); drawPreview();
}
async function previewWelcome(){
  await ctl({welcomeMsg:document.getElementById('welcomeMsg').value.trim()||'WELCOME',welcomeEnabled:document.getElementById('welcomeEnabled').checked,welcomeAnim:Number(document.getElementById('welcomeAnim').value),welcomeSize:Number(document.getElementById('welcomeSize').value),welcomeSpeed:Number(document.getElementById('welcomeSpeed').value),welcomeAlign:Number(document.getElementById('welcomeAlign').value)});
  act('welcome');
}
async function ctl(obj){
  await fetch('/api/control',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(obj)});
  loadState(); drawPreview();
}
async function act(name){
  const r=await fetch('/api/action',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({action:name})});
  document.getElementById('msgStatus').textContent=r.ok?('Done: '+name):'Action failed';
  loadState(); drawPreview();
}
async function sendMsg(){
  const t=document.getElementById('scrollTxt').value.trim();
  if(!t) return;
  const rep=Number(document.getElementById('msgRep').value)||1;
  const pri=document.getElementById('msgPri').checked?1:0;
  const r=await fetch('/api/message',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({text:t,repeats:rep,priority:pri})});
  document.getElementById('msgStatus').textContent=r.ok?(pri?'Alert sent!':'Queued!'):'Failed';
}
async function drawPreview(){
  if(!document.getElementById('livePrev').checked || document.visibilityState!=='visible') return;
  try{
    const r=await fetch('/api/framebuffer'); const d=await r.json();
    const cv=document.getElementById('ledCanvas'), ctx=cv.getContext('2d');
    const w=d.w||32, h=d.h||16, s=16;
    if(cv.width!==w*s||cv.height!==h*s){cv.width=w*s;cv.height=h*s;}
    ctx.fillStyle='#070404'; ctx.fillRect(0,0,cv.width,cv.height);
    const hex=d.hex||'';
    const valBri=(d.bri!==undefined?d.bri:8)/15;
    const redAlpha=0.35+0.65*valBri;
    const onColor='rgba(255,42,42,'+redAlpha.toFixed(2)+')';
    ctx.shadowColor='#ff2a2a';
    for(let y=0;y<h;y++){
      const page=(y>>3), bit=(1<<(y&7));
      for(let x=0;x<w;x++){
        const idx=(page*w+x)*2;
        const val=parseInt(hex.substr(idx,2),16)||0;
        const on=!d.sleeping && (val&bit);
        ctx.shadowBlur=on?(3+valBri*9):0;
        ctx.beginPath();
        ctx.arc(x*s+8,y*s+8,5.6,0,6.283);
        ctx.fillStyle=on?onColor:'#240c0c';
        ctx.fill();
      }
    }
    ctx.shadowBlur=0;
  }catch(e){}
}
function exportCfg(){
  const inc=document.getElementById('expSec').checked?'1':'0';
  window.location='/api/export?includeSecrets='+inc;
}
async function importCfg(file){
  if(!file) return;
  const txt=await file.text();
  const r=await fetch('/api/import',{method:'POST',headers:{'Content-Type':'application/json'},body:txt});
  document.getElementById('bakStatus').textContent=r.ok?'Config restored & applied!':'Import failed';
  if(r.ok) loadState();
}
loadState(); drawPreview(); setInterval(drawPreview,500);
</script>
</body>
</html>)rawliteral";

static void handleRoot() {
  webServer.send_P(200, "text/html", PORTAL_HTML);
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
  StaticJsonDocument<896> doc;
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

  String out;
  serializeJson(doc, out);
  webServer.send(200, "application/json", out);
}

static void handleApiFramebuffer() {
  uint8_t bri = (lastSentBrightness <= 15) ? lastSentBrightness : cfg.brightness;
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
  StaticJsonDocument<896> doc;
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
  if (includeSecrets) {
    doc["wifiPass"] = cfg.wifiPass;
    doc["owmApiKey"] = cfg.owmApiKey;
    doc["mqttPass"] = cfg.mqttPass;
  }
  String out;
  serializeJsonPretty(doc, out);
  webServer.sendHeader("Content-Disposition",
                       "attachment; filename=\"dotclock-config.json\"");
  webServer.send(200, "application/json", out);
}

static void handleApiImport() {
  if (!requireWebAuth())
    return;
  StaticJsonDocument<896> doc;
  if (deserializeJson(doc, webServer.arg("plain"))) {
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
    cfg.webPin[0] = '\0';
  } else if (webServer.hasArg("webPin") && webServer.arg("webPin").length() > 0) {
    copyStr(cfg.webPin, sizeof(cfg.webPin), webServer.arg("webPin").c_str());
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
