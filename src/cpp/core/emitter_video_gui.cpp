// emitter_video_gui.cpp
// Qt6 + GStreamer RTSP servers (no audio)
// Mimics emitter_video.py behaviour:
//  - 30 cameras
//  - each camera has its own RTSP server on port 8554..8583
//  - mountpoint is always: /stream
//
// UI:
//  - Media dir + Browse
//  - Bind host / Public host + Apply
//  - Print all URLs
//  - Camera buttons (toggle on/off) with "missing file" highlight
//
// Notes:
//  - No Q_OBJECT -> no moc include needed.
//  - Avoid Qt keyword macros (signals/slots) conflicting with GLib headers.

#define QT_NO_KEYWORDS 1

#include <cstdio>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMainWindow>
#include <QtWidgets/QWidget>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTextEdit>
#include <QtWidgets/QFileDialog>
#include <QtCore/QTimer>
#include <QtCore/QDateTime>
#include <QtCore/QMutex>
#include <QtCore/QMutexLocker>
#include <QtCore/QFileInfo>
#include <QtCore/QDir>
#include <QtCore/QThread>

#pragma push_macro("signals")
#pragma push_macro("slots")
#ifdef signals
#undef signals
#endif
#ifdef slots
#undef slots
#endif

#include <gst/gst.h>
#include <gst/rtsp-server/rtsp-server.h>
#include <gst/pbutils/pbutils.h>

#pragma pop_macro("slots")
#pragma pop_macro("signals")

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <thread>
#include <vector>
#include <string>
#include <sstream>
#include <mutex>
#include <functional>

#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#include <unistd.h>

#include "../include/emitter_camera_config.hpp"
#include "depth_emitter_engine.hpp"

// Camera config from system.yaml (runtime)
static inline int kCamCount_fn()   { return g_cfg->camera_count; }
static inline int kBasePort_fn()   { return g_cfg->camera_base_port; }
static inline const char* kMount_fn() { return g_cfg->camera_rtsp_path; }
#define kCamCount  kCamCount_fn()
#define kBasePort  kBasePort_fn()
#define kMount     kMount_fn()

// Start-up defaults, set from the command line in main() before the window
// is created. They can still be changed at run time in the window.
static QString g_opt_media_dir;                  // empty = <cwd>/src/media
static QString g_opt_bind_host   = "127.0.0.1";  // address the RTSP servers listen on
static QString g_opt_public_host = "127.0.0.1";  // address printed in rtsp:// URLs

struct SharedState {
    // We may lock this mutex even inside const methods, so it must be mutable.
    mutable QMutex mu;
    QString media_dir   = g_opt_media_dir;
    QString bind_host   = g_opt_bind_host;
    QString public_host = g_opt_public_host;
};

static void log_plain(QTextEdit* log, const QString& s) {
    log->append(s.toHtmlEscaped());
}
static void log_err(QTextEdit* log, const QString& s) {
    log->append(QString("<span style='color:#ff4040'>%1</span>").arg(s.toHtmlEscaped()));
}
static void log_ok(QTextEdit* log, const QString& s) {
    log->append(QString("<span style='color:#40ff40'>%1</span>").arg(s.toHtmlEscaped()));
}

static QString camFileName(int cam) {
    // media files: cam1.ts ... cam20.ts
    return QString("cam%1.ts").arg(cam);
}

/* Query exact file duration via GstDiscoverer (synchronous, ~100ms). Returns ms, or -1 on error. */
static int64_t probe_file_duration_ms(const std::string& path) {
    GError* err = nullptr;
    GstDiscoverer* disc = gst_discoverer_new(5 * GST_SECOND, &err);
    if (!disc) {
        if (err) g_error_free(err);
        return -1;
    }
    std::string uri = "file://" + path;
    GstDiscovererInfo* info = gst_discoverer_discover_uri(disc, uri.c_str(), &err);
    int64_t dur_ms = -1;
    if (info) {
        GstClockTime dur = gst_discoverer_info_get_duration(info);
        if (dur != GST_CLOCK_TIME_NONE)
            dur_ms = static_cast<int64_t>(dur / GST_MSECOND);
        gst_discoverer_info_unref(info);
    }
    if (err) g_error_free(err);
    g_object_unref(disc);
    return dur_ms;
}

static int64_t monotonic_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

