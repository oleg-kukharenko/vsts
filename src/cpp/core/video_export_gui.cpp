#include <QDir>
#include <QApplication>
#include <QMainWindow>
#include <QWidget>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QPushButton>
#include <QComboBox>
#include <QTextEdit>
#include <QCheckBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QDateTime>
#include <QFileDialog>
#include <QDateTimeEdit>
#include <QCoreApplication>
#include <QElapsedTimer>

static void log_html(QTextEdit *log, const QString &html) {
    log->append(html);
}

static void log_plain(QTextEdit *log, const QString &s) {
    log->append(s.toHtmlEscaped());
}

class MainWin : public QMainWindow {
    Q_OBJECT
public:
    MainWin() {
        auto *cw = new QWidget();
        auto *root = new QVBoxLayout(cw);

        auto *grid = new QGridLayout();
        int r = 0;

        // ---- video_export binary path ----
        grid->addWidget(new QLabel("video_export bin:"), r, 0);
        binEdit = new QLineEdit(default_bin_path());
        auto *btnBinBrowse = new QPushButton("Browse...");
        connect(btnBinBrowse, &QPushButton::clicked, this, [this]{
            QString f = QFileDialog::getOpenFileName(this, "Select video_export binary", binEdit->text());
            if (!f.isEmpty()) binEdit->setText(f);
        });
        grid->addWidget(binEdit, r, 1);
        grid->addWidget(btnBinBrowse, r, 2);
        r++;

        // ---- output dir (root) ----
        grid->addWidget(new QLabel("Output dir:"), r, 0);
        outEdit = new QLineEdit(QDir("src/output").absolutePath());
        auto *btnBrowse = new QPushButton("Browse...");
        connect(btnBrowse, &QPushButton::clicked, this, [this]{
            QString d = QFileDialog::getExistingDirectory(this, "Select output directory", outEdit->text());
            if (!d.isEmpty()) outEdit->setText(d);
        });
        grid->addWidget(outEdit, r, 1);
        grid->addWidget(btnBrowse, r, 2);
        r++;

        // ---- start/end (local) ----
        grid->addWidget(new QLabel("Start (local):"), r, 0);
        startDT = new QDateTimeEdit();
        startDT->setDisplayFormat("dd-MM-yyyy HH:mm:ss");
        startDT->setCalendarPopup(true);
        grid->addWidget(startDT, r, 1);

        auto *btnPreset = new QPushButton("Preset: Now-10m .. Now");
        connect(btnPreset, &QPushButton::clicked, this, [this]{
            apply_preset_now_minus_10m(false);
        });
        grid->addWidget(btnPreset, r, 2);
        r++;

        grid->addWidget(new QLabel("End (local):"), r, 0);
        endDT = new QDateTimeEdit();
        endDT->setDisplayFormat("dd-MM-yyyy HH:mm:ss");
        endDT->setCalendarPopup(true);
        grid->addWidget(endDT, r, 1);

        auto *btnNow = new QPushButton("Set End=Now");
        connect(btnNow, &QPushButton::clicked, this, [this]{
            QDateTime n = QDateTime::currentDateTime();
            endDT->setDateTime(n);
        });
        grid->addWidget(btnNow, r, 2);
        r++;

        // ---- camera ----
        grid->addWidget(new QLabel("Camera:"), r, 0);
        camBox = new QComboBox();
        // UI shows 1..20, but internal/CLI camera_id is strictly 0..19.
        for (int cam = 0; cam < 20; ++cam)
            camBox->addItem(QString("Camera %1").arg(cam + 1), cam);
        grid->addWidget(camBox, r, 1);

        auto *btnTsPreset = new QPushButton("TS preset: Now-10m..Now + Camera 1");
        connect(btnTsPreset, &QPushButton::clicked, this, [this]{
            apply_preset_now_minus_10m(true); // also set CAM=1
        });
        grid->addWidget(btnTsPreset, r, 2);
        r++;

        // ---- MJPEG range ----
        grid->addWidget(new QLabel("MJPEG ss (sec):"), r, 0);
        ssSpin = new QDoubleSpinBox();
        ssSpin->setRange(0, 24*3600);
        ssSpin->setDecimals(3);
        ssSpin->setValue(0.0);
        grid->addWidget(ssSpin, r, 1);
        r++;

        grid->addWidget(new QLabel("MJPEG to (sec):"), r, 0);
        toSpin = new QDoubleSpinBox();
        toSpin->setRange(0, 24*3600);
        toSpin->setDecimals(3);
        toSpin->setValue(60.0);
        grid->addWidget(toSpin, r, 1);

        // Auto-update "to" when time range changes
        auto *btnAutoTo = new QPushButton("Auto (full duration)");
        connect(btnAutoTo, &QPushButton::clicked, this, [this]{
            qint64 start_ms = startDT->dateTime().toUTC().toMSecsSinceEpoch();
            qint64 end_ms   = endDT->dateTime().toUTC().toMSecsSinceEpoch();
            double dur_sec = (double)(end_ms - start_ms) / 1000.0;
            if (dur_sec > 0) {
                toSpin->setValue(dur_sec);
            }
        });
        grid->addWidget(btnAutoTo, r, 2);
        r++;

        // ---- H.265 Fast mode checkbox ----
        grid->addWidget(new QLabel("H.265 Fast:"), r, 0);
        fastCheck = new QCheckBox("Enable (~8x realtime)");
        fastCheck->setChecked(true);  // Enable by default
        fastCheck->setToolTip("Single-pass mode: daemon export + VAAPI encode.\nFaster than chunked mode (~8x vs ~3.5x realtime).");
        grid->addWidget(fastCheck, r, 1, 1, 2);
        r++;

        root->addLayout(grid);

        // ---- Buttons ----
        auto *btns = new QHBoxLayout();
        auto *bRaw     = new QPushButton("RAW export");
        auto *bTS      = new QPushButton("Build TS");
        auto *bMJPEG   = new QPushButton("Build MJPEG");
        auto *bTLMJPEG = new QPushButton("Build TL-MJPEG (fast)");
        auto *bH265    = new QPushButton("Export H.265");
        auto *bStop    = new QPushButton("Stop");

        bH265->setStyleSheet("QPushButton { background-color: #4CAF50; color: white; font-weight: bold; }");

        btns->addWidget(bRaw);
        btns->addWidget(bTS);
        btns->addWidget(bMJPEG);
        btns->addWidget(bTLMJPEG);
        btns->addWidget(bH265);
        btns->addStretch(1);
        btns->addWidget(bStop);
        root->addLayout(btns);

        // ---- Log ----
        log = new QTextEdit();
        log->setReadOnly(true);
        root->addWidget(log, 1);

        setCentralWidget(cw);
        setWindowTitle("video_export GUI");

        // ---- Process ----
        proc = new QProcess(this);
        proc->setProcessChannelMode(QProcess::SeparateChannels);

        connect(proc, &QProcess::readyReadStandardOutput, this, [this]{
            QString s = QString::fromUtf8(proc->readAllStandardOutput());
            if (!s.isEmpty()) log_plain(log, s.trimmed());
        });
        connect(proc, &QProcess::readyReadStandardError, this, [this]{
            QString s = QString::fromUtf8(proc->readAllStandardError());
            if (!s.isEmpty()) {
                log_html(log, "<span style='color:#d32f2f; font-weight:600;'>" + s.toHtmlEscaped().trimmed() + "</span>");
            }
        });
        connect(proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus st){
            qint64 elapsed_ms = exportTimer.elapsed();
            double elapsed_sec = elapsed_ms / 1000.0;
            log_plain(log, QString("[DONE] exit_code=%1 status=%2 total_time=%.1fs")
                            .arg(code)
                            .arg(st == QProcess::NormalExit ? "normal" : "crash")
                            .arg(elapsed_sec));
        });

