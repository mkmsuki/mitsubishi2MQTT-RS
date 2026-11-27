# Changelog

## Unreleased (feat/ha-storage-security-hardening)

### Home Assistant Discovery & Memory Optimization
- **Power sensor (`PR #1`):** Added `state_class: "measurement"` so the Power sensor appears under Device power consumption in the Home Assistant Energy Dashboard and records long-term statistics.
- **Room Temperature sensor:** Fixed `device_class` casing from `"Temperature"` to `"temperature"` and added `state_class: "measurement"`.
- **Availability reporting:** Centralized `avty_t`, `pl_avail`, and `pl_not_avail` inside `addMQTTDeviceInfo()` so all discovered Home Assistant entities (sensors, selects, switches, reset button, and climate) reflect offline status when `others_avail_report` is enabled.
- **Heap reduction:** Refactored `haConfig()` to reuse a single `DynamicJsonDocument` and `String` buffer via `publishHADiscovery()`, reducing peak heap allocation during MQTT discovery from ~16 KB to ~3 KB.

### CN105 `HeatPump` Library Fixes
- Preserved custom `rxPin` and `txPin` across `9600` bps fallback and `connect(NULL)` reconnects on ESP32-S3.
- Updated `currentStatus.power` inside the compressor operating-state change branch in `case 0x06:` before invoking `statusChangedCallback`.
- Fixed stack buffer overflow and out-of-bounds read in `HeatPump::sendCustomPacket()`.

### Storage Reliability (OTA-Compatible SPIFFS)
- Kept `SPIFFS` for full backward compatibility with OTA upgrades from `2025.1.0`.
- Added `readJsonFileSingle()`, `saveJsonAtomic()`, and `loadJsonWithBackup()` with `.tmp` -> `.bak` rotation and automatic `.bak` fallback recovery.
- Fixed `deserializeJson()` calls to pass buffer length and null-terminated buffers, check `DeserializationError` and `overflowed()`, enlarged `saveUnit()`/`loadUnit()` JSON capacity, and prevented `uint8_t` overflow on `update_int`.

### Security Hardening
- **Session authentication (`CWE-287`):** Replaced static `M2MSESSIONID=1` cookie with a 128-bit random session token, constant-time comparison, 1-hour inactivity timeout, and `HttpOnly; SameSite=Strict` cookie attributes.
- **Credential protection (`CWE-312`):** Stopped rendering plaintext Wi-Fi PSK, OTA password, MQTT password, and Web UI login password in HTML pages (`PASSWORD_MASK` used instead), and masked `otapwd` / `psk` inputs with `type='password'`.
- **Logger memory safety (`CWE-121`, `CWE-134`, `CWE-125`):** Fixed format-string injection in `Logging::f()`/`ln()`, stack buffer overflow in `vsnprintf`, missing `va_end()`, and out-of-bounds `memmove()` in `logger.cpp`.
- **OTA & Firmware upload (`CWE-306`):** Enforced authentication and same-origin checks on `/upload` (`handleUploadDone` and `handleUploadLoop`), and disabled `ArduinoOTA` unless `ota_pwd` is configured.
- **CSRF protection (`CWE-352`):** Converted `REBOOT` and `RESET` actions to `HTTP_POST` and added `checkSameOrigin()` validation on state-changing `POST` handlers.
- **XSS & Log MIME type (`CWE-79`):** Added `htmlEscape()` for user-controlled values rendered into HTML and changed `/api/logs` to `text/plain; charset=utf-8`.
- **SoftAP & MQTT bounds (`CWE-319`, `CWE-121`):** Used `login_password` or `ap_pwd` (8–63 chars) for fallback SoftAP, bounded `mqttCallback()` payload buffer to 512 bytes, and restricted `custom/send` to `_debugMode` with a fixed 128-byte buffer.

### Stability & 24/7 Reliability Fixes
- **ESP32-S3 Button ISR (`InterruptBTN` / `handleButton`):** Removed non-IRAM `Log.ln()` calls from `IRAM_ATTR InterruptBTN()`, replaced blind edge toggling (`!btnPressed`) with actual `digitalRead(BTN_1) == LOW` state checks to prevent phantom factory resets, fixed `hp.getPowerSetting()` `strcmp()` comparison, and cleared `btnAction` before acting.
- **MQTT Reconnect & Buffer:** Increased `PubSubClient` packet buffer to `512` bytes, set `3s` socket timeout, replaced blocking 6-attempt reconnect loop with non-blocking single-attempt reconnects with WDT resets, and fixed permanent MQTT deadlock when broker returns `state() > MQTT_CONNECTED` on restart.
- **`.rodata` Panic Fix:** Replaced `strcat((char *)"...", topic)` in `mqttCallback()` unknown-topic handler with safe `String` concatenation.
- **49.7-Day `millis()` Rollover & DHCP Timeout:** Replaced deadline-addition checks (`millis() > start + interval`) with rollover-safe subtraction (`millis() - start >= interval`) for Wi-Fi, HVAC exponential backoff, MQTT retries, and session timeouts; added a 15-second timeout to DHCP IP acquisition in `connectWifi()`.
- **Captive Portal Auth:** Registered tracked headers (`Cookie`, `Origin`) and `/login` route in `initCaptivePortal()`, and enforced `checkLogin()` on `handleInitSetup()`.
- **JSON Pools, Energy Reset & Logger:** Enlarged `rootInfo` (`512`), `updateUnitSettings()` (`64`), and `hpPacketDebug()` (`256`); fixed `calculateEnergy()` saving after an Energy Reset (`fabsf`) and sub-second truncation; optimized `Logging::getLogs()` with `reserve()` and null-termination.
- **Automated Stability Tests:** Added `test/test_stability_host.cpp` compiled with AddressSanitizer + UndefinedBehaviorSanitizer (`-fsanitize=address,undefined`) in CI.

### Build & CI
- Standardized `bblanchon/ArduinoJson @^6.21.5` in `platformio.ini`.
- Made `bin release/merge_command.sh` portable (no hardcoded local paths).
- Added `.github/workflows/build.yml` to build `esp07`, `esp12e`, and `wifikit-serial-esp32-s3` and package ESP32-S3 OTA/merged binaries.