static std::string build_pipeline_ts(const std::string& path, Codec codec) {
    // filesrc location=... ! tsdemux ! queue ! {h264parse|h265parse} ! rtp{h264|h265}pay name=pay0 pt=96 config-interval=1
    std::ostringstream ss;
    ss << "( filesrc location=\"" << path << "\" ! "
       << "tsdemux name=demux "
       << "demux. ! queue ! ";

    if (codec == Codec::H264) {
        ss << "h264parse ! rtph264pay name=pay0 pt=96 config-interval=1 ";
    } else {
        ss << "h265parse ! rtph265pay name=pay0 pt=96 config-interval=1 ";
    }
    ss << ")";
    return ss.str();
}

/* ── EOS loop: seek back to 0 so the file replays endlessly ──────── */

struct EosSeekData {
    GstElement* pipeline;                // owns a ref
    std::atomic<int64_t>* start_ts_ptr;  // non-owning, points into RtspCamServer
};

static void eos_seek_data_free(gpointer p) {
    auto* d = static_cast<EosSeekData*>(p);
    if (d->pipeline) gst_object_unref(d->pipeline);
    delete d;
}

static gboolean on_eos_seek_restart(GstBus* /*bus*/, GstMessage* msg, gpointer data)
{
    if (GST_MESSAGE_TYPE(msg) != GST_MESSAGE_EOS)
        return TRUE;

    auto* d = static_cast<EosSeekData*>(data);
    if (!gst_element_seek_simple(d->pipeline, GST_FORMAT_TIME,
                                 static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT),
                                 0)) {
        g_warning("[LOOP] seek failed — file will stop");
    } else {
        /* EOS seek succeeded — reset watchdog timer so it doesn't restart us */
        if (d->start_ts_ptr)
            d->start_ts_ptr->store(monotonic_ms(), std::memory_order_relaxed);
        g_message("[LOOP] EOS seek OK — timer reset");
    }
    return TRUE;
}

static void on_media_configure(GstRTSPMediaFactory* /*factory*/,
                               GstRTSPMedia* media, gpointer user_data)
{
    /* Prevent GstRTSPMedia from tearing down the pipeline on EOS.
     * Without this, EOS is consumed internally and never reaches our bus watch. */
    gst_rtsp_media_set_eos_shutdown(media, FALSE);

    GstElement* element = gst_rtsp_media_get_element(media);
    if (!element) return;

    GstBus* bus = gst_element_get_bus(element);
    if (bus) {
        auto* sd = new EosSeekData{
            static_cast<GstElement*>(gst_object_ref(element)),
            static_cast<std::atomic<int64_t>*>(user_data)
        };
        gst_bus_add_watch_full(bus, G_PRIORITY_DEFAULT,
                               on_eos_seek_restart, sd, eos_seek_data_free);
        gst_object_unref(bus);
    }
    gst_object_unref(element);
}

// Run functions inside GLib main loop thread
class GlibLoop {
public:
    GlibLoop() {
        static std::once_flag once;
        std::call_once(once, []{
            int argc = 0;
            char** argv = nullptr;
            gst_init(&argc, &argv);
        });

        loop_ = g_main_loop_new(nullptr, FALSE);
        thr_ = std::thread([this]{
            g_main_loop_run(loop_);
        });
    }

    ~GlibLoop() {
        if (loop_) {
            g_main_context_invoke(nullptr,
                                  +[](gpointer user)->gboolean{
                                      auto* self = static_cast<GlibLoop*>(user);
                                      if (self->loop_) g_main_loop_quit(self->loop_);
                                      return G_SOURCE_REMOVE;
                                  },
                                  this);
        }
        if (thr_.joinable()) thr_.join();
        if (loop_) { g_main_loop_unref(loop_); loop_ = nullptr; }
    }

    void invoke(std::function<void()> fn) {
        auto* heapFn = new std::function<void()>(std::move(fn));
        g_main_context_invoke(nullptr,
                              +[](gpointer user)->gboolean{
                                  auto* f = static_cast<std::function<void()>*>(user);
                                  (*f)();
                                  delete f;
                                  return G_SOURCE_REMOVE;
                              },
                              heapFn);
    }

private:
    GMainLoop* loop_{nullptr};
    std::thread thr_;
};

class RtspCamServer {
public:
    RtspCamServer(int cam_id, SharedState* st, GlibLoop* glib)
        : cam_id_(cam_id), st_(st), glib_(glib) {}

    int port() const { return kBasePort + (cam_id_ - 1); }

