#include "logger.h"


Logging &Logging::getInstance() {
  static Logging instance ;
  return instance   ;
}

void Logging::storeLog(char *log, size_t size) {
    if (log == nullptr || size == 0) {
        return;
    }
    if (size > 512) {
        size = 512;
    }

    // Rotate log before writing if buffer would overflow
    if (logBuffSize + size >= LOG_SIZE) {
        size_t drop = (size > 512) ? size : 512;
        if (drop >= logBuffSize) {
            logBuffSize = 0;
        } else {
            memmove(logBuffPTR, logBuffPTR + drop, logBuffSize - drop);
            logBuffSize -= drop;
        }
    }

    memcpy(logBuffPTR + logBuffSize, log, sizeof(char) * size);
    logBuffSize += size;
    logBuffPTR[logBuffSize] = '\0';
}

static void formatAndEmitLog(Logging &logger, const char *tag, bool addNewline, const char *format, va_list args) {
    char buff[512];
    int prefixLen = snprintf(buff, sizeof(buff), "[%s:%08lu]\t", tag ? tag : "", (unsigned long)(millis() / 1000UL));
    if (prefixLen < 0) {
        prefixLen = 0;
    } else if ((size_t)prefixLen >= sizeof(buff) - 2) {
        prefixLen = (int)(sizeof(buff) - 3);
    }

    size_t remaining = sizeof(buff) - (size_t)prefixLen - (addNewline ? 1 : 0);
    int msgLen = vsnprintf(buff + prefixLen, remaining, format ? format : "", args);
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

    #ifdef ESP32
        for (size_t i = 0; i < total; i++) {
            Serial.print(buff[i]);
        }
    #endif

    logger.storeLog(buff, total);
}

void Logging::f(const char* tag, char *format, ...) {
    va_list args;
    va_start(args, format);
    formatAndEmitLog(*this, tag, false, format, args);
    va_end(args);
}

void Logging::f(const char* tag, const char *format, ...) {
    va_list args;
    va_start(args, format);
    formatAndEmitLog(*this, tag, false, format, args);
    va_end(args);
}

void Logging::f(const char* tag, String string) {
    this->f(tag, "%s", string.c_str());
}

void Logging::ln(const char* tag, String string) {
    this->ln(tag, "%s", string.c_str());
}

void Logging::ln(const char* tag, const char *format, ...) {
    va_list args;
    va_start(args, format);
    formatAndEmitLog(*this, tag, true, format, args);
    va_end(args);
}

String Logging::getLogs(){
    String logs;
    if (logBuffSize == 0) {
        return logs;
    }
    if (!logs.reserve(logBuffSize + 1)) {
        return String();
    }
    logBuffPTR[logBuffSize] = '\0';
    logs = logBuffPTR;
    return logs;
}

Logging &Log = Log.getInstance();
