/* DRM Monitor v5 — rendering module (no own MQTT connection).
   Shares mqttClient, DEVICE_ID from dashboard.js.
   dashboard.js routes drm/* messages here via handleDrmMessage(). */
"use strict";

// ── Process colors (consistent across CPU bar, legend, table) ──────

const PROCESS_COLORS = {
    daemon:      "#0d6efd",   // bright blue
    counting:    "#dc3545",   // red
    payment:     "#fd7e14",   // orange
    pose:        "#6f42c1",   // purple
    incident:    "#e83e8c",   // pink
    export:      "#20c997",   // teal
    emitter:     "#ffc107",   // yellow
    video_emu:   "#e6b800",   // dark gold
    depth_emu:   "#ffda6a",   // light gold
    test_client: "#6c757d",   // grey
    drm:         "#17a2b8",   // cyan
    mqtt:        "#198754",   // green
    report:      "#9775c7",   // lavender
    system:      "#adb5bd",   // light grey — OS overhead
};

const PROCESS_DESC = {
    daemon:      "Recorder: cameras, GPS, CAN, IMU, audio",
    counting:    "Passenger counting (PoC depth)",
    payment:     "Fare check, MobileNetV3-Lite (simulated budget)",
    incident:    "Incident analysis, HRNet (simulated budget)",
    pose:        "Pose monitoring (simulated budget)",
    export:      "Video export (FFmpeg)",
    emitter:     "Telemetry emitter (GPS/CAN/IMU)",
    video_emu:   "Camera emulator (RTSP)",
    depth_emu:   "Depth emitter (passenger blobs)",
    test_client: "Daemon status monitor",
    drm:         "Resource manager (DRM)",
    mqtt:        "MQTT bridge + DRM scenarios",
    report:      "Report generation",
    system:      "Operating system and other processes",
};

const PRIO_BADGES = {
    FROZEN:     "prio-badge prio-frozen",
    IDLE:       "prio-badge prio-idle",
    BACKGROUND: "prio-badge prio-bg",
    LOW:        "prio-badge prio-low",
    MEDIUM:     "prio-badge prio-medium",
    HIGH:       "prio-badge prio-high",
    CRITICAL:   "prio-badge prio-critical",
    ALWAYS_ON:  "prio-badge prio-always-on",
    SYSTEM:     "prio-badge prio-system",
};

const EXPORT_PHASE_DESC = {
    accepted:  "Starting export...",
    exporting: "Extract + encode (VAAPI)...",
    uploading: "Uploading via SCP...",
};
var exportPhaseDesc = "";   // dynamic override for export task description

const DEFAULT_COLOR = "#6ea8fe";
const FREE_COLOR = "#3a3f44";
const TOTAL_CORES = 8.0;

// ── State ──────────────────────────────────────────────────────────

var drmState = null;
var drmProcesses = [];
var drmLogEntries = [];
var _lastEventIdx = 0;
const MAX_LOG_ENTRIES = 200;

// Smooth interpolation state
var smoothValues = {};
var drmLastRenderTime = 0;
var drmLastDataTime = 0;

// Scenario interpolation
var scenarioLocal = { running: false, name: "", scenario_id: 0,
                       lastServerSec: 0, lastServerTime: 0,
                       totalSec: 1200 };

// ── Message handler (called by dashboard.js) ─────────────────────

function handleDrmMessage(topic, data) {
    switch (topic) {
        case "drm/state":      updateContext(data); break;
        case "drm/processes":  updateProcesses(data); break;
        case "drm/log":        appendLog(data); break;
        case "drm/scenario":   updateScenarioFromServer(data); break;
    }
}

// ── Smooth value interpolation ─────────────────────────────────────

function smoothSet(key, target) {
    if (!smoothValues[key]) {
        smoothValues[key] = { current: target, target: target };
    } else {
        smoothValues[key].target = target;
    }
}

function smoothGet(key, fallback) {
    const sv = smoothValues[key];
    return sv ? sv.current : (fallback || 0);
}

function smoothTick(dt) {
    const rate = 1 - Math.exp(-dt * 1.5);
    for (const key in smoothValues) {
        const sv = smoothValues[key];
        sv.current += (sv.target - sv.current) * rate;
        if (Math.abs(sv.target - sv.current) < 0.01) sv.current = sv.target;
    }
}

// ── Context rendering ──────────────────────────────────────────────

function drmFormatUptime(sec) {
    const h = Math.floor(sec / 3600);
    const m = Math.floor((sec % 3600) / 60);
    const s = sec % 60;
    return String(h).padStart(2, "0") + ":" +
           String(m).padStart(2, "0") + ":" +
           String(s).padStart(2, "0");
}

const MOTION_NAMES = ["Stopped", "Moving", "Braking"];
const MOTION_CLASSES = ["text-secondary", "text-success", "text-danger"];

function updateContext(data) {
    drmState = data;
    drmLastDataTime = performance.now();
    const ctx = data.context || data;

    smoothSet("speed", ctx.speed_kmh || 0);
    smoothSet("accel", ctx.accel_peak_g || 0);
    /* Speed & Accel rendering handled entirely by renderContextSmooth() in animation loop.
       Do NOT set textContent/style.color here — it overrides smooth interpolation colors. */

    const doorsEl = document.getElementById("ctx-doors");
    if (doorsEl) {
        const newDoors = ctx.doors_open ?
            '<span class="badge bg-danger">OPEN</span>' :
            '<span class="badge bg-success">CLOSED</span>';
        if (doorsEl.innerHTML !== newDoors) doorsEl.innerHTML = newDoors;
    }

    const motionEl = document.getElementById("ctx-motion");
    if (motionEl) {
        const ms = ctx.motion_state || 0;
        motionEl.textContent = MOTION_NAMES[ms] || "Unknown";
        motionEl.className = "fw-bold " + (MOTION_CLASSES[ms] || "");
    }

    const incEl = document.getElementById("ctx-incident");
    if (incEl) {
        const newInc = ctx.incident_active ?
            '<span class="badge bg-danger drm-pulse">SEV ' + ctx.incident_severity + '</span>' :
            '<span class="badge bg-success">NONE</span>';
        if (incEl.innerHTML !== newInc) incEl.innerHTML = newInc;
    }

    const uptEl = document.getElementById("ctx-uptime");
    if (uptEl) uptEl.textContent = drmFormatUptime(data.uptime_sec || 0);

    const pcEl = document.getElementById("ctx-prio-changes");
    if (pcEl) pcEl.textContent = data.priority_changes !== undefined ? data.priority_changes : "--";
    const icEl = document.getElementById("ctx-inc-count");
    if (icEl) icEl.textContent = data.incident_count !== undefined ? data.incident_count : "--";
}

function renderContextSmooth() {
    /* Smooth speed display — ALWAYS visible with distinct color */
    const speed = smoothGet("speed", 0);
    const spdEl = document.getElementById("ctx-speed");
    if (spdEl) {
        spdEl.textContent = speed.toFixed(1) + " km/h";
        /* Moving = bright blue, stopped = white (always contrasts with dark bg) */
        spdEl.style.color = speed > 0.5 ? "#4fc3f7" : "#e0e0e0";
    }

    /* Smooth acceleration display — ALWAYS visible */
    const accel = smoothGet("accel", 0);
    const accelEl = document.getElementById("ctx-accel");
    if (accelEl) {
        accelEl.textContent = accel.toFixed(1) + " m/s\u00B2";
        /* Strong braking = red, moderate = yellow, accel = cyan, normal/zero = white */
        if (accel < -2.0)       { accelEl.className = "fw-bold"; accelEl.style.color = "#dc3545"; }
        else if (accel < -0.5)  { accelEl.className = "fw-bold"; accelEl.style.color = "#ffc107"; }
        else if (accel > 0.5)   { accelEl.className = "fw-bold"; accelEl.style.color = "#0dcaf0"; }
        else                    { accelEl.className = "fw-bold"; accelEl.style.color = "#e0e0e0"; }
    }
}

// ── Processes rendering ────────────────────────────────────────────

function getColor(name) {
    return PROCESS_COLORS[name] || DEFAULT_COLOR;
}

// Fixed display order
const PROC_ORDER_REAL = ["system", "daemon", "export", "emitter", "video_emu", "depth_emu", "test_client", "drm", "mqtt", "counting", "report"];
const PROC_ORDER_SIM  = ["payment", "pose", "incident"];
const PROC_ORDER = [...PROC_ORDER_REAL, ...PROC_ORDER_SIM];

function updateProcesses(data) {
    drmLastDataTime = performance.now();
    const procs = data.processes || [];
    const serverMap = {};
    for (const p of procs) serverMap[p.name] = p;

    const prevMap = {};
    for (const p of drmProcesses) prevMap[p.name] = p;

    const merged = [];
    for (const name of PROC_ORDER) {
        const srv = serverMap[name];
        const prev = prevMap[name];
        if (srv) {
            merged.push({
                name:           srv.name,
                pid:            srv.pid || 0,
                priority:       srv.priority,
                priority_num:   srv.priority_num || 0,
                target_priority: srv.target_priority || 0,
                cpu_pct:        srv.cpu_pct || 0,
                gpu_pct:        srv.gpu_pct || 0,
                io_mbps:        srv.io_mbps || 0,
                mem_mb:         srv.mem_mb || 0,
                cpu_weight:     srv.cpu_weight || 0,
                cpu_quota:      srv.cpu_quota || 0,
                remote:         !!srv.remote,
            });
        } else if (prev) {
            merged.push(prev);
        } else {
            merged.push({ name, pid: 0, priority: "BACKGROUND", priority_num: 0,
                          cpu_pct: 0, gpu_pct: 0, io_mbps: 0, mem_mb: 0, cpu_weight: 0 });
        }
    }
    drmProcesses = merged;

    for (const p of merged) {
        var cpuExtra = 0, gpuExtra = 0, memExtra = 0;
        /* Counting view visualization adds renderer overhead to counting process */
        if (p.name === "counting" && _countingViewOpen) {
            cpuExtra = 18 + Math.sin(performance.now() / 1200) * 4;
            gpuExtra = 6 + Math.sin(performance.now() / 900) * 2;
            memExtra = 85;
        }
        smoothSet("cpu_" + p.name, (p.cpu_pct || 0) + cpuExtra);
        smoothSet("gpu_" + p.name, (p.gpu_pct || 0) + gpuExtra);
        smoothSet("io_" + p.name, p.io_mbps || 0);
        smoothSet("mem_" + p.name, (p.mem_mb || 0) + memExtra);
    }

    patchProcessTable();

    // Update process count badge — count only processes present in DRM data
    var realRunning = 0, realTotal = 0;
    for (var j = 0; j < merged.length; j++) {
        if (merged[j].name === "system") continue;
        if (PROC_ORDER_REAL.indexOf(merged[j].name) < 0) continue;
        if (merged[j].remote) continue;  // runs on another machine
        realTotal++;
        if (merged[j].pid > 0) realRunning++;
    }
    var procBadge = document.getElementById("proc-count-badge");
    if (procBadge) {
        procBadge.textContent = realRunning + "/" + realTotal;
    }
}