    QString file_path() const {
        QMutexLocker lk(&st_->mu);
        return QDir(st_->media_dir).filePath(camFileName(cam_id_));
    }

    QString url_public() const {
        QMutexLocker lk(&st_->mu);
        return QString("rtsp://%1:%2%3").arg(st_->public_host).arg(port()).arg(kMount);
    }

    bool active() const { return active_.load(std::memory_order_relaxed); }
    int64_t file_duration_ms() const { return file_duration_ms_; }
    int64_t start_ts() const { return start_ts_.load(std::memory_order_relaxed); }

    void start_async(QTextEdit* log) {
        if (active()) return;

        const QString fp = file_path();
        if (!QFileInfo::exists(fp)) {
            log_err(log, QString("[CAM %1] missing file: %2").arg(cam_id_).arg(fp));
            return;
        }

        // Probe file duration (synchronous, ~100ms)
        int64_t dur = probe_file_duration_ms(fp.toStdString());
        if (dur > 0) {
            file_duration_ms_ = dur;
        }
        start_ts_.store(monotonic_ms(), std::memory_order_relaxed);

        // capture required values now (thread-safe)
        QString bind, pub;
        {
            QMutexLocker lk(&st_->mu);
            bind = st_->bind_host;
            pub  = st_->public_host;
        }
        const int p = port();
        const auto* cfg = emitter_cam_cfg(cam_id_);
        if (!cfg) {
            log_err(log, QString("[CAM %1] no config").arg(cam_id_));
            return;
        }
        const Codec c = cfg->codec;

        const std::string pipe = build_pipeline_ts(fp.toStdString(), c);

        glib_->invoke([this, log, bind, pub, p, pipe]{
            // Create server
            server_ = gst_rtsp_server_new();
            gst_rtsp_server_set_address(server_, bind.toStdString().c_str());
            gst_rtsp_server_set_service(server_, std::to_string(p).c_str());

            // Mount points
            GstRTSPMountPoints* mounts = gst_rtsp_server_get_mount_points(server_);

            // Factory
            factory_ = gst_rtsp_media_factory_new();

            // IMPORTANT: shared=FALSE so the pipeline does not outlive a disconnected camera
            gst_rtsp_media_factory_set_shared(factory_, FALSE);

            // (optional) try to stop pipeline on client disconnect, if the property is supported
            {
                GObjectClass* k = G_OBJECT_GET_CLASS(factory_);
                if (k && g_object_class_find_property(k, "stop-on-disconnect")) {
                    g_object_set(G_OBJECT(factory_), "stop-on-disconnect", TRUE, NULL);
                }
            }

            gst_rtsp_media_factory_set_launch(factory_, pipe.c_str());

            /* Loop: on each new media (client connect), disable eos_shutdown
             * and install a bus watch that seeks back to 0 on EOS.
             * Pass &start_ts_ so EOS seek can reset the watchdog timer. */
            g_signal_connect(factory_, "media-configure",
                             G_CALLBACK(on_media_configure), &start_ts_);

            gst_rtsp_mount_points_add_factory(mounts, kMount, factory_);
            gst_object_unref(mounts);

            attach_id_ = gst_rtsp_server_attach(server_, nullptr);

            active_.store(true, std::memory_order_relaxed);

            QMetaObject::invokeMethod(log, [log, this]{
                log_ok(log, QString("[CAM %1] ON  %2  (duration: %3s)")
                           .arg(cam_id_).arg(url_public())
                           .arg(file_duration_ms_ > 0 ? file_duration_ms_ / 1000 : -1));
            });
        });
    }

    void stop_async(QTextEdit* log) {
        if (!active()) return;

        glib_->invoke([this, log]{
            // Forcibly drop all clients so the daemon/clients receive an immediate disconnect
            if (server_) {
                gst_rtsp_server_client_filter(server_,
                                              +[](GstRTSPServer* /*s*/, GstRTSPClient* /*c*/, gpointer /*u*/)->GstRTSPFilterResult {
                                                  return GST_RTSP_FILTER_REMOVE;
                                              },
                                              nullptr);
            }

            // Detach server source
            if (attach_id_ != 0) {
                g_source_remove(attach_id_);
                attach_id_ = 0;
            }

            if (factory_) {
                g_object_unref(factory_);
                factory_ = nullptr;
            }

            if (server_) {
                g_object_unref(server_);
                server_ = nullptr;
            }

            active_.store(false, std::memory_order_relaxed);

            QMetaObject::invokeMethod(log, [log, this]{
                log_plain(log, QString("[CAM %1] OFF").arg(cam_id_));
            });
        });
    }

private:
    int cam_id_{1};
    SharedState* st_{nullptr};
    GlibLoop* glib_{nullptr};

