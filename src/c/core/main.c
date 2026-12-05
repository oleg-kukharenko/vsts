#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <sched.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <fcntl.h>
#include "errno.h"

#include "raw_storage.h"
#include "logger.h"
#include "camera_state.h"
#include "storage_manager.h"
#include "data_synchronizer.h"
#include "system_monitor.h"
#include "command_server.h"
#include "network_utils.h"
#include "power_recovery.h"
#include "common.h"
#include "errors.h"
#include "system_log.h"
#include "superblock.h"
#include "rtp_receiver.h"
#include "camera_capture.h"
#include "process_incoming_data.h"
#include "time_management.h"


// Daemon global variables
static volatile sig_atomic_t daemon_running = 1;
static volatile int maintenance_mode = 0;
static pthread_t command_server_thread;
static system_status_t system_status;

// Multi-threaded sync: 4 threads for video (5 cameras each) + 1 for telemetry
#define NUM_VIDEO_SYNC_THREADS 2   // Reduced from 4 to lower contention on storage_mutex
#define CAMERAS_PER_THREAD     10  // MAX_CAMERAS / NUM_VIDEO_SYNC_THREADS
static pthread_t g_video_sync_threads[NUM_VIDEO_SYNC_THREADS];
static pthread_t g_telemetry_sync_thread;
static int g_sync_threads_running = 0;
static int g_instance_lock_fd = -1;

// Parameters for video sync threads
typedef struct {
    int cam_start;
    int cam_end;
    int thread_id;
} video_sync_params_t;
static video_sync_params_t g_video_sync_params[NUM_VIDEO_SYNC_THREADS];

pthread_t g_main_thread;

/* signal-safe flags (only set in handler) */
static volatile sig_atomic_t g_stop_requested = 0;
static volatile sig_atomic_t g_last_stop_sig = 0;
static volatile sig_atomic_t g_maintenance_req = 0; /* 1=on, -1=off */
static volatile sig_atomic_t g_reload_req = 0;


// ---------------------------------------------------------------------------
// Signal handler
// ---------------------------------------------------------------------------
void signal_handler(int sig)
{
    // write() is async-signal-safe, use it for debug output
    const char *msg = NULL;
    switch (sig)
    {
        case SIGINT:
            msg = "\n[SIGNAL] SIGINT received, stopping...\n";
            break;
        case SIGTERM:
            msg = "\n[SIGNAL] SIGTERM received, stopping...\n";
            break;
        default:
            break;
    }
    if (msg) {
        ssize_t ret = write(STDERR_FILENO, msg, strlen(msg));
        (void)ret; // No point handling write() error inside signal handler
    }

    switch (sig)
    {
        case SIGINT:
        case SIGTERM:
            g_last_stop_sig = (sig_atomic_t)sig;
            g_stop_requested = 1;
            daemon_running = 0;
            break;

        case SIGUSR1:
            g_maintenance_req = 1;
            break;

        case SIGUSR2:
            g_maintenance_req = -1;
            break;

        case SIGHUP:
            g_reload_req = 1;
            break;

        default:
            break;
    }
}

static void process_pending_signal_actions(void)
{
    /* maintenance mode toggles */
    if (g_maintenance_req != 0)
    {
        if (g_maintenance_req > 0)
        {
            maintenance_mode = 1;
            log_info("Received maintenance mode signal");
            system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_INFO,
                                 "Maintenance mode activated via signal");
        }
        else
        {
            maintenance_mode = 0;
            log_info("Received production mode signal");
            system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_INFO,
                                 "Production mode activated via signal");
        }
        g_maintenance_req = 0;
    }

    /* reload */
    if (g_reload_req)
    {
        g_reload_req = 0;
        log_info("Received reload signal");
        /* config reload logic goes here if needed */
    }

    /* stop: log once */
    if (g_stop_requested)
    {
        static int s_logged = 0;
        if (!s_logged)
        {
            s_logged = 1;
            log_info("Received shutdown signal %d", (int)g_last_stop_sig);
        }
    }
}

static void install_signal_handlers(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = signal_handler;

    /* IMPORTANT: SA_RESTART is NOT set so blocking syscalls are interrupted more easily */
    sigemptyset(&sa.sa_mask);

    (void)sigaction(SIGINT,  &sa, NULL);
    (void)sigaction(SIGTERM, &sa, NULL);
    (void)sigaction(SIGUSR1, &sa, NULL);
    (void)sigaction(SIGUSR2, &sa, NULL);
    (void)sigaction(SIGHUP,  &sa, NULL);
}