function renderCpuBar() {
    const bar = document.getElementById("drm-cpu-bar");
    const legend = document.getElementById("drm-cpu-legend");
    const totalEl = document.getElementById("drm-cpu-total");
    if (!bar || !legend || !totalEl) return;

    let totalCpu = 0;
    for (const p of drmProcesses) {
        totalCpu += smoothGet("cpu_" + p.name, 0);
    }

    const barScale = TOTAL_CORES * 100;

    if (!bar.dataset.built) {
        bar.dataset.built = "1";
        bar.innerHTML = "";
        for (const name of PROC_ORDER) {
            const seg = document.createElement("div");
            seg.className = "cpu-segment cpu-seg-proc";
            seg.dataset.name = name;
            seg.style.width = "0%";
            seg.style.background = getColor(name);
            bar.appendChild(seg);
        }
        const free = document.createElement("div");
        free.className = "cpu-segment cpu-free";
        free.style.width = "100%";
        bar.appendChild(free);
    }

    for (const name of PROC_ORDER) {
        const seg = bar.querySelector('.cpu-seg-proc[data-name="' + name + '"]');
        if (!seg) continue;
        const cpu = smoothGet("cpu_" + name, 0);
        const widthPct = cpu < 0.05 ? 0 : (cpu / barScale) * 100;
        seg.style.width = widthPct.toFixed(2) + "%";
        seg.style.background = getColor(name);
        seg.title = name + ": " + cpu.toFixed(1) + "%";
    }

    const freeSeg = bar.querySelector(".cpu-free");
    const usedPct = (totalCpu / barScale) * 100;
    if (freeSeg) freeSeg.style.width = Math.max(0, 100 - usedPct).toFixed(2) + "%";

    if (!legend.dataset.built) {
        legend.dataset.built = "1";
        let legendHtml = "";
        for (const name of PROC_ORDER) {
            const color = getColor(name);
            legendHtml += '<span class="cpu-legend-item">' +
                '<span class="cpu-legend-dot" style="background:' + color + '"></span>' +
                name + '</span>';
        }
        legendHtml += '<span class="cpu-legend-item">' +
            '<span class="cpu-legend-dot" style="background:' + FREE_COLOR + ';border:1px solid #555"></span>' +
            'free</span>';
        legend.innerHTML = legendHtml;
    }

    const coresUsed = (totalCpu / 100).toFixed(1);
    totalEl.textContent = coresUsed + " / " + TOTAL_CORES.toFixed(0) + " cores";
}

function renderGpuBar() {
    var bar = document.getElementById("gpu-summary-bar");
    var totalEl = document.getElementById("gpu-total");
    if (!bar || !totalEl) return;

    var totalGpu = 0;
    for (var i = 0; i < drmProcesses.length; i++) {
        totalGpu += smoothGet("gpu_" + drmProcesses[i].name, 0);
    }

    if (!bar.dataset.built) {
        bar.dataset.built = "1";
        bar.innerHTML = "";
        for (var j = 0; j < PROC_ORDER.length; j++) {
            var seg = document.createElement("div");
            seg.className = "cpu-segment cpu-seg-proc";
            seg.dataset.name = PROC_ORDER[j];
            seg.style.width = "0%";
            seg.style.background = getColor(PROC_ORDER[j]);
            bar.appendChild(seg);
        }
        var free = document.createElement("div");
        free.className = "cpu-segment cpu-free";
        free.style.width = "100%";
        bar.appendChild(free);
    }

    var barScale = 100; // GPU 100%
    for (var k = 0; k < PROC_ORDER.length; k++) {
        var name = PROC_ORDER[k];
        var segEl = bar.querySelector('.cpu-seg-proc[data-name="' + name + '"]');
        if (!segEl) continue;
        var gpu = smoothGet("gpu_" + name, 0);
        segEl.style.width = (gpu < 0.05 ? 0 : (gpu / barScale) * 100).toFixed(2) + "%";
        segEl.style.background = getColor(name);
    }
    var freeEl = bar.querySelector(".cpu-free");
    if (freeEl) freeEl.style.width = Math.max(0, 100 - totalGpu).toFixed(2) + "%";
    totalEl.textContent = totalGpu.toFixed(1) + "%";
}

function renderRamBar() {
    var bar = document.getElementById("ram-summary-bar");
    var totalEl = document.getElementById("ram-total");
    if (!bar || !totalEl) return;

    var totalMb = 0;
    for (var i = 0; i < drmProcesses.length; i++) {
        totalMb += smoothGet("mem_" + drmProcesses[i].name, 0);
    }

    var maxMb = 16384; // 16 GB
    if (!bar.dataset.built) {
        bar.dataset.built = "1";
        bar.innerHTML = "";
        for (var j = 0; j < PROC_ORDER.length; j++) {
            var seg = document.createElement("div");
            seg.className = "cpu-segment cpu-seg-proc";
            seg.dataset.name = PROC_ORDER[j];
            seg.style.width = "0%";
            seg.style.background = getColor(PROC_ORDER[j]);
            bar.appendChild(seg);
        }
        var free = document.createElement("div");
        free.className = "cpu-segment cpu-free";
        free.style.width = "100%";
        bar.appendChild(free);
    }

    for (var k = 0; k < PROC_ORDER.length; k++) {
        var name = PROC_ORDER[k];
        var segEl = bar.querySelector('.cpu-seg-proc[data-name="' + name + '"]');
        if (!segEl) continue;
        var mem = smoothGet("mem_" + name, 0);
        segEl.style.width = (mem < 0.5 ? 0 : (mem / maxMb) * 100).toFixed(2) + "%";
        segEl.style.background = getColor(name);
    }
    var usedPct = (totalMb / maxMb) * 100;
    var freeEl = bar.querySelector(".cpu-free");
    if (freeEl) freeEl.style.width = Math.max(0, 100 - usedPct).toFixed(2) + "%";
    totalEl.textContent = (totalMb / 1024).toFixed(1) + " / " + (maxMb / 1024).toFixed(0) + " GB";
}

