# Dot Matrix Clock (ESP8266 • 32×16 Red LED Matrix)

A feature-packed, responsive **WiFi Dot Matrix Clock** built on an **ESP8266 (NodeMCU / Wemos D1 Mini)** driving **8× MAX7219** LED matrix modules (`32×16` red display) with a capacitive touch sensor.

Includes **20 bold clock & utility faces**, **7 transition effects**, a **gzipped tabbed Web Portal** with live brightness-aware display preview and device performance telemetry, **OpenWeatherMap** current weather & 12-hour forecast, **Pomodoro timer & stopwatch**, **MQTT / Home Assistant auto-discovery**, **Alexa (Hue bridge) emulation**, **OTA updates**, and automatic **power-cut WiFi recovery**.

![Platform](https://img.shields.io/badge/platform-ESP8266-blue)
![Display](https://img.shields.io/badge/display-32×16_MAX7219_Red-red)
![OTA](https://img.shields.io/badge/updates-ArduinoOTA_%2B_Web-green)
![Smart Home](https://img.shields.io/badge/smart_home-MQTT_%2F_HA_%2F_Alexa-purple)

---

## Highlights

- **20 Faces** — 16 clock faces (upgraded with bold `5×10`, `6×7`, and full-height `16px` cutout typography) + 4 utility faces (Weather, Brightness, Timer/Stopwatch, Event Countdown)
- **7 Transitions** — Slide, Wipe, Matrix Rain, Curtain, Dissolve, Checkerboard, Slide Up
- **Gzipped Responsive Web Portal** — Fast (`~12.4 KB` gzipped, loads in `~0.2 s`), tabbed UI (`Overview`, `Clock Faces`, `Messages`, `Timer`, `Settings`, `System & Perf`) with a live `512×256` red LED canvas preview and non-overlapping smart polling
- **Welcome & Alert Engine** — Boot greeting + 4-slot message queue + urgent priority alerts with 6 animations (`Scroll Left`, `Bounce`, `Typewriter`, `Slide Up`, `Static/Blink`, `Sparkle Reveal`), 4 layout sizes (`Auto-Fit`, `Single`, `2-Line Wrap`, `Big 2×`), 3 speeds, and 3 alignments (`Left`, `Center`, `Right`)
- **Weather & Forecast** — OpenWeatherMap current conditions (animated 8×8 icons, feels-like, humidity, wind, sunrise/sunset) + 12-hour Hi/Lo & rain alert, with URL-encoded city names
- **Power & Display Care** — Night auto-dim (schedule or real sunrise/sunset), scheduled Deep Sleep with tap-to-wake, smooth brightness fading, hourly visual chime, and safe burn-in pixel shift
- **Resilient Networking** — Built-in NTP with POSIX Auto-DST timezones, `WIFI_AP_STA` fallback with 30s background retry after power cuts (so the clock reconnects automatically when your router finishes booting), plus captive setup portal at `192.168.4.1`
- **Smart Home** — Full **Home Assistant MQTT auto-discovery** and **Alexa Hue v1 emulation** (SSDP + `/description.xml` + `/api`)
- **Safe Persistence & Maintenance** — Checksummed EEPROM config (`CFG_VERSION = 8` with lossless v7 → v8 migration) with deferred wear-leveling writes, JSON export/import backup, ring-buffer live logs (`/logs`), optional HTTP Basic Auth PIN, ArduinoOTA, and web firmware updater (`/update`)
- **Auto-Cycle Playlist** — Rotate automatically through only your selected favorite faces every `5–600s` (auto-pauses while sleeping, animating, or running a timer)
- **Daily Recurring Alarms (3 Slots)** — Weekday schedules (`Sun–Sat`), custom labels (`WAKE UP`, `MEDS`, etc.), sleep wake-up, and flashing urgent banner alerts
- **Pixel Art Studio** — Interactive `32×16` red LED drawing canvas right in the Web Portal with presets (`Heart`, `Smile`, `Star`, `Arrow`, `Invert`, `Copy Live`) and live display hold/expiry

---

## Hardware & Wiring

| Component | NodeMCU / D1 Mini Pin | GPIO | Notes |
|---|---|---|---|
| **MAX7219 DIN** | `D7` (MOSI) | `GPIO 13` | 8 cascaded 8×8 modules (`32×16`) |
| **MAX7219 CS** | `D6` (MISO) | `GPIO 12` | Chip select |
| **MAX7219 CLK** | `D5` (SCK) | `GPIO 14` | Clock |
| **Touch Sensor** | `D1` | `GPIO 5` | Active-high (`TTP223` or similar) |
| **Power** | `5V` / `GND` | — | Use a stable 5V 2A+ supply for 8 modules |

Default display constants in `dot_matrix_clock.ino`:
```cpp
#define NUM_MAX 8
#define LINE_WIDTH 32
#define ROTATE 90
```

---

## Faces (20 Modes)

### Clock Faces (16)
| Mode | Name | Style |
|---:|---|---|
| `0` | **Big Time** | Full 16px bold `digits7x16` (auto-fits to `5×16` on wide 24h hours) |
| `1` | **Time + Sec** | 16px bold time + seconds + AM/PM indicator |
| `2` | **Date & Day** | Time + alternating weekday / full date |
| `6` | **Binary BCD** | Classic binary-coded decimal clock |
| `7` | **Progress Bars** | Bold `5×10` time + Day / Hour / Second bars |
| `9` | **Matrix Rain** | Full 16px bold `HH:MM` halo cutout over falling rain |
| `10` | **Analog + Dig** | 15×15 round dial (with orbiting second pip) + bold `6×7` `HH`/`MM` |
| `11` | **Stacked + Sec** | Bold `6×7` `HH`/`MM` + big `5×10` `SS` + live seconds bar |
| `12` | **Bounce** | Bold `5×10` `HH:MM` bouncing smoothly with wall-impact sparks |
| `13` | **Skyline EQ** | Bold `5×10` time + 10-band equalizer with peak-hold dots |
| `14` | **ECG Pulse** | Bold `5×10` time + hospital-monitor sweep with erase gap |
| `15` | **Pac-Man** | Bold `5×10` time + chomping Pac-Man chased by an animated ghost |
| `16` | **Hourglass** | Live draining hourglass + sand stream + bold `6×7` `HH`/`MM` |
| `17` | **Pong** | Full 16px court with net, paddles, XOR ball & bold `5×10` scores |
| `18` | **Ocean Wave** | Bold `5×10` time + wind-reactive shimmering wave |
| `19` | **Starfield** | Full 16px bold `HH:MM` halo cutout inside 16-ray warp streaks |

### Utility & Info Faces (4)
| Mode | Name | Description |
|---:|---|---|
| `3` | **Weather** | Animated 8×8 icon, temperature, condition, feels-like, RH, Hi/Lo & rain flag |
| `4` | **Brightness** | Visual brightness bar (0–15) |
| `5` | **Timer / SW** | Pomodoro countdown timer & stopwatch with flashing alarm |
| `8` | **Event Count** | Days remaining until your custom event (fireworks on `TODAY`) |

---

## Touch Gestures

| Gesture | Context | Action |
|---|---|---|
| **Single tap** | Any face (except Brightness) | Next face (with transition) |
| **Single tap** | Brightness face (`4`) | Step brightness +1 |
| **Double tap** | Normal faces | Sleep (display off) |
| **Double tap** | Brightness face (`4`) | Exit to next face |
| **Triple tap** | Normal faces | Scroll live status info (IP, weather, etc.) |
| **Triple tap** | Brightness face (`4`) | Toggle `12H / 24H` |
| **Long press (700 ms)** | Normal faces | Jump to Brightness face |
| **Hold** | Brightness face (`4`) | Smoothly cycle brightness; release to save |
| **Any tap** | Sleeping / Deep Sleep / Alarm / Urgent Alert | Wake or dismiss immediately |

---

## Getting Started

### 1. Prerequisites
- **Arduino IDE** or **arduino-cli**
- **ESP8266 board package** (`esp8266:esp8266`, tested with `3.1.2`)
- **ArduinoJson** library (v6.x / v7.x — compiled with `7.4.3`)
- `PubSubClient.h` is bundled in the repository.

### 2. Configure Credentials
Copy the example secrets file and fill in your values (`secrets.h` is gitignored):
```bash
cp secrets.h.example secrets.h
```
```cpp
static const char *ssid = "YOUR_WIFI_SSID";
static const char *password = "YOUR_WIFI_PASSWORD";
static const char *OWM_API_KEY = "YOUR_OPENWEATHERMAP_API_KEY";
```

### 3. Compile & Upload (USB)
Select **NodeMCU 1.0 (ESP-12E Module)** (`esp8266:esp8266:nodemcuv2`) and upload, or use `arduino-cli`:
```bash
arduino-cli compile --fqbn esp8266:esp8266:nodemcuv2 --output-dir ./build .
arduino-cli upload --fqbn esp8266:esp8266:nodemcuv2 -p /dev/cu.usbserial-0001 --input-dir ./build
```

### 4. Subsequent OTA Updates
Once on WiFi, flash over the air with `espota.py` or upload the `.bin` at `http://dot-matrix-clock.local/update`:
```bash
python3 espota.py -i <CLOCK_IP> -p 8266 -f ./build/dot_matrix_clock.ino.bin
```

---

## Web Portal & API

Open `http://dot-matrix-clock.local` (or the clock's IP shown on boot).

| Endpoint | Method | Purpose |
|---|---|---|
| `/` | `GET` | Gzipped responsive tabbed Web Portal |
| `/api/state` | `GET` | Live status, config, weather, and ESP8266 performance metrics |
| `/api/framebuffer` | `GET` | Live `32×16` framebuffer hex + brightness for canvas preview |
| `/api/control` | `POST` | Live JSON updates (mode, brightness, sleep, message/welcome styles, transitions) |
| `/api/action` | `POST` | `dismiss`, `info`, `refresh_weather`, `test_chime`, `welcome`, `toggle_24h`, `restart` |
| `/api/message` | `POST` | Queue or send priority alert (`text`, `repeats`, `priority`) |
| `/api/timer` | `POST` | `start`, `pause`, `stop`, `sw_start`, `sw_reset` (`minutes`) |
| `/api/alarms` | `POST` | Update the 3 daily recurring alarm slots (`alarms[]`) |
| `/api/pixelart` | `POST` | Push custom `32×16` pixel art (`hex`, `sec`) or `{clear:true}` |
| `/api/export` / `/api/import` | `GET`/`POST` | JSON backup & restore (`?includeSecrets=1` optional) |
| `/logs` / `/api/logs` | `GET` | Live event ring-buffer log viewer |
| `/update` | `GET`/`POST` | Browser-based OTA firmware upload |
| `/save` | `POST` | Save full settings form to EEPROM |

> **Note:** If you change or clear the **Web Portal PIN**, reboot the clock once so `/update` reloads the updated Basic Auth credentials.

### Updating the Web UI (`portal_ui.html` → `portal_ui_gz.h`)
The readable portal source lives in `portal_ui.html` and is served pre-compressed from `portal_ui_gz.h` (`PROGMEM`). After editing `portal_ui.html`, regenerate the header:
```bash
python3 - <<'PY'
import gzip
raw = open("portal_ui.html", "rb").read()
gz = gzip.compress(raw, compresslevel=9, mtime=0)
lines = ['#pragma once', '#include <Arduino.h>', '',
         f'static const size_t PORTAL_HTML_GZ_LEN = {len(gz)};',
         'static const uint8_t PORTAL_HTML_GZ[] PROGMEM = {']
for i in range(0, len(gz), 16):
    lines.append('  ' + ','.join(f'0x{b:02x}' for b in gz[i:i+16]) + (',' if i+16 < len(gz) else ''))
lines.append('};\n')
open("portal_ui_gz.h", "w").write('\n'.join(lines))
print(f"{len(raw)} B -> {len(gz)} B ({100*len(gz)/len(raw):.1f}%)")
PY
```

---

## Performance Footprint (Verified Live)

| Metric | Value |
|---|---|
| **Portal Payload (`/`)** | `12,367 B` gzipped (`50,239 B` raw, `~0.20 s` load) |
| **Main Loop Rate** | `~465 Hz` |
| **RAM (Global/Static)** | `46,232 / 80,192 B` (`57%`) |
| **Live Free Heap / Frag** | `~26.5 KB` free / `~4%` fragmentation |
| **IRAM** | `61,351 / 65,536 B` (`93%`) |
| **Flash (`IROM`)** | `425,472 / 1,048,576 B` (`40%`) |

---

## Repository Structure

```text
dot_matrix_clock/
├── dot_matrix_clock.ino   # Main firmware, 20 faces, animations, touch, WiFi/NTP/OWM/OTA
├── config.h               # Checksummed EEPROM config schema (CFG_VERSION = 7)
├── fonts.h                # PROGMEM fonts (7×16, 5×16, 5×10, 6×7, 5×8, 3×7, 3×5)
├── max7219.h              # MAX7219 driver (0/90/270° rotation support)
├── web_portal.h           # HTTP server, REST API, captive DNS & Alexa Hue emulation
├── portal_ui.html         # Editable responsive tabbed Web Portal source
├── portal_ui_gz.h         # Pre-compressed gzipped portal asset in PROGMEM
├── mqtt_ha.h              # MQTT client & Home Assistant auto-discovery
├── event_log.h            # Circular 24-line event log ring buffer
├── PubSubClient.h         # Bundled MQTT client header
├── secrets.h.example      # Credential template (copy to gitignored secrets.h)
└── .gitignore             # Excludes secrets.h
```