// ---------------------------------------------------------------------------
// Last daily maintenance timestamp in superblock
// ---------------------------------------------------------------------------

static uint64_t get_last_maintenance_from_superblock(void)
{
    return superblock_get_last_maintenance_ms();
}

static void set_last_maintenance_in_superblock(uint64_t ts_ms)
{
    int rc = superblock_set_last_maintenance_ms(ts_ms);
    if (rc != SUCCESS) {
        log_error("Failed to persist last maintenance timestamp (%lu ms) to superblock: %d",
                  (unsigned long)ts_ms, rc);
    }
}

// ---------------------------------------------------------------------------
// Startup check: camera and telemetry availability
// ---------------------------------------------------------------------------

static void log_startup_device_status(void)
{
    // Explicitly check all cameras via camera_state (RTSP URLs from common.h)
    int active_cameras = camera_state_check_all_availability();
    if (active_cameras < 0) {
        log_error("Initial camera availability check failed: %d", active_cameras);
    } else {
        log_info("Initial camera availability: %d active cameras", active_cameras);
    }

    // Overall device availability check (cameras + telemetry)
    device_availability_t availability = network_get_device_availability();

    log_info("Startup device availability - Cameras: %d, Audio: %s, GPS: %s, CAN: %s, Sensors: %s",
             availability.active_cameras,
             availability.audio_available   ? "YES" : "NO",
             availability.gps_available     ? "YES" : "NO",
             availability.can_available     ? "YES" : "NO",
             availability.sensors_available ? "YES" : "NO");

    // Store active camera count in system status
    system_status.active_cameras = availability.active_cameras;
}

// ---------------------------------------------------------------------------
// Daemon subsystem initialization
// ---------------------------------------------------------------------------
int initialize_daemon_subsystems(void) {
    log_info("Initializing telemetry daemon subsystems");

    // 1. Power failure recovery
    if (power_recovery_init() != ERROR_SUCCESS) {
        log_error("Failed to initialize power recovery system");
        return ERROR_STORAGE_INIT;
    }

    // 2. System log
    if (system_log_init() != ERROR_SUCCESS) {
        log_error("Failed to initialize system log");
        power_recovery_cleanup();
        return ERROR_STORAGE_INIT;
    }

    system_log_add_entry(EVENT_TYPE_SYSTEM, 0, SEVERITY_INFO, "Daemon initialization started");

    // 3. Camera states
    if (camera_state_init() != ERROR_SUCCESS) {
        log_error("Failed to initialize camera states");
        system_log_cleanup();
        power_recovery_cleanup();
        return ERROR_STORAGE_INIT;
    }

    // 3.1. Startup check of all RTSP servers and telemetry channels
    log_startup_device_status();

    // 4. Camera capture module
    if (camera_capture_init() != ERROR_SUCCESS) {
        log_error("Failed to initialize camera capture module");
        camera_state_cleanup();
        system_log_cleanup();
        power_recovery_cleanup();
        return ERROR_STORAGE_INIT;
    }

    // 5. Data synchronizer (telemetry/video buffering)
    if (data_synchronizer_init() != ERROR_SUCCESS) {
        log_error("Failed to initialize data synchronizer");
        camera_capture_cleanup();
        camera_state_cleanup();
        system_log_cleanup();
        power_recovery_cleanup();
        return ERROR_STORAGE_INIT;
    }

    // 6. Storage
    if (storage_manager_init(STORAGE_DEVICE_PATH) != ERROR_SUCCESS) {
        log_error("Failed to initialize storage manager");
        data_synchronizer_cleanup();
        camera_capture_cleanup();
        camera_state_cleanup();
        system_log_cleanup();
        power_recovery_cleanup();
        return ERROR_STORAGE_INIT;
    }
    // TL quick-check only after unsafe shutdown
    power_recovery_status_t st;
    memset(&st, 0, sizeof(st));
    if (power_recovery_get_status(&st) == SUCCESS && st.recovery_attempts > 0) {
        (void)raw_storage_timeline_quick_check();
    }

    // 7. System monitor
    if (system_monitor_init() != ERROR_SUCCESS) {
        log_error("Failed to initialize system monitor");
        storage_manager_cleanup();
        data_synchronizer_cleanup();
        camera_capture_cleanup();
        camera_state_cleanup();
        system_log_cleanup();
        power_recovery_cleanup();
        return ERROR_STORAGE_INIT;
    }

    // 8. Command server (may fail to start due to socket permissions)
    if (command_server_start() != ERROR_SUCCESS) {
        log_error("Failed to start command server");
        // non-fatal, just log it
    }

    system_log_add_entry(EVENT_TYPE_SYSTEM, 0, SEVERITY_INFO,
                         "All subsystems initialized successfully");
    log_info("All daemon subsystems initialized successfully");
    return ERROR_SUCCESS;
}