// DOM-patching process table
function patchProcessTable() {
    const tbody = document.getElementById("proc-table-body");
    if (!tbody) return;

    if (drmProcesses.length === 0) {
        if (tbody.dataset.state !== "empty") {
            tbody.innerHTML = '<tr><td colspan="9" class="text-center text-muted py-4">Waiting for process data...</td></tr>';
            tbody.dataset.state = "empty";
        }
        return;
    }
    tbody.dataset.state = "data";

    const procMap = {};
    for (const p of drmProcesses) procMap[p.name] = p;
    const simSet = new Set(PROC_ORDER_SIM);
    const sorted = [];
    for (const name of PROC_ORDER_REAL) {
        if (procMap[name]) sorted.push(procMap[name]);
    }
    for (const name of PROC_ORDER_SIM) {
        if (procMap[name]) sorted.push(procMap[name]);
    }

    const rowMap = {};
    tbody.querySelectorAll("tr[data-proc]").forEach(tr => {
        rowMap[tr.dataset.proc] = tr;
    });

    const activeNames = new Set();
    const fragment = document.createDocumentFragment();
    let dividerInserted = false;

    for (const p of sorted) {
        activeNames.add(p.name);

        if (!dividerInserted && simSet.has(p.name)) {
            dividerInserted = true;
            let divRow = tbody.querySelector("tr.proc-divider");
            if (!divRow) {
                divRow = document.createElement("tr");
                divRow.className = "proc-divider";
                const td = document.createElement("td");
                td.colSpan = 9;
                td.innerHTML = '<div class="proc-divider-line"><span class="proc-divider-label">Simulated</span></div>';
                divRow.appendChild(td);
            }
            fragment.appendChild(divRow);
        }

        let tr = rowMap[p.name];
        const isNew = !tr;

        if (isNew) {
            tr = document.createElement("tr");
            tr.dataset.proc = p.name;
            tr.className = "proc-row";
            for (let i = 0; i < 9; i++) tr.appendChild(document.createElement("td"));
        }

        const color = getColor(p.name);
        const badgeClass = PRIO_BADGES[p.priority] || "prio-badge prio-idle";
        const isFrozen = p.priority === "FROZEN";

        tr.style.borderLeftColor = color;
        tr.className = "proc-row" + (isFrozen ? " proc-row-frozen" : "");

        const cells = tr.children;

        const isInactive = isFrozen || (p.pid === 0 && (p.cpu_pct || 0) < 0.1);
        const dotClass = isInactive ? "proc-dot" : "proc-dot proc-dot-active";
        const dotHtml = '<span class="' + dotClass + '" style="background:' + color + '"></span>';
        if (cells[0].innerHTML !== dotHtml) cells[0].innerHTML = dotHtml;

        const nameHtml = '<span class="fw-bold">' + escHtml(p.name) + '</span>';
        if (cells[1].dataset.key !== p.name) {
            cells[1].innerHTML = nameHtml;
            cells[1].dataset.key = p.name;
        }

        cells[2].className = "text-end text-muted";
        const pidStr = p.pid > 0 ? "" + p.pid : (p.remote ? "remote" : "\u2014");
        if (cells[2].textContent !== pidStr) cells[2].textContent = pidStr;

        if (cells[3].dataset.prio !== p.priority) {
            cells[3].innerHTML = '<span class="' + badgeClass + '">' + escHtml(p.priority) + '</span>';
            cells[3].dataset.prio = p.priority;
            if (!isNew) {
                tr.classList.add("proc-row-flash");
                setTimeout(() => tr.classList.remove("proc-row-flash"), 800);
            }
        }

        cells[4].className = "text-end";
        if (!cells[4].querySelector(".proc-bar-wrap")) {
            cells[4].innerHTML =
                '<div class="proc-bar-wrap"><div class="proc-bar-bg"></div>' +
                '<div class="proc-bar-fill" data-bar="cpu"></div>' +
                '<span class="proc-bar-text" data-val="cpu"></span></div>';
        }

        cells[5].className = "text-end";
        if (!cells[5].querySelector(".proc-bar-wrap")) {
            cells[5].innerHTML =
                '<div class="proc-bar-wrap"><div class="proc-bar-bg"></div>' +
                '<div class="proc-bar-fill" data-bar="gpu"></div>' +
                '<span class="proc-bar-text" data-val="gpu"></span></div>';
        }

        cells[6].className = "text-end";
        if (!cells[6].querySelector(".proc-bar-wrap")) {
            cells[6].innerHTML =
                '<div class="proc-bar-wrap"><div class="proc-bar-bg"></div>' +
                '<div class="proc-bar-fill proc-bar-mem" data-bar="mem"></div>' +
                '<span class="proc-bar-text" data-val="mem"></span></div>';
        }

        cells[7].className = "text-end";
        if (!cells[7].querySelector(".proc-bar-wrap")) {
            cells[7].innerHTML =
                '<div class="proc-bar-wrap"><div class="proc-bar-bg"></div>' +
                '<div class="proc-bar-fill" data-bar="io"></div>' +
                '<span class="proc-bar-text" data-val="io"></span></div>';
        }

        const desc = (p.name === "export" && exportPhaseDesc)
                   ? exportPhaseDesc : (PROCESS_DESC[p.name] || "");
        const descKey = desc + "|" + (p.pid > 0 ? "1" : "0");
        if (cells[8].dataset.desc !== descKey) {
            var taskStyle = "";
            var taskCls = "";
            if (p.name === "export" && exportPhaseDesc) {
                taskCls = "text-info";
            } else if (p.pid > 0) {
                taskStyle = ' style="color:#111;font-weight:700"';
            } else {
                taskCls = "text-muted";
            }
            cells[8].innerHTML = '<small class="' + taskCls + '"' + taskStyle + '>' + escHtml(desc) + '</small>';
            cells[8].dataset.desc = descKey;
        }

        fragment.appendChild(tr);
    }

    tbody.querySelectorAll("tr[data-proc]").forEach(tr => {
        if (!activeNames.has(tr.dataset.proc)) tr.remove();
    });
    tbody.querySelectorAll("tr:not([data-proc])").forEach(tr => tr.remove());
    tbody.appendChild(fragment);
}

function renderProcessTableSmooth() {
    const tbody = document.getElementById("proc-table-body");
    if (!tbody) return;
    const rows = tbody.querySelectorAll("tr[data-proc]");

    const CPU_BAR_MAX = 250;
    const GPU_BAR_MAX = 100;
    const IO_BAR_MAX = 500;   /* 500 MB/s max for I/O bar scale */
    const MEM_BAR_MAX = 5000;

    rows.forEach(tr => {
        const name = tr.dataset.proc;
        const cpu = smoothGet("cpu_" + name, 0);
        const gpu = smoothGet("gpu_" + name, 0);
        const io = smoothGet("io_" + name, 0);
        const mem = smoothGet("mem_" + name, 0);
        const color = getColor(name);

        const cpuBar = tr.querySelector('[data-bar="cpu"]');
        const cpuVal = tr.querySelector('[data-val="cpu"]');
        if (cpuBar) {
            cpuBar.style.width = Math.min(cpu / CPU_BAR_MAX * 100, 100).toFixed(1) + "%";
            cpuBar.style.background = color;
        }
        if (cpuVal) {
            const txt = cpu.toFixed(1) + "%";
            if (cpuVal.textContent !== txt) {
                const now = performance.now();
                if (now - (parseFloat(cpuVal.dataset.t) || 0) > 500) {
                    cpuVal.textContent = txt;
                    cpuVal.dataset.t = now;
                }
            }
        }

        const gpuBar = tr.querySelector('[data-bar="gpu"]');
        const gpuVal = tr.querySelector('[data-val="gpu"]');
        if (gpuBar) {
            gpuBar.style.width = Math.min(gpu / GPU_BAR_MAX * 100, 100).toFixed(1) + "%";
            gpuBar.style.background = color;
        }
        if (gpuVal) {
            const txt = gpu < 0.1 ? "\u2014" : gpu.toFixed(0) + "%";
            if (gpuVal.textContent !== txt) {
                const now = performance.now();
                if (now - (parseFloat(gpuVal.dataset.t) || 0) > 500) {
                    gpuVal.textContent = txt;
                    gpuVal.dataset.t = now;
                }
            }
        }

        const ioBar = tr.querySelector('[data-bar="io"]');
        const ioVal = tr.querySelector('[data-val="io"]');
        if (ioBar) {
            ioBar.style.width = Math.min(io / IO_BAR_MAX * 100, 100).toFixed(1) + "%";
            ioBar.style.background = color;
        }
        if (ioVal) {
            const txt = io < 0.001 ? "\u2014"
                      : io < 1.0 ? (io * 1024).toFixed(0) + "K/s"
                      : io.toFixed(1) + "M/s";
            if (ioVal.textContent !== txt) {
                const now = performance.now();
                if (now - (parseFloat(ioVal.dataset.t) || 0) > 500) {
                    ioVal.textContent = txt;
                    ioVal.dataset.t = now;
                }
            }
        }

        const memBar = tr.querySelector('[data-bar="mem"]');
        const memVal = tr.querySelector('[data-val="mem"]');
        if (memBar) {
            memBar.style.width = Math.min(mem / MEM_BAR_MAX * 100, 100).toFixed(1) + "%";
            memBar.style.background = color;
        }
        if (memVal) {
            const txt = mem.toFixed(0) + "M";
            if (memVal.textContent !== txt) {
                const now = performance.now();
                if (now - (parseFloat(memVal.dataset.t) || 0) > 500) {
                    memVal.textContent = txt;
                    memVal.dataset.t = now;
                }
            }
        }

        const totalLoad = cpu + gpu + Math.min(io, 50);
        const glowAlpha = Math.min(totalLoad / 80, 0.15).toFixed(3);
        tr.style.background = totalLoad > 0.5 ?
            "rgba(" + hexToRgb(color) + "," + glowAlpha + ")" : "";
    });
}

// ── Log ────────────────────────────────────────────────────────────

function appendLog(data) {
    const msg = data.message || "";
    const ts = data.timestamp ? new Date(data.timestamp) : new Date();
    const timeStr = ts.toLocaleTimeString("en-GB", { hour12: false });

    let logType = "";
    const lower = msg.toLowerCase();
    if (lower.includes("incident") &&
        !lower.includes("documented")) logType = "log-incident";
    else if (lower.includes("documented") ||
             lower.includes("normalized")) logType = "log-resolve";
    else if (lower.includes("doors open") ||
             lower.includes("stop #") || lower.includes("bus stop")) logType = "log-stop";
    else if (lower.includes("moving") ||
             lower.includes("doors closed")) logType = "log-move";
    else if (lower.includes("braking")) logType = "log-brake";
    else if (msg.includes("\u2192")) logType = "log-priority";

    drmLogEntries.unshift({ time: timeStr, message: msg, type: logType });
    if (drmLogEntries.length > MAX_LOG_ENTRIES) drmLogEntries.pop();

    const container = document.getElementById("drm-log");
    if (!container) return;
    const placeholder = container.querySelector(".text-muted.p-3");
    if (placeholder) placeholder.remove();

    const div = document.createElement("div");
    div.className = "drm-log-entry " + logType + " drm-log-new";
    div.innerHTML = '<span class="drm-log-time">' + timeStr + '</span>' + escHtml(msg);
    container.insertBefore(div, container.firstChild);
    container.scrollTop = 0;

    requestAnimationFrame(() => {
        requestAnimationFrame(() => div.classList.remove("drm-log-new"));
    });

    while (container.children.length > MAX_LOG_ENTRIES) {
        container.removeChild(container.lastChild);
    }
}

// ── Scenarios ──────────────────────────────────────────────────────

function startScenario(id) {
    if (!mqttClient || !DEVICE_ID) {
        alert("MQTT not connected — waiting for first telemetry message");
        return;
    }
    mqttClient.publish(
        "telemetry/" + DEVICE_ID + "/drm/scenario/start",
        JSON.stringify({ scenario_id: id }),
        { qos: 1 }
    );
}

function stopScenario() {
    if (!mqttClient || !DEVICE_ID) return;
    mqttClient.publish(
        "telemetry/" + DEVICE_ID + "/drm/scenario/stop",
        "{}",
        { qos: 1 }
    );
    /* Immediately reset scenario panel UI (don't wait for server ack) */
    resetScenarioPanel();
}

/* Reset only scenario-specific UI: progress, buttons, context indicators.
   Resource bars and process table are NOT touched — they show live data. */
