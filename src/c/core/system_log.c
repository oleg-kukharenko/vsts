#include "system_log.h"
#include "logger.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <pthread.h>

static system_log_entry_t g_log_entries[MAX_LOG_ENTRIES];
static uint32_t g_log_count = 0;
static uint32_t g_log_next_index = 0;
static int g_log_initialized = 0;
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;

int system_log_init(void) {
    if (g_log_initialized) {
        return 0;
    }
    
    pthread_mutex_init(&g_log_mutex, NULL);
    g_log_count = 0;
    g_log_next_index = 0;
    g_log_initialized = 1;
    
    return 0;
}

int system_log_cleanup(void) {
    if (!g_log_initialized) {
        return 0;
    }
    
    g_log_initialized = 0;
    log_info("System log cleanup completed");
    return 0;
}

int system_log_add_entry(event_type_t event_type, uint32_t camera_id, severity_t severity, const char* message) {
    if (!g_log_initialized) {
        return -1;
    }

    if (message == NULL) {
        return -1;
    }

    // Create a new entry (outside lock to minimize critical section)
    system_log_entry_t entry;
    entry.timestamp = (uint64_t)time(NULL);
    entry.event_type = event_type;
    entry.camera_id = camera_id;
    entry.severity = severity;
    strncpy(entry.message, message, sizeof(entry.message) - 1);
    entry.message[sizeof(entry.message) - 1] = '\0';

    // Add to circular buffer under lock
    pthread_mutex_lock(&g_log_mutex);
    g_log_entries[g_log_next_index] = entry;
    g_log_next_index = (g_log_next_index + 1) % MAX_LOG_ENTRIES;

    if (g_log_count < MAX_LOG_ENTRIES) {
        g_log_count++;
    }
    pthread_mutex_unlock(&g_log_mutex);

    // Also log to the main logging system
    const char* severity_str = "UNKNOWN";
    switch (severity) {
        case SEVERITY_DEBUG: severity_str = "DEBUG"; break;
        case SEVERITY_INFO: severity_str = "INFO"; break;
        case SEVERITY_WARNING: severity_str = "WARNING"; break;
        case SEVERITY_ERROR: severity_str = "ERROR"; break;
        case SEVERITY_CRITICAL: severity_str = "CRITICAL"; break;
    }

    log_debug("System log: [%s] Camera %u: %s", severity_str, camera_id, message);

    return 0;
}

int system_log_get_entries(system_log_entry_t* entries, uint32_t max_entries, uint32_t* actual_entries) {
    if (!g_log_initialized || entries == NULL || actual_entries == NULL) {
        return -1;
    }

    pthread_mutex_lock(&g_log_mutex);

    if (g_log_count == 0) {
        *actual_entries = 0;
        pthread_mutex_unlock(&g_log_mutex);
        return 0;
    }

    uint32_t entries_to_copy = (max_entries < g_log_count) ? max_entries : g_log_count;

    if (g_log_count < MAX_LOG_ENTRIES) {
        memcpy(entries, g_log_entries, entries_to_copy * sizeof(system_log_entry_t));
    } else {
        uint32_t start_index = g_log_next_index;
        for (uint32_t i = 0; i < entries_to_copy; i++) {
            entries[i] = g_log_entries[(start_index + i) % MAX_LOG_ENTRIES];
        }
    }

    *actual_entries = entries_to_copy;
    pthread_mutex_unlock(&g_log_mutex);
    return 0;
}



