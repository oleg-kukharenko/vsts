/*
 * mqtt_export_handler.c — MQTT video export request handler
 *
 * Parses JSON requests, invokes video_export CLI, uploads via SCP,
 * publishes MQTT status/result messages.
 */

#include "mqtt_export_handler.h"
#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <spawn.h>
#include <time.h>
#include <errno.h>
#include <inttypes.h>
#include <time.h>
#include <signal.h>

extern char **environ;

/* ------------------------------------------------------------------ */
/*  Logging                                                            */
/* ------------------------------------------------------------------ */

static void log_info(const char *fmt, ...) {
    va_list ap;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    fprintf(stdout, "[%04d-%02d-%02d %02d:%02d:%02d] [INFO] ",
            tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
            tm.tm_hour, tm.tm_min, tm.tm_sec);
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    fprintf(stdout, "\n");
    fflush(stdout);
}

static void log_error(const char *fmt, ...) {
    va_list ap;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    fprintf(stderr, "[%04d-%02d-%02d %02d:%02d:%02d] [ERROR] ",
            tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
            tm.tm_hour, tm.tm_min, tm.tm_sec);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    fflush(stderr);
}

/* ------------------------------------------------------------------ */
/*  Configuration                                                      */
/* ------------------------------------------------------------------ */

static const char *env_or(const char *name, const char *def) {
    const char *v = getenv(name);
    return (v && v[0]) ? v : def;
}

void mqtt_export_config_load(mqtt_export_config_t *cfg) {
    memset(cfg, 0, sizeof(*cfg));

    snprintf(cfg->mqtt_host, sizeof(cfg->mqtt_host), "%s",
             env_or("MQTT_HOST", "localhost"));
    cfg->mqtt_port = atoi(env_or("MQTT_PORT", "1884"));

    /* Device ID: env or hostname */
    const char *dev = getenv("MQTT_DEVICE_ID");
    if (dev && dev[0]) {
        snprintf(cfg->device_id, sizeof(cfg->device_id), "%s", dev);
    } else {
        gethostname(cfg->device_id, sizeof(cfg->device_id));
        cfg->device_id[sizeof(cfg->device_id) - 1] = '\0';
    }

    const char *cid = getenv("MQTT_CLIENT_ID");
    if (cid && cid[0]) {
        snprintf(cfg->client_id, sizeof(cfg->client_id), "%s", cid);
    } else {
        snprintf(cfg->client_id, sizeof(cfg->client_id),
                 "tl_export_%s", cfg->device_id);
    }

    const char *ve_env = getenv("TL_VIDEO_EXPORT_BIN");
    if (ve_env && ve_env[0]) {
        snprintf(cfg->video_export_bin, sizeof(cfg->video_export_bin), "%s", ve_env);
    } else {
        /* Derive path from own executable directory */
        char self_path[240] = {0};  /* zero-init for NUL termination after readlink */
        ssize_t n = readlink("/proc/self/exe", self_path, sizeof(self_path) - 1);
        if (n > 0) {
            self_path[n] = '\0';
            char *slash = strrchr(self_path, '/');
            if (slash) {
                slash[1] = '\0';  /* keep trailing / */
                snprintf(cfg->video_export_bin, sizeof(cfg->video_export_bin),
                         "%svideo_export", self_path);
            } else {
                snprintf(cfg->video_export_bin, sizeof(cfg->video_export_bin),
                         "./video_export");
            }
        } else {
            snprintf(cfg->video_export_bin, sizeof(cfg->video_export_bin),
                     "./video_export");
        }
    }
    snprintf(cfg->tmp_dir, sizeof(cfg->tmp_dir), "%s",
             env_or("TL_EXPORT_TMP_DIR", "logs"));
    /* Resolve tmp_dir to absolute path — daemon resolves paths relative to
       its own CWD, which may differ from ours */
    if (cfg->tmp_dir[0] != '/') {
        char cwd[512];
        if (getcwd(cwd, sizeof(cwd))) {
            char abs[512];
            snprintf(abs, sizeof(abs), "%s/%s", cwd, cfg->tmp_dir);
            snprintf(cfg->tmp_dir, sizeof(cfg->tmp_dir), "%s", abs);
        }
    }
    snprintf(cfg->daemon_socket, sizeof(cfg->daemon_socket), "%s",
             env_or("TL_DAEMON_SOCKET", "/tmp/telemetry_daemon.sock"));
}