// ---------------------------------------------------------------------------
// Subsystem cleanup
// ---------------------------------------------------------------------------
void cleanup_daemon_subsystems(void) {
    log_info("Cleaning up daemon subsystems");
    system_log_add_entry(EVENT_TYPE_SYSTEM, 0, SEVERITY_INFO, "Daemon cleanup started");

    system_monitor_cleanup();
    storage_manager_cleanup();
    data_synchronizer_cleanup();
    camera_capture_cleanup();
    camera_state_cleanup();
    system_log_cleanup();

    log_info("Daemon cleanup completed");
}


// ---------------------------------------------------------------------------
// Main telemetry data processing loop
// ---------------------------------------------------------------------------
void* data_processing_loop(void* arg) {
    (void)arg;
    log_info("Starting data processing loop");

    while (daemon_running && !g_stop_requested) {

        process_pending_signal_actions();
        time_t current_time = time(NULL);

        if (!maintenance_mode) {
            // Periodic camera availability check (uses RTSP ping)
            camera_state_periodic_check();

            // Update overall device availability (logic in network_utils.c)
            process_network_data();

            // Read new telemetry data
            int rc = process_incoming_data();
            if (rc != SUCCESS &&
                rc != ERROR_NOT_AVAILABLE &&
                rc != ERROR_FILE_NOT_FOUND)
            {
                log_warn("process_incoming_data() failed with code %d", rc);
            }
        }

        // System temperature check
        if (system_monitor_is_temperature_critical()) {
            log_error("Critical temperature detected");
            system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_CRITICAL,
                                 "Critical temperature detected");
        }

        /* Superblock sync and timeline heartbeat run in storage_sync_loop:
         * they take the storage lock, which the writer threads hold while
         * a slow device completes a write. Here they stalled reading the
         * sensors and GPS for seconds at a time. */

        usleep(MAIN_LOOP_SLEEP_US); // CPU optimization
    }

    process_pending_signal_actions();
    return NULL;
}

// ---------------------------------------------------------------------------
// Storage sync loop: superblock sync and timeline heartbeat. Separate from
// data_processing_loop so that waiting for the storage lock never delays
// reading the sources.
// ---------------------------------------------------------------------------
static void* storage_sync_loop(void* arg) {
    (void)arg;
    uint64_t last_hb_tick_ms = 0;

    while (daemon_running && !g_stop_requested) {
        int sync_rc = raw_storage_periodic_sync();
        if (sync_rc != SUCCESS && sync_rc != ERROR_STORAGE_NOT_READY) {
            log_error("raw_storage_periodic_sync() failed: %d", sync_rc);
        }

        uint64_t now_ms = get_system_timestamp_ms();
        if (now_ms - last_hb_tick_ms >= TIMELINE_HEARTBEAT_CHECK_INTERVAL_MS) {
            last_hb_tick_ms = now_ms;
            raw_storage_timeline_heartbeat_tick(now_ms);
        }

        raw_storage_health_check_refresh();

        usleep(MAIN_LOOP_SLEEP_US);
    }
    return NULL;
}



// ---------------------------------------------------------------------------
// Daily maintenance
// ---------------------------------------------------------------------------