function resetScenarioPanel() {
    /* 1. Scenario progress & buttons */
    updateScenarioFromServer({ running: false });

    /* Check if reports exist — grey if none, blue if available */
    var reportBtn = document.getElementById("btn-event-report");
    if (reportBtn) {
        fetch("/api/events").then(function(r) { return r.json(); }).then(function(d) {
            if (d.count && d.count > 0) {
                reportBtn.className = "btn btn-primary btn-sm";
            } else {
                reportBtn.className = "btn btn-secondary btn-sm";
            }
        }).catch(function() {});
    }

    /* 2. Context indicators — reset to defaults */
    var doorsEl = document.getElementById("ctx-doors");
    if (doorsEl) doorsEl.innerHTML = '<span class="badge bg-success">CLOSED</span>';

    var motionEl = document.getElementById("ctx-motion");
    if (motionEl) { motionEl.textContent = "Stopped"; motionEl.className = "fw-bold text-secondary"; }

    var incEl = document.getElementById("ctx-incident");
    if (incEl) incEl.innerHTML = '<span class="badge bg-success">NONE</span>';

    var passEl = document.getElementById("ctx-passengers");
    if (passEl) { passEl.innerHTML = "ERR\u00a0-- IN\u00a0-- OUT\u00a0-- Salon\u00a0-- Accur\u00a0--%"; _countingPrevHtml = ""; }

    /* Smooth targets to zero so values decay naturally */
    smoothSet("speed", 0);
    smoothSet("accel", 0);

    /* 3. Footer stats stay as-is (uptime, priority changes keep accumulating) */
}

function updateScenarioFromServer(data) {
    scenarioLocal.running = data.running;
    scenarioLocal.name = data.name || "";
    scenarioLocal.scenario_id = data.scenario_id || 0;
    scenarioLocal.totalSec = data.total_sec || 1200;
    scenarioLocal.lastServerSec = data.elapsed_sec || 0;
    scenarioLocal.lastServerTime = performance.now() / 1000;

    const statusEl = document.getElementById("scenario-status");
    const progEl = document.getElementById("scenario-progress");
    const stopBtn = document.getElementById("btn-stop-scenario");
    if (!statusEl || !progEl || !stopBtn) return;

    if (!data.running) {
        statusEl.textContent = "No scenario";
        progEl.style.width = "0%";
        progEl.className = "progress-bar";
        stopBtn.disabled = true;
        document.querySelectorAll(".scenario-btn").forEach(btn => btn.classList.remove("active"));
    } else {
        stopBtn.disabled = false;
        document.querySelectorAll(".scenario-btn").forEach(btn => {
            const sid = parseInt(btn.getAttribute("data-id"));
            btn.classList.toggle("active", sid === data.scenario_id);
        });
        progEl.className = "progress-bar bg-primary progress-bar-striped progress-bar-animated";
    }

    /* Report button — always visible (grey=no reports, blue=has reports) */
    var reportBtn = document.getElementById("btn-event-report");
    var accDot = document.getElementById("accident-dot");

    /* GPS blinking + accident dot */
    if (!data.running) {
        /* Scenario stopped/completed — stop GPS blinking, reset accident dot */
        if (accDot) {
            accDot.classList.add("d-none");
            accDot._resolved = false;
            accDot._checking = false;
        }
        if (typeof setGpsBlinking === "function") setGpsBlinking(false);
    } else if (data.accident_triggered) {
        if (typeof setGpsBlinking === "function") setGpsBlinking(true);
        /* Show blinking dot + poll for report readiness */
        if (accDot && !accDot._resolved) {
            accDot.classList.remove("d-none");
            if (!accDot._checking) {
                accDot._checking = true;
                var checkInterval = setInterval(function() {
                    fetch("/api/events").then(function(r) { return r.json(); }).then(function(d) {
                        if (d.count && d.count > 0) {
                            accDot.classList.add("d-none");
                            accDot._resolved = true;
                            clearInterval(checkInterval);
                            if (reportBtn) reportBtn.className = "btn btn-primary btn-sm";
                        }
                    }).catch(function(){});
                }, 2000);
            }
        }
    } else {
        /* Different scenario running (not accident) — stop blinking */
        if (typeof setGpsBlinking === "function") setGpsBlinking(false);
    }
}

function renderScenarioSmooth() {
    if (!scenarioLocal.running) return;
    const now = performance.now() / 1000;
    const elapsed = Math.min(scenarioLocal.lastServerSec + (now - scenarioLocal.lastServerTime),
                             scenarioLocal.totalSec);
    const total = scenarioLocal.totalSec;
    const pct = (elapsed / total) * 100;

    const statusEl = document.getElementById("scenario-status");
    if (statusEl) {
        statusEl.innerHTML = '<span class="drm-scenario-active">' +
            escHtml(scenarioLocal.name || "Scenario") + '</span> ' +
            drmPad2(Math.floor(elapsed / 60)) + ":" + drmPad2(Math.floor(elapsed % 60)) +
            " / " + drmPad2(Math.floor(total / 60)) + ":" + drmPad2(total % 60);
    }

    const progEl = document.getElementById("scenario-progress");
    if (progEl) progEl.style.width = pct.toFixed(1) + "%";
}

// ── Counting state (passenger counter) ───────────────────────────

var _countingPrevHtml = "";  /* cache to avoid DOM thrash */

function handleCountingState(data) {
    const el = document.getElementById("ctx-passengers");
    if (!el) return;
    const totalIn = data.total_in || 0;
    const totalOut = data.total_out || 0;
    const salonCount = (data.salon_count != null) ? Math.max(0, data.salon_count) : Math.max(0, totalIn - totalOut);

    /* Error count: prefer C++ error_ids array; fallback to |in_error|+|out_error|
       Use explicit null checks — || treats 0 as falsy */
    var errorIds = data.error_ids || [];
    var errCount = errorIds.length;
    if (errCount === 0 && (data.in_error != null || data.out_error != null)) {
        errCount = Math.abs(data.in_error != null ? data.in_error : 0) +
                   Math.abs(data.out_error != null ? data.out_error : 0);
    }

    /* Accuracy = (total_blobs - errors) / total_blobs */
    const totalBlobs = totalIn + totalOut;
    const correctBlobs = Math.max(0, totalBlobs - errCount);
    const accNum = totalBlobs > 0 ? Math.min(100, 100 * correctBlobs / totalBlobs) : 0;
    const accStyle = accNum >= 98.5 ? "color:#4caf50"
                   : accNum >= 95   ? "color:#ffc107"
                   : totalBlobs > 0 ? "color:#f44336" : "color:#8a9199";
    const errStyle = errCount > 0 ? "color:#f44336" : "color:#8a9199";
    /* All inline — div already has monospace .72rem nowrap overflow:hidden */
    function pad(n, w) { var s = "" + n; while (s.length < w) s = "\u00a0" + s; return s; }
    var accStr = totalBlobs > 0 ? Math.round(accNum) + "%" : "--%";
    var html =
        '<span style="' + errStyle + '">ERR' + pad(errCount, 2) + '</span> ' +
        '<span style="color:#8a9199">IN' + pad(totalIn, 3) + '</span> ' +
        '<span style="color:#8a9199">OUT' + pad(totalOut, 3) + '</span> ' +
        '<b style="color:#17a2b8">Salon' + pad(salonCount, 3) + '</b> ' +
        '<span style="' + accStyle + '">Accur' + pad(accStr, 4) + '</span>';
    /* Only touch DOM if content actually changed — prevents reflow jitter */
    if (html !== _countingPrevHtml) {
        _countingPrevHtml = html;
        el.innerHTML = html;
    }
}

// ── Heartbeat indicator ───────────────────────────────────────────

function renderDrmHeartbeat() {
    const el = document.getElementById("mqtt-status");
    if (!el || !drmLastDataTime) return;
    const age = performance.now() - drmLastDataTime;
    if (age < 500) {
        el.style.boxShadow = "0 0 8px rgba(25,135,84,0.8)";
    } else {
        el.style.boxShadow = "";
    }
}

// ── Animation loop ─────────────────────────────────────────────────

var drmTabVisible = false;

function drmAnimationLoop(timestamp) {
    requestAnimationFrame(drmAnimationLoop);

    /* Skip rendering when DRM tab is hidden — saves CPU */
    if (!drmTabVisible) return;

    const dt = drmLastRenderTime ? (timestamp - drmLastRenderTime) / 1000 : 0.016;
    drmLastRenderTime = timestamp;

    smoothTick(dt);

    try { renderContextSmooth(); } catch(e) { /* silent */ }
    try { renderCpuBar(); } catch(e) { /* silent */ }
    try { renderGpuBar(); } catch(e) { /* silent */ }
    try { renderRamBar(); } catch(e) { /* silent */ }
    try { renderProcessTableSmooth(); } catch(e) { /* silent */ }
    try { renderScenarioSmooth(); } catch(e) { /* silent */ }
    try { renderDrmHeartbeat(); } catch(e) { /* silent */ }
}

// ── Full DRM+Counting reset (called on system Stop) ────────────────

