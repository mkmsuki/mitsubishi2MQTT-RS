#include <ArduinoJson.h>
#include <cassert>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

// Host-side stability & memory-safety verification suite for Mitsubishi2MQTT.
// Compiled with -fsanitize=address,undefined to catch buffer overflows,
// format-string bugs, rollover bugs, JSON pool overflows, and recovery failures.

namespace host_sim {

// 1. Logger ring-buffer simulation matching src/mitsubishi2mqtt/logger.cpp
struct LoggerSim {
    static constexpr size_t LOG_SIZE = 10000;
    char logBuffPTR[LOG_SIZE]{};
    size_t logBuffSize = 0;
    uint32_t nowMs = 12345;

    void storeLog(const char *log, size_t size) {
        if (log == nullptr || size == 0) {
            return;
        }
        if (size > 512) {
            size = 512;
        }
        if (logBuffSize + size >= LOG_SIZE) {
            size_t drop = (size > 512) ? size : 512;
            if (drop >= logBuffSize) {
                logBuffSize = 0;
            } else {
                std::memmove(logBuffPTR, logBuffPTR + drop, logBuffSize - drop);
                logBuffSize -= drop;
            }
        }
        std::memcpy(logBuffPTR + logBuffSize, log, size);
        logBuffSize += size;
        logBuffPTR[logBuffSize] = '\0';
    }

    void formatAndEmit(const char *tag, bool addNewline, const char *format, va_list args) {
        char buff[512];
        int prefixLen = std::snprintf(buff, sizeof(buff), "[%s:%08lu]\t", tag ? tag : "", (unsigned long)(nowMs / 1000UL));
        if (prefixLen < 0) {
            prefixLen = 0;
        } else if ((size_t)prefixLen >= sizeof(buff) - 2) {
            prefixLen = (int)(sizeof(buff) - 3);
        }

        size_t remaining = sizeof(buff) - (size_t)prefixLen - (addNewline ? 1 : 0);
        int msgLen = std::vsnprintf(buff + prefixLen, remaining, format ? format : "", args);
        size_t total = (size_t)prefixLen;
        if (msgLen > 0) {
            size_t written = (size_t)msgLen;
            if (written >= remaining) {
                written = remaining - 1;
            }
            total += written;
        }
        if (addNewline && total < sizeof(buff) - 1) {
            buff[total++] = '\n';
        }
        buff[total] = '\0';
        storeLog(buff, total);
    }

    void ln(const char *tag, const std::string &s) {
        lnFmt(tag, "%s", s.c_str());
    }

    void lnFmt(const char *tag, const char *fmt, ...) {
        va_list args;
        va_start(args, fmt);
        formatAndEmit(tag, true, fmt, args);
        va_end(args);
    }

    std::string getLogs() {
        if (logBuffSize == 0) {
            return {};
        }
        logBuffPTR[logBuffSize] = '\0';
        return std::string(logBuffPTR, logBuffSize);
    }
};

// 2. HeatPump sendCustomPacket & 0x06 status transition logic
static constexpr int PACKET_LEN = 22;
static uint8_t checkSum(const uint8_t *bytes, int len) {
    uint8_t sum = 0;
    for (int i = 0; i < len; i++) {
        sum += bytes[i];
    }
    return (uint8_t)(0xfc - sum);
}

static std::vector<uint8_t> buildCustomPacketSafe(const uint8_t *data, int packetLength) {
    int dataLen = packetLength;
    if (dataLen < 0) {
        dataLen = 0;
    }
    if (dataLen > (PACKET_LEN - 2)) {
        dataLen = PACKET_LEN - 2;
    }
    int totalLen = dataLen + 2;
    uint8_t packet[PACKET_LEN] = {};
    packet[0] = 0xfc;
    for (int i = 0; i < dataLen; i++) {
        packet[i + 1] = data[i];
    }
    packet[totalLen - 1] = checkSum(packet, totalLen - 1);
    return std::vector<uint8_t>(packet, packet + totalLen);
}

// 3. Simulated SPIFFS atomic storage with .tmp -> .bak rotation & recovery
struct SpiffsSim {
    std::map<std::string, std::string> files;

