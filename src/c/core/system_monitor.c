#include "system_monitor.h"
#include "logger.h"
#include "raw_storage.h"
#include "camera_state.h"
#include "system_log.h"
#include "common_utils.h"
#include "common.h"
#include "errors.h"
#include "power_recovery.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/statvfs.h>
#include <time.h>
#include <pthread.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <fcntl.h>
#include <errno.h>

// Forward declarations
int system_monitor_check_gpu_health(void);
int system_monitor_check_net_health(void);

// Global monitoring variables
static system_status_t g_system_status;
static performance_metrics_t g_performance_metrics;
static time_t g_start_time;
static bool g_initialized = false;

// Monitoring threshold values
/* use LOW_STORAGE_THRESHOLD_MB, CRITICAL_TEMPERATURE, HIGH_CPU_USAGE & HIGH_MEMORY_USAGE from common.h */

int system_monitor_init(void) {
    if (g_initialized) {
        return SUCCESS;
    }
    
    memset(&g_system_status, 0, sizeof(g_system_status));
    memset(&g_performance_metrics, 0, sizeof(g_performance_metrics));
    
    g_start_time = time(NULL);
    g_system_status.system_health = 0; // Assume healthy system
    
    log_info("System monitor initialized");
    g_initialized = true;
    
    return SUCCESS;
}

int system_monitor_cleanup(void) {
    if (!g_initialized) {
        return SUCCESS;
    }
    
    log_info("System monitor cleanup completed");
    g_initialized = false;
    
    return SUCCESS;
}

int system_monitor_get_status(system_status_t* status) {
    if (!status || !g_initialized) {
        return ERROR_INVALID_PARAMETER;
    }
    
    return system_monitor_update_status(status);
}

int system_monitor_update_status(system_status_t* status) {
    if (!status) {
        return ERROR_INVALID_PARAMETER;
    }

    // Update uptime
    g_system_status.uptime = system_monitor_get_uptime();

    // Update free space
    g_system_status.free_space_mb = system_monitor_get_free_space();

    // Update active cameras
    g_system_status.active_cameras = system_monitor_get_active_cameras();

    // Update active cameras bitmask
    g_system_status.camera_active_mask = camera_state_get_active_mask();

    // TODO: g_system_status.total_errors -- aggregate from modules

    // Check system health
    system_health_report_t health;
    uint8_t sys_health = 0; // 0=OK, 1=WARNING, 2=CRITICAL

    if (system_monitor_get_health_report(&health) == SUCCESS) {
        sys_health = health.overall_health;
    } else {
        // if health report itself failed, consider it CRITICAL
        sys_health = 2;
    }

    g_system_status.system_health = sys_health;

    // Copy data to the output structure
    memcpy(status, &g_system_status, sizeof(system_status_t));

    return SUCCESS;
}


int system_monitor_get_health_report(system_health_report_t* health) {
    if (!health) {
        return ERROR_INVALID_PARAMETER;
    }

    memset(health, 0, sizeof(system_health_report_t));

    // 0 = OK, 2 = CRITICAL (no level 1 warnings for now)

    health->storage_health =
        (system_monitor_check_storage_health() == SUCCESS) ? 0 : 2;

    health->memory_health =
        (system_monitor_check_memory_health() == SUCCESS) ? 0 : 2;

    health->cpu_health =
        (system_monitor_check_cpu_health() == SUCCESS) ? 0 : 2;

    health->network_health =
        (system_monitor_check_network_health() == SUCCESS) ? 0 : 2;

    health->temperature_health =
        (system_monitor_check_temperature() == SUCCESS) ? 0 : 2;

    health->gpu_health =
        (system_monitor_check_gpu_health() == SUCCESS) ? 0 : 2;

    health->net_health =
        (system_monitor_check_net_health() == SUCCESS) ? 0 : 2;

    // Overall health = maximum across subsystems
    uint8_t overall = 0;
    if (health->storage_health      > overall) overall = health->storage_health;
    if (health->memory_health       > overall) overall = health->memory_health;
    if (health->cpu_health          > overall) overall = health->cpu_health;
    if (health->network_health      > overall) overall = health->network_health;
    if (health->temperature_health  > overall) overall = health->temperature_health;
    if (health->gpu_health          > overall) overall = health->gpu_health;
    if (health->net_health          > overall) overall = health->net_health;

    health->overall_health = overall;

    // Logging
    if (overall == 0) {
        log_debug("HEALTH OK: storage=%u memory=%u cpu=%u gpu=%u net=%u netconn=%u temp=%u",
                  health->storage_health,
                  health->memory_health,
                  health->cpu_health,
                  health->gpu_health,
                  health->network_health,
                  health->net_health,
                  health->temperature_health);
    } else {
        log_error("HEALTH CRITICAL: storage=%u memory=%u cpu=%u gpu=%u net=%u netconn=%u temp=%u (overall=%u)",
                  health->storage_health,
                  health->memory_health,
                  health->cpu_health,
                  health->gpu_health,
                  health->network_health,
                  health->net_health,
                  health->temperature_health,
                  overall);
    }

    return SUCCESS;
}