function resetDrmPanel() {
    /* 1. Process table — clear all rows */
    var tbody = document.getElementById("proc-table-body");
    if (tbody) tbody.innerHTML = "";

    /* 2. Resource summary bars — remove built flag so they rebuild on next data */
    ["drm-cpu-bar", "gpu-summary-bar", "ram-summary-bar"].forEach(function(id) {
        var el = document.getElementById(id);
        if (el) { el.innerHTML = ""; delete el.dataset.built; }
    });
    var cpuLeg = document.getElementById("drm-cpu-legend");
    if (cpuLeg) { cpuLeg.innerHTML = ""; delete cpuLeg.dataset.built; }
    var cpuTotal = document.getElementById("drm-cpu-total");
    if (cpuTotal) cpuTotal.textContent = "--";
    var gpuTotal = document.getElementById("gpu-total");
    if (gpuTotal) gpuTotal.textContent = "--";
    var ramTotal = document.getElementById("ram-total");
    if (ramTotal) ramTotal.textContent = "--";

    /* 3. Scenario panel */
    resetScenarioPanel();

    /* 4. Context card — reset all indicators */
    var doorsEl = document.getElementById("ctx-doors");
    if (doorsEl) doorsEl.innerHTML = "";
    var motionEl = document.getElementById("ctx-motion");
    if (motionEl) { motionEl.textContent = "--"; motionEl.className = "fw-bold text-secondary"; }
    var incEl = document.getElementById("ctx-incident");
    if (incEl) incEl.innerHTML = "";
    var passEl = document.getElementById("ctx-passengers");
    if (passEl) { passEl.innerHTML = "ERR\u00a0-- IN\u00a0-- OUT\u00a0-- Salon\u00a0-- Accur\u00a0--%"; _countingPrevHtml = ""; }
    var speedEl = document.getElementById("ctx-speed");
    if (speedEl) speedEl.textContent = "--";
    var accelEl = document.getElementById("ctx-accel");
    if (accelEl) accelEl.textContent = "--";
    var uptimeEl = document.getElementById("ctx-uptime");
    if (uptimeEl) uptimeEl.textContent = "--:--:--";
    var prioEl = document.getElementById("ctx-prio-changes");
    if (prioEl) prioEl.textContent = "--";
    var incCntEl = document.getElementById("ctx-inc-count");
    if (incCntEl) incCntEl.textContent = "--";

    /* 5. Close counting view if open, reset numbering for new scenario */
    if (_countingViewOpen) toggleCountingView();
    _countingBlobs = [];
    _countingErrorCircles = [];
    _countingNextId = 1;
    _countingPrevIn = 0;
    _countingPrevOut = 0;
    _countingIdMap = {};
    _countingIdNext = 1;
    _countingTracks = [];
    _countingLineY = 0;
    _countingLastState = null;

    /* 6. DRM log — preserve across reconnects */

    /* 7. Process count badge */
    var procBadge = document.getElementById("proc-count-badge");
    if (procBadge) procBadge.textContent = "--";

    /* 7. Clear internal state (keep log entries) */
    drmState = null;
    drmProcesses = [];
    smoothValues = {};
}

// ── Utilities ──────────────────────────────────────────────────────

function drmPad2(n) { return n < 10 ? "0" + n : "" + n; }

function escHtml(s) {
    const div = document.createElement("div");
    div.textContent = s;
    return div.innerHTML;
}

function hexToRgb(hex) {
    const r = parseInt(hex.slice(1, 3), 16);
    const g = parseInt(hex.slice(3, 5), 16);
    const b = parseInt(hex.slice(5, 7), 16);
    return r + "," + g + "," + b;
}

// ── Export phase tracking (called by dashboard.js) ─────────────────

function updateExportPhase(data) {
    if (data.status === "completed" || data.status === "error") {
        exportPhaseDesc = "";
    } else {
        exportPhaseDesc = EXPORT_PHASE_DESC[data.status] || "";
    }
    /* Force table re-render so description updates immediately */
    patchProcessTable();

    /* Track incident video export progress */
    var rid = data.request_id;
    if (rid && _incidentExportIds[rid] !== undefined && _incidentExportIds[rid] === "pending") {
        if (data.status === "completed" || data.status === "error") {
            _incidentExportIds[rid] = data.status;
            _incidentExportDone++;
            var btn = document.getElementById("btn-save-video");
            var statusEl = document.getElementById("incident-save-status");
            if (_incidentExportDone >= _incidentExportTotal) {
                /* All done */
                _incidentVideoSaved = true;
                if (btn) { btn.textContent = "Already Saved"; btn.className = "btn btn-secondary btn-sm"; }
                var errors = Object.values(_incidentExportIds).filter(function(s) { return s === "error"; }).length;
                if (statusEl) {
                    statusEl.textContent = errors > 0
                        ? (_incidentExportTotal - errors) + " saved, " + errors + " failed"
                        : _incidentExportTotal + " video(s) saved";
                }
                refreshDrmVideoList();
            } else {
                if (btn) btn.textContent = "Exporting " + _incidentExportDone + "/" + _incidentExportTotal + "...";
            }
        }
    }
}

// ── Event Report (Black Box) ───────────────────────────────────────

var evtChartAccel = null, evtChartGyro = null, evtChartSpeed = null;
var _incidentReportSaved = false;
var _incidentVideoSaved = false;
var _incidentVideoMode = false;  /* true when camera grid is visible */
var _incidentSelectedCams = {};  /* cam_id -> true */
var _incidentEventData = null;   /* stored event JSON for video export timing */
var _incidentExportIds = {};     /* request_id -> "pending"|"completed"|"error" */
var _incidentExportTotal = 0;
var _incidentExportDone = 0;

/* Refresh report/video lists when modal closes (export may still be running in background) */
document.addEventListener("DOMContentLoaded", function() {
    var modalEl = document.getElementById("eventReportModal");
    if (modalEl) {
        modalEl.addEventListener("hidden.bs.modal", function() {
            refreshDrmReportList();
            refreshDrmVideoList();
        });
    }
});

function openEventReport() {
    /* Reset state for this modal session */
    _incidentReportSaved = false;
    _incidentVideoSaved = false;
    _incidentVideoMode = false;
    _incidentSelectedCams = {};
    _incidentEventData = null;

    var btnSave = document.getElementById("btn-save-report");
    var btnVideo = document.getElementById("btn-save-video");
    btnSave.disabled = true;
    btnSave.textContent = "Save Report";
    btnSave.className = "btn btn-success btn-sm";
    btnVideo.disabled = true;
    btnVideo.textContent = "Save Video Report";
    btnVideo.className = "btn btn-primary btn-sm";
    document.getElementById("incident-save-status").textContent = "";
    document.getElementById("incident-cam-panel").classList.add("d-none");

    /* Build camera grid */
    var grid = document.getElementById("incident-cam-grid");
    grid.innerHTML = "";
    for (var c = 1; c <= 20; c++) {
        var btn = document.createElement("button");
        btn.className = "btn btn-outline-secondary btn-sm";
        btn.style.cssText = "width:48px;height:38px;font-size:.75rem;padding:0";
        btn.textContent = "Cam " + c;
        btn.dataset.cam = c;
        btn.onclick = function() { toggleIncidentCam(this); };
        grid.appendChild(btn);
    }

    var modal = new bootstrap.Modal(document.getElementById("eventReportModal"));
    modal.show();

    document.getElementById("eventReportLoading").classList.remove("d-none");
    document.getElementById("eventReportContent").classList.add("d-none");

    /* Load briefs for dropdown */
    fetch("/api/events/briefs").then(function(r) { return r.json(); }).then(function(briefs) {
        if (!briefs || briefs.length === 0) {
            document.getElementById("eventReportLoading").innerHTML =
                '<p class="text-warning">No incident reports yet. Events appear after event recorder triggers.</p>';
            return;
        }

        /* Show content with selector but hide charts */
        document.getElementById("eventReportLoading").classList.add("d-none");
        document.getElementById("eventReportContent").classList.remove("d-none");
        hideEventCharts();

        /* Populate dropdown — newest first */
        briefs.sort(function(a, b) { return (b.trigger_wall_sec || 0) - (a.trigger_wall_sec || 0); });
        var sel = document.getElementById("evt-selector");
        sel.innerHTML = '<option value="" selected>-- Select incident --</option>';
        briefs.forEach(function(b) {
            var opt = document.createElement("option");
            opt.value = b.index;
            var dt = b.trigger_wall_sec ? new Date(b.trigger_wall_sec * 1000) : null;
            var dateStr = dt ? fmtDate(dt.getTime()) + " " + fmtTimeMs(dt.getTime()) : "---";
            opt.textContent = b.trigger_type + "  sev:" + b.severity + "  " + dateStr;
            sel.appendChild(opt);
        });

        sel.onchange = function() {
            sel.size = 1; /* collapse after selection */
            var hint = document.getElementById("evt-select-hint");
            if (hint) hint.classList.add("d-none");
            if (!sel.value) {
                hideEventCharts();
                btnSave.disabled = true;
                btnVideo.disabled = true;
                return;
            }
            loadAndRenderEvent(parseInt(sel.value));
        };

        /* Auto-open dropdown + show hint */
        sel.size = briefs.length + 1;
        sel.focus();
        var hint = document.getElementById("evt-select-hint");
        if (hint) hint.classList.remove("d-none");
    }).catch(function(err) {
        document.getElementById("eventReportLoading").innerHTML =
            '<p class="text-danger">Error loading incidents: ' + escHtml(err.message) + '</p>';
    });
}

function hideEventCharts() {
    var charts = document.getElementById("evt-charts-area");
    if (charts) charts.classList.add("d-none");
    /* Clear summary fields */
    ["evt-type-badge","evt-date","evt-bus-id","evt-interval",
     "evt-severity","evt-duration","evt-pre","evt-post","evt-rate"]
        .forEach(function(id) {
            var el = document.getElementById(id);
            if (el) el.textContent = "--";
        });
}

function loadAndRenderEvent(idx) {
    _lastEventIdx = idx;
    var btnSave = document.getElementById("btn-save-report");
    var btnVideo = document.getElementById("btn-save-video");

    document.getElementById("incident-save-status").textContent = "Loading...";
    btnSave.disabled = true;
    btnVideo.disabled = true;

    fetch("/api/events/" + idx).then(function(r) { return r.json(); }).then(function(evt) {
        if (!evt || !evt.samples) {
            document.getElementById("incident-save-status").textContent = "No data";
            return;
        }
        _incidentEventData = evt;
        _incidentReportSaved = false;
        _incidentVideoSaved = false;
        _incidentVideoMode = false;
        btnSave.disabled = false;
        btnSave.textContent = "Save Report";
        btnSave.className = "btn btn-success btn-sm";
        btnVideo.disabled = false;
        btnVideo.textContent = "Save Video Report";
        btnVideo.className = "btn btn-primary btn-sm";
        document.getElementById("incident-save-status").textContent = "";
        document.getElementById("incident-cam-panel").classList.add("d-none");

        var charts = document.getElementById("evt-charts-area");
        if (charts) charts.classList.remove("d-none");
        renderEventReport(evt);
    }).catch(function(err) {
        document.getElementById("incident-save-status").textContent = "Error: " + err.message;
    });
}

