/*
 * drm_scenario_engine.c — Automated DRM scenario player
 *
 * Four 20-minute scenarios simulating bus operations.
 * Each scenario is a timeline of events that change DRM context
 * and process priorities via IPC.
 *
 * tick() is called from the main loop every ~100ms (mosquitto_loop timeout).
 */

#include "drm_scenario_engine.h"
#include "drm_mqtt_publisher.h"
#include "telemetry_ipc_client.h"

#define DRM_CLIENT_IMPLEMENTATION
#include "drm_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>

/* Scenario duration */
#define SCENARIO_DURATION_SEC 1200  /* 20 minutes */

/* ------------------------------------------------------------------ */
/*  Helpers                                                            */
/* ------------------------------------------------------------------ */

static uint64_t now_ms_mono(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static void drm_force_context(const char *sock, uint8_t doors, uint8_t motion,
                                float speed, uint8_t at_stop, float accel_g) {
    bus_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.doors_open = doors;
    ctx.motion_state = motion;
    ctx.speed_kmh = speed;
    ctx.at_stop = at_stop;
    ctx.accel_peak_g = accel_g;
    drm_client_rpc(sock, DRM_CMD_FORCE_CONTEXT,
                    &ctx, sizeof(ctx), NULL, 0, NULL);
}

static void drm_trigger_incident(const char *sock, uint8_t severity,
                                   const char *desc) {
    drm_incident_trigger_t req;
    memset(&req, 0, sizeof(req));
    req.severity = severity;
    req.source = 0; /* manual */
    if (desc)
        snprintf(req.description, sizeof(req.description), "%s", desc);
    drm_client_rpc(sock, DRM_CMD_TRIGGER_INCIDENT,
                    &req, sizeof(req), NULL, 0, NULL);
}

static void daemon_panic_button(const char *daemon_sock) {
    if (!daemon_sock || daemon_sock[0] == '\0') return;
    int fd = ipc_connect(daemon_sock);
    if (fd < 0) return;
    uint32_t actual = 0;
    ipc_send_command(fd, 0x0800 /* CMD_EVENT_MANUAL_TRIGGER */,
                     NULL, 0, NULL, 0, &actual);
    ipc_close(fd);
}

static void drm_resolve_incident(const char *sock) {
    drm_client_rpc(sock, DRM_CMD_RESOLVE_INCIDENT,
                    NULL, 0, NULL, 0, NULL);
}

static void drm_set_prio(const char *sock, const char *name, uint8_t prio) {
    drm_set_priority_t req;
    memset(&req, 0, sizeof(req));
    snprintf(req.name, DRM_NAME_MAX, "%s", name);
    req.priority = prio;
    drm_client_rpc(sock, DRM_CMD_SET_PRIORITY,
                    &req, sizeof(req), NULL, 0, NULL);
}

/* ------------------------------------------------------------------ */
/*  Event types                                                        */
/* ------------------------------------------------------------------ */

typedef enum {
    EVT_CONTEXT,         /* change bus context (doors/motion/speed/stop) */
    EVT_INCIDENT,        /* trigger incident */
    EVT_RESOLVE,         /* resolve incident */
    EVT_PRIORITIES,      /* set process priorities */
    EVT_PANIC,           /* driver panic button → event recorder manual trigger */
} event_type_t;

typedef struct {
    uint32_t     offset_sec;      /* seconds from scenario start */
    event_type_t type;

    /* EVT_CONTEXT */
    uint8_t  doors;
    uint8_t  motion;       /* 0=stop, 1=moving, 2=braking */
    float    speed;
    uint8_t  at_stop;
    float    accel_g;

    /* EVT_INCIDENT */
    uint8_t  severity;

    /* EVT_PRIORITIES — up to 4 processes */
    const char *pname[4];
    uint8_t     pprio[4];

    /* Log message */
    const char *log_msg;
} scenario_event_t;

/* Shorthand macros for readability */
#define CTX(t, d, m, s, st, a, msg) \
    { .offset_sec=t, .type=EVT_CONTEXT, .doors=d, .motion=m, \
      .speed=s, .at_stop=st, .accel_g=a, .log_msg=msg }

#define INC(t, sev, msg) \
    { .offset_sec=t, .type=EVT_INCIDENT, .severity=sev, .log_msg=msg }

#define RES(t, msg) \
    { .offset_sec=t, .type=EVT_RESOLVE, .log_msg=msg }

#define PANIC(t, msg) \
    { .offset_sec=t, .type=EVT_PANIC, .log_msg=msg }

#define PRI1(t, n1, p1, msg) \
    { .offset_sec=t, .type=EVT_PRIORITIES, \
      .pname={n1}, .pprio={p1}, .log_msg=msg }

#define PRI2(t, n1, p1, n2, p2, msg) \
    { .offset_sec=t, .type=EVT_PRIORITIES, \
      .pname={n1, n2}, .pprio={p1, p2}, .log_msg=msg }

#define PRI3(t, n1, p1, n2, p2, n3, p3, msg) \
    { .offset_sec=t, .type=EVT_PRIORITIES, \
      .pname={n1, n2, n3}, .pprio={p1, p2, p3}, .log_msg=msg }

#define PRI4(t, n1, p1, n2, p2, n3, p3, n4, p4, msg) \
    { .offset_sec=t, .type=EVT_PRIORITIES, \
      .pname={n1, n2, n3, n4}, .pprio={p1, p2, p3, p4}, .log_msg=msg }

/* Priority aliases */
#define AO  PROC_PRIO_ALWAYS_ON
#define CR  PROC_PRIO_CRITICAL
#define HI  PROC_PRIO_HIGH
#define ME  PROC_PRIO_MEDIUM
#define LO  PROC_PRIO_LOW
#define BG  PROC_PRIO_BACKGROUND
#define ID  PROC_PRIO_IDLE
#define FR  PROC_PRIO_FROZEN

/* ------------------------------------------------------------------ */
/*  Scenario 1: City Route  (20 min, ~50 events)                       */
/* ------------------------------------------------------------------ */

static const scenario_event_t scenario_city[] = {
    /* 0:00 — Departure */
    CTX(0,   0, 1, 32.0, 0, 0.0,  "Departure"),
    PRI2(0,  "counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 0:45 — Braking */
    CTX(45,  0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 1:00 — Stop 1, doors open */
    CTX(60,  1, 0, 0.0, 1, 0.0,   "Stop #1. Doors open"),
    PRI2(60, "counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 2:00 — Doors close, depart */
    CTX(120, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(120,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 2:15 — Moving */
    CTX(135, 0, 1, 34.0, 0, 0.0,  "Moving"),

    /* 3:30 — Braking */
    CTX(210, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 3:45 — Stop 2 */
    CTX(225, 1, 0, 0.0, 1, 0.0,   "Stop #2. Doors open"),
    PRI2(225,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 4:30 — Doors close */
    CTX(270, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(270,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 4:45 — Moving */
    CTX(285, 0, 1, 30.0, 0, 0.0,  "Moving"),

    /* 5:30 — Hard braking */
    CTX(330, 0, 2, 0.0, 0, 0.8,   "Hard braking (0.8 g)"),
    PRI2(330,"incident", HI, "pose", HI,
         "incident - HIGH, pose - HIGH"),

    /* 5:35 — Normalize */
    CTX(335, 0, 1, 28.0, 0, 0.0,  "Normalized. Moving"),
    PRI2(335,"incident", ID, "pose", ME,
         "incident - IDLE, pose - MEDIUM"),

    /* 6:00 — Moving */
    CTX(360, 0, 1, 33.0, 0, 0.0,  "Moving"),

    /* 7:00 — Braking */
    CTX(420, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 7:15 — Stop 3 */
    CTX(435, 1, 0, 0.0, 1, 0.0,   "Stop #3. Doors open"),
    PRI2(435,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 7:45 — Doors close */
    CTX(465, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(465,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 8:00 — Moving */
    CTX(480, 0, 1, 35.0, 0, 0.0,  "Moving"),

    /* 9:00 — Braking */
    CTX(540, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 9:15 — Stop 4 */
    CTX(555, 1, 0, 0.0, 1, 0.0,   "Stop #4. Doors open"),
    PRI2(555,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 9:45 — Incident sev 2 */
    INC(585, 2,  "INCIDENT sev.2: suspicious passenger behavior"),
    PRI2(585,"incident", HI, "pose", HI,
         "incident - HIGH, pose - HIGH"),

    /* 10:00 — Documented */
    RES(600, "Incident documented — generating report"),
    PRI4(600,"incident", ID, "pose", ME, "report", LO, "export", LO,
         "incident - IDLE, report - LOW, export - LOW"),

    /* 10:15 — Doors close */
    CTX(615, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(615,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 10:30 — Moving */
    CTX(630, 0, 1, 31.0, 0, 0.0,  "Moving"),

    /* 11:00 — Fare evader detected by pose analysis */
    PRI2(660, "report", LO, "export", LO,
         "Fare evader detected — generating protocol + video"),

    /* 11:20 — Protocol complete, sent to server */
    PRI2(680, "report", ID, "export", ID,
         "Fare evader protocol sent to server"),

    /* 11:30 — Braking */
    CTX(690, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 11:45 — Stop 5 */
    CTX(705, 1, 0, 0.0, 1, 0.0,   "Stop #5. Doors open"),
    PRI2(705,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 12:30 — Doors close */
    CTX(750, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(750,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 12:45 — Moving */
    CTX(765, 0, 1, 29.0, 0, 0.0,  "Moving"),

    /* 13:30 — Hard braking */
    CTX(810, 0, 2, 0.0, 0, 0.7,   "Hard braking (0.7 g)"),
    PRI2(810,"incident", HI, "pose", HI,
         "incident - HIGH, pose - HIGH"),

    /* 13:35 — Normalize */
    CTX(815, 0, 1, 27.0, 0, 0.0,  "Normalized"),
    PRI2(815,"incident", ID, "pose", ME,
         "incident - IDLE, pose - MEDIUM"),

    /* 14:00 — Moving */
    CTX(840, 0, 1, 33.0, 0, 0.0,  "Moving"),

    /* 15:00 — Stop 6 */
    CTX(900, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(910, 1, 0, 0.0, 1, 0.0,   "Stop #6. Doors open"),
    PRI2(910,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 15:45 — Doors close */
    CTX(945, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(945,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 16:00 — Moving */
    CTX(960, 0, 1, 35.0, 0, 0.0,  "Moving"),

    /* 17:00 — Braking */
    CTX(1020, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 17:15 — Stop 7 */
    CTX(1035, 1, 0, 0.0, 1, 0.0,  "Stop #7. Doors open"),
    PRI2(1035,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 18:00 — Doors close */
    CTX(1080, 0, 0, 0.0, 1, 0.0,  "Doors closed"),
    PRI2(1080,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 18:15 — Moving */
    CTX(1095, 0, 1, 30.0, 0, 0.0, "Moving"),

    /* 19:30 — Final braking */
    CTX(1170, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 19:45 — Terminus */
    CTX(1185, 1, 0, 0.0, 1, 0.0,  "Terminus. Doors open"),
    PRI2(1185,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),
};

static const int scenario_city_count =
    sizeof(scenario_city) / sizeof(scenario_city[0]);

/* ------------------------------------------------------------------ */
/*  Scenario 2: Incident at Stop  (20 min, ~55 events)                 */
/* ------------------------------------------------------------------ */

static const scenario_event_t scenario_incident[] = {
    /* 0:00 — Moving */
    CTX(0,   0, 1, 30.0, 0, 0.0,  "Moving"),
    PRI2(0,  "counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 0:30 — Braking */
    CTX(30,  0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 0:45 — Stop 1 */
    CTX(45,  1, 0, 0.0, 1, 0.0,   "Bus stop. Doors open"),
    PRI2(45, "counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 1:30 — Incident sev 2 */
    INC(90,  2,  "INCIDENT sev.2: passenger dispute with driver"),
    PRI1(90, "incident", HI, "incident - HIGH"),
    PANIC(93, "PANIC BUTTON: driver pressed alarm (dispute)"),

    /* 2:00 — Documented */
    RES(120, "Incident documented — generating report"),
    PRI3(120,"incident", ID, "report", LO, "export", LO,
         "incident - IDLE, report - LOW, export - LOW"),

    /* 2:30 — Doors close */
    CTX(150, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(150,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 2:45 — Moving */
    CTX(165, 0, 1, 33.0, 0, 0.0,  "Moving"),

    /* 3:30 — Stop 2 */
    CTX(210, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(220, 1, 0, 0.0, 1, 0.0,   "Bus stop. Doors open"),
    PRI2(220,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 4:00 — Incident sev 3 */
    INC(240, 3,  "INCIDENT sev.3: passenger pushed"),
    PRI2(240,"incident", CR, "pose", HI,
         "incident - CRITICAL, pose - HIGH"),
    PANIC(243, "PANIC BUTTON: driver pressed alarm (assault)"),

    /* 4:20 — Documented */
    RES(260, "Incident documented — generating report"),
    PRI4(260,"incident", ID, "pose", ME, "report", LO, "export", LO,
         "incident - IDLE, report - LOW, export - LOW"),

    /* 4:45 — Doors close */
    CTX(285, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(285,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 5:00 — Moving */
    CTX(300, 0, 1, 31.0, 0, 0.0,  "Moving"),

    /* 5:30 — Hard braking -> auto incident */
    CTX(330, 0, 2, 0.0, 0, 0.9,   "Emergency braking (0.9 g)"),
    INC(330, 3,  "INCIDENT sev.3: automatic — emergency braking"),
    PRI2(330,"incident", CR, "pose", HI,
         "incident - CRITICAL, pose - HIGH"),

    /* 5:40 — Documented */
    CTX(340, 0, 1, 28.0, 0, 0.0,  "Normalized. Moving"),
    RES(340, "Incident documented — generating report"),
    PRI4(340,"incident", ID, "pose", ME, "report", LO, "export", LO,
         "incident - IDLE, report - LOW, export - LOW"),

    /* 6:00 — Moving */
    CTX(360, 0, 1, 34.0, 0, 0.0,  "Moving"),

    /* 6:30 — Stop 3 */
    CTX(390, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(400, 1, 0, 0.0, 1, 0.0,   "Bus stop. Doors open"),
    PRI2(400,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 7:00 — Doors close */
    CTX(420, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(420,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 7:15 — Moving */
    CTX(435, 0, 1, 29.0, 0, 0.0,  "Moving"),

    /* 8:00 — Stop 4 */
    CTX(480, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(490, 1, 0, 0.0, 1, 0.0,   "Bus stop. Doors open"),
    PRI2(490,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 8:30 — Incident sev 4 (fight) */
    INC(510, 4,  "INCIDENT sev.4: fight in cabin"),
    PRI2(510,"incident", CR, "pose", HI,
         "incident - CRITICAL, pose - HIGH"),
    PANIC(513, "PANIC BUTTON: driver pressed alarm (fight)"),

    /* 9:00 — Incident continues */
    PRI1(540,"incident", CR,
         "INCIDENT sev.4 ongoing — all resources on analysis"),

    /* 9:30 — Documented */
    RES(570, "Incident documented — report with cameras and telemetry"),
    PRI4(570,"incident", ID, "pose", ME, "report", LO, "export", LO,
         "incident - IDLE, report - LOW, export - LOW"),

    /* 9:45 — Doors close */
    CTX(585, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(585,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 10:00 — Moving */
    CTX(600, 0, 1, 35.0, 0, 0.0,  "Moving"),

    /* 10:30 — Stop 5 */
    CTX(630, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(640, 1, 0, 0.0, 1, 0.0,   "Bus stop. Doors open"),
    PRI2(640,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 11:00 — Doors close */
    CTX(660, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(660,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 11:15 — Moving */
    CTX(675, 0, 1, 32.0, 0, 0.0,  "Moving"),

    /* 12:00 — Braking */
    CTX(720, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 12:15 — Stop 6 */
    CTX(735, 1, 0, 0.0, 1, 0.0,   "Bus stop. Doors open"),
    PRI2(735,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 12:45 — Incident sev 3 (fall) */
    INC(765, 3,  "INCIDENT sev.3: passenger fall"),
    PRI2(765,"incident", CR, "pose", HI,
         "incident - CRITICAL, pose - HIGH"),
    PANIC(768, "PANIC BUTTON: driver pressed alarm (fall)"),

    /* 13:00 — Documented */
    RES(780, "Incident documented — generating report"),
    PRI4(780,"incident", ID, "pose", ME, "report", LO, "export", LO,
         "incident - IDLE, report - LOW, export - LOW"),

    /* 13:15 — Doors close */
    CTX(795, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(795,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 13:30 — Moving */
    CTX(810, 0, 1, 27.0, 0, 0.0,  "Moving"),

    /* 14:00 — Hard braking */
    CTX(840, 0, 2, 0.0, 0, 0.8,   "Hard braking (0.8 g)"),
    PRI2(840,"incident", HI, "pose", HI,
         "incident - HIGH, pose - HIGH"),

    /* 14:05 — Normalize */
    CTX(845, 0, 1, 30.0, 0, 0.0,  "Normalized"),
    PRI2(845,"incident", ID, "pose", ME,
         "incident - IDLE, pose - MEDIUM"),

    /* 14:30 — Stop 7 */
    CTX(870, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(880, 1, 0, 0.0, 1, 0.0,   "Bus stop. Doors open"),
    PRI2(880,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 15:00 — Doors close */
    CTX(900, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(900,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 15:15 — Moving */
    CTX(915, 0, 1, 33.0, 0, 0.0,  "Moving"),

    /* 16:00 — Stop 8 */
    CTX(960, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(970, 1, 0, 0.0, 1, 0.0,   "Bus stop. Doors open"),
    PRI2(970,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 16:30 — Incident sev 2 */
    INC(990, 2,  "INCIDENT sev.2: loud altercation"),
    PRI1(990,"incident", HI, "incident - HIGH"),
    PANIC(993, "PANIC BUTTON: driver pressed alarm (altercation)"),

    /* 16:45 — Documented */
    RES(1005, "Incident documented — generating report"),
    PRI3(1005,"incident", ID, "report", LO, "export", LO,
         "incident - IDLE, report - LOW, export - LOW"),

    /* 17:00 — Doors close */
    CTX(1020, 0, 0, 0.0, 1, 0.0,  "Doors closed"),
    PRI2(1020,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 17:15 — Moving */
    CTX(1035, 0, 1, 35.0, 0, 0.0, "Moving"),

    /* 18:00 — Stop 9 */
    CTX(1080, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(1090, 1, 0, 0.0, 1, 0.0,  "Bus stop. Doors open"),
    PRI2(1090,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 18:30 — Doors close */
    CTX(1110, 0, 0, 0.0, 1, 0.0,  "Doors closed"),
    PRI2(1110,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 19:00 — Moving */
    CTX(1140, 0, 1, 29.0, 0, 0.0, "Moving"),

    /* 19:30 — Braking */
    CTX(1170, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 19:45 — Terminus */
    CTX(1185, 1, 0, 0.0, 1, 0.0,  "Terminus. Doors open"),
    PRI2(1185,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),
};

static const int scenario_incident_count =
    sizeof(scenario_incident) / sizeof(scenario_incident[0]);

/* ------------------------------------------------------------------ */
/*  Scenario 3: Rush Hour  (20 min, ~60 events)                        */
/* ------------------------------------------------------------------ */

static const scenario_event_t scenario_rush[] = {
    /* 0:00 — Already at stop */
    CTX(0,   1, 0, 0.0, 1, 0.0,   "Rush hour. At bus stop. Doors open"),
    PRI2(0,  "counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 0:45 — Doors close */
    CTX(45,  0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(45, "counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 1:00 — Slow traffic */
    CTX(60,  0, 1, 27.0, 0, 0.0,  "Moving (traffic jam)"),

    /* 1:30 — Braking */
    CTX(90,  0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 1:45 — Stop 1 */
    CTX(105, 1, 0, 0.0, 1, 0.0,   "Stop #1. Doors open"),
    PRI2(105,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 2:15 — Doors close */
    CTX(135, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(135,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 2:30 — Moving */
    CTX(150, 0, 1, 29.0, 0, 0.0,  "Moving"),

    /* 3:00 — Braking */
    CTX(180, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 3:15 — Stop 2 */
    CTX(195, 1, 0, 0.0, 1, 0.0,   "Stop #2. Doors open"),
    PRI2(195,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 3:30 — Incident sev 2 (crowding) */
    INC(210, 2,  "INCIDENT sev.2: crowding at doors"),
    PRI1(210,"incident", HI, "incident - HIGH"),

    /* 3:45 — Documented */
    RES(225, "Incident documented — generating report"),
    PRI3(225,"incident", ID, "report", LO, "export", LO,
         "incident - IDLE, report - LOW, export - LOW"),

    /* 4:00 — Doors close */
    CTX(240, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(240,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 4:15 — Moving */
    CTX(255, 0, 1, 30.0, 0, 0.0,  "Moving"),

    /* 4:45 — Hard braking */
    CTX(285, 0, 2, 0.0, 0, 0.8,   "Hard braking (0.8 g)"),
    PRI2(285,"incident", HI, "pose", HI,
         "incident - HIGH, pose - HIGH"),

    /* 4:50 — Normalize */
    CTX(290, 0, 1, 28.0, 0, 0.0,  "Normalized"),
    PRI2(290,"incident", ID, "pose", ME,
         "incident - IDLE, pose - MEDIUM"),

    /* 5:00 — Stop 3 */
    CTX(300, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(310, 1, 0, 0.0, 1, 0.0,   "Stop #3. Doors open"),
    PRI2(310,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 5:30 — Doors close */
    CTX(330, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(330,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 5:45 — Moving */
    CTX(345, 0, 1, 31.0, 0, 0.0,  "Moving"),

    /* 6:15 — Braking */
    CTX(375, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 6:30 — Stop 4 */
    CTX(390, 1, 0, 0.0, 1, 0.0,   "Stop #4. Doors open"),
    PRI2(390,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 7:00 — Doors close */
    CTX(420, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(420,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 7:15 — Moving */
    CTX(435, 0, 1, 28.0, 0, 0.0,  "Moving"),

    /* 7:30 — Braking */
    CTX(450, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 7:45 — Stop 5 */
    CTX(465, 1, 0, 0.0, 1, 0.0,   "Stop #5. Doors open"),
    PRI2(465,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 8:00 — Incident sev 3 (seat conflict) */
    INC(480, 3,  "INCIDENT sev.3: seat conflict"),
    PRI2(480,"incident", CR, "pose", HI,
         "incident - CRITICAL, pose - HIGH"),

    /* 8:15 — Documented */
    RES(495, "Incident documented — generating report"),
    PRI4(495,"incident", ID, "pose", ME, "report", LO, "export", LO,
         "incident - IDLE, report - LOW, export - LOW"),

    /* 8:30 — Doors close */
    CTX(510, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(510,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 8:45 — Moving */
    CTX(525, 0, 1, 27.0, 0, 0.0,  "Moving"),

    /* 9:00 — Braking */
    CTX(540, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 9:15 — Stop 6 */
    CTX(555, 1, 0, 0.0, 1, 0.0,   "Stop #6. Doors open"),
    PRI2(555,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 9:45 — Doors close */
    CTX(585, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(585,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 10:00 — Moving */
    CTX(600, 0, 1, 30.0, 0, 0.0,  "Moving"),

    /* 10:30 — Hard braking */
    CTX(630, 0, 2, 0.0, 0, 0.7,   "Hard braking (0.7 g)"),
    PRI2(630,"incident", HI, "pose", HI,
         "incident - HIGH, pose - HIGH"),

    /* 10:35 — Normalize */
    CTX(635, 0, 1, 29.0, 0, 0.0,  "Normalized"),
    PRI2(635,"incident", ID, "pose", ME,
         "incident - IDLE, pose - MEDIUM"),

    /* 10:45 — Stop 7 */
    CTX(645, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(655, 1, 0, 0.0, 1, 0.0,   "Stop #7. Doors open"),
    PRI2(655,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 11:15 — Doors close */
    CTX(675, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(675,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 11:30 — Moving */
    CTX(690, 0, 1, 32.0, 0, 0.0,  "Moving"),

    /* 12:00 — Stop 8 */
    CTX(720, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(730, 1, 0, 0.0, 1, 0.0,   "Stop #8. Doors open"),
    PRI2(730,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 12:30 — Doors close */
    CTX(750, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(750,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 12:45 — Moving faster (less traffic) */
    CTX(765, 0, 1, 35.0, 0, 0.0,  "Moving (traffic easing)"),

    /* 13:00 — Fare evader detected by pose analysis */
    PRI2(780, "report", LO, "export", LO,
         "Fare evader detected — generating protocol + video"),

    /* 13:10 — Protocol complete, sent to server */
    PRI2(790, "report", ID, "export", ID,
         "Fare evader protocol sent to server"),

    /* 13:15 — Braking */
    CTX(795, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 13:30 — Stop 9 */
    CTX(810, 1, 0, 0.0, 1, 0.0,   "Stop #9. Doors open"),
    PRI2(810,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 14:00 — Incident sev 4 (emergency braking - falls) */
    INC(840, 4,  "INCIDENT sev.4: emergency braking, passenger falls"),
    PRI2(840,"incident", CR, "pose", HI,
         "incident - CRITICAL, pose - HIGH"),

    /* 14:15 — Documented */
    RES(855, "Incident documented — generating report"),
    PRI4(855,"incident", ID, "pose", ME, "report", LO, "export", LO,
         "incident - IDLE, report - LOW, export - LOW"),

    /* 14:30 — Doors close */
    CTX(870, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(870,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 14:45 — Moving */
    CTX(885, 0, 1, 33.0, 0, 0.0,  "Moving"),

    /* 15:15 — Stop 10 */
    CTX(915, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(925, 1, 0, 0.0, 1, 0.0,   "Stop #10. Doors open"),
    PRI2(925,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 15:45 — Doors close */
    CTX(945, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(945,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 16:00 — Moving */
    CTX(960, 0, 1, 35.0, 0, 0.0,  "Moving"),

    /* 16:30 — Stop 11 */
    CTX(990, 0, 2, 0.0, 0, 0.3,   "Braking"),
    CTX(1000,1, 0, 0.0, 1, 0.0,   "Stop #11. Doors open"),
    PRI2(1000,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 17:00 — Doors close */
    CTX(1020, 0, 0, 0.0, 1, 0.0,  "Doors closed"),
    PRI2(1020,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 17:15 — Moving faster (rush hour ending) */
    CTX(1035, 0, 1, 34.0, 0, 0.0, "Moving (traffic easing)"),

    /* 17:45 — Braking */
    CTX(1065, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 18:00 — Stop 12 */
    CTX(1080, 1, 0, 0.0, 1, 0.0,  "Stop #12. Doors open"),
    PRI2(1080,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 18:30 — Doors close */
    CTX(1110, 0, 0, 0.0, 1, 0.0,  "Doors closed"),
    PRI2(1110,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 18:45 — Moving */
    CTX(1125, 0, 1, 30.0, 0, 0.0, "Moving"),

    /* 19:15 — Braking */
    CTX(1155, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 19:30 — Terminus */
    CTX(1170, 1, 0, 0.0, 1, 0.0,  "Terminus. Doors open"),
    PRI2(1170,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),
};

static const int scenario_rush_count =
    sizeof(scenario_rush) / sizeof(scenario_rush[0]);

/* ------------------------------------------------------------------ */
/*  Scenario 4: Road Accident  (20 min, ~40 events)                    */
/*  Normal driving → collision at ~5:00 → event recorder trigger →     */
/*  DRM processes (pose, incident, report) → passengers exit → idle    */
/* ------------------------------------------------------------------ */

static const scenario_event_t scenario_accident[] = {
    /* 0:00 — Departure from terminus */
    CTX(0,   0, 1, 35.0, 0, 0.0,  "Departure from terminus"),
    PRI2(0,  "counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 0:45 — Braking */
    CTX(45,  0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 1:00 — Stop 1, doors open */
    CTX(60,  1, 0, 0.0, 1, 0.0,   "Stop #1. Doors open"),
    PRI2(60, "counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 1:45 — Doors close, depart */
    CTX(105, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(105,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 2:00 — Moving */
    CTX(120, 0, 1, 38.0, 0, 0.0,  "Moving"),

    /* 2:45 — Braking */
    CTX(165, 0, 2, 0.0, 0, 0.3,   "Braking"),

    /* 3:00 — Stop 2, doors open */
    CTX(180, 1, 0, 0.0, 1, 0.0,   "Stop #2. Doors open"),
    PRI2(180,"counting", HI, "payment", HI,
         "counting - HIGH, payment - HIGH"),

    /* 3:45 — Doors close */
    CTX(225, 0, 0, 0.0, 1, 0.0,   "Doors closed"),
    PRI2(225,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 4:00 — Moving, speed building up */
    CTX(240, 0, 1, 42.0, 0, 0.0,  "Moving (accelerating)"),

    /* 4:45 — Higher speed segment before collision */
    CTX(285, 0, 1, 48.0, 0, 0.0,  "Moving at 48 km/h"),

    /* ═════════════════════════════════════════════════════════════════
       5:00 — COLLISION!  accel_g=1.5 triggers event recorder in daemon.
       The scenario engine writes accel_g to bus context JSON.
       Emitter reads it and generates a real IMU spike for the daemon.
       ═════════════════════════════════════════════════════════════════ */
    CTX(300, 0, 2, 0.0, 0, 1.5,   "*** ROAD ACCIDENT *** 1.5g frontal collision"),

    /* 5:02 — Full stop after impact. Pose + incident analysis starts. */
    CTX(302, 0, 0, 0.0, 0, 0.0,   "Vehicle stopped after impact"),
    INC(302, 5,  "INCIDENT sev.5: road traffic accident — automatic trigger"),
    PRI2(302,"incident", CR, "pose", CR,
         "incident - CRITICAL, pose - CRITICAL"),

    /* 5:10 — Incident analysis in progress, hazard lights */
    CTX(310, 1, 0, 0.0, 0, 0.0,   "Hazard lights ON. Analyzing incident..."),

    /* 5:20 — Report process starts (20s after trigger = post-recording done) */
    PRI1(320,"report", HI, "REPORT READY — event recording complete, black box data preserved"),

    /* 5:30 — Incident documented */
    RES(330, "Incident documented — CSV report available for download"),
    PRI4(330,"incident", ME, "pose", ME, "report", LO, "export", LO,
         "incident - MED, pose - MED, report - LOW, export - LOW"),

    /* 6:00 — Report generation complete */
    PRI2(360,"report", ID, "export", ID,
         "Report finalized — click Report button to view charts and download"),

    /* 7:00 — Doors open for passenger evacuation */
    CTX(420, 1, 0, 0.0, 1, 0.0,   "Doors opened — passengers evacuating"),
    PRI2(420,"counting", HI, "payment", ID,
         "counting - HIGH (tracking evacuation)"),

    /* 7:30 — Evacuation in progress */
    CTX(450, 1, 0, 0.0, 1, 0.0,   "Evacuation in progress..."),

    /* 8:00 — All passengers exited, counter reset */
    CTX(480, 1, 0, 0.0, 1, 0.0,   "All passengers exited"),
    PRI2(480,"counting", LO, "payment", ID,
         "counting - LOW, payment - IDLE"),

    /* 8:30 — Doors closed, waiting for emergency services */
    CTX(510, 0, 0, 0.0, 1, 0.0,   "Doors closed. Waiting for emergency services"),
    PRI2(510,"incident", LO, "pose", ID,
         "incident - LOW, pose - IDLE"),

    /* 10:00 — Periodic status */
    CTX(600, 0, 0, 0.0, 1, 0.0,   "Standing by — emergency services en route"),

    /* 12:00 — Status update */
    CTX(720, 0, 0, 0.0, 1, 0.0,   "Emergency services on scene"),
    PRI1(720,"incident", ID, "incident - IDLE (handed to authorities)"),

    /* 15:00 — Vehicle inspection */
    CTX(900, 0, 0, 0.0, 1, 0.0,   "Vehicle inspection in progress"),

    /* 18:00 — All processes idle, waiting */
    CTX(1080, 0, 0, 0.0, 1, 0.0,  "Awaiting tow / clearance"),

    /* 19:45 — Scenario ending */
    CTX(1185, 0, 0, 0.0, 1, 0.0,  "End of recording"),
};

static const int scenario_accident_count =
    sizeof(scenario_accident) / sizeof(scenario_accident[0]);

/* ------------------------------------------------------------------ */
/*  Scenario table                                                     */
/* ------------------------------------------------------------------ */

typedef struct {
    const scenario_event_t *events;
    int count;
    const char *name;
} scenario_def_t;

static const scenario_def_t scenarios[] = {
    [0] = { NULL, 0, "" },
    [1] = { scenario_city,     scenario_city_count,     "City Route" },
    [2] = { scenario_incident, scenario_incident_count, "Incident at Stop" },
    [3] = { scenario_rush,     scenario_rush_count,     "Rush Hour" },
    [4] = { scenario_accident, scenario_accident_count, "Road Accident" },
};

#define SCENARIO_MAX 4

/* ------------------------------------------------------------------ */
/*  Event execution                                                    */
/* ------------------------------------------------------------------ */

static void execute_event(drm_scenario_engine_t *eng,
                           const scenario_event_t *ev) {
    drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;

    switch (ev->type) {
    case EVT_CONTEXT:
        /* Save targets — tick() will interpolate speed smoothly */
        eng->target_speed = ev->speed;
        eng->current_motion = ev->motion;
        eng->current_doors = ev->doors;
        eng->current_at_stop = ev->at_stop;
        /* Hard braking (>= 0.6 g) and collisions inject an accel override
           that the emitter turns into a real IMU spike for the event
           recorder (thresholds: 0.6 g braking, 1.0 g collision). Normal
           braking is computed from the speed change in tick(). */
        if (ev->accel_g >= 0.6f) {
            eng->accel_override_g = ev->accel_g;
            eng->accel_override_until_ms = now_ms_mono() + 2000;  /* keep for 2 s */
        }
        if (ev->log_msg && pub)
            drm_mqtt_publish_log(pub, ev->log_msg);
        break;

    case EVT_INCIDENT:
        drm_trigger_incident(eng->drm_socket, ev->severity, ev->log_msg);
        eng->incident_active = 1;
        eng->pose_active = 0;  /* pose managed by scenario during incidents */
        if (pub)
            drm_mqtt_publisher_trigger_incident(pub, ev->severity);
        if (ev->log_msg && pub)
            drm_mqtt_publish_log(pub, ev->log_msg);
        break;

    case EVT_RESOLVE:
        drm_resolve_incident(eng->drm_socket);
        eng->incident_active = 0;
        if (pub)
            drm_mqtt_publisher_resolve_incident(pub);
        if (ev->log_msg && pub)
            drm_mqtt_publish_log(pub, ev->log_msg);
        break;

    case EVT_PRIORITIES:
        for (int i = 0; i < 4 && ev->pname[i]; i++) {
            drm_set_prio(eng->drm_socket, ev->pname[i], ev->pprio[i]);
            /* Directly update publisher priority cache */
            if (pub)
                drm_mqtt_publisher_set_sim_priority(pub, ev->pname[i], ev->pprio[i]);
        }
        if (ev->log_msg && pub)
            drm_mqtt_publish_log(pub, ev->log_msg);
        break;

    case EVT_PANIC:
        daemon_panic_button(eng->daemon_socket);
        eng->accident_triggered = 1;
        if (ev->log_msg && pub)
            drm_mqtt_publish_log(pub, ev->log_msg);
        break;
    }
}

/* ------------------------------------------------------------------ */
/*  Public API                                                         */
/* ------------------------------------------------------------------ */

void scenario_engine_init(drm_scenario_engine_t *eng,
                           const char *drm_socket,
                           void *mqtt_pub)
{
    memset(eng, 0, sizeof(*eng));
    eng->drm_socket = drm_socket;
    eng->mqtt_pub = mqtt_pub;

    /* Daemon socket for event recorder IPC (panic button) */
    const char *dsock = getenv("TL_DAEMON_SOCKET");
    if (!dsock) dsock = "/tmp/telemetry_daemon.sock";
    eng->daemon_socket = dsock;

    /* Remove stale bus context from previous run — otherwise emitter_telemetry
     * reads the old file and stays frozen at speed=0 until a new scenario starts. */
    unlink("/tmp/drm_bus_context.json");
}

/* Simulated processes that scenarios manage.
   Must be registered with DRM manager so SET_PRIORITY works. */
static const char *SIM_PROCS[] = {
    "counting", "payment", "pose", "incident"
};
#define NUM_SIM_PROCS (sizeof(SIM_PROCS) / sizeof(SIM_PROCS[0]))

static void register_sim_processes(const char *sock) {
    for (int i = 0; i < (int)NUM_SIM_PROCS; i++) {
        drm_client_register(sock, 0 /* no real PID */,
                            SIM_PROCS[i], PROC_PRIO_IDLE, 0);
    }
}

static void unregister_sim_processes(const char *sock) {
    for (int i = 0; i < (int)NUM_SIM_PROCS; i++) {
        drm_client_unregister(sock, SIM_PROCS[i]);
    }
}

/* Reset all simulated process priorities to IDLE in publisher cache
   and reset bus context. Called on scenario stop/completion. */
static void reset_scenario_state(drm_scenario_engine_t *eng) {
    drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;

    /* Reset simulated process priorities to IDLE */
    if (pub) {
        for (int i = 0; i < (int)NUM_SIM_PROCS; i++)
            drm_mqtt_publisher_set_sim_priority(pub, SIM_PROCS[i], PROC_PRIO_IDLE);
        /* Reset export priority (real process, but scenarios modify it) */
        drm_mqtt_publisher_set_sim_priority(pub, "export", PROC_PRIO_LOW);
    }

    /* Reset bus context to default */
    drm_force_context(eng->drm_socket, 0, 0, 0.0, 0, 0.0);
    if (pub) {
        drm_mqtt_publisher_force_context(pub, 0, 0, 0.0, 0, 0.0);
        drm_mqtt_publisher_resolve_incident(pub);
    }

    /* Unregister simulated processes from DRM manager */
    unregister_sim_processes(eng->drm_socket);
}

/* ------------------------------------------------------------------ */
/*  Depth emitter lifecycle                                            */
/* ------------------------------------------------------------------ */

/* Safe replacement for system("pkill -x NAME") — avoids shell invocation */
static void safe_pkill(const char *name) {
    pid_t pid = fork();
    if (pid == 0) {
        execlp("pkill", "pkill", "-x", name, (char *)NULL);
        _exit(0);
    } else if (pid > 0) {
        int st;
        waitpid(pid, &st, 0);
    }
}

/* Kill depth emitter process only (does NOT touch flag file) */
static void kill_depth_emitter_process(drm_scenario_engine_t *eng) {
    if (eng->depth_emitter_pid > 0) {
        fprintf(stderr, "[INFO] Killing depth emitter (PID %d)\n",
                (int)eng->depth_emitter_pid);
        drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
        if (pub) {
            char msg[128];
            snprintf(msg, sizeof(msg), "Depth emitter stopped — port 8574 released (PID %d)",
                     (int)eng->depth_emitter_pid);
            drm_mqtt_publish_log(pub, msg);
        }
        kill(eng->depth_emitter_pid, SIGTERM);
        int status = 0;
        waitpid(eng->depth_emitter_pid, &status, 0);
        eng->depth_emitter_pid = 0;
    }
    /* Kill any stale standalone emitter_depth processes */
    safe_pkill("emitter_depth");
}

/* Full stop: kill process + remove flag (for scenario stop/completion) */
static void kill_depth_emitter(drm_scenario_engine_t *eng) {
    kill_depth_emitter_process(eng);
    remove("/tmp/drm_depth_active");
}

static void write_depth_flag(int scenario_id) {
    int fd = open("/tmp/drm_depth_active", O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) return;
    FILE *f = fdopen(fd, "w");
    if (f) {
        fprintf(f, "%d\n", scenario_id);
        fclose(f);  /* closes fd too */
    } else {
        close(fd);
    }
}

static void spawn_depth_emitter(drm_scenario_engine_t *eng, int scenario_id) {
    if (!eng->emitter_path || eng->emitter_path[0] == '\0') {
        fprintf(stderr, "[WARN] No emitter_path configured, skipping depth emitter spawn\n");
        return;
    }

    /* Write flag FIRST — tells GUI to release port 8574 */
    write_depth_flag(scenario_id);

    /* Kill old emitter process (flag stays — no GUI flicker on restart) */
    kill_depth_emitter_process(eng);

    usleep(200000);  /* 200ms — wait for GUI to release port + port cleanup */

    char scenario_arg[8];
    snprintf(scenario_arg, sizeof(scenario_arg), "%d", scenario_id);

    pid_t pid = fork();
    if (pid == 0) {
        /* Child: exec emitter_depth with DRM scenario route */
        execl(eng->emitter_path, "emitter_depth",
              "--drm-scenario", scenario_arg,
              "--no-viewer", (char *)NULL);
        /* exec failed */
        fprintf(stderr, "[ERROR] Failed to exec %s: %m\n", eng->emitter_path);
        _exit(1);
    } else if (pid > 0) {
        eng->depth_emitter_pid = pid;
        /* Brief check that child didn't exit immediately (exec fail) */
        usleep(100000);  /* 100ms */
        int status;
        pid_t ret = waitpid(pid, &status, WNOHANG);
        if (ret == pid) {
            /* Child already exited — exec or port bind failed */
            fprintf(stderr, "[ERROR] Depth emitter exited immediately (PID %d)\n",
                    (int)pid);
            eng->depth_emitter_pid = 0;
            remove("/tmp/drm_depth_active");  /* remove flag on failure */
            drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
            if (pub)
                drm_mqtt_publish_log(pub,
                    "Depth emitter failed to start (port 8574 busy?)");
        } else {
            fprintf(stderr, "[INFO] Spawned depth emitter: PID %d, scenario %d (%s), port 8574\n",
                    (int)pid, scenario_id, scenarios[scenario_id].name);
            drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
            if (pub) {
                char msg[256];
                snprintf(msg, sizeof(msg),
                         "Depth emitter started — port 8574 (PID %d, %s)",
                         (int)pid, scenarios[scenario_id].name);
                drm_mqtt_publish_log(pub, msg);
            }
        }
    } else {
        fprintf(stderr, "[ERROR] fork() failed for depth emitter: %m\n");
        remove("/tmp/drm_depth_active");  /* remove flag on failure */
        return;
    }
}

/* ------------------------------------------------------------------ */
/*  Passenger counter lifecycle                                        */
/* ------------------------------------------------------------------ */

static void kill_passenger_counter(drm_scenario_engine_t *eng) {
    if (eng->counter_pid > 0) {
        fprintf(stderr, "[INFO] Killing passenger_counter (PID %d)\n",
                (int)eng->counter_pid);
        drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
        if (pub) {
            char msg[128];
            snprintf(msg, sizeof(msg), "Passenger counter stopped (PID %d)",
                     (int)eng->counter_pid);
            drm_mqtt_publish_log(pub, msg);
        }
        kill(eng->counter_pid, SIGTERM);
        int status = 0;
        waitpid(eng->counter_pid, &status, 0);
        eng->counter_pid = 0;
    }
    /* Kill any stale standalone passenger_counter processes */
    safe_pkill("passenger_counter");
}

static void spawn_passenger_counter(drm_scenario_engine_t *eng) {
    if (!eng->counter_path || eng->counter_path[0] == '\0') {
        fprintf(stderr, "[WARN] No counter_path configured, skipping passenger_counter spawn\n");
        return;
    }

    /* Kill old counter process first (counters reset on fresh start) */
    kill_passenger_counter(eng);

    /* Wait for depth emitter TCP server to be ready */
    usleep(500000);  /* 500ms — emitter_depth needs time to bind port 8574 */

    pid_t pid = fork();
    if (pid == 0) {
        /* Child: exec passenger_counter headless with MQTT */
        execl(eng->counter_path, "passenger_counter",
              "--headless", (char *)NULL);
        /* exec failed */
        fprintf(stderr, "[ERROR] Failed to exec %s: %m\n", eng->counter_path);
        _exit(1);
    } else if (pid > 0) {
        eng->counter_pid = pid;
        /* Brief check that child didn't exit immediately */
        usleep(100000);  /* 100ms */
        int status;
        pid_t ret = waitpid(pid, &status, WNOHANG);
        if (ret == pid) {
            fprintf(stderr, "[ERROR] passenger_counter exited immediately (PID %d)\n",
                    (int)pid);
            eng->counter_pid = 0;
            drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
            if (pub)
                drm_mqtt_publish_log(pub, "Passenger counter failed to start");
        } else {
            fprintf(stderr, "[INFO] Spawned passenger_counter: PID %d (headless)\n",
                    (int)pid);
            drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
            if (pub) {
                char msg[128];
                snprintf(msg, sizeof(msg),
                         "Passenger counter started (PID %d)", (int)pid);
                drm_mqtt_publish_log(pub, msg);
            }
        }
    } else {
        fprintf(stderr, "[ERROR] fork() failed for passenger_counter: %m\n");
        return;
    }
}

/* ------------------------------------------------------------------ */
/*  Incident report lifecycle                                          */
/* ------------------------------------------------------------------ */

static void kill_incident_report(drm_scenario_engine_t *eng) {
    if (eng->incident_report_pid > 0) {
        fprintf(stderr, "[INFO] Killing incident_report (PID %d)\n",
                (int)eng->incident_report_pid);
        drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
        if (pub)
            drm_mqtt_publish_log(pub, "Incident report process stopped");
        kill(eng->incident_report_pid, SIGTERM);
        int status = 0;
        waitpid(eng->incident_report_pid, &status, 0);
        eng->incident_report_pid = 0;
    }
    /* Unregister real process from DRM (incident is simulated, managed separately) */
    drm_client_unregister(eng->drm_socket, "report");
}

static void spawn_incident_report(drm_scenario_engine_t *eng) {
    if (!eng->report_path || eng->report_path[0] == '\0') {
        fprintf(stderr, "[WARN] No report_path configured, skipping incident_report spawn\n");
        return;
    }

    /* Kill old if somehow still running */
    kill_incident_report(eng);

    /* Register as real processes with DRM (PID will be updated after fork) */
    /* We register TWO names pointing to the same process — incident + report */

    pid_t pid = fork();
    if (pid == 0) {
        /* Child: exec incident_report with retries for event data */
        /* Next to the exports the dashboard lists: $EXPORT_LOCAL_DIR on a
           single machine, ./exports otherwise. */
        char out_dir[512];
        const char *base = getenv("EXPORT_LOCAL_DIR");
        snprintf(out_dir, sizeof(out_dir), "%s/incident_reports",
                 (base && base[0]) ? base : "exports");
        execl(eng->report_path, "incident_report",
              "--output-dir", out_dir,
              "--retries", "30",  /* wait up to 30s for event data */
              (char *)NULL);
        fprintf(stderr, "[ERROR] Failed to exec %s: %m\n", eng->report_path);
        _exit(1);
    } else if (pid > 0) {
        eng->incident_report_pid = pid;
        eng->report_spawned = 1;

        /* Register with DRM as "report" with real PID */
        drm_client_register(eng->drm_socket, pid, "report", PROC_PRIO_HIGH, 0);

        /* Brief check that child didn't exit immediately */
        usleep(100000);  /* 100ms */
        int status;
        pid_t ret = waitpid(pid, &status, WNOHANG);
        if (ret == pid) {
            fprintf(stderr, "[ERROR] incident_report exited immediately (PID %d)\n", (int)pid);
            eng->incident_report_pid = 0;
            eng->report_spawned = 0;  /* allow retry on next collision */
            drm_client_unregister(eng->drm_socket, "report");
        } else {
            fprintf(stderr, "[INFO] Spawned incident_report: PID %d\n", (int)pid);
            drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
            if (pub) {
                char msg[256];
                snprintf(msg, sizeof(msg),
                         "Incident analysis started (PID %d) — analyzing black box data",
                         (int)pid);
                drm_mqtt_publish_log(pub, msg);
            }
        }
    } else {
        fprintf(stderr, "[ERROR] fork() failed for incident_report: %m\n");
    }
}

/* Check if incident_report process has finished (non-blocking) */
static void check_incident_report(drm_scenario_engine_t *eng) {
    if (eng->incident_report_pid <= 0) return;

    int status;
    pid_t ret = waitpid(eng->incident_report_pid, &status, WNOHANG);
    if (ret == eng->incident_report_pid) {
        int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        fprintf(stderr, "[INFO] incident_report (PID %d) exited with code %d\n",
                (int)eng->incident_report_pid, exit_code);
        eng->incident_report_pid = 0;

        drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
        if (exit_code == 0) {
            if (pub) {
                drm_mqtt_publish_log(pub,
                    "REPORT READY — incident analysis complete, CSV report generated");
            }
            /* Lower report priority after completion */
            drm_set_prio(eng->drm_socket, "report", LO);
            if (pub) {
                drm_mqtt_publisher_set_sim_priority(pub, "report", LO);
            }
            /* Unregister real process — it's done */
            drm_client_unregister(eng->drm_socket, "report");
        } else {
            if (pub)
                drm_mqtt_publish_log(pub, "Incident report failed — no event data available");
            drm_client_unregister(eng->drm_socket, "report");
        }
    }
}

void scenario_engine_start(drm_scenario_engine_t *eng, int scenario_id) {
    if (scenario_id < 1 || scenario_id > SCENARIO_MAX) return;

    /* Stop any running scenario first (keep context file — new scenario
       will overwrite it, avoiding a free-running gap that causes speed spikes) */
    if (eng->running)
        scenario_engine_stop_ex(eng, 0);

    /* Register simulated processes with DRM manager
       so SET_PRIORITY commands actually take effect */
    register_sim_processes(eng->drm_socket);

    eng->scenario_id = scenario_id;
    eng->start_ms = now_ms_mono();
    eng->next_event_idx = 0;
    eng->running = 1;
    eng->report_spawned = 0;
    eng->report_spawn_at_ms = 0;
    eng->last_tick_ms = 0;
    eng->accident_triggered = 0;
    eng->accel_override_g = 0.0f;
    eng->accel_override_until_ms = 0;

    drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
    if (pub) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Scenario \"%s\" started (20 min)",
                 scenarios[scenario_id].name);
        drm_mqtt_publish_log(pub, msg);
        drm_mqtt_publish_scenario(pub, scenario_id,
                                   scenarios[scenario_id].name,
                                   0, SCENARIO_DURATION_SEC, 1, 0);
    }

    /* Spawn depth emitter with synchronized route */
    spawn_depth_emitter(eng, scenario_id);

    /* Spawn passenger_counter (fresh — counters start from zero) */
    spawn_passenger_counter(eng);

    fprintf(stderr, "[INFO] Scenario %d (%s) started\n",
            scenario_id, scenarios[scenario_id].name);
}

void scenario_engine_stop(drm_scenario_engine_t *eng) {
    scenario_engine_stop_ex(eng, 1);
}

void scenario_engine_stop_ex(drm_scenario_engine_t *eng, int remove_context) {
    if (!eng->running) return;

    drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
    if (pub) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Scenario \"%s\" stopped",
                 scenarios[eng->scenario_id].name);
        drm_mqtt_publish_log(pub, msg);
        drm_mqtt_publish_scenario(pub, eng->scenario_id,
                                   scenarios[eng->scenario_id].name,
                                   0, SCENARIO_DURATION_SEC, 0, 0);
        drm_mqtt_publish_counting_reset(pub);
    }

    /* Kill incident report if running */
    kill_incident_report(eng);

    /* Kill passenger counter first (it depends on depth emitter) */
    kill_passenger_counter(eng);

    /* Kill depth emitter */
    kill_depth_emitter(eng);

    /* Reset all priorities, context, unregister sim processes */
    reset_scenario_state(eng);

    eng->running = 0;
    eng->scenario_id = 0;
    eng->next_event_idx = 0;
    eng->accident_triggered = 0;
    eng->accel_override_g = 0.0f;
    eng->report_spawn_at_ms = 0;
    eng->last_tick_ms = 0;

    if (remove_context) {
        /* Remove bus context file — emitter returns to free-running */
        unlink("/tmp/drm_bus_context.json");
    }

    fprintf(stderr, "[INFO] Scenario stopped%s\n",
            remove_context ? "" : " (switching)");
}

void scenario_engine_tick(drm_scenario_engine_t *eng) {
    if (!eng->running) return;

    uint64_t elapsed_ms = now_ms_mono() - eng->start_ms;
    uint32_t elapsed_sec = (uint32_t)(elapsed_ms / 1000);

    /* Check if scenario is done */
    if (elapsed_sec >= SCENARIO_DURATION_SEC) {
        drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
        if (pub) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Scenario \"%s\" completed",
                     scenarios[eng->scenario_id].name);
            drm_mqtt_publish_log(pub, msg);
            drm_mqtt_publish_scenario(pub, eng->scenario_id,
                                       scenarios[eng->scenario_id].name,
                                       SCENARIO_DURATION_SEC,
                                       SCENARIO_DURATION_SEC, 0,
                                       0 /* clear accident on completion */);
            drm_mqtt_publish_counting_reset(pub);
        }

        /* Kill passenger counter first */
        kill_passenger_counter(eng);

        /* Kill depth emitter */
        kill_depth_emitter(eng);

        /* Reset all priorities, context, unregister sim processes */
        reset_scenario_state(eng);

        eng->running = 0;
        eng->scenario_id = 0;

        /* Remove bus context file — emitter returns to free-running */
        unlink("/tmp/drm_bus_context.json");

        fprintf(stderr, "[INFO] Scenario completed (20 min)\n");
        return;
    }

    /* Fire all events whose time has arrived */
    const scenario_def_t *def = &scenarios[eng->scenario_id];

    while (eng->next_event_idx < def->count &&
           def->events[eng->next_event_idx].offset_sec <= elapsed_sec) {
        execute_event(eng, &def->events[eng->next_event_idx]);
        eng->next_event_idx++;
    }

    /* ── Smooth speed interpolation, using the real tick interval ─── */
    {
        uint64_t tnow = now_ms_mono();
        float dt = eng->last_tick_ms ? (float)(tnow - eng->last_tick_ms) / 1000.0f : 0.1f;
        if (dt > 1.0f) dt = 1.0f;
        eng->last_tick_ms = tnow;
        float spd = eng->current_speed;
        float target = eng->target_speed;

        if (eng->current_motion == 1) {
            /* Moving: accelerate toward target, add gentle variation */
            float accel_rate = 6.0f;  /* km/h per second — ~5s to reach 30 */
            if (spd < target)
                spd += accel_rate * dt;
            else if (spd > target + 2.0f)
                spd -= accel_rate * dt * 0.5f;  /* gentle slowdown to target */

            /* Add small random variation ±1.5 km/h using sine waves */
            double t = (double)elapsed_ms / 1000.0;
            float var = (float)(sin(t * 0.7) * 1.0 + sin(t * 1.3) * 0.5);
            spd += var * dt;  /* gradual variation */

            if (spd < 0.0f) spd = 0.0f;
            if (spd > target + 3.0f) spd = target + 3.0f;

        } else if (eng->current_motion == 2) {
            /* Braking: decelerate quickly */
            float brake_rate = 15.0f;  /* km/h per second — ~2s to stop */
            spd -= brake_rate * dt;
            if (spd < target) spd = target;
            if (spd < 0.0f) spd = 0.0f;

        } else {
            /* Stopped: converge to 0 */
            if (spd > 0.5f)
                spd -= 10.0f * dt;
            else
                spd = 0.0f;
        }

        eng->current_speed = spd;

        /* Compute longitudinal acceleration from speed change (m/s²) */
        eng->current_accel = (eng->current_speed - eng->prev_speed) / 3.6f / dt;
        eng->prev_speed = eng->current_speed;

        /* Push smoothed context to DRM manager + publisher cache */
        drm_force_context(eng->drm_socket, eng->current_doors,
                           eng->current_motion, eng->current_speed,
                           eng->current_at_stop, eng->current_accel);
        drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
        if (pub)
            drm_mqtt_publisher_force_context(pub, eng->current_doors,
                                              eng->current_motion,
                                              eng->current_speed,
                                              eng->current_at_stop,
                                              eng->current_accel);

        /* Write bus context JSON for CAN emitter synchronization */
        {
            char tmp_path[] = "/tmp/drm_bus_context.json.tmp";
            FILE *cf = fopen(tmp_path, "w");
            if (cf) {
                fprintf(cf,
                    "{\"motion\":%d,\"doors\":%d,\"at_stop\":%d,"
                    "\"speed\":%.1f,\"accel\":%.2f,\"incident\":%d,"
                    "\"scenario\":%d,\"accel_override_g\":%.2f,"
                    "\"accident_triggered\":%d}\n",
                    eng->current_motion, eng->current_doors,
                    eng->current_at_stop, eng->current_speed,
                    eng->current_accel, eng->incident_active,
                    eng->scenario_id, eng->accel_override_g,
                    eng->accident_triggered);
                fclose(cf);
                rename(tmp_path, "/tmp/drm_bus_context.json");
            }
        }

        /* Keep the accel override for 2 s so the emitter reliably reads it
           (it polls bus_context.json every 200 ms). */
        if (eng->accel_override_g > 0.0f) {
            eng->accident_triggered = 1;
            if (now_ms_mono() >= eng->accel_override_until_ms) {
                eng->accel_override_g = 0.0f;
                /* Spawn the report 25 s later, when the event recorder has
                   finished its 20 s post-trigger recording. */
                if (!eng->report_spawned && eng->report_spawn_at_ms == 0) {
                    eng->report_spawn_at_ms = now_ms_mono() + 25000;
                }
            }
        }
    }

    /* Delayed incident_report spawn (waits for post-recording to finish) */
    if (eng->report_spawn_at_ms && now_ms_mono() >= eng->report_spawn_at_ms) {
        eng->report_spawn_at_ms = 0;
        if (!eng->report_spawned) {
            spawn_incident_report(eng);
        }
    }

    /* Check if incident_report process has finished */
    check_incident_report(eng);

    /* ── Auto-manage pose priority based on bus context ──────────────
       Pose/uniform recognition activates when doors closed + bus moving.
       Deactivates when doors open (counting/payment take over).
       Exception: during incident analysis, pose stays at its current
       priority (managed by scenario events, not auto). */
    if (!eng->incident_active) {
        drm_mqtt_publisher_t *pub_pose = (drm_mqtt_publisher_t *)eng->mqtt_pub;
        int moving_closed = (eng->current_motion == 1 && !eng->current_doors);
        int at_stop_open = (eng->current_doors && eng->current_motion == 0);

        if (moving_closed && !eng->pose_active) {
            eng->pose_active = 1;
            drm_set_prio(eng->drm_socket, "pose", ME);
            if (pub_pose) {
                drm_mqtt_publisher_set_sim_priority(pub_pose, "pose", ME);
                drm_mqtt_publish_log(pub_pose,
                    "pose - MEDIUM (uniform/fare check active)");
            }
        }
        if (at_stop_open && eng->pose_active) {
            eng->pose_active = 0;
            drm_set_prio(eng->drm_socket, "pose", ID);
            if (pub_pose)
                drm_mqtt_publisher_set_sim_priority(pub_pose, "pose", ID);
        }
    }

    /* Publish scenario progress every 1s (JS interpolates between updates) */
    if (elapsed_ms - eng->last_progress_ms >= 1000) {
        eng->last_progress_ms = elapsed_ms;
        drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)eng->mqtt_pub;
        if (pub) {
            drm_mqtt_publish_scenario(pub, eng->scenario_id,
                                       def->name, elapsed_sec,
                                       SCENARIO_DURATION_SEC, 1,
                                       eng->accident_triggered);
        }
    }
}

const char *scenario_engine_name(int scenario_id) {
    if (scenario_id >= 1 && scenario_id <= SCENARIO_MAX)
        return scenarios[scenario_id].name;
    return "";
}
