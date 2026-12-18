#pragma once
#include <Arduino.h>
#include <stdarg.h>

#define LOG_MAX_LINES 24
#define LOG_LINE_LEN 64

static char logRing[LOG_MAX_LINES][LOG_LINE_LEN];
static uint8_t logHead = 0;
static uint8_t logCount = 0;

static void logEvent(const char *msg) {
  if (!msg)
    return;
  unsigned long sec = millis() / 1000UL;
  snprintf(logRing[logHead], LOG_LINE_LEN, "[%lus] %s", sec, msg);
  Serial.println(logRing[logHead]);
  logHead = (logHead + 1) % LOG_MAX_LINES;
  if (logCount < LOG_MAX_LINES)
    logCount++;
}

static void logEventF(const char *fmt, ...) {
  char body[LOG_LINE_LEN - 10];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(body, sizeof(body), fmt, ap);
  va_end(ap);
  logEvent(body);
}

static void writeLogsJson(String &out) {
  out.reserve(logCount * 48 + 16);
  out = "[";
  uint8_t start = (logCount == LOG_MAX_LINES) ? logHead : 0;
  for (uint8_t i = 0; i < logCount; ++i) {
    if (i > 0)
      out += ',';
    out += '"';
    const char *s = logRing[(start + i) % LOG_MAX_LINES];
    while (*s) {
      if (*s == '"' || *s == '\\')
        out += '\\';
      if ((unsigned char)*s >= 0x20)
        out += *s;
      ++s;
    }
    out += '"';
  }
  out += ']';
}
