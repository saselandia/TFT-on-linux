#pragma once

#include <cstdio>
#include <cstdarg>
#include <mutex>
#include <unistd.h>

namespace tft {

enum class LogLevel {
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3,
};

class Logger {
public:
    static Logger& instance() {
        static Logger logger;
        return logger;
    }

    void set_level(LogLevel lvl) { level_ = lvl; }
    LogLevel level() const { return level_; }

    void log(LogLevel lvl, const char* tag, const char* fmt, ...) {
        if (static_cast<int>(lvl) < static_cast<int>(level_)) {
            return;
        }
        std::lock_guard<std::mutex> lock(mu_);
        const bool tty = isatty(STDERR_FILENO) != 0;
        const char* color = "";
        const char* reset = tty ? "\033[0m" : "";
        const char* label = "INFO";
        switch (lvl) {
            case LogLevel::Debug: color = tty ? "\033[36m" : ""; label = "DBG "; break;
            case LogLevel::Info:  color = tty ? "\033[32m" : ""; label = "INFO"; break;
            case LogLevel::Warn:  color = tty ? "\033[33m" : ""; label = "WARN"; break;
            case LogLevel::Error: color = tty ? "\033[31m" : ""; label = "ERR "; break;
        }
        std::fprintf(stderr, "%s[%s]%s [%s] ", color, label, reset, tag);
        va_list args;
        va_start(args, fmt);
        std::vfprintf(stderr, fmt, args);
        va_end(args);
        std::fprintf(stderr, "\n");
        std::fflush(stderr);
    }

private:
    std::mutex mu_;
    LogLevel level_ = LogLevel::Info;
};

} // namespace tft

#define LOGD(tag, ...) ::tft::Logger::instance().log(::tft::LogLevel::Debug, tag, __VA_ARGS__)
#define LOGI(tag, ...) ::tft::Logger::instance().log(::tft::LogLevel::Info,  tag, __VA_ARGS__)
#define LOGW(tag, ...) ::tft::Logger::instance().log(::tft::LogLevel::Warn,  tag, __VA_ARGS__)
#define LOGE(tag, ...) ::tft::Logger::instance().log(::tft::LogLevel::Error, tag, __VA_ARGS__)
