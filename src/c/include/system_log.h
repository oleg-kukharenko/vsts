#ifndef SYSTEM_LOG_H
#define SYSTEM_LOG_H

#include "common.h"
#include "errors.h"
#include <stdint.h>
#include <time.h>
#include <stdbool.h>

// System log event types
typedef enum {
    EVENT_SYSTEM_START = 0,
    EVENT_SYSTEM_SHUTDOWN = 1,
    EVENT_VIDEO_CHUNK_WRITTEN = 2,
    EVENT_ERROR = 3,
    EVENT_CAMERA_REGISTERED = 4,
    EVENT_STORAGE_FULL = 5,
    EVENT_TYPE_SYSTEM = 6,
    EVENT_TYPE_CAMERA = 7,
    EVENT_TYPE_STORAGE = 8,
    EVENT_TYPE_EXPORT = 9,
    EVENT_TYPE_MAINTENANCE = 10,
    EVENT_TYPE_ERROR = 11,
    EVENT_VIDEO_FILE_EXPORT = 12,
    EVENT_VIDEO_CHUNK_READ = 13,
    EVENT_VIDEO_FILE_READ = 14,
    EVENT_TYPE_NETWORK = 15,
    EVENT_TYPE_SECURITY = 16,
    EVENT_TYPE_RECOVERY = 19
} event_type_t;

// Event severity levels
typedef enum {
    SEVERITY_DEBUG = 0,
    SEVERITY_INFO = 1,
    SEVERITY_WARNING = 2,
    SEVERITY_ERROR = 3,
    SEVERITY_CRITICAL = 4
} severity_t;

// System log entry structure
typedef struct {
    uint64_t timestamp;
    event_type_t event_type;
    uint32_t camera_id;
    severity_t severity;
    char message[256];
} system_log_entry_t;

// Maximum number of log entries
#define MAX_LOG_ENTRIES 10000

// System log functions
int system_log_init(void);
int system_log_cleanup(void);
int system_log_add_entry(event_type_t event_type, uint32_t camera_id, severity_t severity, const char* message);
int system_log_get_entries(system_log_entry_t* entries, uint32_t max_entries, uint32_t* actual_entries);
int system_log_clear_old_entries(uint64_t cutoff_timestamp);
void system_log_print_recent(uint32_t count);
void system_log_clear(void);

#endif // SYSTEM_LOG_H