        connect(bRaw, &QPushButton::clicked, this, [this]{ runCmd("raw"); });
        connect(bTS,  &QPushButton::clicked, this, [this]{ runCmd("ts"); });
        connect(bMJPEG,&QPushButton::clicked,this, [this]{ runCmd("mjpeg"); });
        connect(bTLMJPEG,&QPushButton::clicked,this, [this]{ runCmd("tl-mjpeg"); });
        connect(bH265,&QPushButton::clicked,this, [this]{ runCmd("tl-h265"); });
        connect(bStop,&QPushButton::clicked,this, [this]{
            if (proc->state() != QProcess::NotRunning) {
                log_plain(log, "[INFO] stopping process...");
                proc->kill();
            }
        });

        // Auto-update toSpin when time range changes
        auto updateToSpin = [this]{
            qint64 start_ms = startDT->dateTime().toUTC().toMSecsSinceEpoch();
            qint64 end_ms   = endDT->dateTime().toUTC().toMSecsSinceEpoch();
            double dur_sec = (double)(end_ms - start_ms) / 1000.0;
            if (dur_sec > 0 && dur_sec < 24*3600) {
                toSpin->setValue(dur_sec);
            }
        };
        connect(startDT, &QDateTimeEdit::dateTimeChanged, this, updateToSpin);
        connect(endDT, &QDateTimeEdit::dateTimeChanged, this, updateToSpin);

        // Default preset on startup
        apply_preset_now_minus_10m(false);
        // Set initial toSpin to full duration
        updateToSpin();
    }

