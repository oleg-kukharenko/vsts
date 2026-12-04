#ifndef POWER_RECOVERY_H
#define POWER_RECOVERY_H

#include "common.h"
#include <stdint.h>
#include <stdbool.h>

// Recovery status
typedef struct {
    bool recovery_in_progress;
    int recovery_attempts;
    bool unsafe_shutdown_detected;
} power_recovery_status_t;

// Initialization and cleanup
int power_recovery_init(void);
int power_recovery_cleanup(void);

// Marker management
int power_recovery_create_marker(void);
int power_recovery_remove_marker(void);
int power_recovery_check_unsafe_shutdown(void);

// System recovery
int power_recovery_perform_recovery(void);
int power_recovery_get_status(power_recovery_status_t* status);
int power_recovery_marker_exists(void);

#endif // POWER_RECOVERY_H