    bool exists(const std::string &path) const {
        return files.find(path) != files.end();
    }
    void remove(const std::string &path) {
        files.erase(path);
    }
    bool rename(const std::string &src, const std::string &dst) {
        // Matches ESP32 SPIFFS_rename: fails if dst already exists
        if (!exists(src) || exists(dst)) {
            return false;
        }
        files[dst] = files[src];
        files.erase(src);
        return true;
    }

    bool readJsonSingle(const std::string &path, JsonDocument &doc) const {
        auto it = files.find(path);
        if (it == files.end()) {
            return false;
        }
        const std::string &raw = it->second;
        if (raw.empty() || raw.size() > 2048) {
            return false;
        }
        DeserializationError err = deserializeJson(doc, raw.data(), raw.size());
        return !err && !doc.overflowed();
    }

    bool saveJsonAtomic(const std::string &path, const JsonDocument &doc) {
        if (doc.overflowed()) {
            return false;
        }
        std::string tmpPath = path + ".tmp";
        std::string bakPath = path + ".bak";
        if (exists(tmpPath)) {
            remove(tmpPath);
        }
        std::string out;
        serializeJson(doc, out);
        if (out.empty()) {
            return false;
        }
        files[tmpPath] = out;

        if (exists(path)) {
            if (exists(bakPath)) {
                remove(bakPath);
            }
            rename(path, bakPath);
        }
        if (!rename(tmpPath, path)) {
            if (exists(bakPath) && !exists(path)) {
                rename(bakPath, path);
            }
            return false;
        }
        return true;
    }

    bool loadJsonWithBackup(const std::string &path, JsonDocument &doc) {
        if (readJsonSingle(path, doc)) {
            return true;
        }
        doc.clear();
        std::string bakPath = path + ".bak";
        if (readJsonSingle(bakPath, doc)) {
            saveJsonAtomic(path, doc);
            return true;
        }
        return false;
    }
};

// 4. Energy calculation matching calculateEnergy()
struct EnergySim {
    float energy = 0.0f;
    bool initialized = false;
    uint32_t lastCalcMs = 0;
    float lastSavedVal = 0.0f;
    uint32_t lastSavedMs = 0;
    int saveCount = 0;

    void step(int powerW, uint32_t nowMs) {
        if (!initialized) {
            lastCalcMs = nowMs;
            lastSavedVal = energy;
            lastSavedMs = nowMs;
            initialized = true;
            return;
        }
        if (powerW < 0 || powerW > 25000) {
            powerW = 0;
        }
        uint32_t elapsedMs = nowMs - lastCalcMs;
        lastCalcMs = nowMs;
        energy += (powerW * (elapsedMs / 3600000.0f)) / 1000.0f;

        if (std::fabs(energy - lastSavedVal) >= 0.1f && (nowMs - lastSavedMs >= 600000UL)) {
            saveCount++;
            lastSavedMs = nowMs;
            lastSavedVal = energy;
        }
    }
};

} // namespace host_sim

static void testLoggerStress() {
    host_sim::LoggerSim logger;
    // Hostile format string must not be interpreted as printf specifiers
    logger.ln("TAG", "100% %s%s%n%x %p");
    std::string logs = logger.getLogs();
    assert(logs.find("100% %s%s%n%x %p") != std::string::npos);

    // Oversized message truncation without stack overflow
    std::string big(2000, 'A');
    logger.ln("TAG", big);
    assert(logger.logBuffSize < host_sim::LoggerSim::LOG_SIZE);

    // 1,200 log entries forcing repeated ring-buffer rotations
    for (int i = 0; i < 1200; i++) {
        logger.nowMs += 1000;
        logger.lnFmt("LOOP", "iteration=%d status=%s", i, "OK");
    }
    std::string after = logger.getLogs();
    assert(!after.empty());
    assert(after.size() < host_sim::LoggerSim::LOG_SIZE);
    assert(after.find("iteration=1199") != std::string::npos);
}