    std::atomic<bool> active_{false};
    int64_t file_duration_ms_{0};  // exact file duration (from GstDiscoverer)
    std::atomic<int64_t> start_ts_{0};  // monotonic ms when camera was started (atomic: written from GLib thread on EOS seek)

    GstRTSPServer* server_{nullptr};
    GstRTSPMediaFactory* factory_{nullptr};
    guint attach_id_{0};
};

/* ------------------------------------------------------------------ */
/* Control socket: accepts JSON commands from mqtt_export_service      */
/* Protocol: {"cmd":"toggle_cam","camera_id":N}\n  over Unix socket   */
/* ------------------------------------------------------------------ */
class ControlSocketListener {
public:
    ControlSocketListener() = default;
    ~ControlSocketListener() { stop(); }

    void start(std::function<void(int)> toggle_cb,
               std::function<void()> all_on_cb = nullptr,
               std::function<void()> all_off_cb = nullptr) {
        toggle_cb_ = std::move(toggle_cb);
        all_on_cb_ = std::move(all_on_cb);
        all_off_cb_ = std::move(all_off_cb);
        running_.store(true);
        thread_ = std::thread([this]{ run(); });
    }

    void stop() {
        running_.store(false);
        if (listen_fd_ >= 0) {
            shutdown(listen_fd_, SHUT_RDWR);
            ::close(listen_fd_);
            listen_fd_ = -1;
        }
        if (thread_.joinable()) thread_.join();
        ::unlink(kSocketPath);
    }

private:
    static constexpr const char* kSocketPath = "/tmp/emitter_control.sock";
    std::atomic<bool> running_{false};
    std::function<void(int)> toggle_cb_;
    std::function<void()> all_on_cb_;
    std::function<void()> all_off_cb_;
    int listen_fd_{-1};
    std::thread thread_;