private:
    QLineEdit *binEdit{};
    QLineEdit *outEdit{};
    QDateTimeEdit *startDT{};
    QDateTimeEdit *endDT{};
    QComboBox *camBox{};
    QDoubleSpinBox *ssSpin{};
    QDoubleSpinBox *toSpin{};
    QCheckBox *fastCheck{};
    QTextEdit *log{};
    QProcess *proc{};
    QElapsedTimer exportTimer;

    QString default_bin_path() const {
        QString appDir = QCoreApplication::applicationDirPath();
        return appDir + "/video_export";
    }

    void apply_preset_now_minus_10m(bool set_cam1) {
        QDateTime n = QDateTime::currentDateTime(); // local
        startDT->setDateTime(n.addSecs(-10 * 60));
        endDT->setDateTime(n);  // T1 = now (no 1-minute offset)
        if (set_cam1) camBox->setCurrentIndex(0); // UI Camera 1 -> cam=0
    }

    static uint64_t align_down_u64(uint64_t t, uint64_t q) {
        return (q == 0) ? t : (t - (t % q));
    }

    QString export_dir_for_window(const QString &out_root, qint64 start_ms, qint64 end_ms) const {
        QString root = out_root;
        if (root.endsWith("/")) root.chop(1);
        return QString("%1/export_%2_%3").arg(root).arg(start_ms).arg(end_ms);
    }

    void runCmd(const QString &mode) {
        if (proc->state() != QProcess::NotRunning) {
            log_html(log, "<span style='color:#d32f2f; font-weight:600;'>[ERR] process already running</span>");
            return;
        }

        QString bin = binEdit->text().trimmed();
        if (bin.isEmpty()) {
            log_html(log, "<span style='color:#d32f2f; font-weight:600;'>[ERR] fill video_export bin path</span>");
            return;
        }

        QString out_root = outEdit->text().trimmed();
        if (out_root.isEmpty()) {
            log_html(log, "<span style='color:#d32f2f; font-weight:600;'>[ERR] fill Output dir</span>");
            return;
        }

        qint64 start_ms = startDT->dateTime().toUTC().toMSecsSinceEpoch();
        qint64 end_ms   = endDT->dateTime().toUTC().toMSecsSinceEpoch();
        if (end_ms <= start_ms) {
            log_html(log, "<span style='color:#d32f2f; font-weight:600;'>[ERR] End must be &gt; Start</span>");
            return;
        }

        // TL requires window length multiple of TL_SLOT_MS (=10ms)
        const uint64_t TL_SLOT_MS = 10;

        uint64_t t0 = align_down_u64((uint64_t)start_ms, TL_SLOT_MS);
        uint64_t t1 = align_down_u64((uint64_t)end_ms, TL_SLOT_MS);
        if (t1 <= t0) t1 = t0 + TL_SLOT_MS;

        start_ms = (qint64)t0;
        end_ms   = (qint64)t1;

        int cam = camBox->currentData().toInt();

        // IMPORTANT:
        // raw: --out is root output dir (raw creates export_<start>_<end> inside it)
        // ts/mjpeg: --out MUST be export_<start>_<end>, otherwise export looks for artifacts in the wrong place
        QString out_arg;
        if (mode == "raw") {
            out_arg = out_root;
        } else if (mode == "ts" || mode == "mjpeg") {
            out_arg = export_dir_for_window(out_root, start_ms, end_ms);
        } else {
            // tl-mjpeg expects file path, keep previous behavior
            out_arg = out_root;
        }

        if (mode == "tl-mjpeg") {
            QString ts = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
            QString root = out_root;
            if (!root.endsWith("/")) root += "/";
            out_arg = root + QString("tl_cam%1_%2_%3.mjpeg")
                              .arg(cam)
                              .arg(QString::number(start_ms))
                              .arg(ts);
        }

        if (mode == "tl-h265") {
            QString ts = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
            QString root = out_root;
            if (!root.endsWith("/")) root += "/";
            out_arg = root + QString("tl_cam%1_%2_%3.mkv")
                              .arg(cam)
                              .arg(QString::number(start_ms))
                              .arg(ts);
        }

        // tl-h265 is actually tl-mjpeg with --codec h265
        QString actual_mode = (mode == "tl-h265") ? "tl-mjpeg" : mode;

        QStringList args;
        args << actual_mode
             << "--start-ms" << QString::number(start_ms)
             << "--end-ms"   << QString::number(end_ms)
             << "--cam"      << QString::number(cam)
             << "--out"      << out_arg;

        if (mode == "mjpeg") {
            args << "--ss" << QString::number(ssSpin->value(), 'f', 3)
                 << "--to" << QString::number(toSpin->value(), 'f', 3);
        }

        if (mode == "tl-mjpeg") {
            args << "--chunk-ms"   << "5000"
                 << "--output-fps" << "15";
        }

        if (mode == "tl-h265") {
            args << "--chunk-ms"   << "5000"
                 << "--output-fps" << "15"
                 << "--codec"      << "h265"
                 << "--crf"        << "36";
        }

        log_plain(log, "[CMD] " + bin + " " + args.join(' '));

        if (mode == "ts" || mode == "mjpeg") {
            log_plain(log, QString("[INFO] using export_dir=%1").arg(out_arg));
        }

        // Set environment for H.265 fast mode
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        if (mode == "tl-h265" && fastCheck->isChecked()) {
            env.insert("TL_H265_FAST", "1");
            log_plain(log, "[INFO] TL_H265_FAST=1 (fast mode: ~8x realtime)");
        }
        proc->setProcessEnvironment(env);

        exportTimer.start();
        proc->start(bin, args);
    }
};

#include "video_export_gui.moc"

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    MainWin w;
    w.resize(1050, 760);
    w.show();
    return app.exec();
}