/* ------------------------------------------------------------------ */
/*  JSON parsing                                                       */
/* ------------------------------------------------------------------ */

/* Safe string copy from cJSON item */
static void json_str(const cJSON *root, const char *key,
                     char *dst, int dst_sz, const char *def) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    const char *val = (item && cJSON_IsString(item)) ? item->valuestring : def;
    snprintf(dst, dst_sz, "%s", val);
}

static int json_int(const cJSON *root, const char *key, int def) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    return (item && cJSON_IsNumber(item)) ? item->valueint : def;
}

static uint64_t json_uint64(const cJSON *root, const char *key) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!item || !cJSON_IsNumber(item)) return 0;
    return (uint64_t)item->valuedouble;
}

int parse_export_request(const char *json, int json_len,
                         export_request_t *req) {
    memset(req, 0, sizeof(*req));

    /* cJSON needs null-terminated string */
    char *buf = malloc(json_len + 1);
    if (!buf) return -1;
    memcpy(buf, json, json_len);
    buf[json_len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) {
        log_error("JSON parse failed");
        return -1;
    }

    json_str(root, "request_id", req->request_id, sizeof(req->request_id), "");
    req->camera_id = json_int(root, "camera_id", -1);
    req->start_ms  = json_uint64(root, "start_ms");
    req->end_ms    = json_uint64(root, "end_ms");
    json_str(root, "codec", req->codec, sizeof(req->codec), "h265");
    req->crf = json_int(root, "crf", 36);
    json_str(root, "output_prefix", req->output_prefix, sizeof(req->output_prefix), "cam");
    req->incident_time = (uint32_t)json_int(root, "incident_time", 0);

    /* Upload section.
     *
     * The destination is NOT taken from the request: anyone who can publish
     * to the export topic could otherwise make the recorder copy video to a
     * host of their choice with the recorder's SSH credentials. Host, user,
     * key and base directory come from this service's environment; the
     * request only says whether to upload and into which of two fixed
     * subdirectories:
     *
     *   EXPORT_UPLOAD_HOST  dashboard server; empty = keep exports locally
     *   EXPORT_UPLOAD_USER  SSH user (default: vsts)
     *   EXPORT_UPLOAD_KEY   SSH private key path (default: ssh's default)
     *   EXPORT_UPLOAD_DIR   base directory on the server
     *                       (default: /var/www/telemetry/exports/)
     */
    const cJSON *up = cJSON_GetObjectItemCaseSensitive(root, "upload");
    const char *up_host = getenv("EXPORT_UPLOAD_HOST");
    if (up && cJSON_IsObject(up) && up_host && up_host[0]) {
        char req_path[512];
        json_str(up, "path", req_path, sizeof(req_path), "");
        const char *subdir = strstr(req_path, "incident_video")
                                 ? "incident_video/" : "video_export/";
        const char *up_user = getenv("EXPORT_UPLOAD_USER");
        const char *up_key  = getenv("EXPORT_UPLOAD_KEY");
        const char *up_dir  = getenv("EXPORT_UPLOAD_DIR");
        if (!up_user || !up_user[0]) up_user = "vsts";
        if (!up_dir  || !up_dir[0])  up_dir  = "/var/www/telemetry/exports/";

        snprintf(req->upload.method, sizeof(req->upload.method), "scp");
        snprintf(req->upload.host, sizeof(req->upload.host), "%s", up_host);
        snprintf(req->upload.user, sizeof(req->upload.user), "%s", up_user);
        snprintf(req->upload.key,  sizeof(req->upload.key),  "%s", up_key ? up_key : "");
        snprintf(req->upload.path, sizeof(req->upload.path), "%s%s%s", up_dir,
                 (up_dir[strlen(up_dir) - 1] == '/') ? "" : "/", subdir);
    }

    cJSON_Delete(root);

    /* Validation */
    if (req->request_id[0] == '\0') {
        log_error("Missing request_id");
        return -1;
    }
    if (req->camera_id < 0 || req->camera_id > 19) {
        log_error("Invalid camera_id: %d", req->camera_id);
        return -1;
    }
    if (req->end_ms <= req->start_ms) {
        log_error("Invalid time range: start=%" PRIu64 " end=%" PRIu64,
                  req->start_ms, req->end_ms);
        return -1;
    }

    return 0;
}