    void run() {
        ::unlink(kSocketPath);

        listen_fd_ = socket(AF_UNIX, SOCK_STREAM, 0);
        if (listen_fd_ < 0) { perror("ctrl_socket"); return; }

        struct sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        strncpy(addr.sun_path, kSocketPath, sizeof(addr.sun_path) - 1);

        if (::bind(listen_fd_, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
            perror("ctrl_socket bind"); ::close(listen_fd_); listen_fd_ = -1; return;
        }
        if (::listen(listen_fd_, 4) < 0) {
            perror("ctrl_socket listen"); ::close(listen_fd_); listen_fd_ = -1; return;
        }

        fprintf(stderr, "[CTRL] Listening on %s\n", kSocketPath);

        while (running_.load()) {
            struct pollfd pfd{listen_fd_, POLLIN, 0};
            int r = ::poll(&pfd, 1, 500);
            if (r <= 0) continue;

            int client = ::accept(listen_fd_, nullptr, nullptr);
            if (client < 0) continue;

            handleClient(client);
            ::close(client);
        }
    }

    void handleClient(int fd) {
        char buf[4096];
        ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
        if (n <= 0) return;
        buf[n] = '\0';

        QJsonDocument doc = QJsonDocument::fromJson(QByteArray(buf, (int)n));
        if (doc.isNull() || !doc.isObject()) return;
        QJsonObject obj = doc.object();

        QString cmd = obj.value("cmd").toString();
        if (cmd == "toggle_cam") {
            int cam_id = obj.value("camera_id").toInt(0);
            if (cam_id >= 1 && cam_id <= 20 && toggle_cb_) {
                fprintf(stderr, "[CTRL] toggle_cam(%d)\n", cam_id);
                toggle_cb_(cam_id);
            }
        } else if (cmd == "all_on") {
            fprintf(stderr, "[CTRL] all_on\n");
            if (all_on_cb_) all_on_cb_();
        } else if (cmd == "all_off") {
            fprintf(stderr, "[CTRL] all_off\n");
            if (all_off_cb_) all_off_cb_();
        }
    }
};

class MainWin : public QMainWindow {
public:
    MainWin(bool auto_start = false) {
        resize(980, 680);
        setWindowTitle("emitter_video_gui (C++)");

        // UI
        auto* central = new QWidget();
        auto* v = new QVBoxLayout();

        lblInfo_ = new QLabel();
        lblInfo_->setText("RTSP emitters (no audio). 30 cameras. Each cam -> its own port. /stream");
        v->addWidget(lblInfo_);

        auto* row1 = new QHBoxLayout();
        row1->addWidget(new QLabel("Media dir:"));
        mediaEdit_ = new QLineEdit(st_.media_dir);
        row1->addWidget(mediaEdit_, 1);
        auto* btnBrowse = new QPushButton("Browse");
        row1->addWidget(btnBrowse);
        v->addLayout(row1);

        auto* row2 = new QHBoxLayout();
        row2->addWidget(new QLabel("Bind host:"));
        bindEdit_ = new QLineEdit(st_.bind_host);
        row2->addWidget(bindEdit_);
        row2->addWidget(new QLabel("Public host:"));
        publicEdit_ = new QLineEdit(st_.public_host);
        row2->addWidget(publicEdit_);
        auto* btnApply = new QPushButton("Apply");
        row2->addWidget(btnApply);
        v->addLayout(row2);

        auto* row3 = new QHBoxLayout();
        auto* btnAllOff = new QPushButton("All OFF");
        auto* btnAllOn  = new QPushButton("All ON");
        auto* btnUrls   = new QPushButton("Print all URLs");
        row3->addWidget(btnAllOn);
        row3->addWidget(btnAllOff);
        row3->addWidget(btnUrls);
        row3->addStretch(1);
        v->addLayout(row3);

        auto* grid = new QGridLayout();
        grid->setSpacing(8);

        // init GLib loop
        glib_ = std::make_unique<GlibLoop>();

        // cams
        cams_.reserve(kCamCount);
        buttons_.reserve(kCamCount);
        for (int i = 0; i < kCamCount; ++i) {
            int cam_id = i + 1;
            cams_.push_back(new RtspCamServer(cam_id, &st_, glib_.get()));

            auto* b = new QPushButton(QString("CAM %1").arg(cam_id));
            b->setCheckable(true);
            b->setMinimumHeight(38);
            buttons_.push_back(b);

            int r = i / 5;
            int c = i % 5;
            grid->addWidget(b, r, c);

            connect(b, &QPushButton::clicked, this, [this, cam_id]{
                toggleCam(cam_id);
            });
        }

        // Depth camera button (row 4, col 0) — separate from RTSP cameras
        btnDepth_ = new QPushButton("DEPTH");
        btnDepth_->setCheckable(true);
        btnDepth_->setMinimumHeight(38);
        grid->addWidget(btnDepth_, 4, 0);

        connect(btnDepth_, &QPushButton::clicked, this, [this]{
            toggleDepth();
        });

        v->addLayout(grid);

        log_ = new QTextEdit();
        log_->setReadOnly(true);
        log_->setMinimumHeight(220);
        v->addWidget(log_, 1);

        central->setLayout(v);
        setCentralWidget(central);

        // signals
        connect(btnBrowse, &QPushButton::clicked, this, [this]{
            QString d = QFileDialog::getExistingDirectory(this, "Select media directory", mediaEdit_->text());
            if (!d.isEmpty()) mediaEdit_->setText(d);
        });

        connect(btnApply, &QPushButton::clicked, this, [this]{
            applySettings();
        });

        connect(btnUrls, &QPushButton::clicked, this, [this]{
            printAllUrls();
        });

        connect(btnAllOff, &QPushButton::clicked, this, [this]{
            for (auto* c : cams_) c->stop_async(log_);
            if (depth_engine_.running()) {
                depth_engine_.stop();
                log_plain(log_, "[DEPTH] OFF");
            }
            QTimer::singleShot(250, this, [this]{ updateButtons(); });
        });

        connect(btnAllOn, &QPushButton::clicked, this, [this]{
            for (int cam_id = 1; cam_id <= kCamCount; ++cam_id) {
                if (fileExistsFor(cam_id)) cams_[cam_id-1]->start_async(log_);
            }
            // Depth managed by standalone emitter_depth process (not internal engine)
            QTimer::singleShot(250, this, [this]{ updateButtons(); });
        });

        // periodic button refresh
        auto* t = new QTimer(this);
        connect(t, &QTimer::timeout, this, [this]{
            updateButtons();
        });
        t->start(800);

        // Loop watchdog: checks every 5s if any camera exceeded its file duration.
        // Primary loop mechanism — does NOT rely on EOS detection.
        // If EOS seek (on_eos_seek_restart) works, the file loops seamlessly and this
        // never triggers. If EOS is unreliable, this restarts the camera within seconds.
        auto* watchdog = new QTimer(this);
        connect(watchdog, &QTimer::timeout, this, [this]{
            int64_t now = monotonic_ms();
            for (int cam_id = 1; cam_id <= kCamCount; ++cam_id) {
                auto* c = cams_[cam_id - 1];
                if (!c->active() || c->file_duration_ms() <= 0)
                    continue;
                int64_t elapsed = now - c->start_ts();
                int64_t restart_at = c->file_duration_ms() - 10000; // 10s before EOF
                if (restart_at < 10000) restart_at = c->file_duration_ms(); // sanity: very short files
                if (elapsed < restart_at)
                    continue;
                // Approaching file end — restart before stream dies
                log_plain(log_, QString("[LOOP] CAM %1: restarting (elapsed %2s / %3s)")
                                 .arg(cam_id)
                                 .arg(elapsed / 1000)
                                 .arg(c->file_duration_ms() / 1000));
                c->stop_async(log_);
                // Stagger restart by cam_id to avoid thundering herd
                int delay_ms = 500 + (cam_id - 1) * 50;
                QTimer::singleShot(delay_ms, this, [this, cam_id]{
                    auto* cam = cams_[cam_id - 1];
                    if (!cam->active() && fileExistsFor(cam_id))
                        cam->start_async(log_);  // resets start_ts_ and re-probes duration
                });
            }
        });
        watchdog->start(5000);  // check every 5 seconds

        updateButtons();
        printAllUrls();

        // Start control socket for remote camera toggle
        ctrl_socket_.start(
            [this](int cam_id) {
                QMetaObject::invokeMethod(this, [this, cam_id]{
                    toggleCam(cam_id);
                });
            },
            [this]() {
                QMetaObject::invokeMethod(this, [this]{
                    for (int cam_id = 1; cam_id <= kCamCount; ++cam_id) {
                        if (fileExistsFor(cam_id)) cams_[cam_id-1]->start_async(log_);
                    }
                                QTimer::singleShot(250, this, [this]{ updateButtons(); });
                });
            },
            [this]() {
                QMetaObject::invokeMethod(this, [this]{
                    for (auto* c : cams_) c->stop_async(log_);
                    if (depth_engine_.running()) {
                        depth_engine_.stop();
                        setDepthFlag(false);
                        log_plain(log_, "[DEPTH] OFF");
                    }
                    QTimer::singleShot(250, this, [this]{ updateButtons(); });
                });
            }
        );

        // Auto-start all cameras in headless mode
        if (auto_start) {
            QTimer::singleShot(500, this, [this]{
                log_plain(log_, "[AUTO] --all-on: starting all cameras...");
                for (int cam_id = 1; cam_id <= kCamCount; ++cam_id) {
                    if (fileExistsFor(cam_id)) cams_[cam_id-1]->start_async(log_);
                }
                // Depth managed by standalone emitter_depth process (not internal engine)
                QTimer::singleShot(250, this, [this]{ updateButtons(); });
            });
        }
    }

