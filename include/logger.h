#ifndef LOGGER_H
#define LOGGER_H

#include "basic.h"

// Log levels
typedef enum {
    LOG_DEBUG = 0,
    LOG_INFO,
    LOG_WARN,
    LOG_ERROR
} LogLevel;

// Logger initialization and cleanup
int logger_init(const char *log_file_path);
void logger_cleanup(void);

// Main logging function
void logger_log(LogLevel level, const char *format, ...);

// Convenience macros for different log levels
#define LOG_DEBUG_MSG(fmt, ...) logger_log(LOG_DEBUG, fmt, ##__VA_ARGS__)
#define LOG_INFO_MSG(fmt, ...) logger_log(LOG_INFO, fmt, ##__VA_ARGS__)
#define LOG_WARN_MSG(fmt, ...) logger_log(LOG_WARN, fmt, ##__VA_ARGS__)
#define LOG_ERROR_MSG(fmt, ...) logger_log(LOG_ERROR, fmt, ##__VA_ARGS__)

#endif // LOGGER_H
