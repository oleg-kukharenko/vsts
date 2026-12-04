#include "power_recovery.h"
#include "logger.h"
#include "system_log.h"
#include "raw_storage.h"
#include "camera_state.h"
#include "storage_manager.h"
#include "system_monitor.h"
#include "common_utils.h"
#include "errors.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>

#define DEFAULT_RECOVERY_MARKER_FILE "/var/run/telemetry_recovery.marker"
#define FALLBACK_RECOVERY_MARKER_FILE "/tmp/telemetry_recovery.marker"

static int g_recovery_in_progress = 0;
static int g_recovery_attempts = 0;
// Unsafe shutdown detected during current run
static int g_unsafe_shutdown_detected = 0;

/* -----------------------------------------------------------
 * Helper function:
 * 1) if TELEMETRY_RECOVERY_MARKER env var is set -> use it
 * 2) otherwise -> /var/run/...
 * ----------------------------------------------------------- */
static const char* power_recovery_resolve_marker_path(void) {
    const char *env_path = getenv("TELEMETRY_RECOVERY_MARKER");
    if (env_path && env_path[0] != '\0') {
        return env_path;
    }
    return DEFAULT_RECOVERY_MARKER_FILE;
}

/* Check if marker file exists on disk (used only at startup) */
static int power_recovery_marker_exists_on_disk(void) {
    const char *marker_path = power_recovery_resolve_marker_path();
    if (access(marker_path, F_OK) == 0) {
        return 1;
    }
    if (access(FALLBACK_RECOVERY_MARKER_FILE, F_OK) == 0) {
        return 1;
    }
    return 0;
}

/* -----------------------------------------------------------
 * Create the "unsafe shutdown occurred" marker file.
 * Logic:
 *   - try the primary path first;
 *   - if permission/directory error -> try /tmp fallback;
 *   - if that also fails -> return error.
 * ----------------------------------------------------------- */
int power_recovery_create_marker(void) {
    const char *marker_path = power_recovery_resolve_marker_path();
    FILE *marker = fopen(marker_path, "w");
    if (marker == NULL) {
        int saved_errno = errno;

        /* try fallback in /tmp */
        marker = fopen(FALLBACK_RECOVERY_MARKER_FILE, "w");
        if (marker == NULL) {
            log_error("Failed to create power recovery marker at '%s' (err=%d) "
                      "and fallback '%s' (err=%d)",
                      marker_path, saved_errno,
                      FALLBACK_RECOVERY_MARKER_FILE, errno);
            return ERROR_WRITE_FAILED;   // defined in errors.c
        }

        log_warn("Using fallback recovery marker path: %s", FALLBACK_RECOVERY_MARKER_FILE);
        fprintf(marker, "unsafe_shutdown\n");
        fclose(marker);
        return SUCCESS;
    }

    fprintf(marker, "unsafe_shutdown\n");
    fclose(marker);

    log_debug("Power recovery marker created at %s", marker_path);
    return SUCCESS;
}

/* -----------------------------------------------------------
 * Remove the marker file
 * ----------------------------------------------------------- */
int power_recovery_remove_marker(void) {
    const char *marker_path = power_recovery_resolve_marker_path();

    if (access(marker_path, F_OK) == 0) {
        if (unlink(marker_path) != 0) {
            /* try removing the fallback marker */
            if (access(FALLBACK_RECOVERY_MARKER_FILE, F_OK) == 0) {
                if (unlink(FALLBACK_RECOVERY_MARKER_FILE) != 0) {
                    log_error("Failed to remove power recovery marker at '%s' and fallback '%s'",
                              marker_path, FALLBACK_RECOVERY_MARKER_FILE);
                    return ERROR_INVALID_PARAMETER;
                }
                log_debug("Power recovery marker (fallback) removed");
                return SUCCESS;
            }

            log_error("Failed to remove power recovery marker at '%s'", marker_path);
            return ERROR_INVALID_PARAMETER;
        }
        log_debug("Power recovery marker removed from %s", marker_path);
        return SUCCESS;
    }

    /* if primary marker is absent, check for fallback */
    if (access(FALLBACK_RECOVERY_MARKER_FILE, F_OK) == 0) {
        if (unlink(FALLBACK_RECOVERY_MARKER_FILE) != 0) {
            log_error("Failed to remove fallback power recovery marker at '%s'",
                      FALLBACK_RECOVERY_MARKER_FILE);
            return ERROR_INVALID_PARAMETER;
        }
        log_debug("Power recovery marker (fallback) removed");
    }

    return SUCCESS;
}