    ~MainWin() override {
        ctrl_socket_.stop();
        depth_engine_.stop();
        setDepthFlag(false);
        for (auto* c : cams_) c->stop_async(log_);
        // give GLib a moment to process stop requests
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        for (auto* c : cams_) delete c;
        cams_.clear();
    }

private:
    void applySettings() {
        const QString new_media  = mediaEdit_->text().trimmed();
        const QString new_bind   = bindEdit_->text().trimmed();
        const QString new_public = publicEdit_->text().trimmed();

        if (new_media.isEmpty() || new_bind.isEmpty() || new_public.isEmpty()) {
            log_err(log_, "[CFG] Media dir / Bind host / Public host must not be empty");
            return;
        }

        {
            QMutexLocker lk(&st_.mu);
            st_.media_dir = new_media;
            st_.bind_host = new_bind;
            st_.public_host = new_public;
        }

        log_plain(log_, QString("[CFG] Applied: media=%1 bind=%2 public=%3")
                         .arg(new_media).arg(new_bind).arg(new_public));
        printAllUrls();
        updateButtons();
    }

    bool fileExistsFor(int cam_id) const {
        QMutexLocker lk(&st_.mu);
        const QString fp = QDir(st_.media_dir).filePath(camFileName(cam_id));
        return QFileInfo::exists(fp);
    }