function toggleIncidentCam(btn) {
    var cam = parseInt(btn.dataset.cam);
    if (_incidentSelectedCams[cam]) {
        delete _incidentSelectedCams[cam];
        btn.className = "btn btn-outline-secondary btn-sm";
    } else {
        _incidentSelectedCams[cam] = true;
        btn.className = "btn btn-info btn-sm";
    }
}

function incidentSaveReport() {
    if (_incidentReportSaved) return;
    var btn = document.getElementById("btn-save-report");
    btn.disabled = true;
    btn.textContent = "Saving...";

    fetch("/api/events/" + _lastEventIdx + "/save", { method: "POST" })
        .then(function(r) { return r.json(); })
        .then(function(data) {
            _incidentReportSaved = true;
            btn.textContent = "Already Saved";
            btn.className = "btn btn-secondary btn-sm";
            refreshDrmReportList();
        })
        .catch(function(err) {
            btn.disabled = false;
            btn.textContent = "Save Report";
            document.getElementById("incident-save-status").textContent = "Error: " + err.message;
        });
}

function incidentSaveWithVideo() {
    if (_incidentVideoSaved) return;

    var btn = document.getElementById("btn-save-video");
    var camPanel = document.getElementById("incident-cam-panel");

    if (!_incidentVideoMode) {
        /* First click: show camera grid, highlight button */
        _incidentVideoMode = true;
        btn.className = "btn btn-warning btn-sm";
        btn.textContent = "Confirm & Export";
        camPanel.classList.remove("d-none");
        return;
    }

    /* Second click: export selected cameras */
    var cams = Object.keys(_incidentSelectedCams).map(Number);
    if (cams.length === 0) {
        document.getElementById("incident-save-status").textContent = "Select at least one camera!";
        return;
    }

    btn.disabled = true;
    btn.textContent = "Exporting...";

    /* Export video only — report is saved separately via Save Report button */
    (function() {
        /* Compute time range from event metadata.
           Use trigger_wall_sec + fixed 30s pre / 20s post window.
           Video exists in ring buffer regardless of IMU sample count. */
        var evt = _incidentEventData;
        var startMs, endMs;
        if (evt && evt.trigger_wall_sec) {
            var triggerMs = evt.trigger_wall_sec * 1000;
            startMs = triggerMs - 30000;
            endMs = triggerMs + 20000;
        } else {
            startMs = Date.now() - 30000;
            endMs = Date.now();
        }
        /* Round to TL_SLOT_MS (10ms) — video_export requires aligned range */
        startMs = Math.floor(startMs / 10) * 10;
        endMs = Math.ceil(endMs / 10) * 10;

        /* Send MQTT export requests for each selected camera */
        if (!mqttClient || !mqttClient.connected || !DEVICE_ID) {
            document.getElementById("incident-save-status").textContent = "MQTT not connected!";
            btn.disabled = false;
            btn.textContent = "Confirm & Export";
            return;
        }

        _incidentExportIds = {};
        _incidentExportTotal = cams.length;
        _incidentExportDone = 0;

        cams.forEach(function(cam) {
            var reqId = "incident-cam" + cam + "-" + Date.now();
            _incidentExportIds[reqId] = "pending";
            var request = {
                request_id: reqId,
                camera_id: cam - 1,
                start_ms: startMs,
                end_ms: endMs,
                codec: "h265",
                crf: 28,
                output_prefix: "incident_cam",
                incident_time: evt.trigger_wall_sec || 0,
                // Destination is configured on the recorder (EXPORT_UPLOAD_*)
                upload: { path: "incident_video/" }
            };
            mqttClient.publish(
                "telemetry/" + DEVICE_ID + "/export/request",
                JSON.stringify(request),
                { qos: 1 }
            );
        });

        btn.disabled = true;
        btn.textContent = "Exporting 0/" + _incidentExportTotal + "...";
        btn.className = "btn btn-warning btn-sm";
        camPanel.classList.add("d-none");
        document.getElementById("incident-save-status").textContent =
            "Exporting " + _incidentExportTotal + " camera(s)...";
    })();
}

function fmtTimeMs(ms) {
    var d = new Date(ms);
    var hh = String(d.getHours()).padStart(2, "0");
    var mm = String(d.getMinutes()).padStart(2, "0");
    var ss = String(d.getSeconds()).padStart(2, "0");
    var ms3 = String(d.getMilliseconds()).padStart(3, "0");
    return hh + ":" + mm + ":" + ss + "." + ms3;
}

function fmtDate(ms) {
    var d = new Date(ms);
    return String(d.getDate()).padStart(2, "0") + "." +
           String(d.getMonth() + 1).padStart(2, "0") + "." +
           d.getFullYear();
}

// Convert daemon-internal monotonic ms to wall clock ms using trigger_wall_sec anchor.
function monoToWallMs(monoMs, triggerMonoMs, triggerWallSec) {
    if (!triggerWallSec) return monoMs; // fallback for old data
    return triggerWallSec * 1000 + (monoMs - triggerMonoMs);
}

function renderEventReport(evt) {
    document.getElementById("eventReportLoading").classList.add("d-none");
    document.getElementById("eventReportContent").classList.remove("d-none");

    /* Wall clock conversion */
    var wallSec = evt.trigger_wall_sec || 0;
    var monoMs = evt.trigger_time_ms;
    var triggerMs = monoToWallMs(monoMs, monoMs, wallSec);
    var preSec = evt.pre_seconds || 30;
    var postSec = evt.post_seconds || 20;
    var startMs = triggerMs - preSec * 1000;
    var endMs = triggerMs + postSec * 1000;
    var busId = typeof DEVICE_ID !== "undefined" && DEVICE_ID ? DEVICE_ID : "Unknown";

    document.getElementById("evt-type-badge").textContent = evt.trigger_type;
    var dateEl = document.getElementById("evt-date");
    if (dateEl) dateEl.textContent = fmtDate(triggerMs);
    var busEl = document.getElementById("evt-bus-id");
    if (busEl) busEl.textContent = busId;
    var intEl = document.getElementById("evt-interval");
    if (intEl) intEl.textContent = fmtTimeMs(startMs) + " \u2014 " + fmtTimeMs(endMs);
    document.getElementById("evt-severity").textContent = evt.severity;
    document.getElementById("evt-duration").textContent = evt.duration_sec.toFixed(1);
    document.getElementById("evt-pre").textContent = evt.pre_samples;
    document.getElementById("evt-post").textContent = evt.post_samples;
    document.getElementById("evt-rate").textContent = evt.sample_rate_hz;

    /* Build data arrays */
    var step = Math.max(1, Math.floor(evt.samples.length / 800));
    var labels = [], axData = [], ayData = [], spdData = [];
    var triggerLabel = fmtTimeMs(triggerMs);

    for (var i = 0; i < evt.samples.length; i += step) {
        var s = evt.samples[i];
        labels.push(fmtTimeMs(monoToWallMs(s.t, monoMs, wallSec)));
        axData.push(s.ax / 9.81);
        ayData.push(s.ay / 9.81);
        spdData.push(s.speed * 1.60934);
    }

    /* Compute Y-axis ranges with padding */
    function yRange(arr, unit) {
        var mn = Math.min.apply(null, arr), mx = Math.max.apply(null, arr);
        var pad = Math.max(0.5, (mx - mn) * 0.15);
        return { min: Math.floor((mn - pad) * 10) / 10, max: Math.ceil((mx + pad) * 10) / 10 };
    }
    var axRange = yRange(axData);
    var ayRange = yRange(ayData);
    var spdRange = yRange(spdData);
    spdRange.min = Math.max(0, spdRange.min);

    /* Find trigger annotation index */
    var triggerAnnotation = {
        type: "line", xMin: triggerLabel, xMax: triggerLabel,
        borderColor: "#ff0000", borderWidth: 2, borderDash: [6, 3],
        label: { display: true, content: "TRIGGER", color: "#ff0000",
                 font: { size: 10, weight: "bold" }, position: "start" }
    };

    function makeOpts(title, yLabel, range) {
        return {
            responsive: true, animation: false, maintainAspectRatio: false,
            plugins: {
                legend: { display: false },
                title: { display: true, text: title, color: "#ddd", font: { size: 13 } },
                annotation: { annotations: { triggerLine: triggerAnnotation } }
            },
            scales: {
                x: {
                    ticks: {
                        color: "#aaa", font: { size: 9 }, maxRotation: 0,
                        callback: function(val, idx) {
                            /* Show ~1 tick per second */
                            var totalTicks = this.chart.data.labels.length;
                            var ticksPerSec = evt.sample_rate_hz / step;
                            var every = Math.max(1, Math.round(ticksPerSec));
                            return (idx % every === 0) ? this.getLabelForValue(val) : "";
                        }
                    },
                    title: { display: false }
                },
                y: {
                    min: range.min, max: range.max,
                    ticks: { color: "#aaa", font: { size: 10 } },
                    title: { display: true, text: yLabel, color: "#aaa", font: { size: 11 } }
                }
            }
        };
    }

    function makeDs(label, data, color) {
        return { label: label, data: data, borderColor: color, borderWidth: 1.5,
                 pointRadius: 0, fill: false, tension: 0.1 };
    }

    /* Destroy old charts */
    if (evtChartAccel) evtChartAccel.destroy();
    if (evtChartGyro) evtChartGyro.destroy();
    if (evtChartSpeed) evtChartSpeed.destroy();

    evtChartAccel = new Chart(document.getElementById("evt-chart-accel"), {
        type: "line",
        data: { labels: labels, datasets: [makeDs("AX (g)", axData, "#ff4444")] },
        options: makeOpts("Longitudinal Acceleration AX (g)  \u2014  " + fmtDate(triggerMs) + "  Bus: " + busId, "g", axRange)
    });

    evtChartGyro = new Chart(document.getElementById("evt-chart-gyro"), {
        type: "line",
        data: { labels: labels, datasets: [makeDs("AY (g)", ayData, "#44cc44")] },
        options: makeOpts("Lateral Acceleration AY (g)  \u2014  " + fmtDate(triggerMs) + "  Bus: " + busId, "g", ayRange)
    });

    evtChartSpeed = new Chart(document.getElementById("evt-chart-speed"), {
        type: "line",
        data: { labels: labels, datasets: [makeDs("Speed (km/h)", spdData, "#ffdd44")] },
        options: makeOpts("Speed (km/h)  \u2014  " + fmtDate(triggerMs) + "  Bus: " + busId, "km/h", spdRange)
    });
}