int system_monitor_check_storage_health(void) {
    // Device unplugged / re-enumerated and not yet re-attached: nothing is
    // being recorded, which matters more than free space.
    if (raw_storage_device_lost()) {
        log_error("Storage health check failed: storage device lost");
        return ERROR_DEVICE_OPEN;
    }

    uint64_t free_space = system_monitor_get_free_space();
    
    if (free_space < LOW_STORAGE_THRESHOLD_MB) {
        log_warn("Storage health check failed: %lu MB free", free_space);
        return ERROR_STORAGE_FULL;
    }
    
    // Verify storage integrity
    if (raw_storage_health_check() != SUCCESS) {
        log_error("Storage integrity check failed");
        return ERROR_STORAGE_CORRUPT;
    }
    
    return SUCCESS;
}

int system_monitor_check_memory_health(void) {
    FILE* meminfo = fopen("/proc/meminfo", "r");
    if (!meminfo) {
        log_warn("Failed to read memory info");
        return SUCCESS; // Not critical for operation
    }
    
    char line[256];
    uint64_t total_memory = 0;
    uint64_t free_memory = 0;
    uint64_t available_memory = 0;
    
    while (fgets(line, sizeof(line), meminfo)) {
        if (strstr(line, "MemTotal:")) {
            sscanf(line, "MemTotal: %lu kB", &total_memory);
        } else if (strstr(line, "MemFree:")) {
            sscanf(line, "MemFree: %lu kB", &free_memory);
        } else if (strstr(line, "MemAvailable:")) {
            sscanf(line, "MemAvailable: %lu kB", &available_memory);
        }
    }
    
    fclose(meminfo);
    
    if (total_memory > 0 && available_memory > 0) {
        uint32_t memory_usage = 100 - (available_memory * 100 / total_memory);
        
        if (memory_usage > HIGH_MEMORY_USAGE) {
            log_warn("High memory usage: %u%%", memory_usage);
            return ERROR_OUT_OF_MEMORY;
        }
    }
    
    return SUCCESS;
}

int system_monitor_check_cpu_health(void) {
    FILE* stat = fopen("/proc/stat", "r");
    if (!stat) {
        log_warn("Failed to read CPU info");
        return SUCCESS; // Not critical for operation
    }
    
    char line[256];
    unsigned long user, nice, system, idle, iowait, irq, softirq;
    
    if (fgets(line, sizeof(line), stat)) {
        sscanf(line, "cpu %lu %lu %lu %lu %lu %lu %lu", 
               &user, &nice, &system, &idle, &iowait, &irq, &softirq);
    }
    
    fclose(stat);
    
    unsigned long total_time = user + nice + system + idle + iowait + irq + softirq;
    unsigned long idle_time = idle;
    
    // Basic check - whether the system is running at all
    if (total_time == 0) {
        log_error("CPU health check failed: unable to read CPU stats");
        return ERROR_INVALID_PARAMETER;
    }
    
    // A more accurate CPU load check would require two measurements with a delay.
    // For simplicity, the system is considered healthy if /proc/stat is readable.
    
    return SUCCESS;
}