    void toggleCam(int cam_id) {
        if (cam_id < 1 || cam_id > (int)cams_.size()) return;

        auto* c = cams_[cam_id - 1];
        if (!fileExistsFor(cam_id)) {
            log_err(log_, QString("[CAM %1] cannot start: missing file %2")
                         .arg(cam_id).arg(c->file_path()));
            updateButtons();
            return;
        }

        if (c->active()) c->stop_async(log_);
        else            c->start_async(log_);

        QTimer::singleShot(200, this, [this]{ updateButtons(); });
    }

    void printAllUrls() {
        QString pub;
        {
            QMutexLocker lk(&st_.mu);
            pub = st_.public_host;
        }
        log_plain(log_, "================= RTSP URLs =================");
        for (int cam_id = 1; cam_id <= kCamCount; ++cam_id) {
            int p = kBasePort + (cam_id - 1);
            log_plain(log_, QString("CAM %1 -> rtsp://%2:%3/stream").arg(cam_id).arg(pub).arg(p));
        }
        log_plain(log_, "============================================");
        log_plain(log_, "Tip: ffplay -rtsp_transport tcp rtsp://127.0.0.1:8554/stream  (cam1)");
    }

    void setDepthFlag(bool active) {
        if (active) {
            FILE* f = fopen("/tmp/drm_depth_active", "w");
            if (f) fclose(f);
        } else {
            ::unlink("/tmp/drm_depth_active");
        }
    }

    void toggleDepth() {
        // Don't toggle if DRM scenario controls depth
        int drmId = drmDepthScenario();
        if (drmId > 0) {
            log_err(log_, QString("[DEPTH] Cannot toggle — DRM scenario %1: %2 active")
                           .arg(drmId).arg(drmScenarioName(drmId)));
            return;
        }
        if (depth_engine_.running()) {
            depth_engine_.stop();
            setDepthFlag(false);
            log_plain(log_, "[DEPTH] OFF — Local test mode stopped");
        } else {
            depth_engine_.set_status_callback([this](const std::string& msg){
                QMetaObject::invokeMethod(log_, [this, s=QString::fromStdString(msg)]{
                    log_plain(log_, s);
                });
            });
            try {
                DepthEmitterEngine::Config cfg;
                cfg.tcp_port   = 8574;
                cfg.use_shm    = true;
                cfg.route_mode = true;
                if (depth_engine_.start(cfg)) {
                    setDepthFlag(true);
                    log_ok(log_, "[DEPTH] ON — Local test mode (10 stops, loop)");
                } else {
                    log_err(log_, "[DEPTH] Failed to start");
                }
            } catch (const std::exception& e) {
                log_err(log_, QString("[DEPTH] Exception: %1").arg(e.what()));
            } catch (...) {
                log_err(log_, "[DEPTH] Unknown exception during start");
            }
        }
        updateDepthButton();
    }

    // Read DRM depth flag file. Returns scenario ID (1-3) or 0 if not active.
    int drmDepthScenario() {
        QFile f("/tmp/drm_depth_active");
        if (!f.open(QIODevice::ReadOnly)) return 0;
        int id = f.readAll().trimmed().toInt();
        return (id >= 1 && id <= 3) ? id : 0;
    }

    static const char* drmScenarioName(int id) {
        switch (id) {
            case 1: return "City Route";
            case 2: return "Incident at Stop";
            case 3: return "Rush Hour";
            default: return "Unknown";
        }
    }