/* -----------------------------------------------------------
 * Check whether an unsafe shutdown was detected
 * ----------------------------------------------------------- */
int power_recovery_check_unsafe_shutdown(void) {
    return g_unsafe_shutdown_detected;
}


/* -----------------------------------------------------------
 * Recovery logic
 * ----------------------------------------------------------- */
int power_recovery_perform_recovery(void) {
    if (g_recovery_in_progress) {
        log_warn("Power recovery already in progress");
        return SUCCESS;
    }

    // If no marker found at startup, the previous shutdown was clean
    if (!g_unsafe_shutdown_detected) {
        log_info("No unsafe shutdown detected, normal startup");
        return SUCCESS;
    }

    g_recovery_in_progress = 1;
    g_recovery_attempts++;

    log_warn("Unsafe shutdown detected, performing system recovery");
    system_log_add_entry(
        EVENT_TYPE_MAINTENANCE,
        0,
        SEVERITY_WARNING,
        "Unsafe shutdown detected, starting recovery procedure"
    );

    int rc_storage = raw_storage_recover();
    if (rc_storage != SUCCESS) {
        log_error("Storage recovery failed with code %d", rc_storage);
    } else {
        log_info("Storage recovery finished successfully");
    }

    int rc_integrity = raw_storage_verify_data_integrity();
    if (rc_integrity != SUCCESS) {
        log_error("Data integrity verification reported problems, code %d", rc_integrity);
    } else {
        log_info("Data integrity verification finished successfully");
    }

    // Final status
    int rc = SUCCESS;
    if (rc_storage != SUCCESS || rc_integrity != SUCCESS) {
        rc = ERROR_INVALID_PARAMETER; // generic code for "recovery completed with issues"
    }

    if (rc == SUCCESS) {
        system_log_add_entry(
            EVENT_TYPE_MAINTENANCE,
            0,
            SEVERITY_INFO,
            "Power recovery completed successfully"
        );
        // Logically: the unsafe shutdown has been handled
        g_unsafe_shutdown_detected = 0;
    } else {
        system_log_add_entry(
            EVENT_TYPE_MAINTENANCE,
            0,
            SEVERITY_ERROR,
            "Power recovery completed with errors"
        );
    }

    g_recovery_in_progress = 0;

    // The on-disk marker belongs to the previous session; remove it after recovery
    power_recovery_remove_marker();

    return rc;
}


int power_recovery_init(void) {
    // 1. Check if a marker was left from the previous run
    g_unsafe_shutdown_detected = power_recovery_marker_exists_on_disk();
    if (g_unsafe_shutdown_detected) {
        log_warn("Recovery marker found on startup, previous shutdown was unsafe");
        int rc = power_recovery_perform_recovery();
        if (rc != SUCCESS) {
            log_error("Power recovery procedure finished with errors (rc=%d)", rc);
            // Continue startup, but leave the error recorded in logs and health check
        }
    } else {
        log_info("No recovery marker found on startup, previous shutdown was clean");
    }

    // 2. Create a marker for the CURRENT session:
    // if the daemon crashes without calling power_recovery_cleanup(),
    // this marker will remain and be treated as a crash indicator.
    int rc_marker = power_recovery_create_marker();
    if (rc_marker != SUCCESS) {
        log_error("Failed to create power recovery marker, rc=%d", rc_marker);
        return rc_marker;
    }

    return SUCCESS;
}


int power_recovery_cleanup(void) {
    return power_recovery_remove_marker();
}

int power_recovery_get_status(power_recovery_status_t* status) {
    if (status == NULL) {
        return ERROR_INVALID_PARAMETER;
    }

    status->recovery_in_progress = (g_recovery_in_progress != 0);
    status->recovery_attempts = g_recovery_attempts;
    status->unsafe_shutdown_detected = power_recovery_check_unsafe_shutdown();
    return SUCCESS;
}

// Whether the unsafe marker exists, indicating a crash.
int power_recovery_marker_exists(void)
{
    return (access(RECOVERY_MARKER_PATH, F_OK) == 0) ? 1 : 0;
}