int system_monitor_check_network_health(void) {
    // Check network interface availability.
    // In a production system, camera and network device connectivity should be verified here.
    
    FILE* net_dev = fopen("/proc/net/dev", "r");
    if (!net_dev) {
        log_warn("Failed to read network info");
        return SUCCESS; // Not critical for basic operation
    }
    
    char line[256];
    int interface_count = 0;
    
    // Skip headers
    for (int i = 0; i < 2; i++) {
        if (!fgets(line, sizeof(line), net_dev)) {
            break;
        }
    }
    
    // Count active interfaces (excluding lo)
    while (fgets(line, sizeof(line), net_dev)) {
        char interface[32];
        unsigned long received, transmitted;
        
        if (sscanf(line, " %31[^:]: %lu %*u %*u %*u %*u %*u %*u %*u %lu",
                   interface, &received, &transmitted) == 3) {
            if (strcmp(interface, "lo") != 0 && (received > 0 || transmitted > 0)) {
                interface_count++;
            }
        }
    }
    
    fclose(net_dev);
    
    if (interface_count == 0) {
        log_warn("No active network interfaces detected");
        // Not treated as an error since the system may operate in standalone mode
    }
    
    return SUCCESS;
}

int system_monitor_check_temperature(void) {
    // Check temperature for Jetson Orin
    FILE* temp_file = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    if (!temp_file) {
        // The path may differ on some systems
        temp_file = fopen("/sys/class/hwmon/hwmon0/temp1_input", "r");
    }
    
    if (!temp_file) {
        log_warn("Failed to read temperature sensor");
        return SUCCESS; // Not critical for operation
    }
    
    int temperature = 0;
    if (fscanf(temp_file, "%d", &temperature) == 1) {
        fclose(temp_file);
        
        // Convert to degrees Celsius (typically in millidegrees)
        int temp_c = temperature / 1000;
        
        /* This check runs many times per second; log at most once a minute. */
        static time_t s_last_temp_log = 0;
        time_t now_s = time(NULL);
        int may_log = (now_s - s_last_temp_log) >= 60;
        if (temp_c >= CRITICAL_TEMPERATURE) {
            if (may_log) {
                s_last_temp_log = now_s;
                log_error("Critical temperature: %d°C", temp_c);
                system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_CRITICAL,
                                   "Critical temperature detected");
            }
            return ERROR_INVALID_PARAMETER;
        } else if (temp_c >= CRITICAL_TEMPERATURE - 10) {
            if (may_log) {
                s_last_temp_log = now_s;
                log_warn("High temperature: %d°C", temp_c);
            }
        }
    } else {
        fclose(temp_file);
    }
    
    return SUCCESS;
}

int system_monitor_check_gpu_health(void) {
    // Check VAAPI render device
    if (access("/dev/dri/renderD128", F_OK) == 0)
        return SUCCESS;
    // Fallback: check amdgpu sysfs
    FILE *f = fopen("/sys/class/drm/card0/device/gpu_busy_percent", "r");
    if (f) { fclose(f); return SUCCESS; }
    f = fopen("/sys/class/drm/card1/device/gpu_busy_percent", "r");
    if (f) { fclose(f); return SUCCESS; }
    log_warn("GPU not available (no /dev/dri/renderD128 or amdgpu sysfs)");
    return ERROR_INVALID_PARAMETER;
}

/* Connectivity check: TCP connect to a DNS server. The status request runs
 * it, and clients give up after 2 s, so the result is cached for
 * NET_CHECK_CACHE_S seconds and the connect waits at most 500 ms. */
#define NET_CHECK_CACHE_S 30
static int net_health_probe(void);

int system_monitor_check_net_health(void) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static time_t checked_at = 0;
    static int cached_rc = SUCCESS;

    pthread_mutex_lock(&lock);
    time_t now = time(NULL);
    if (checked_at == 0 || now - checked_at >= NET_CHECK_CACHE_S) {
        cached_rc = net_health_probe();
        checked_at = now;
    }
    int rc = cached_rc;
    pthread_mutex_unlock(&lock);
    return rc;
}