    void updateDepthButton() {
        if (!btnDepth_) return;
        bool localOn = depth_engine_.running();
        int drmId = drmDepthScenario();
        bool drmOn = (drmId > 0);

        // If DRM scenario took over, stop local engine to release port
        if (drmOn && localOn) {
            depth_engine_.stop();
            log_plain(log_, QString("[DEPTH] Stopped local engine (DRM scenario %1: %2)")
                             .arg(drmId).arg(drmScenarioName(drmId)));
            localOn = false;
        }

        // Log state transitions
        if (drmOn && !prevDrmDepth_) {
            log_ok(log_, QString("[DEPTH] ON — DRM scenario %1: %2")
                          .arg(drmId).arg(drmScenarioName(drmId)));
        } else if (!drmOn && prevDrmDepth_) {
            log_plain(log_, "[DEPTH] OFF — DRM scenario stopped");
        }
        prevDrmDepth_ = drmOn;

        bool on = localOn || drmOn;
        btnDepth_->setChecked(on);
        if (drmOn) {
            btnDepth_->setStyleSheet("background:#302060; color:#c0a0ff; font-weight:700;");
            btnDepth_->setToolTip(QString("tcp://0.0.0.0:8574 | DRM #%1: %2")
                                  .arg(drmId).arg(drmScenarioName(drmId)));
        } else if (localOn) {
            btnDepth_->setStyleSheet("background:#203060; color:#a0c0ff; font-weight:700;");
            btnDepth_->setToolTip(QString("tcp://0.0.0.0:8574 | Local test | Salon:%1 Stop:%2/%3")
                                  .arg(depth_engine_.salon_count())
                                  .arg(depth_engine_.current_stop())
                                  .arg(depth_engine_.total_stops()));
        } else {
            btnDepth_->setStyleSheet("");
            btnDepth_->setToolTip("D457 Depth Camera Emitter (TCP 8574)");
        }
    }

    void updateButtons() {
        for (int cam_id = 1; cam_id <= kCamCount; ++cam_id) {
            auto* b = buttons_[cam_id - 1];
            auto* c = cams_[cam_id - 1];

            const bool exists = fileExistsFor(cam_id);
            const bool on = c->active();

            b->setChecked(on);

            if (!exists) {
                // missing file highlight
                b->setStyleSheet("background:#402020; color:#ff9090; font-weight:600;");
                b->setToolTip("Missing media file camX.ts");
            } else if (on) {
                b->setStyleSheet("background:#204020; color:#b0ffb0; font-weight:700;");
                b->setToolTip(c->url_public());
            } else {
                b->setStyleSheet("");
                b->setToolTip(c->url_public());
            }
        }
        updateDepthButton();
    }

private:
    SharedState st_;
    std::unique_ptr<GlibLoop> glib_;
    DepthEmitterEngine depth_engine_;

    QLabel* lblInfo_{nullptr};
    QLineEdit* mediaEdit_{nullptr};
    QLineEdit* bindEdit_{nullptr};
    QLineEdit* publicEdit_{nullptr};
    QTextEdit* log_{nullptr};
    QPushButton* btnDepth_{nullptr};

    std::vector<RtspCamServer*> cams_;
    std::vector<QPushButton*> buttons_;
    bool prevDrmDepth_{false};
    ControlSocketListener ctrl_socket_;
};

int main(int argc, char** argv) {
    // Load config (system.yaml or defaults)
    const char* cfg_path = std::getenv("TL_CONFIG");
    if (!cfg_path || !cfg_path[0]) cfg_path = "config/system.yaml";
    tl_config_load(cfg_path);

    // Options are parsed before QApplication, which ignores unknown arguments.
    bool all_on = false;
    const char* env_media = std::getenv("TL_MEDIA_DIR");
    QString media_dir = (env_media && env_media[0]) ? QString(env_media) : QString("src/media");
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&](const char* name) -> QString {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s needs a value\n", name);
                std::exit(2);
            }
            return QString(argv[++i]);
        };
        if (a == "--all-on") {
            all_on = true;
        } else if (a == "--media-dir") {
            media_dir = next("--media-dir");
        } else if (a == "--bind") {
            g_opt_bind_host = next("--bind");
        } else if (a == "--public-host") {
            g_opt_public_host = next("--public-host");
        } else if (a == "--help" || a == "-h") {
            std::printf(
                "Usage: emitter_video_gui [--all-on] [--media-dir DIR] [--bind ADDR] [--public-host ADDR]\n"
                "  --all-on            start all cameras at once (use with QT_QPA_PLATFORM=offscreen)\n"
                "  --media-dir DIR     directory with cam1.ts ... camN.ts (default: src/media, or $TL_MEDIA_DIR)\n"
                "  --bind ADDR         listen address of the RTSP servers (default: 127.0.0.1)\n"
                "  --public-host ADDR  host name shown in rtsp:// URLs (default: 127.0.0.1)\n"
                "Camera N listens on cameras.base_port + N - 1 (config/system.yaml, TL_CONFIG).\n");
            return 0;
        }
    }
    // GstDiscoverer needs an absolute file:// URI.
    g_opt_media_dir = QDir(media_dir).absolutePath();

    QApplication app(argc, argv);
    MainWin w(all_on);
    w.show();
    return app.exec();
}