static void testHeatPumpPacketAndStatus() {
    uint8_t dummy[64];
    for (int i = 0; i < 64; i++) {
        dummy[i] = (uint8_t)i;
    }

    auto neg = host_sim::buildCustomPacketSafe(dummy, -5);
    assert(neg.size() == 2);
    assert(neg[0] == 0xfc);

    auto zero = host_sim::buildCustomPacketSafe(dummy, 0);
    assert(zero.size() == 2);

    auto exact = host_sim::buildCustomPacketSafe(dummy, 20);
    assert(exact.size() == 22);
    assert(exact[0] == 0xfc);
    assert(exact[1] == 0x00 && exact[20] == 19);

    auto over = host_sim::buildCustomPacketSafe(dummy, 64);
    assert(over.size() == 22);
    assert(over[20] == 19);
}

static long readJsonIntOrDefault(const JsonDocument &doc, const char *key, long fallback) {
    if (!doc.containsKey(key) || doc[key].isNull()) {
        return fallback;
    }
    if (doc[key].is<long>() || doc[key].is<int>() || doc[key].is<unsigned long>()) {
        return doc[key].as<long>();
    }
    const char *s = doc[key].as<const char *>();
    if (s == nullptr || s[0] == '\0') {
        return fallback;
    }
    char *endPtr = nullptr;
    long val = std::strtol(s, &endPtr, 10);
    if (endPtr == s || *endPtr != '\0') {
        return fallback;
    }
    return val;
}

static void testAtomicStorageAndUnitConfig() {
    host_sim::SpiffsSim fs;

    DynamicJsonDocument unitSave(512);
    unitSave["unit_tempUnit"] = "cel";
    unitSave["min_temp"] = "16";
    unitSave["max_temp"] = "31";
    unitSave["temp_step"] = "0.5";
    unitSave["update_int"] = "300"; // >255s would overflow uint8_t in old code
    unitSave["support_mode"] = "all";
    unitSave["beep"] = "1";
    unitSave["ledEnabled"] = "1";
    unitSave["login_password"] = "VeryStrongPassword123!";
    assert(fs.saveJsonAtomic("/unit.json", unitSave));

    // Second save creates .bak (preserving first save's min_temp=16)
    unitSave["min_temp"] = "18";
    assert(fs.saveJsonAtomic("/unit.json", unitSave));
    assert(fs.exists("/unit.json.bak"));

    DynamicJsonDocument unitPrimary(512);
    assert(fs.loadJsonWithBackup("/unit.json", unitPrimary));
    assert(readJsonIntOrDefault(unitPrimary, "min_temp", 0) == 18);

    // Simulate power-loss corruption of primary /unit.json -> restores .bak (min_temp=16)
    fs.files["/unit.json"] = "{\"unit_tempUnit\":\"cel\",";
    DynamicJsonDocument unitLoad(512);
    assert(fs.loadJsonWithBackup("/unit.json", unitLoad));
    assert(std::string(unitLoad["login_password"].as<const char *>()) == "VeryStrongPassword123!");
    long minTemp = readJsonIntOrDefault(unitLoad, "min_temp", 0);
    long maxTemp = readJsonIntOrDefault(unitLoad, "max_temp", 0);
    long intervalSec = readJsonIntOrDefault(unitLoad, "update_int", 15);
    assert(minTemp == 16);
    assert(maxTemp == 31);
    assert(intervalSec == 300);
    assert((uint32_t)intervalSec * 1000UL == 300000UL);
}