static int net_health_probe(void) {
    static const char *dns_host = NULL;
    if (!dns_host) dns_host = getenv("NET_CHECK_HOST");
    if (!dns_host) dns_host = "8.8.8.8";
    int sock = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (sock < 0) {
        log_warn("Net health: socket() failed: %s", strerror(errno));
        return ERROR_INVALID_PARAMETER;
    }
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53);
    inet_pton(AF_INET, dns_host, &addr.sin_addr);

    connect(sock, (struct sockaddr*)&addr, sizeof(addr));
    // EINPROGRESS is expected for non-blocking connect

    struct pollfd pfd = { .fd = sock, .events = POLLOUT };
    int ret = poll(&pfd, 1, 500);
    close(sock);

    if (ret > 0 && (pfd.revents & POLLOUT)) {
        return SUCCESS;
    }
    log_warn("Net health: connectivity check failed (no route to %s:53)", dns_host);
    return ERROR_INVALID_PARAMETER;
}

int system_monitor_get_performance_metrics(performance_metrics_t* metrics) {
    if (!metrics) {
        return ERROR_INVALID_PARAMETER;
    }
    
    memcpy(metrics, &g_performance_metrics, sizeof(performance_metrics_t));
    return SUCCESS;
}

int system_monitor_update_performance_metrics(void) {
    // In a production system, performance metrics collection should be done here.
    // For now, only basic metrics are updated.
    
    // Get statistics from storage
    storage_info_t storage_info;
    if (raw_storage_get_info(&storage_info) == SUCCESS) {
        g_performance_metrics.total_data_written = storage_info.used_size;
    }
    
    // Update write speed metrics (simplified)
    static uint64_t last_data_written = 0;
    static time_t last_update = 0;
    time_t current_time = time(NULL);
    
    if (last_update > 0 && current_time > last_update) {
        uint64_t data_delta = g_performance_metrics.total_data_written - last_data_written;
        uint32_t time_delta = current_time - last_update;
        
        if (time_delta > 0) {
            g_performance_metrics.data_write_speed = (data_delta / time_delta) / 1024; // KB/s
        }
    }
    
    last_data_written = g_performance_metrics.total_data_written;
    last_update = current_time;
    
    return SUCCESS;
}

bool system_monitor_is_storage_low(void) {
    return system_monitor_get_free_space() < LOW_STORAGE_THRESHOLD_MB;
}

bool system_monitor_is_temperature_critical(void) {
    return system_monitor_check_temperature() != SUCCESS;
}

bool system_monitor_is_system_overloaded(void) {
    // Simplified system overload check
    system_health_report_t health;
    if (system_monitor_get_health_report(&health) != SUCCESS) {
        return true;
    }
    
    return !health.overall_health;
}

uint64_t system_monitor_get_uptime(void) {
    if (g_start_time == 0) {
        return 0;
    }
    
    return time(NULL) - g_start_time;
}

uint64_t system_monitor_get_free_space(void) {
    uint64_t free_sectors = 0;
    uint64_t used_sectors = 0;

    int rc = raw_storage_get_free_space(&free_sectors, &used_sectors);
    if (rc != SUCCESS) {
        log_warn("Failed to get free space from raw storage, rc=%d", rc);
        return 0;
    }

    uint64_t free_bytes = free_sectors * (uint64_t)STORAGE_SECTOR_SIZE;
    return free_bytes / (1024 * 1024); // MB
}

 
uint32_t system_monitor_get_active_cameras(void)
{
    uint32_t active_count = 0;

    for (int camera_id = 0; camera_id < MAX_CAMERAS; camera_id++) {
        camera_state_t state;
        if (camera_state_get(camera_id, &state) == SUCCESS) {
            if (state.status == CAMERA_STATUS_ACTIVE && state.is_stream_active) {
                active_count++;
            }
        }
    }

    return active_count;
}