/* ------------------------------------------------------------------ */
/*  MQTT publish helpers                                               */
/* ------------------------------------------------------------------ */

static void mqtt_publish_json(struct mosquitto *mosq,
                              const char *topic,
                              const char *json_str_val) {
    int rc = mosquitto_publish(mosq, NULL, topic,
                               (int)strlen(json_str_val),
                               json_str_val, 1, false);
    if (rc != MOSQ_ERR_SUCCESS) {
        log_error("MQTT publish to %s failed: %s",
                  topic, mosquitto_strerror(rc));
    }
}

void publish_status(struct mosquitto *mosq,
                    const mqtt_export_config_t *cfg,
                    const char *request_id,
                    const char *status,
                    int progress_pct) {
    char topic[256];
    snprintf(topic, sizeof(topic),
             "telemetry/%s/export/status", cfg->device_id);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "request_id", request_id);
    cJSON_AddStringToObject(root, "status", status);
    cJSON_AddNumberToObject(root, "progress_pct", progress_pct);

    char *out = cJSON_PrintUnformatted(root);
    if (out) {
        log_info("[STATUS] %s → %s", request_id, status);
        mqtt_publish_json(mosq, topic, out);
        free(out);
    }
    cJSON_Delete(root);
}

void publish_error(struct mosquitto *mosq,
                   const mqtt_export_config_t *cfg,
                   const char *request_id,
                   const char *fmt, ...) {
    char topic[256];
    snprintf(topic, sizeof(topic),
             "telemetry/%s/export/result", cfg->device_id);

    char errmsg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(errmsg, sizeof(errmsg), fmt, ap);
    va_end(ap);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "request_id", request_id);
    cJSON_AddStringToObject(root, "status", "error");
    cJSON_AddStringToObject(root, "error", errmsg);

    char *out = cJSON_PrintUnformatted(root);
    if (out) {
        log_error("[RESULT] %s → error: %s", request_id, errmsg);
        mqtt_publish_json(mosq, topic, out);
        free(out);
    }
    cJSON_Delete(root);
}

void publish_result(struct mosquitto *mosq,
                    const mqtt_export_config_t *cfg,
                    const char *request_id,
                    const char *file_name,
                    int64_t file_size,
                    double duration_sec,
                    double export_time_sec,
                    const char *remote_path) {
    char topic[256];
    snprintf(topic, sizeof(topic),
             "telemetry/%s/export/result", cfg->device_id);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "request_id", request_id);
    cJSON_AddStringToObject(root, "status", "completed");
    cJSON_AddStringToObject(root, "file_name", file_name);
    cJSON_AddNumberToObject(root, "file_size_bytes", (double)file_size);
    cJSON_AddNumberToObject(root, "duration_sec", duration_sec);
    cJSON_AddNumberToObject(root, "export_time_sec", export_time_sec);

    char *out = cJSON_PrintUnformatted(root);
    if (out) {
        log_info("[RESULT] %s → completed, %s (%" PRId64 " bytes)",
                 request_id, file_name, file_size);
        mqtt_publish_json(mosq, topic, out);
        free(out);
    }
    cJSON_Delete(root);
}

/* ------------------------------------------------------------------ */
/*  SCP upload                                                         */
/* ------------------------------------------------------------------ */

