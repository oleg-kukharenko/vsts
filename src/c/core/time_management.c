// Timestamp management

#include "time_management.h"
#include "common_utils.h"
#include "logger.h"
#include "common.h"
#include <time.h>
#include <sys/time.h>

// Global system base timestamp
static uint64_t g_system_base_time = 0;
static pthread_mutex_t g_time_mutex = PTHREAD_MUTEX_INITIALIZER;

uint64_t get_system_timestamp_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);

    uint64_t ms = (uint64_t)tv.tv_sec * 1000ULL + (uint64_t)(tv.tv_usec / 1000ULL);
    return ms;
}

uint64_t get_monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        /*
         * In the unlikely case of clock_gettime failure,
         * fall back to system-relative time.
         * Only the time difference matters for idle detection timeouts.
         */
        return get_system_timestamp_ms();
    }

    uint64_t ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
    return ms;
}
 
void reset_system_time_base(void) {
    pthread_mutex_lock(&g_time_mutex);
    g_system_base_time = 0;
    pthread_mutex_unlock(&g_time_mutex);
    log_info("System time base reset");
}

uint64_t convert_to_absolute_time(uint64_t relative_timestamp) {
    pthread_mutex_lock(&g_time_mutex);
    uint64_t absolute_time = g_system_base_time + relative_timestamp;
    pthread_mutex_unlock(&g_time_mutex);
    return absolute_time;
}

uint64_t convert_to_relative_time(uint64_t absolute_timestamp) {
    pthread_mutex_lock(&g_time_mutex);
    
    if (g_system_base_time == 0) {
        // If base is not yet set, use the provided time as the base
        g_system_base_time = absolute_timestamp;
        pthread_mutex_unlock(&g_time_mutex);
        return 0;
    }
    
    uint64_t relative_time = absolute_timestamp - g_system_base_time;
    pthread_mutex_unlock(&g_time_mutex);
    
    return relative_time;
}

int validate_timestamp_range(uint64_t timestamp, uint64_t max_age_ms) {
    uint64_t current_time = get_system_timestamp_ms();
    
    if (timestamp > current_time) {
        log_warn("Future timestamp detected: %lu > %lu", timestamp, current_time);
        return ERROR_INVALID_TIMESTAMP;
    }
    
    if (max_age_ms > 0 && (current_time - timestamp) > max_age_ms) {
        log_warn("Timestamp too old: %lu ms ago", current_time - timestamp);
        return ERROR_INVALID_TIMESTAMP;
    }
    
    return SUCCESS;
}