function deleteEventReport(name) {
    fetch("/api/event-reports/" + encodeURIComponent(name), {
        method: "DELETE",
        headers: { "X-Requested-With": "XMLHttpRequest" }
    }).then(function() { refreshDrmReportList(); });
}

// ── DRM report list (inline in scenario section) ────────────────────

function fmtUnixDate(epochSec) {
    var d = new Date(epochSec * 1000);
    if (isNaN(d.getTime())) return "—";
    var dd = String(d.getDate()).padStart(2, "0");
    var mm = String(d.getMonth() + 1).padStart(2, "0");
    var yyyy = d.getFullYear();
    var hh = String(d.getHours()).padStart(2, "0");
    var mi = String(d.getMinutes()).padStart(2, "0");
    var ss = String(d.getSeconds()).padStart(2, "0");
    return dd + "." + mm + "." + yyyy + " " + hh + ":" + mi + ":" + ss;
}

function refreshDrmReportList() {
    var el = document.getElementById("drm-report-list");
    if (!el) return;
    fetch("/api/event-reports").then(function(r) { return r.json(); }).then(function(files) {
        if (!files || files.length === 0) {
            el.innerHTML = '<span class="text-muted" style="font-size:.8rem">No reports</span>';
            return;
        }
        var html = '<table class="table table-sm table-dark mb-0" style="font-size:.8rem;white-space:nowrap">'
            + '<thead><tr><th>File</th><th>Date / Time</th><th></th><th></th></tr></thead><tbody>';
        files.forEach(function(f) {
            html += '<tr>'
                + '<td class="text-info text-truncate" style="max-width:180px">' + escHtml(f.name) + '</td>'
                + '<td class="text-muted text-nowrap">' + fmtUnixDate(f.mtime) + '</td>'
                + '<td><a href="/exports/incident_reports/' + encodeURIComponent(f.name) + '" class="btn btn-outline-info btn-sm py-0 px-1" '
                + 'style="font-size:.7rem" download>Save</a></td>'
                + '<td><button class="btn btn-outline-danger btn-sm py-0 px-1" style="font-size:.7rem" '
                + 'onclick="deleteDrmReport(\'' + escHtml(f.name) + '\')">Delete</button></td>'
                + '</tr>';
        });
        html += '</tbody></table>';
        el.innerHTML = html;
    }).catch(function() {});
}

function deleteDrmReport(name) {
    fetch("/api/event-reports/" + encodeURIComponent(name), {
        method: "DELETE",
        headers: { "X-Requested-With": "XMLHttpRequest" }
    }).then(function() {
        refreshDrmReportList();
    });
}

// ── DRM incident video list ─────────────────────────────────────────

function refreshDrmVideoList() {
    var el = document.getElementById("drm-video-list");
    if (!el) return;
    fetch("/api/incident-videos").then(function(r) { return r.json(); }).then(function(files) {
        if (!files || files.length === 0) {
            el.innerHTML = '<span class="text-muted" style="font-size:.8rem">No videos</span>';
            return;
        }
        var html = '<table class="table table-sm table-dark mb-0" style="font-size:.8rem;white-space:nowrap">'
            + '<thead><tr><th>File</th><th class="text-end" style="width:60px;padding-right:12px">MB</th><th style="padding-left:12px">Date / Time</th><th></th><th></th></tr></thead><tbody>';
        files.forEach(function(f) {
            var dtStr = f.mtime ? fmtUnixDate(f.mtime) : "—";
            var sizeMb = (typeof f.size_mb === "number") ? f.size_mb.toFixed(1) : "—";
            html += '<tr>'
                + '<td class="text-info text-truncate" style="max-width:180px">' + escHtml(f.name) + '</td>'
                + '<td class="text-end text-white" style="padding-right:12px">' + sizeMb + '</td>'
                + '<td class="text-muted text-nowrap" style="padding-left:12px">' + dtStr + '</td>'
                + '<td><a href="/exports/incident_video/' + encodeURIComponent(f.name) + '" class="btn btn-outline-info btn-sm py-0 px-1" '
                + 'style="font-size:.7rem" download>Save</a></td>'
                + '<td><button class="btn btn-outline-danger btn-sm py-0 px-1" style="font-size:.7rem" '
                + 'onclick="deleteDrmVideo(\'' + escHtml(f.name) + '\')">Delete</button></td>'
                + '</tr>';
        });
        html += '</tbody></table>';
        el.innerHTML = html;
    }).catch(function() {});
}

function deleteDrmVideo(name) {
    fetch("/api/incident-videos/" + encodeURIComponent(name), {
        method: "DELETE",
        headers: { "X-Requested-With": "XMLHttpRequest" }
    }).then(function() {
        refreshDrmVideoList();
    });
}

// ── Init (called by dashboard.js) ──────────────────────────────────

function initDRM() {
    requestAnimationFrame(drmAnimationLoop);
    refreshDrmReportList();
    refreshDrmVideoList();
    var _drmReportTimer = setInterval(refreshDrmReportList, 30000);
    var _drmVideoTimer = setInterval(refreshDrmVideoList, 30000);
    window.addEventListener("beforeunload", function() {
        clearInterval(_drmReportTimer);
        clearInterval(_drmVideoTimer);
    });

    /* Track DRM tab visibility to skip rendering when hidden */
    var drmBtn = document.getElementById("tab-btn-drm");
    if (drmBtn) {
        drmBtn.addEventListener("shown.bs.tab", function() { drmTabVisible = true; drmLastRenderTime = 0; });
        drmBtn.addEventListener("hidden.bs.tab", function() { drmTabVisible = false; });
    }
}

// ── Counting View — passenger blob visualization ─────────────────

var _countingViewOpen = false;
var _countingAnimId = null;
var _countingBlobs = [];      // simulated blob objects (kept for crossing animations)
var _countingErrorCircles = []; // erroneous crossing circles on bench
var _countingNextId = 1;
var _countingLastState = null; // last counting/state data
var _countingPrevIn = 0;
var _countingPrevOut = 0;
var _countingTracks = [];     // real track positions from C++ [{id,x,y,c,d,s}]
var _countingLineY = 0;       // counting line Y in mm (from C++)
var _countingIdMap = {};       // track_id → sequential display number
var _countingIdNext = 1;      // next display number to assign

var CV_W = 368, CV_H = 276;  // logical canvas resolution (+15%)

/* Check if error IDs from C++ differ from current bench */
function _countingErrorIdsChanged(newIds) {
    for (var i = 0; i < _countingErrorCircles.length; i++) {
        var expected = (i < newIds.length) ? newIds[i] : "#";
        if (_countingErrorCircles[i].id !== expected) return true;
    }
    return false;
}
var CV_LINE_Y = 0.5;         // crossing line at 50% height
var CV_BLOB_COLORS = ["#4fc3f7","#81c784","#ffb74d","#ba68c8","#e57373","#64b5f6","#aed581","#fff176"];

function toggleCountingView() {
    var btn = document.getElementById("btn-counting-view");
    var closeBtn = document.getElementById("counting-close-btn");
    if (!btn) return;

    _countingViewOpen = !_countingViewOpen;

    if (_countingViewOpen) {
        if (closeBtn) closeBtn.style.display = "block";
        btn.innerHTML = '<span style="background:#6c757d;color:#fff;padding:2px 8px;border-radius:4px;font-size:.7rem">Close view</span>';
        _countingBlobs = [];
        _countingLastTime = 0;
        /* Error bench + tracks + line_y are already up-to-date from
           handleCountingViewState() which accumulates state continuously.
           Just make sure error circles are fully visible when opening. */
        for (var ei = 0; ei < _countingErrorCircles.length; ei++) {
            _countingErrorCircles[ei].alpha = 1.0;
            _countingErrorCircles[ei].targetAlpha = 1.0;
        }
        initCountingCanvas();
        _countingAnimId = requestAnimationFrame(countingAnimLoop);
    } else {
        if (closeBtn) closeBtn.style.display = "none";
        btn.innerHTML = '<span style="background:#0d6efd;color:#fff;padding:2px 8px;border-radius:4px;font-size:.7rem">Counting view</span>';
        _countingBlobs = [];
        /* NOTE: do NOT clear _countingErrorCircles here — state accumulates regardless of view */
        if (_countingAnimId) { cancelAnimationFrame(_countingAnimId); _countingAnimId = null; }
        /* Clear canvas */
        var canvas = document.getElementById("counting-canvas");
        if (canvas) {
            var ctx = canvas.getContext("2d");
            ctx.clearRect(0, 0, canvas.width, canvas.height);
        }
    }
}

function initCountingCanvas() {
    var canvas = document.getElementById("counting-canvas");
    if (!canvas) return;
    /* Match logical canvas size to CSS display size — prevents elliptical blobs */
    var rect = canvas.getBoundingClientRect();
    CV_W = Math.round(rect.width) || 368;
    CV_H = Math.round(rect.height) || 276;
    canvas.width = CV_W;
    canvas.height = CV_H;
}

/* Called from dashboard.js handleDrmMessage for counting/state.
   ALWAYS accumulates state regardless of _countingViewOpen so that
   opening the view mid-scenario shows the correct picture. */