void system_log_print_recent(uint32_t count) {
    if (!g_log_initialized) {
        printf("System log not initialized\n");
        return;
    }
    
    if (count > g_log_count) {
        count = g_log_count;
    }
    
    printf("=== Recent System Log Entries (%u of %u) ===\n", count, g_log_count);
    
    for (uint32_t i = 0; i < count; i++) {
        uint32_t index = (g_log_next_index + g_log_count - count + i) % MAX_LOG_ENTRIES;
        system_log_entry_t* entry = &g_log_entries[index];
        
        const char* event_type_str = "UNKNOWN";
        switch (entry->event_type) {
            case EVENT_TYPE_SYSTEM: event_type_str = "SYSTEM"; break;
            case EVENT_TYPE_CAMERA: event_type_str = "CAMERA"; break;
            case EVENT_TYPE_STORAGE: event_type_str = "STORAGE"; break;
            case EVENT_TYPE_EXPORT: event_type_str = "EXPORT"; break;
            case EVENT_TYPE_MAINTENANCE: event_type_str = "MAINTENANCE"; break;
            case EVENT_TYPE_ERROR: event_type_str = "ERROR"; break;
            case EVENT_VIDEO_FILE_EXPORT: event_type_str = "VIDEO FILE EXPORT"; break;
            case EVENT_VIDEO_CHUNK_READ: event_type_str = "VIDEO CHUNK READ"; break;
            case EVENT_VIDEO_FILE_READ: event_type_str = "VIDEO FILE READ"; break;
            case EVENT_TYPE_NETWORK: event_type_str = "NETWORK"; break;
            case EVENT_TYPE_SECURITY: event_type_str = "SECURITY"; break;
        }



        const char* severity_str = "UNKNOWN";
        switch (entry->severity) {
            case SEVERITY_DEBUG: severity_str = "DEBUG"; break;
            case SEVERITY_INFO: severity_str = "INFO"; break;
            case SEVERITY_WARNING: severity_str = "WARNING"; break;
            case SEVERITY_ERROR: severity_str = "ERROR"; break;
            case SEVERITY_CRITICAL: severity_str = "CRITICAL"; break;
        }
        
        char time_buf[64];
        time_t timestamp = (time_t)entry->timestamp;
        struct tm* timeinfo = localtime(&timestamp);
        strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", timeinfo);
        
        printf("[%s] %s %s Camera %u: %s\n", 
               time_buf, event_type_str, severity_str, entry->camera_id, entry->message);
    }
}

void system_log_clear(void) {
    if (!g_log_initialized) {
        return;
    }
    
    pthread_mutex_lock(&g_log_mutex);
    
    // Just reset counters - the array remains in memory
    g_log_count = 0;
    g_log_next_index = 0;
    
    pthread_mutex_unlock(&g_log_mutex);
    
    // Log the clear operation
    system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_INFO, "System log cleared");
}

int system_log_clear_old_entries(uint64_t max_entries) {
    if (!g_log_initialized) {
        return ERROR_SUCCESS;
    }
    
    pthread_mutex_lock(&g_log_mutex);
    
    if (max_entries >= g_log_count) {
        // No need to clear, already fewer entries than the limit
        pthread_mutex_unlock(&g_log_mutex);
        return ERROR_SUCCESS;
    }
    
    if (max_entries == 0) {
        // Clear all entries
        g_log_count = 0;
        g_log_next_index = 0;
    } else {
        // Keep only the last max_entries entries
        // In the circular buffer, the newest entries are at the end
        uint32_t new_count = max_entries;
        
        if (g_log_count < MAX_LOG_ENTRIES) {
            // Buffer not yet full - simply trim old entries
            uint32_t start_index = g_log_count - new_count;
            memmove(g_log_entries, &g_log_entries[start_index], new_count * sizeof(system_log_entry_t));
            g_log_count = new_count;
            g_log_next_index = new_count;
        } else {
            // Buffer is full - handle circular buffer wraparound carefully
            uint32_t start_index = (g_log_next_index + MAX_LOG_ENTRIES - new_count) % MAX_LOG_ENTRIES;
            
            // Create a temporary buffer for the retained entries
            system_log_entry_t temp_entries[MAX_LOG_ENTRIES];
            for (uint32_t i = 0; i < new_count; i++) {
                temp_entries[i] = g_log_entries[(start_index + i) % MAX_LOG_ENTRIES];
            }
            
            // Copy back into the main buffer
            memcpy(g_log_entries, temp_entries, new_count * sizeof(system_log_entry_t));
            g_log_count = new_count;
            g_log_next_index = new_count;
        }
    }
    
    pthread_mutex_unlock(&g_log_mutex);
    
    log_info("System log cleared: %u entries remaining", g_log_count);
    return ERROR_SUCCESS;
}