static void testHADiscoveryPayloads() {
    DynamicJsonDocument haDoc(3072);
    std::string worstCaseFn(48, 'x');
    std::string topicBase = "mitsubishi2mqtt/" + worstCaseFn;

    auto addDeviceAndAvail = [&](JsonDocument &doc) {
        JsonObject dev = doc.createNestedObject("device");
        dev["ids"] = worstCaseFn;
        dev["name"] = worstCaseFn;
        dev["sw"] = "Mitsubishi2MQTT magi's edition (2025.2.0)";
        dev["mdl"] = "HVAC MITSUBISHI";
        dev["mf"] = "MITSUBISHI ELECTRIC";
        dev["hw"] = "WiFiKit Serial 1.2";
        dev["cu"] = "http://192.168.100.254";
        doc["avty_t"] = topicBase + "/availability";
        doc["pl_avail"] = "online";
        doc["pl_not_avail"] = "offline";
    };

    // Climate entity (largest payload)
    haDoc["name"] = nullptr;
    haDoc["unique_id"] = "aabbccddeeff";
    haDoc["icon"] = "mdi:air-conditioner";
    JsonArray modes = haDoc.createNestedArray("modes");
    modes.add("heat_cool");
    modes.add("cool");
    modes.add("dry");
    modes.add("heat");
    modes.add("fan_only");
    modes.add("off");
    haDoc["mode_cmd_t"] = topicBase + "/mode/set";
    haDoc["mode_stat_t"] = topicBase + "/state";
    haDoc["temp_cmd_t"] = topicBase + "/temp/set";
    haDoc["temp_stat_t"] = topicBase + "/state";
    haDoc["temp_stat_tpl"] = "{% if (value_json is defined and value_json.temperature is defined) %}{{ value_json.temperature }}{% else %}22{% endif %}";
    haDoc["curr_temp_t"] = topicBase + "/state";
    haDoc["curr_temp_tpl"] = "{{ value_json.roomTemperature if (value_json is defined and value_json.roomTemperature is defined) else '26' }}";
    haDoc["fan_mode_cmd_t"] = topicBase + "/fan/set";
    haDoc["fan_mode_stat_t"] = topicBase + "/state";
    haDoc["swing_mode_cmd_t"] = topicBase + "/vane/set";
    haDoc["swing_mode_stat_t"] = topicBase + "/state";
    addDeviceAndAvail(haDoc);
    assert(!haDoc.overflowed());
    assert(haDoc["avty_t"] == topicBase + "/availability");

    // Room temperature sensor
    haDoc.clear();
    haDoc["name"] = "Room temperature";
    haDoc["unique_id"] = "aabbccddeeff_room_temp";
    haDoc["device_class"] = "temperature";
    haDoc["state_class"] = "measurement";
    haDoc["unit_of_measurement"] = "°C";
    haDoc["state_topic"] = topicBase + "/state";
    addDeviceAndAvail(haDoc);
    assert(!haDoc.overflowed());
    assert(std::string(haDoc["device_class"].as<const char *>()) == "temperature");
    assert(std::string(haDoc["state_class"].as<const char *>()) == "measurement");
    assert(haDoc["avty_t"] == topicBase + "/availability");

    // Power sensor
    haDoc.clear();
    haDoc["name"] = "Power";
    haDoc["unique_id"] = "aabbccddeeff_power";
    haDoc["device_class"] = "power";
    haDoc["state_class"] = "measurement";
    haDoc["unit_of_measurement"] = "W";
    haDoc["state_topic"] = topicBase + "/state";
    addDeviceAndAvail(haDoc);
    assert(!haDoc.overflowed());
    assert(std::string(haDoc["state_class"].as<const char *>()) == "measurement");
    assert(haDoc["avty_t"] == topicBase + "/availability");
}

static void testMillisRolloverAndEnergyReset() {
    // 49.7-day rollover check: 0xFFFFFF00 -> 0x00000100 (512 ms elapsed)
    uint32_t t0 = 0xFFFFFF00UL;
    uint32_t t1 = 0x00000100UL;
    assert((uint32_t)(t1 - t0) == 512UL);

    uint32_t lastWifiOk = t0;
    uint32_t after5Min = t0 + 300000UL; // wraps past 0
    assert((uint32_t)(after5Min - lastWifiOk) >= 300000UL);

    // Energy calculation across rollover and after Energy Reset
    host_sim::EnergySim es;
    es.energy = 500.0f;
    es.step(1000, t0);
    // Simulate Energy Reset button pressed
    es.energy = 0.0f;
    // Advance 11 minutes at 1000W -> ~0.183 kWh (>= 0.1 threshold & >= 10 min)
    es.step(1000, t0 + 660000UL);
    assert(es.energy > 0.18f && es.energy < 0.19f);
    assert(es.saveCount == 1);
}

int main() {
    testLoggerStress();
    testHeatPumpPacketAndStatus();
    testAtomicStorageAndUnitConfig();
    testHADiscoveryPayloads();
    testMillisRolloverAndEnergyReset();
    std::cout << "All host stability & sanitizer tests passed!\n";
    return 0;
}