function handleCountingViewState(data) {
    _countingPrevIn = data.total_in || 0;
    _countingPrevOut = data.total_out || 0;

    /* Store real track positions from C++ (id = sequential display number) */
    _countingTracks = data.tracks || [];
    if (data.line_y != null) _countingLineY = data.line_y;

    /* Sync error bench with C++ error_ids (seq_nums of erroneous crossings).
       Rebuild bench completely each update to keep IDs in sync. */
    var errorIds = data.error_ids || [];
    var errTotal = errorIds.length;
    /* Fallback: if error_ids empty but in_error/out_error indicate errors */
    if (errTotal === 0 && (data.in_error != null || data.out_error != null)) {
        errTotal = Math.abs(data.in_error != null ? data.in_error : 0) +
                   Math.abs(data.out_error != null ? data.out_error : 0);
    }
    /* Rebuild bench — always keep IDs fresh from C++ */
    if (_countingErrorCircles.length !== errTotal || _countingErrorIdsChanged(errorIds)) {
        var oldAlphas = _countingErrorCircles.map(function(c) { return c.alpha; });
        _countingErrorCircles = [];
        for (var ei = 0; ei < errTotal; ei++) {
            _countingErrorCircles.push({
                id: (ei < errorIds.length) ? errorIds[ei] : "#",
                color: "#e57373",
                alpha: (ei < oldAlphas.length) ? oldAlphas[ei] : 0,
                targetAlpha: 1.0
            });
        }
    }

    _countingLastState = data;
}

function spawnCountingBlob(dir) {
    var x = 40 + Math.random() * (CV_W - 110);  /* leave room for error column on right */
    var y, vy;
    if (dir === "in") {
        y = -15;
        vy = 40 + Math.random() * 30;
    } else {
        y = CV_H + 15;
        vy = -(40 + Math.random() * 30);
    }
    var r = 10 + Math.random() * 6;
    _countingBlobs.push({
        id: _countingNextId++,
        x: x, y: y, vx: (Math.random() - 0.5) * 6, vy: vy,
        r: r, dir: dir, crossed: false,
        color: CV_BLOB_COLORS[Math.floor(Math.random() * CV_BLOB_COLORS.length)],
        alpha: 1.0
    });
}

var _countingLastTime = 0;

function countingAnimLoop(ts) {
    if (!_countingViewOpen) return;
    _countingAnimId = requestAnimationFrame(countingAnimLoop);

    var dt = _countingLastTime ? Math.min((ts - _countingLastTime) / 1000, 0.05) : 0.016;
    _countingLastTime = ts;

    var canvas = document.getElementById("counting-canvas");
    if (!canvas) return;

    /* Keep canvas logical size in sync with display size (handles resize, initial 0-height) */
    var rect = canvas.getBoundingClientRect();
    var rw = Math.round(rect.width) || 368;
    var rh = Math.round(rect.height) || 276;
    if (canvas.width !== rw || canvas.height !== rh) {
        CV_W = rw; CV_H = rh;
        canvas.width = CV_W; canvas.height = CV_H;
    }

    var ctx = canvas.getContext("2d");

    /* World→canvas coordinate mapping.
       C++ world: x_mm ≈ -600..600, y_mm ≈ -1000..1000, line at y=0.
       Canvas: 0..CV_W (left to right), 0..CV_H (top = inside bus, bottom = outside).
       Leave 36px on right for error bench. */
    var fieldW = CV_W - 40;  /* usable width (minus bench) */
    var WORLD_X_RANGE = 1200; /* -600..600 mm */
    var WORLD_Y_RANGE = 2000; /* -1000..1000 mm */
    var scaleX = fieldW / WORLD_X_RANGE;
    var scaleY = CV_H / WORLD_Y_RANGE;
    function worldToCanvas(xmm, ymm) {
        /* x: center-origin → left-origin */
        var cx = fieldW / 2 + xmm * scaleX;
        /* y: C++ depth camera y>0 = down (outside bus) → canvas bottom */
        var cy = CV_H / 2 + ymm * scaleY;
        return [cx, cy];
    }
    var lineCanvasY = CV_H / 2 + _countingLineY * scaleY;

    /* Draw */
    ctx.clearRect(0, 0, CV_W, CV_H);

    /* Background gradient */
    var bg = ctx.createLinearGradient(0, 0, 0, CV_H);
    bg.addColorStop(0, "#0d1117");
    bg.addColorStop(1, "#161b22");
    ctx.fillStyle = bg;
    ctx.fillRect(0, 0, CV_W, CV_H);

    /* Grid lines (subtle) */
    ctx.strokeStyle = "rgba(255,255,255,0.03)";
    ctx.lineWidth = 1;
    for (var gy = 0; gy < CV_H; gy += 30) {
        ctx.beginPath(); ctx.moveTo(0, gy); ctx.lineTo(CV_W, gy); ctx.stroke();
    }
    for (var gx = 0; gx < CV_W; gx += 30) {
        ctx.beginPath(); ctx.moveTo(gx, 0); ctx.lineTo(gx, CV_H); ctx.stroke();
    }

    /* Crossing line — at real C++ line_y position */
    ctx.strokeStyle = "rgba(255,82,82,0.7)";
    ctx.lineWidth = 2;
    ctx.setLineDash([6, 4]);
    ctx.beginPath();
    ctx.moveTo(20, lineCanvasY);
    ctx.lineTo(CV_W - 44, lineCanvasY);
    ctx.stroke();
    ctx.setLineDash([]);

    /* Line labels: OUT above with ↑, IN below with ↓ */
    ctx.fillStyle = "rgba(255,82,82,0.4)";
    ctx.textAlign = "left";
    /* Large arrows */
    ctx.font = "bold 30px monospace";
    ctx.fillText("\u2191", 20, lineCanvasY - 6);
    ctx.fillText("\u2193", 20, lineCanvasY + 28);
    /* Normal text labels */
    ctx.font = "bold 15px monospace";
    ctx.fillText("OUT", 46, lineCanvasY - 8);
    ctx.fillText("IN",  46, lineCanvasY + 22);

    /* Error blob column — vertical separator line on right */
    var errColX = CV_W - 36;
    ctx.strokeStyle = "rgba(255,255,255,0.06)";
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(errColX, 0);
    ctx.lineTo(errColX, CV_H);
    ctx.stroke();

    /* "Bench" label at top of error column — under close button */
    ctx.font = "bold 12px monospace";
    ctx.fillStyle = "rgba(255,100,100," + (_countingErrorCircles.length > 0 ? "0.8" : "0.3") + ")";
    ctx.textAlign = "center";
    ctx.fillText("ERR", errColX + 18, 50);

    /* Draw error blobs — "bench" column, stacking from top to bottom (order of appearance) */
    var errCenterX = errColX + 18;
    var errR = 11;
    var errSpacing = errR * 2 + 4;
    var errStartY = errR + 58;  /* start below ERR label + clear close button */
    for (var e = 0; e < _countingErrorCircles.length; e++) {
        var erc = _countingErrorCircles[e];
        var ey = errStartY + e * errSpacing;
        if (ey > CV_H - errR - 4) break;  /* don't overflow bottom */

        /* Fade in */
        if (erc.alpha < erc.targetAlpha) erc.alpha = Math.min(erc.alpha + dt * 3, erc.targetAlpha);

        /* Radial gradient blob — same cloud style as main blobs */
        var egrd = ctx.createRadialGradient(errCenterX, ey, 0, errCenterX, ey, errR);
        egrd.addColorStop(0, "rgba(229,115,115," + (0.9 * erc.alpha) + ")");
        egrd.addColorStop(0.5, "rgba(229,115,115," + (0.4 * erc.alpha) + ")");
        egrd.addColorStop(1, "rgba(229,115,115," + (0.05 * erc.alpha) + ")");
        ctx.beginPath();
        ctx.arc(errCenterX, ey, errR, 0, Math.PI * 2);
        ctx.fillStyle = egrd;
        ctx.fill();

        /* Thin outline */
        ctx.strokeStyle = "rgba(229,115,115," + (0.5 * erc.alpha) + ")";
        ctx.lineWidth = 1;
        ctx.stroke();

        /* Error number */
        ctx.font = "bold 9px monospace";
        ctx.fillStyle = "rgba(255,255,255," + (0.85 * erc.alpha) + ")";
        ctx.textAlign = "center";
        ctx.textBaseline = "middle";
        ctx.fillText(erc.id, errCenterX, ey);
    }

    /* Draw real C++ tracks — radial gradient blobs at world coordinates */
    for (var k = 0; k < _countingTracks.length; k++) {
        var t = _countingTracks[k];
        var pos = worldToCanvas(t.x, t.y);
        var tx = pos[0], ty = pos[1];

        /* Fixed blob radius — uniform size for all tracks */
        var tr = 14;

        /* Color: uncounted=cyan, IN=green, OUT=orange, counted+fading=dimmer */
        var color;
        if (t.c) {
            color = t.d === 1 ? [129,199,132] : [255,183,77];  /* green / orange */
        } else {
            color = [79,195,247];  /* cyan — not yet crossed */
        }

        /* Radial gradient: bright center fading to transparent edge */
        var alpha = t.c ? 0.5 : 1.0;
        var grd = ctx.createRadialGradient(tx, ty, 0, tx, ty, tr);
        grd.addColorStop(0, "rgba(" + color[0] + "," + color[1] + "," + color[2] + "," + (0.95 * alpha) + ")");
        grd.addColorStop(0.4, "rgba(" + color[0] + "," + color[1] + "," + color[2] + "," + (0.55 * alpha) + ")");
        grd.addColorStop(1, "rgba(" + color[0] + "," + color[1] + "," + color[2] + "," + (0.08 * alpha) + ")");
        ctx.beginPath();
        ctx.arc(tx, ty, tr, 0, Math.PI * 2);
        ctx.fillStyle = grd;
        ctx.fill();

        /* Thin circle outline */
        ctx.strokeStyle = "rgba(" + color[0] + "," + color[1] + "," + color[2] + "," + (0.6 * alpha) + ")";
        ctx.lineWidth = 1;
        ctx.stroke();

        /* Track display number (sequential, not internal tracker ID) */
        ctx.font = "bold 9px monospace";
        ctx.fillStyle = "rgba(255,255,255," + (0.85 * alpha) + ")";
        ctx.textAlign = "center";
        ctx.textBaseline = "middle";
        ctx.fillText(t.id, tx, ty);
    }

    /* Reset text alignment */
    ctx.textAlign = "left";
    ctx.textBaseline = "alphabetic";
}
