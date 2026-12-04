#ifndef SYSTEM_MONITOR_H
#define SYSTEM_MONITOR_H

#include "common.h"
#include "errors.h"
#include <stdint.h>
#include <stdbool.h>


// Initialization and cleanup
int system_monitor_init(void);
int system_monitor_cleanup(void);

// Get system status
int system_monitor_get_status(system_status_t* status);
int system_monitor_update_status(system_status_t* status);

// System health monitoring
int system_monitor_get_health_report(system_health_report_t* health);
int system_monitor_check_storage_health(void);
int system_monitor_check_memory_health(void);
int system_monitor_check_cpu_health(void);
int system_monitor_check_network_health(void);
int system_monitor_check_temperature(void);

// Performance monitoring
int system_monitor_get_performance_metrics(performance_metrics_t* metrics);
int system_monitor_update_performance_metrics(void);

// Critical condition checks
bool system_monitor_is_storage_low(void);
bool system_monitor_is_temperature_critical(void);
bool system_monitor_is_system_overloaded(void);

// Utilities
uint64_t system_monitor_get_uptime(void);
uint64_t system_monitor_get_free_space(void);
uint32_t system_monitor_get_active_cameras(void);

#endif // SYSTEM_MONITOR_H
