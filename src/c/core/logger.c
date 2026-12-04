#include "logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <time.h>
#include <sys/stat.h>
#include <string.h>
#include <pthread.h>

static log_level_t current_log_level = LOG_LEVEL_INFO;
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static int g_log_inited = 0;
static FILE *g_log_file = NULL;

static void log_shutdown(void)
{
    if (g_log_file) {
        fclose(g_log_file);
        g_log_file = NULL;
    }
}

static void log_init_once(void)
{
    if (!g_log_inited) {
        /* line-buffered so logs are not accumulated when using pipe/tee */
        setvbuf(stdout, NULL, _IOLBF, 0);
        /* Also open log file for persistent logging */
        g_log_file = fopen("logs/system.log", "a");
        if (g_log_file)
            setvbuf(g_log_file, NULL, _IOLBF, 0);
        atexit(log_shutdown);
        g_log_inited = 1;
    }
}

/*
 * Rotate logs/system.log when it exceeds 50 MB.
 * Renames system.log → system.log.1 (overwriting previous .1) and reopens
 * a fresh empty log file. Called from the daily maintenance routine.
 */
void log_rotate_if_needed(void)
{
    struct stat st;
    if (stat("logs/system.log", &st) != 0) return;
    if (st.st_size < 50 * 1024 * 1024) return;

    if (g_log_file) {
        fclose(g_log_file);
        g_log_file = NULL;
    }
    rename("logs/system.log", "logs/system.log.1");
    g_log_file = fopen("logs/system.log", "a");
    if (g_log_file)
        setvbuf(g_log_file, NULL, _IOLBF, 0);
}

void set_log_level(log_level_t level) {
    current_log_level = level;
}

// Helper function for formatting and printing log messages
static void vlog_message(log_level_t level, const char* format, va_list args)
{
    if (level < current_log_level) {
        return;
    }

    pthread_mutex_lock(&g_log_mutex);
    log_init_once();

    const char* level_str;
    switch (level) {
        case LOG_LEVEL_DEBUG: level_str = "DEBUG"; break;
        case LOG_LEVEL_INFO:  level_str = "INFO";  break;
        case LOG_LEVEL_WARN:  level_str = "WARN";  break;
        case LOG_LEVEL_ERROR: level_str = "ERROR"; break;
        default: level_str = "UNKNOWN"; break;
    }

    time_t now = time(NULL);

    /* thread-safe variant */
    struct tm tm_local;
    localtime_r(&now, &tm_local);

    char time_buf[20];
    strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", &tm_local);

    /* Print to stdout + log file */
    va_list args_copy;
    if (g_log_file)
        va_copy(args_copy, args);

    fprintf(stdout, "[%s] %s: ", time_buf, level_str);
    vfprintf(stdout, format, args);
    fputc('\n', stdout);

    if (g_log_file) {
        fprintf(g_log_file, "[%s] %s: ", time_buf, level_str);
        vfprintf(g_log_file, format, args_copy);
        va_end(args_copy);
        fputc('\n', g_log_file);
    }

    pthread_mutex_unlock(&g_log_mutex);
}

void log_message(log_level_t level, const char* format, ...) {
    va_list args;
    va_start(args, format);
    vlog_message(level, format, args);
    va_end(args);
}

void log_debug(const char* format, ...) {
    va_list args;
    va_start(args, format);
    vlog_message(LOG_LEVEL_DEBUG, format, args);
    va_end(args);
}

void log_info(const char* format, ...) {
    va_list args;
    va_start(args, format);
    vlog_message(LOG_LEVEL_INFO, format, args);
    va_end(args);
}

void log_warn(const char* format, ...) {
    va_list args;
    va_start(args, format);
    vlog_message(LOG_LEVEL_WARN, format, args);
    va_end(args);
}

void log_error(const char* format, ...) {
    va_list args;
    va_start(args, format);
    vlog_message(LOG_LEVEL_ERROR, format, args);
    va_end(args);
}