/*
 * drm_protocol.h — DRM IPC protocol: message format, commands, payloads
 *
 * Transport: Unix domain socket, SOCK_STREAM
 * Default path: /tmp/drm.sock (override: DRM_SOCKET env)
 *
 * See DRM_SPECIFICATION.md §9 for details.
 */
#ifndef DRM_PROTOCOL_H
#define DRM_PROTOCOL_H

#include <stdint.h>
#include "drm_types.h"

#define DRM_MAGIC          0x44524D00u   /* "DRM\0" */
#define DRM_VERSION        2
#define DRM_DEFAULT_SOCKET "/tmp/drm.sock"
#define DRM_IPC_TIMEOUT_MS 1000

/* ── Request header (16 bytes) ───────────────────────────────────── */

typedef struct __attribute__((packed)) {
    uint32_t magic;           /* DRM_MAGIC                             */
    uint8_t  version;         /* DRM_VERSION                           */
    uint8_t  command;         /* drm_command_t                         */
    uint16_t flags;           /* reserved, 0                           */
    uint32_t payload_size;    /* bytes after this header               */
    uint32_t seq;             /* sequence number (echoed in response)  */
} drm_request_header_t;

/* ── Response header (16 bytes) ──────────────────────────────────── */

typedef struct __attribute__((packed)) {
    uint32_t magic;           /* DRM_MAGIC                             */
    uint8_t  version;         /* DRM_VERSION                           */
    uint8_t  status;          /* drm_status_t                          */
    uint16_t flags;           /* reserved, 0                           */
    uint32_t payload_size;    /* bytes after this header               */
    uint32_t seq;             /* echo of request seq                   */
} drm_response_header_t;

/* ── Commands ────────────────────────────────────────────────────── */

typedef enum {
    /* Information */
    DRM_CMD_GET_STATE       = 0x01,  /* → drm_state_info_t              */
    DRM_CMD_GET_METRICS     = 0x02,  /* → drm_metrics_t (Phase 2)       */
    DRM_CMD_GET_PROCESSES   = 0x03,  /* → drm_processes_resp_t          */
    DRM_CMD_GET_CONTEXT     = 0x04,  /* → bus_context_t                 */

    /* Incident */
    DRM_CMD_TRIGGER_INCIDENT = 0x10, /* drm_incident_trigger_t →        */
    DRM_CMD_RESOLVE_INCIDENT = 0x11, /* (no payload) →                  */

    /* Context */
    DRM_CMD_UPDATE_CONTEXT  = 0x15,  /* bus_context_t → (from daemon)   */

    /* Process management */
    DRM_CMD_REGISTER        = 0x20,  /* drm_register_t → drm_register_resp_t */
    DRM_CMD_UNREGISTER      = 0x21,  /* drm_unregister_t →              */
    DRM_CMD_HEARTBEAT       = 0x22,  /* drm_heartbeat_t →               */

    /* Configuration / Debug */
    DRM_CMD_SET_PRIORITY    = 0x30,  /* drm_set_priority_t →            */
    DRM_CMD_RELOAD_CONFIG   = 0x31,  /* (no payload) →                  */
    DRM_CMD_FORCE_CONTEXT   = 0x32,  /* bus_context_t → (test/debug)    */
} drm_command_t;

/* ── Status codes ────────────────────────────────────────────────── */

typedef enum {
    DRM_STATUS_OK           = 0,
    DRM_STATUS_ERROR        = 1,
    DRM_STATUS_NOT_FOUND    = 2,
    DRM_STATUS_FULL         = 3,     /* max processes reached           */
    DRM_STATUS_INVALID      = 4,     /* bad command or payload          */
    DRM_STATUS_DENIED       = 5,     /* cannot change ALWAYS_ON         */
} drm_status_t;

/* ── Payloads ────────────────────────────────────────────────────── */

/* GET_STATE response */
typedef struct __attribute__((packed)) {
    uint32_t      uptime_sec;
    uint16_t      registered_procs;
    uint16_t      active_procs;        /* priority > IDLE               */
    uint32_t      priority_changes;
    uint32_t      incident_count;
    bus_context_t context;
} drm_state_info_t;

/* GET_PROCESSES response: header + array */
typedef struct __attribute__((packed)) {
    char     name[DRM_NAME_MAX];
    int32_t  pid;
    uint8_t  current_priority;
    uint8_t  target_priority;
    uint8_t  flags;
    uint8_t  reserved;
    float    cpu_usage_pct;
    uint64_t mem_current_bytes;
    uint32_t cpu_quota_us;            /* current cpu.max                 */
    uint16_t cpu_weight;              /* current cpu.weight              */
    uint16_t reserved2;
} drm_process_info_t;

typedef struct __attribute__((packed)) {
    uint16_t count;
    uint16_t reserved;
    /* followed by count * drm_process_info_t */
} drm_processes_resp_t;

/* REGISTER request */
typedef struct __attribute__((packed)) {
    int32_t  pid;
    char     name[DRM_NAME_MAX];
    uint8_t  initial_priority;        /* proc_priority_t                 */
    uint8_t  flags;                   /* DRM_PROC_FLAG_*                 */
    uint16_t reserved;
} drm_register_t;

/* REGISTER response */
typedef struct __attribute__((packed)) {
    uint8_t  status;                  /* drm_status_t                    */
    uint8_t  assigned_priority;
    uint16_t reserved;
    char     cgroup_scope[DRM_SCOPE_MAX];
} drm_register_resp_t;

/* UNREGISTER request */
typedef struct __attribute__((packed)) {
    char     name[DRM_NAME_MAX];
} drm_unregister_t;

/* HEARTBEAT request */
typedef struct __attribute__((packed)) {
    int32_t  pid;
    uint64_t timestamp_ms;
    float    cpu_usage_pct;           /* self-reported                   */
    uint64_t rss_bytes;               /* self-reported                   */
} drm_heartbeat_t;

/* SET_PRIORITY request (debug/manual override) */
typedef struct __attribute__((packed)) {
    char     name[DRM_NAME_MAX];
    uint8_t  priority;                /* proc_priority_t                 */
    uint8_t  reserved[3];
    uint32_t duration_sec;            /* 0 = permanent                   */
} drm_set_priority_t;

/* TRIGGER_INCIDENT request */
typedef struct __attribute__((packed)) {
    uint8_t  severity;                /* 1-4                             */
    uint8_t  source;                  /* 0=manual, 1=imu, 2=ml, 3=ext   */
    uint16_t reserved;
    char     description[128];
} drm_incident_trigger_t;

#endif /* DRM_PROTOCOL_H */