void perform_daily_maintenance(void) {
    log_info("Starting daily maintenance routine");
    maintenance_mode = 1;

    system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_INFO,
                         "Daily maintenance started");

    // Data integrity check
    if (raw_storage_verify_data_integrity() != SUCCESS) {
        log_error("Data integrity check failed");
        system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_ERROR,
                             "Data integrity check failed");
    }

    // Clear old system log entries
    system_log_clear_old_entries(1000); // keep last 1000 entries

    // Free space check
    uint64_t free_sectors = 0, used_sectors = 0;
    if (raw_storage_get_free_space(&free_sectors, &used_sectors) == SUCCESS) {
        log_info("Storage usage: %lu free sectors, %lu used sectors",
                 (unsigned long)free_sectors,
                 (unsigned long)used_sectors);
    }

    log_rotate_if_needed();

    // Save last maintenance date to superblock
    uint64_t now_ms = (uint64_t)time(NULL) * 1000ULL;
    set_last_maintenance_in_superblock(now_ms);

    maintenance_mode = 0;
    log_info("Daily maintenance completed");
    system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_INFO,
                         "Daily maintenance completed");
}

// Run maintenance right after power-on
static void* maintenance_worker_thread(void* arg)
{
    (void)arg;
    log_warn("Startup maintenance: HEAVY checks started (background)");

    // IMPORTANT: perform_daily_maintenance may run long scans internally.
    // Kept as-is, but now it does not block daemon startup.
    perform_daily_maintenance();

    log_warn("Startup maintenance: HEAVY checks finished (background)");
    return NULL;
}

static void perform_startup_maintenance_light(void)
{
    log_warn("Startup maintenance: LIGHT started");
    maintenance_mode = 1;

    system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_INFO,
                         "Startup maintenance (LIGHT) started");

    /* No HEAVY scans at startup! Only quick checks. */
    (void)raw_storage_timeline_quick_check();

    /* Minor housekeeping */
    system_log_clear_old_entries(1000);

    uint64_t free_sectors = 0, used_sectors = 0;
    if (raw_storage_get_free_space(&free_sectors, &used_sectors) == SUCCESS) {
        log_info("Storage usage: %lu free sectors, %lu used sectors",
     
            (unsigned long)free_sectors,
                 (unsigned long)used_sectors);
    }
    maintenance_mode = 0;

    log_warn("Startup maintenance: LIGHT finished");
    system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_INFO,
                         "Startup maintenance (LIGHT) finished");
}

static void* startup_maintenance_thread(void* arg)
{
    (void)arg;

    log_warn("Startup maintenance: thread started");

    /* CRITICAL:
       detached thread MUST be able to self-terminate on shutdown */
    while (!g_stop_requested && daemon_running)
    {
        /* Run LIGHT maintenance and exit immediately */
        perform_startup_maintenance_light();
        break;
    }

    log_warn("Startup maintenance: thread exiting");
    return NULL;
}

static void run_startup_maintenance(void)
{
    /* If shutdown is already in progress, do NOT start anything */
    if (g_stop_requested || !daemon_running) {
        log_warn("Startup maintenance: skipped (shutdown in progress)");
        return;
    }

    power_recovery_status_t st;
    memset(&st, 0, sizeof(st));

    int rc = power_recovery_get_status(&st);
    if (rc != SUCCESS) {
        log_warn("Startup maintenance: cannot query power recovery status (rc=%d) -> skip", rc);
        return;
    }

    if (st.recovery_attempts <= 0) {
        log_info("Startup maintenance: skipped (no unsafe shutdown detected)");
        return;
    }

    log_warn("Startup maintenance: unsafe shutdown detected (recovery_attempts=%d) -> scheduling",
             st.recovery_attempts);

    pthread_t th;
    int trc = pthread_create(&th, NULL, startup_maintenance_thread, NULL);
    if (trc != 0) {
        log_error("Startup maintenance: pthread_create failed: %s", strerror(trc));
        return;
    }

    /* detached — but the thread now self-terminates on shutdown */
    pthread_detach(th);
}


//  Multi-threaded video sync
static void* video_sync_thread_func(void *arg)
{
    video_sync_params_t *params = (video_sync_params_t *)arg;
    int cam_start = params->cam_start;
    int cam_end = params->cam_end;
    int thread_id = params->thread_id;

    log_info("Video sync thread #%d started (cameras %d-%d)",
             thread_id, cam_start + 1, cam_end);

    while (daemon_running && !g_stop_requested)
    {
        int rc = data_synchronizer_process_video_range(cam_start, cam_end);
        if (rc == ERROR_STORAGE_NOT_READY)
        {
            usleep(10000);  // 10ms - Storage not ready, wait
        }
        else if (rc > 0)
        {
            /* Data processed (rc = chunk count) - continue immediately without pause.
             * Removed sched_yield() as it caused extra context switches
             * and slowed writes (drops ~50%). RTP receiver runs in separate threads
             * with blocking recv(), so it does not compete with sync threads.
             */
        }
        else
        {
            /* rc == 0: buffers empty - short pause to avoid CPU spinning */
            usleep(500);  // 0.5ms - wake up quickly when data arrives
        }
    }

    log_info("Video sync thread #%d exiting (stop_requested=%d)", thread_id, (int)g_stop_requested);
    return NULL;
}