int upload_file_scp(const char *local_path,
                    const upload_config_t *up) {
    if (up->host[0] == '\0') {
        log_error("SCP upload: no host specified");
        return -1;
    }

    char dest[1024];
    snprintf(dest, sizeof(dest), "%s@%s:%s", up->user, up->host, up->path);

    /* Build argv without shell — no command injection possible */
    const char *argv[16];
    int argc = 0;
    argv[argc++] = "scp";
    if (up->key[0]) {
        argv[argc++] = "-i";
        argv[argc++] = up->key;
    }
    argv[argc++] = "-o";
    argv[argc++] = "BatchMode=yes";           /* fail immediately if auth requires password */
    argv[argc++] = "-o";
    argv[argc++] = "StrictHostKeyChecking=accept-new";
    argv[argc++] = "-o";
    argv[argc++] = "ConnectTimeout=30";
    argv[argc++] = local_path;
    argv[argc++] = dest;
    argv[argc]   = NULL;

    log_info("[SCP] %s → %s", local_path, dest);

    pid_t pid;
    int rc = posix_spawnp(&pid, "scp", NULL, NULL,
                          (char *const *)argv, environ);
    if (rc != 0) {
        log_error("SCP: posix_spawnp failed: %s", strerror(rc));
        return -1;
    }

    /* Wait with timeout (120s) — prevents infinite hang on stalled transfers */
    const int timeout_sec = 120;
    time_t deadline = time(NULL) + timeout_sec;
    int status;
    pid_t result;

    while ((result = waitpid(pid, &status, WNOHANG)) == 0) {
        if (time(NULL) >= deadline) {
            log_error("SCP: timeout after %ds — killing pid %d", timeout_sec, (int)pid);
            kill(pid, SIGTERM);
            usleep(500000);
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            return -1;
        }
        usleep(200000); /* 200ms poll */
    }

    if (result == -1) {
        log_error("SCP: waitpid failed: %s", strerror(errno));
        return -1;
    }
    if (WIFEXITED(status)) {
        int exit_code = WEXITSTATUS(status);
        if (exit_code != 0) {
            log_error("SCP: exit code %d", exit_code);
            return -1;
        }
        return 0;
    }

    log_error("SCP: abnormal termination");
    return -1;
}

/* ------------------------------------------------------------------ */
/*  Main export handler                                                */
/* ------------------------------------------------------------------ */

