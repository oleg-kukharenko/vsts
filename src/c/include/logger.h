#ifndef LOGGER_H
#define LOGGER_H

// Log levels
typedef enum {
    LOG_LEVEL_DEBUG = 0,
    LOG_LEVEL_INFO = 1,
    LOG_LEVEL_WARN = 2,
    LOG_LEVEL_ERROR = 3
} log_level_t;

// Logging functions
void set_log_level(log_level_t level);
void log_debug(const char* format, ...);
void log_info(const char* format, ...);
void log_warn(const char* format, ...);
void log_error(const char* format, ...);
void log_message(log_level_t level, const char* format, ...);

/* Rotate logs/system.log when it exceeds 50 MB. Called from daily maintenance. */
void log_rotate_if_needed(void);

#endif