//  Telemetry sync (audio/gps/sensors/can)
static void* telemetry_sync_thread_func(void *arg)
{
    (void)arg;

    log_info("Telemetry sync thread started");

    while (daemon_running && !g_stop_requested)
    {
        int rc = data_synchronizer_process_telemetry();
        if (rc == ERROR_STORAGE_NOT_READY)
        {
            usleep(10000);
        }
        else
        {
            usleep(5000);  // 5ms
        }
    }

    log_info("Telemetry sync thread exiting (stop_requested=%d)", (int)g_stop_requested);
    return NULL;
}


// Prevent running a second daemon instance (lockfile)
static int acquire_single_instance_lock(void)
{
    const char* lock_path = "/tmp/telemetry_poc.lock";

    /* IMPORTANT: CLOEXEC so child processes (sh/gst-launch) do NOT inherit lock FD */
#ifdef O_CLOEXEC
    int fd = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC, 0644);
#else
    int fd = open(lock_path, O_CREAT | O_RDWR, 0644);
#endif
    if (fd < 0) {
        log_warn("Cannot open lock file %s (errno=%d)", lock_path, errno);
        return -1; // non-fatal
    }

#ifndef O_CLOEXEC
    /* If O_CLOEXEC is unavailable, set FD_CLOEXEC via fcntl */
    int flags = fcntl(fd, F_GETFD);
    if (flags >= 0) {
        (void)fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    }
#endif

    if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
        if (errno == EWOULDBLOCK) {
            log_error("Another telemetry_poc instance is already running (lock=%s)", lock_path);
        } else {
            log_error("Cannot lock %s (errno=%d)", lock_path, errno);
        }
        close(fd);
        return -2; // fatal: another instance running
    }

    /* Keep fd open for the entire process lifetime — lock stays active */
    g_instance_lock_fd = fd;
    return 0;
}


static void on_process_exit(void)
{
    power_recovery_cleanup();

    if (g_instance_lock_fd >= 0) {
        close(g_instance_lock_fd);
        g_instance_lock_fd = -1;
    }
}



// ---------------------------------------------------------------------------
// main()
// ---------------------------------------------------------------------------