int handle_export_request(struct mosquitto *mosq,
                          const mqtt_export_config_t *cfg,
                          const export_request_t *req) {
    log_info("=== Export request: id=%s cam=%d range=[%" PRIu64 "..%" PRIu64
             "] codec=%s crf=%d ===",
             req->request_id, req->camera_id,
             req->start_ms, req->end_ms,
             req->codec, req->crf);

    /* 1. Publish "accepted" */
    publish_status(mosq, cfg, req->request_id, "accepted", 0);

    /* 2. Ensure tmp directory exists */
    mkdir(cfg->tmp_dir, 0755);

    /* 3. Build output file path with incident timestamp */
    char out_path[512];
    {
        time_t ts = req->incident_time > 0 ? (time_t)req->incident_time : time(NULL);
        struct tm tm_buf;
        localtime_r(&ts, &tm_buf);
        char ts_str[32];
        strftime(ts_str, sizeof(ts_str), "%d%m%Y_%H%M%S", &tm_buf);
        snprintf(out_path, sizeof(out_path),
                 "%s/%s%d_%s.mkv",
                 cfg->tmp_dir, req->output_prefix, req->camera_id + 1,
                 ts_str);
    }

    /* 3b. Check if this exact export already exists (same cam + time range) */
    {
        struct stat existing;
        if (stat(out_path, &existing) == 0 && existing.st_size > 0) {
            double duration_sec = (req->end_ms - req->start_ms) / 1000.0;
            const char *basename = strrchr(out_path, '/');
            basename = basename ? basename + 1 : out_path;
            log_info("[EXPORT] File already exists: %s (%" PRId64 " bytes) — skipping re-export",
                     basename, (int64_t)existing.st_size);
            publish_result(mosq, cfg, req->request_id,
                           basename, (int64_t)existing.st_size,
                           duration_sec, 0.0, out_path);
            return 0;
        }
    }

    /* 4. Publish "exporting" */
    publish_status(mosq, cfg, req->request_id, "exporting", 10);

    /* 5. Build and run video_export command */
    char log_path[512];
    snprintf(log_path, sizeof(log_path),
             "%s/export_cam%d_%" PRIu64 ".log",
             cfg->tmp_dir, req->camera_id + 1, req->start_ms);

    /* Calculate timeout: 10x the requested duration, min 120s, max 1800s */
    double req_dur_sec = (req->end_ms - req->start_ms) / 1000.0;
    int timeout_sec = (int)(req_dur_sec * 10);
    if (timeout_sec < 120) timeout_sec = 120;
    if (timeout_sec > 1800) timeout_sec = 1800;

    char start_ms_str[32], end_ms_str[32], cam_str[16], crf_str[16];
    char timeout_str[16];
    snprintf(start_ms_str, sizeof(start_ms_str), "%" PRIu64, req->start_ms);
    snprintf(end_ms_str,   sizeof(end_ms_str),   "%" PRIu64, req->end_ms);
    snprintf(cam_str,      sizeof(cam_str),       "%d",       req->camera_id);
    snprintf(crf_str,      sizeof(crf_str),       "%d",       req->crf);
    snprintf(timeout_str,  sizeof(timeout_str),   "%d",       timeout_sec);

    /* Build argv without shell — no command injection possible
       Include --output-fps 15 and --chunk-ms 5000 (same as video_export_gui) */
    const char *argv[] = {
        "timeout", timeout_str,
        cfg->video_export_bin, "tl-mjpeg",
        "--start-ms",    start_ms_str,
        "--end-ms",      end_ms_str,
        "--cam",         cam_str,
        "--codec",       req->codec,
        "--crf",         crf_str,
        "--output-fps",  "15",
        "--chunk-ms",    "5000",
        "--sock",        cfg->daemon_socket,
        "--out",         out_path,
        NULL
    };

    log_info("[EXPORT] timeout %s %s tl-mjpeg --start-ms %s --end-ms %s "
             "--cam %s --codec %s --crf %s --output-fps 15 --chunk-ms 5000 "
             "--sock %s --out %s",
             timeout_str, cfg->video_export_bin, start_ms_str, end_ms_str,
             cam_str, req->codec, crf_str, cfg->daemon_socket, out_path);
    log_info("[EXPORT] log -> %s", log_path);

    struct timespec t0, t1, t_total_start;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    t_total_start = t0;

    /* Redirect stdout+stderr to log file via posix_spawn file actions */
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    int log_fd = open(log_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (log_fd < 0) {
        log_error("Cannot open log file %s: %s", log_path, strerror(errno));
        posix_spawn_file_actions_destroy(&fa);
        publish_error(mosq, cfg, req->request_id, "cannot open log file");
        return -1;
    }
    close(log_fd);  /* just created; spawn will reopen via dup2 */
    posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, log_path,
                                     O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_adddup2(&fa, STDOUT_FILENO, STDERR_FILENO);

    /* Set TL_H265_FAST=1 in child environment */
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);

    /* Copy current environ + add TL_H265_FAST=1 */
    int env_count = 0;
    for (char **e = environ; *e; e++) env_count++;
    char **child_env = malloc((env_count + 2) * sizeof(char *));
    if (!child_env) {
        posix_spawn_file_actions_destroy(&fa);
        posix_spawnattr_destroy(&attr);
        publish_error(mosq, cfg, req->request_id, "out of memory");
        return -1;
    }
    int j = 0;
    for (int i = 0; i < env_count; i++) {
        if (strncmp(environ[i], "TL_H265_FAST=", 13) != 0)
            child_env[j++] = environ[i];
    }
    child_env[j++] = "TL_H265_FAST=1";
    child_env[j]   = NULL;

    pid_t pid;
    int rc = posix_spawnp(&pid, "timeout", &fa, &attr,
                          (char *const *)argv, child_env);
    free(child_env);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&attr);

    if (rc != 0) {
        log_error("video_export posix_spawnp failed: %s", strerror(rc));
        publish_error(mosq, cfg, req->request_id,
                      "video_export spawn failed: %s", strerror(rc));
        unlink(out_path);
        return -1;
    }

    int status;
    waitpid(pid, &status, 0);

    clock_gettime(CLOCK_MONOTONIC, &t1);
    double elapsed = (t1.tv_sec - t0.tv_sec)
                   + (t1.tv_nsec - t0.tv_nsec) / 1e9;

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        const char *reason = (exit_code == 124) ? "timeout" : "failed";
        log_error("video_export %s: exit_code=%d (%.1fs, timeout=%ds) — see %s",
                  reason, exit_code, elapsed, timeout_sec, log_path);
        publish_error(mosq, cfg, req->request_id,
                      "video_export %s (exit=%d, %.0fs)", reason, exit_code, elapsed);
        unlink(out_path);
        return -1;
    }

    log_info("[EXPORT] completed in %.1fs — log: %s", elapsed, log_path);

    /* 6. Check output file */
    struct stat st;
    if (stat(out_path, &st) != 0) {
        log_error("Output file not found: %s", out_path);
        publish_error(mosq, cfg, req->request_id,
                      "output file not found after export");
        return -1;
    }

    double duration_sec = (req->end_ms - req->start_ms) / 1000.0;

    log_info("[FILE] %s size=%" PRId64 " bytes (%.1f MB), duration=%.1fs",
             out_path, (int64_t)st.st_size,
             st.st_size / (1024.0 * 1024.0), duration_sec);

    /* 7. Upload via SCP (if host specified) */
    if (req->upload.host[0] != '\0') {
        publish_status(mosq, cfg, req->request_id, "uploading", 60);

        clock_gettime(CLOCK_MONOTONIC, &t0);
        rc = upload_file_scp(out_path, &req->upload);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        elapsed = (t1.tv_sec - t0.tv_sec)
                + (t1.tv_nsec - t0.tv_nsec) / 1e9;

        if (rc != 0) {
            log_error("SCP upload failed (%.1fs)", elapsed);
            publish_error(mosq, cfg, req->request_id,
                          "SCP upload failed");
            unlink(out_path);
            return -1;
        }

        log_info("[SCP] upload completed in %.1fs (%.1f MB/s)",
                 elapsed,
                 elapsed > 0 ? st.st_size / (1024.0 * 1024.0 * elapsed) : 0);

        /* Build remote file path */
        char remote_path[1024];
        const char *basename = strrchr(out_path, '/');
        basename = basename ? basename + 1 : out_path;
        snprintf(remote_path, sizeof(remote_path),
                 "%s%s", req->upload.path, basename);

        /* 8. Keep local copy in exports/ */
        {
            const char *subdir = (strncmp(req->output_prefix, "incident", 8) == 0)
                                 ? "exports/incident_video" : "exports/video_export";
            char local_dir[512], local_copy[1024];
            snprintf(local_dir, sizeof(local_dir), "%s", subdir);
            mkdir(local_dir, 0755);
            snprintf(local_copy, sizeof(local_copy), "%s/%s", local_dir, basename);
            if (link(out_path, local_copy) != 0) {
                /* hard link failed (cross-device?), try copy */
                FILE *fin = fopen(out_path, "rb");
                FILE *fout = fin ? fopen(local_copy, "wb") : NULL;
                if (fin && fout) {
                    char cpbuf[65536];
                    size_t n;
                    while ((n = fread(cpbuf, 1, sizeof(cpbuf), fin)) > 0)
                        fwrite(cpbuf, 1, n, fout);
                }
                if (fout) fclose(fout);
                if (fin) fclose(fin);
            }
            log_info("[LOCAL] saved copy: %s", local_copy);
        }

        /* 9. Publish result */
        double total_elapsed = (t1.tv_sec - t_total_start.tv_sec)
                             + (t1.tv_nsec - t_total_start.tv_nsec) / 1e9;
        publish_result(mosq, cfg, req->request_id,
                       basename, (int64_t)st.st_size,
                       duration_sec, total_elapsed, remote_path);

        /* 10. Remove temp file */
        unlink(out_path);
    } else {
        /* No upload. With EXPORT_LOCAL_DIR (dashboard server on the same
         * machine), move the file into the dashboard's exports directory so
         * it shows up in the export list; otherwise leave it where it is. */
        const char *local_dir = getenv("EXPORT_LOCAL_DIR");
        if (local_dir && local_dir[0]) {
            const char *sub = (strncmp(req->output_prefix, "incident", 8) == 0)
                                  ? "incident_video" : "video_export";
            const char *bn = strrchr(out_path, '/');
            bn = bn ? bn + 1 : out_path;
            char dst_dir[1024], dst[1280];
            snprintf(dst_dir, sizeof(dst_dir), "%s/%s", local_dir, sub);
            mkdir(dst_dir, 0755);
            snprintf(dst, sizeof(dst), "%s/%s", dst_dir, bn);
            if (rename(out_path, dst) == 0) {
                snprintf(out_path, sizeof(out_path), "%s", dst);
            } else {
                log_error("EXPORT_LOCAL_DIR: cannot move %s to %s: %s",
                         out_path, dst, strerror(errno));
            }
        }

        const char *basename = strrchr(out_path, '/');
        basename = basename ? basename + 1 : out_path;

        double total_elapsed = (t1.tv_sec - t_total_start.tv_sec)
                             + (t1.tv_nsec - t_total_start.tv_nsec) / 1e9;
        publish_result(mosq, cfg, req->request_id,
                       basename, (int64_t)st.st_size,
                       duration_sec, total_elapsed, out_path);

        log_info("[RESULT] No upload configured, file kept at %s", out_path);
    }

    return 0;
}