int main(int argc, char* argv[]) {
    int run_as_daemon = 1;
    int verbose = 0;
    // g_main_thread is set AFTER fork() (see below)

    // Load configuration from YAML (first thing — before any constants are used)
    {
        const char* cfg_path = getenv("TL_CONFIG");
        if (!cfg_path || !cfg_path[0]) cfg_path = "config/system.yaml";
        if (tl_config_load(cfg_path) != 0) {
            fprintf(stderr, "WARNING: config load returned error, using defaults\n");
        }
    }

    // Command-line argument parsing
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            verbose = 1;
        } else if (strcmp(argv[i], "--foreground") == 0) {
            run_as_daemon = 0;
        } else if (strcmp(argv[i], "--maintenance") == 0) {
            perform_daily_maintenance();
            return 0;
        } else if (strcmp(argv[i], "--check") == 0) {
            printf("System check mode\n");
            // extended diagnostics can be added here
            return 0;
        }
    }

    // TELEMETRY_FOREGROUND=1 env var forces foreground mode
    const char *fg_env = getenv("TELEMETRY_FOREGROUND");
    if (fg_env && fg_env[0] != '\0' && strcmp(fg_env, "0") != 0) {
        run_as_daemon = 0;
    }

    // IMPORTANT: Signal handlers are installed BEFORE fork() so the parent can react properly.
    // After fork() the child process inherits the handlers.
    install_signal_handlers();

    // Logging setup
    if (verbose) {
        set_log_level(LOG_LEVEL_DEBUG);
        tl_config_dump();
    } else {
        set_log_level(LOG_LEVEL_INFO);
    }

    int lock_rc = acquire_single_instance_lock();
    if (lock_rc == -2) {
        return 1;
    }

    // Start in daemon mode
    if (run_as_daemon) {
        pid_t pid = fork();
        if (pid < 0) {
            fprintf(stderr, "Failed to fork daemon process\n");
            return ERROR_STORAGE_INIT;
        }
        if (pid > 0) {
            printf("Telemetry daemon started with PID: %d\n", pid);
            printf("To stop: kill %d (or kill -TERM %d)\n", pid, pid);
            printf("For foreground mode (Ctrl+C support): use --foreground flag\n");
            return ERROR_SUCCESS;
        }

        // Become new session leader
        setsid();

        // Set working directory
        if (chdir("/") != 0) {
            fprintf(stderr, "chdir(\"/\") failed: errno=%d (%s)\n", errno, strerror(errno));
        }

        // Close standard file descriptors
        close(STDIN_FILENO);
        close(STDOUT_FILENO);
        close(STDERR_FILENO);
    }

    // IMPORTANT: set AFTER fork(), otherwise pthread_kill in CMD_SHUTDOWN_DAEMON
    // would use the parent process thread ID
    g_main_thread = pthread_self();

    log_info("Industrial Telemetry Daemon starting");

    // Initialize subsystems
    if (initialize_daemon_subsystems() != ERROR_SUCCESS) {
        log_error("Failed to initialize daemon subsystems");
        return ERROR_STORAGE_INIT;
    }

    // Start multi-threaded sync
    // 4 threads for video (5 cameras each) + 1 for telemetry
    log_info("Starting %d video sync threads + 1 telemetry sync thread", NUM_VIDEO_SYNC_THREADS);

    // IMPORTANT: block SIGINT/SIGTERM before creating threads,
    // so worker threads inherit the blocked signal mask.
    // Then unblock in the main thread — only it will receive signals.
    sigset_t block_set, old_set;
    sigemptyset(&block_set);
    sigaddset(&block_set, SIGINT);
    sigaddset(&block_set, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &block_set, &old_set);

    for (int i = 0; i < NUM_VIDEO_SYNC_THREADS; i++) {
        g_video_sync_params[i].cam_start = i * CAMERAS_PER_THREAD;
        g_video_sync_params[i].cam_end = (i + 1) * CAMERAS_PER_THREAD;
        if (g_video_sync_params[i].cam_end > MAX_CAMERAS) {
            g_video_sync_params[i].cam_end = MAX_CAMERAS;
        }
        g_video_sync_params[i].thread_id = i;

        int rc = pthread_create(&g_video_sync_threads[i], NULL,
                                video_sync_thread_func, &g_video_sync_params[i]);
        if (rc != 0) {
            log_error("Failed to start video sync thread #%d: %d", i, rc);
            return EXIT_FAILURE;
        }
    }

    int rc = pthread_create(&g_telemetry_sync_thread, NULL, telemetry_sync_thread_func, NULL);
    if (rc != 0) {
        log_error("Failed to start telemetry sync thread: %d", rc);
        return EXIT_FAILURE;
    }
    g_sync_threads_running = 1;

    // Maintenance runs only after unsafe shutdown, in background only
    run_startup_maintenance();

    // Telemetry data processing thread
    pthread_t data_thread;
    if (pthread_create(&data_thread, NULL, data_processing_loop, NULL) != 0) {
        log_error("Failed to create data processing thread");
        command_server_stop();
        cleanup_daemon_subsystems();
        return ERROR_STORAGE_INIT;
    }

    // Superblock sync and timeline heartbeat
    pthread_t storage_sync_thread;
    if (pthread_create(&storage_sync_thread, NULL, storage_sync_loop, NULL) != 0) {
        log_error("Failed to create storage sync thread");
        daemon_running = 0;
        pthread_join(data_thread, NULL);
        command_server_stop();
        cleanup_daemon_subsystems();
        return ERROR_STORAGE_INIT;
    }

    // Camera monitoring/restart thread (RTP + future RTSP clients)
    if (camera_capture_start_monitoring_thread() != ERROR_SUCCESS) {
        log_error("Failed to start camera capture monitoring thread");
        // Continue running, but without automatic camera monitoring
    }

    // IMPORTANT: unblock signals only in the main thread after all worker threads are created.
    // Now only the main thread will receive SIGINT/SIGTERM.
    pthread_sigmask(SIG_SETMASK, &old_set, NULL);

    log_info("Telemetry daemon started successfully in %s mode",
             run_as_daemon ? "daemon" : "foreground");

    if (!run_as_daemon) {
        // In foreground mode write to stderr so the stop instructions are visible
        fprintf(stderr, "[INFO] Foreground mode - press Ctrl+C to stop\n");
    }

    // Retrieve last maintenance date from superblock (informational only),
    // do NOT run heavy maintenance immediately at startup.
    uint64_t sb_last_maint_ms = get_last_maintenance_from_superblock();
    time_t sb_last_maintenance = 0;
    if (sb_last_maint_ms > 0) {
        sb_last_maintenance = (time_t)(sb_last_maint_ms / 1000ULL);
    }

    if (sb_last_maintenance > 0) {
        log_info("Last maintenance from superblock: %ld sec ago",
                 (long)(time(NULL) - sb_last_maintenance));
    }

    // last_maintenance is the scheduler timer, initialized to current time
    // to avoid running raw_storage_verify_data_integrity() right after daemon start.
    time_t last_maintenance = time(NULL);

    time_t last_health_check = 0;
    time_t last_device_check = 0;
    
    // Main daemon loop
    while (daemon_running) {
 
        process_pending_signal_actions();

        time_t current_time = time(NULL);

        // Daily maintenance every 24 hours since last run
        if (current_time - last_maintenance >= 24 * 60 * 60) {
            log_info("24h passed since last maintenance, running scheduled maintenance");
            perform_daily_maintenance();
            last_maintenance = current_time;
        }

        // Follow the RAW storage stick across a USB drop/re-enumeration
        // (sda -> sdb). Cheap: one fstat + one stat when nothing changed.
        if (current_time - last_device_check >= 2) {
            raw_storage_check_device();
            last_device_check = current_time;
        }

        // Hourly system health check
        if (current_time - last_health_check > 3600) {
            system_health_report_t health;
            if (system_monitor_get_health_report(&health) == SUCCESS) {
                if (health.overall_health >= 2) {
                    log_error("System health check failed (overall=%u)", health.overall_health);
                    system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_ERROR,
                                      "System health check failed");
                } else if (health.overall_health == 1) {
                    log_warn("System health check reported WARNING state");
                    system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_WARNING,
                                         "System health check reported WARNING state");
                } else {
                    log_info("System health check passed");
                }

                last_health_check = current_time;
            }
        }

        // Use short intervals instead of sleep(1) to respond to SIGINT faster
        for (int i = 0; daemon_running && !g_stop_requested && i < 10; i++) {
            usleep(100000);  // 100ms, ~1 second total per loop iteration
        }
    }

    process_pending_signal_actions();

    log_info("Shutting down telemetry daemon (signal=%d)", (int)g_last_stop_sig);

    /* 1) Stop command server first (releases socket and stops accepting new commands) */
    command_server_stop();

    /* 2) Then join sync threads (with timeout to avoid hanging) */
    if (g_sync_threads_running) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 3;  // 3 seconds max per thread

        for (int i = 0; i < NUM_VIDEO_SYNC_THREADS; i++) {
            int jrc = pthread_timedjoin_np(g_video_sync_threads[i], NULL, &ts);
            if (jrc != 0) {
                log_warn("Video sync thread #%d join timeout/error: %d", i, jrc);
            }
        }

        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 3;
        int jrc = pthread_timedjoin_np(g_telemetry_sync_thread, NULL, &ts);
        if (jrc != 0) {
            log_warn("Telemetry sync thread join timeout/error: %d", jrc);
        }
        g_sync_threads_running = 0;
    }

    {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 3;
        int jrc = pthread_timedjoin_np(data_thread, NULL, &ts);
        if (jrc != 0) {
            log_warn("Data thread join timeout/error: %d", jrc);
        }
    }

    {
        /* May wait for one write to finish on a slow device. */
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 10;
        int jrc = pthread_timedjoin_np(storage_sync_thread, NULL, &ts);
        if (jrc != 0) {
            log_warn("Storage sync thread join timeout/error: %d", jrc);
        }
    }

    /* 3) Stop monitor thread BEFORE cleanup to prevent camera restarts */
    camera_capture_stop_monitoring_thread();

    /* 4) Clean up subsystems */
    cleanup_daemon_subsystems();

    /* 5) Remove recovery marker ONCE, at the very end */
    power_recovery_cleanup();

    log_info("Telemetry daemon stopped");
    return ERROR_SUCCESS;

}

