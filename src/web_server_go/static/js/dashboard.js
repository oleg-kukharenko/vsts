/* Telemetry Dashboard — MQTT.js + Leaflet + Chart.js
   Single MQTT connection for both Telemetry and DRM tabs. */
"use strict";

/* Prefer real telemetry device over VPS mqtt_export_service.
   URL param ?device=xxx overrides; fallback to stand hostname. */
var PREFERRED_DEVICE = new URLSearchParams(window.location.search).get("device") || "";
var DEVICE_ID = null;
var IS_OWNER = false;
var msgCount = 0;
var _mqttRateCount = 0;
var _mqttRateTimer = null;

// ── Operator / Bus ID dropdown data ──────────────────────────────
var ALL_BUS_IDS = [
    {id:"DEMO-001", active:true},
    {id:"DEMO-002", active:false},
    {id:"DEMO-003", active:false},
    {id:"DEMO-004", active:false},
    {id:"DEMO-005", active:false},
    {id:"DEMO-006", active:false},
    {id:"DEMO-007", active:false},
];
var selectedOperator = null;
var selectedBusId = null;
var exportTimeoutId = null;
// NOTE: In production, enforce wss:// only. ws:// is for local development.
var MQTT_WS_URL = (window.location.protocol === "https:" ? "wss://" : "ws://")
    + window.location.host + "/telemetry/ws";

// ── MQTT connection (shared) ──────────────────────────────────────

var mqttClient = null;
var _disconnectTimer = null;

function resetCameraIndicators() {
    var grid = document.getElementById("camera-grid");
    if (!grid || !grid._initialized) return;
    var dots = grid.querySelectorAll(".cam-dot:not(.depth)");
    dots.forEach(function(dot) { dot.className = "cam-dot"; });
    var depthDot = grid.querySelector(".cam-dot.depth");
    if (depthDot) depthDot.className = "cam-dot depth";
    var btnOn = document.getElementById("cam-btn-on");
    var btnOff = document.getElementById("cam-btn-off");
    if (btnOn) btnOn.className = "cam-bulk-btn";
    if (btnOff) btnOff.className = "cam-bulk-btn";
}

function resetAllTelemetry() {
    // Cameras
    resetCameraIndicators();

    // Uptime & overall health
    var el;
    el = document.getElementById("val-uptime");
    if (el) el.textContent = "0m";
    el = document.getElementById("val-overall-health");
    if (el) { el.textContent = "--"; el.className = "fs-5 fw-bold text-secondary"; }

    // Health dots
    ["storage","memory","cpu","gpu","network","net","temperature","overall"].forEach(function(f) {
        var dot = document.querySelector("#h-" + f + " .health-dot");
        if (dot) dot.className = "health-dot";
    });

    // Counters
    ["rate-video","rate-audio","rate-gps"].forEach(function(id) {
        el = document.getElementById(id);
        if (el) el.textContent = "--";
    });
    el = document.getElementById("rate-drops");
    if (el) el.textContent = "0 (0.00%)";

    // GPS
    ["gps-lat","gps-lon","gps-speed","gps-alt","gps-sats"].forEach(function(id) {
        el = document.getElementById(id);
        if (el) el.textContent = "--";
    });
    // Clear GPS track
    gpsTrack = [];
    if (gpsPolyline) gpsPolyline.setLatLngs([]);

    // Sensors
    el = document.getElementById("val-temp");
    if (el) el.textContent = "-- \u00B0C";
    el = document.getElementById("val-humidity");
    if (el) el.textContent = "-- %";
    el = document.getElementById("val-pressure");
    if (el) el.textContent = "-- hPa";

    // Accel chart — clear
    accelData.x.length = 0;
    accelData.y.length = 0;
    accelData.z.length = 0;
    accelData.labels.length = 0;
    if (accelChartXY) accelChartXY.update();
    if (accelChartZ) accelChartZ.update();

    // CAN gauges reset
    ["can-throttle","can-brake"].forEach(function(id) {
        el = document.getElementById(id);
        if (el) { el.style.width = "0%"; el.textContent = "0%"; }
    });
    ["val-speed-can","val-rpm","val-coolant","val-oil-temp","val-fuel","val-steering"].forEach(function(id) {
        el = document.getElementById(id);
        if (el) el.textContent = "--";
    });
    ["gauge-speed","gauge-rpm","gauge-coolant","gauge-oil","gauge-fuel"].forEach(function(id) {
        setGauge(id, 0, 0, 100);
    });
    ["turn-left","turn-right"].forEach(function(id) {
        el = document.getElementById(id);
        if (el) { el.classList.remove("active","blink"); }
    });
    ["door-front","door-middle","door-rear"].forEach(function(id) {
        el = document.getElementById(id);
        if (el) el.classList.remove("open");
    });

    // System bars (CPU, GPU, RAM, Storage)
    ["cpu-bar","gpu-bar","ram-bar","storage-bar"].forEach(function(id) {
        el = document.getElementById(id);
        if (el) { el.style.width = "0%"; el.textContent = ""; el.className = "progress-bar bg-primary"; }
    });
    ["cpu-text","gpu-text","ram-text","storage-text"].forEach(function(id) {
        el = document.getElementById(id);
        if (el) el.textContent = "--";
    });

    // RSSI
    el = document.getElementById("rssi-bars");
    if (el) el.innerHTML = "";
    el = document.getElementById("rssi-value");
    if (el) el.textContent = "-- dBm";

    // DRM + Counting panel
    if (typeof resetDrmPanel === "function") resetDrmPanel();

    // Export UI
    resetExportUI();
}

function connectMQTT() {
    const statusEl = document.getElementById("mqtt-status");
    const statusDot = document.getElementById("mqtt-status-dot");
    function setMqttDot(color, title) {
        if (statusDot) { statusDot.style.background = color; statusDot.title = title; }
    }
    statusEl.textContent = "Connecting...";
    statusEl.style.color = "#fff";
    setMqttDot("#f0ad4e", "MQTT Connecting...");

    mqttClient = mqtt.connect(MQTT_WS_URL, {
        clientId: "dashboard_" + Math.random().toString(16).substr(2, 8),
        keepalive: 0,
        reconnectPeriod: 3000,
        connectTimeout: 10000,
    });

    mqttClient.on("connect", () => {
        statusEl.textContent = "Connected";
        statusEl.style.color = "#fff";
        setMqttDot("#28a745", "MQTT Connected");
        if (_disconnectTimer) { clearTimeout(_disconnectTimer); _disconnectTimer = null; }
        /* Subscribe to ALL topics — telemetry + DRM */
        mqttClient.subscribe("telemetry/+/#");
        /* Start msg/s rate counter */
        if (!_mqttRateTimer) {
            _mqttRateTimer = setInterval(function() {
                var cntEl = document.getElementById("msg-counter");
                if (cntEl) cntEl.textContent = _mqttRateCount;
                _mqttRateCount = 0;
            }, 1000);
        }
    });

    mqttClient.on("close", () => {
        statusEl.textContent = "Reconnecting...";
        statusEl.style.color = "#fff";
        setMqttDot("#f0ad4e", "MQTT Reconnecting...");
        // Debounce: only reset indicators after 30s of sustained disconnect
        if (!_disconnectTimer) {
            _disconnectTimer = setTimeout(() => {
                _disconnectTimer = null;
                if (!mqttClient || !mqttClient.connected) {
                    statusEl.textContent = "Disconnected";
                    statusEl.style.color = "#fff";
                    setMqttDot("#dc3545", "MQTT Disconnected");
                    resetAllTelemetry();
                }
            }, 30000);
        }
    });

    mqttClient.on("error", (err) => {
        /* MQTT error — silent */
        statusEl.textContent = "Error";
        statusEl.style.color = "#fff";
        setMqttDot("#dc3545", "MQTT Error");
    });

    mqttClient.on("message", (topic, payload) => {
        try {
            let raw = payload;
            if (raw instanceof ArrayBuffer) raw = new Uint8Array(raw);
            const parts = topic.split("/");
            if (parts.length < 3 || parts[0] !== "telemetry") return;
            const suffix = parts.slice(2).join("/");

            /* CAN topic: 36-byte binary struct — decode and route directly */
            if (suffix === "can") {
                const canData = decodeCanBinary(raw instanceof Uint8Array ? raw : new Uint8Array(raw));
                if (canData) {
                    if (!DEVICE_ID) { DEVICE_ID = parts[1]; }
                    if (parts[1] !== DEVICE_ID) return;
                    msgCount++; _mqttRateCount++;
                    updateCAN(canData);
                }
                return;
            }

            const text = (raw.length > 0 && raw[0] === 0x78)
                ? pako.inflate(raw, {to: "string"})
                : (typeof raw === "string" ? raw : new TextDecoder().decode(raw));
            const data = JSON.parse(text);
            if (typeof data !== "object" || data === null) return;

            /* Device selection: prefer PREFERRED_DEVICE */
            if (!DEVICE_ID) {
                DEVICE_ID = parts[1];
            } else if (DEVICE_ID !== PREFERRED_DEVICE &&
                       parts[1] === PREFERRED_DEVICE) {
                DEVICE_ID = PREFERRED_DEVICE;
            }
            if (parts[1] !== DEVICE_ID) return;

            msgCount++;
            _mqttRateCount++;

            handleMessage(suffix, data);
        } catch (e) {
            /* malformed MQTT message — silent skip */
        }
    });
}

// ── Message handler (routes to telemetry + DRM) ───────────────────

function handleMessage(topic, data) {
    switch (topic) {
        case "status":        updateStatus(data); break;
        case "health":        updateHealth(data); break;
        case "storage":       updateStorage(data); break;
        case "gps":           updateGPS(data); break;
        case "sensors":       updateSensors(data); break;
        case "can":           updateCAN(data); break;
        case "counters":      updateCounters(data); break;
        case "rssi":          updateRSSI(data); break;
        case "export/status":
            updateExportStatus(data);
            if (typeof updateExportPhase === "function") updateExportPhase(data);
            break;
        case "export/result":
            updateExportResult(data);
            if (typeof updateExportPhase === "function") updateExportPhase(data);
            break;
        case "counting/state":
            if (typeof handleCountingState === "function") handleCountingState(data);
            if (typeof handleCountingViewState === "function") handleCountingViewState(data);
            break;
        default:
            /* Route drm/* topics to DRM module */
            if (topic.startsWith("drm/") && typeof handleDrmMessage === "function") {
                handleDrmMessage(topic, data);
            }
            break;
    }
}

// ── Status & Health ────────────────────────────────────────────────

function formatUptime(sec) {
    const d = Math.floor(sec / 86400);
    const h = Math.floor((sec % 86400) / 3600);
    const m = Math.floor((sec % 3600) / 60);
    if (d > 0) return d + "d " + h + "h " + m + "m";
    if (h > 0) return h + "h " + m + "m";
    return m + "m";
}

const HEALTH_LABELS = ["OK", "WARNING", "CRITICAL"];
const HEALTH_CLASSES = ["ok", "warning", "critical"];

function updateStatus(data) {
    document.getElementById("val-uptime").textContent = formatUptime(data.uptime || 0);

    const overall = data.system_health || 0;
    const el = document.getElementById("val-overall-health");
    el.textContent = HEALTH_LABELS[overall] || "UNKNOWN";
    el.className = "fs-5 fw-bold text-" + (overall === 0 ? "success" : overall === 1 ? "warning" : "danger");

    const mask = data.camera_active_mask || 0;
    const grid = document.getElementById("camera-grid");
    if (!grid._initialized) {
        grid.innerHTML = "";
        grid.className = "cam-grid-container mb-3 mt-1";

        // Two rows of 10 cameras
        const rowsDiv = document.createElement("div");
        rowsDiv.className = "cam-rows";
        for (let r = 0; r < 2; r++) {
            const row = document.createElement("div");
            row.className = "cam-row";
            for (let c = 0; c < 10; c++) {
                const idx = r * 10 + c;
                const dot = document.createElement("div");
                dot.className = "cam-dot";
                dot.textContent = (idx + 1);
                dot.dataset.camIdx = idx;
                dot.style.cursor = "pointer";
                row.appendChild(dot);
            }
            rowsDiv.appendChild(row);
        }
        grid.appendChild(rowsDiv);

        // Depth camera (1.5x larger, to the right)
        const depthDot = document.createElement("div");
        depthDot.className = "cam-dot depth";
        depthDot.textContent = "D457";
        depthDot.title = "Depth Camera D457";
        depthDot.dataset.camIdx = "depth";
        depthDot.style.cursor = "pointer";
        grid.appendChild(depthDot);

        // Single delegated click handler on the grid container
        grid.addEventListener("click", function(e) {
            var dot = e.target.closest(".cam-dot");
            if (!dot) return;
            if (dot.dataset.camIdx === "depth") {
                toggleDepth();
            } else {
                toggleCamera(parseInt(dot.dataset.camIdx) + 1);
            }
        });

        // All ON / All OFF buttons (below camera grid)
        const btnWrap = document.createElement("div");
        btnWrap.className = "cam-bulk-btns";
        const btnOn = document.createElement("button");
        btnOn.id = "cam-btn-on";
        btnOn.className = "cam-bulk-btn";
        btnOn.textContent = "All ON";
        btnOn.onclick = function() { cameraBulk("on"); };
        const btnOff = document.createElement("button");
        btnOff.id = "cam-btn-off";
        btnOff.className = "cam-bulk-btn";
        btnOff.textContent = "All OFF";
        btnOff.onclick = function() { cameraBulk("off"); };
        btnWrap.appendChild(btnOn);
        btnWrap.appendChild(btnOff);
        grid.parentNode.insertBefore(btnWrap, grid.nextSibling);

        grid._initialized = true;
    }
    // Update active states
    let activeCount = 0;
    const dots = grid.querySelectorAll(".cam-dot:not(.depth)");
    dots.forEach((dot) => {
        const idx = parseInt(dot.dataset.camIdx);
        const active = (mask >> idx) & 1;
        dot.className = "cam-dot" + (active ? " active" : "");
        if (active) activeCount++;
    });
    // Depth camera status — separate field from daemon
    const depthDot = grid.querySelector(".cam-dot.depth");
    if (depthDot) {
        const depthActive = data.depth_active ? 1 : 0;
        depthDot.className = "cam-dot depth" + (depthActive ? " active" : "");
    }
    // Highlight All ON / All OFF based on state
    const btnOn = document.getElementById("cam-btn-on");
    const btnOff = document.getElementById("cam-btn-off");
    if (btnOn && btnOff) {
        btnOn.className = "cam-bulk-btn" + (activeCount === 20 ? " on" : "");
        btnOff.className = "cam-bulk-btn" + (activeCount === 0 ? " off" : "");
    }
}

function cameraBulk(action) {
    fetch("api/camera/all/" + action, {
        method: "POST",
        headers: { "X-Requested-With": "XMLHttpRequest" }
    })
        .then(function(r) { return r.json(); })
        .then(function(data) { /* ok */ })
        .catch(function(e) { /* silently retry on next click */ });
}

function toggleCamera(camId) {
    fetch("api/camera/" + camId + "/toggle", {
        method: "POST",
        headers: { "X-Requested-With": "XMLHttpRequest" }
    })
        .then(function(r) { return r.json(); })
        .then(function(data) { /* toggled */ })
        .catch(function() { /* retry on next click */ });
}

function toggleDepth() {
    fetch("api/depth/toggle", {
        method: "POST",
        headers: { "X-Requested-With": "XMLHttpRequest" }
    })
        .then(function(r) { return r.json(); })
        .then(function(data) {
            var depthDot = document.querySelector(".cam-dot.depth");
            if (depthDot) {
                var on = (data.status === "started");
                depthDot.className = "cam-dot depth" + (on ? " active" : "");
            }
        })
        .catch(function() { /* retry on next click */ });
}

function updateHealth(data) {
    const fields = ["storage", "memory", "cpu", "gpu", "network", "net", "temperature", "overall"];
    fields.forEach(f => {
        const el = document.querySelector("#h-" + f + " .health-dot");
        if (el) {
            const v = data[f + "_health"] !== undefined ? data[f + "_health"] : (data[f] !== undefined ? data[f] : 0);
            el.className = "health-dot " + (HEALTH_CLASSES[v] || "");
        }
    });

    // CPU bar
    var cpuCores = data.cpu_cores > 0 ? data.cpu_cores : 8;
    var cpuPct = data.cpu_usage_pct || 0;
    var cpuLoad = cpuPct / 100 * cpuCores;
    var cpuFrac = Math.min(cpuLoad / cpuCores, 1);
    var cpuBar = document.getElementById("cpu-bar");
    var cpuText = document.getElementById("cpu-text");
    if (cpuBar) {
        cpuBar.style.width = (cpuFrac * 100).toFixed(0) + "%";
        cpuBar.className = "progress-bar" + (cpuLoad > 7.2 ? " bg-danger" : cpuLoad > 6 ? " bg-warning" : " bg-primary");
    }
    if (cpuText) cpuText.textContent = cpuLoad.toFixed(1) + " / " + cpuCores + " cores";

    // GPU bar
    var gpuPct = data.gpu_usage_pct || 0;
    var gpuBar = document.getElementById("gpu-bar");
    var gpuText = document.getElementById("gpu-text");
    if (gpuBar) {
        gpuBar.style.width = gpuPct.toFixed(0) + "%";
        gpuBar.className = "progress-bar" + (gpuPct > 90 ? " bg-danger" : gpuPct > 70 ? " bg-warning" : " bg-primary");
    }
    if (gpuText) gpuText.textContent = gpuPct.toFixed(0) + "%";

    // RAM bar
    var ramTotalBytes = data.ram_total_bytes || 0;
    var ramUsedBytes = data.ram_used_bytes || 0;
    var ramTotalGb = ramTotalBytes / 1073741824;
    var ramUsedGb = ramUsedBytes / 1073741824;
    var ramFrac = ramTotalGb > 0 ? Math.min(ramUsedGb / ramTotalGb, 1) : 0;
    var ramBar = document.getElementById("ram-bar");
    var ramText = document.getElementById("ram-text");
    if (ramBar) {
        ramBar.style.width = (ramFrac * 100).toFixed(0) + "%";
        ramBar.className = "progress-bar" + (ramUsedGb > 14 ? " bg-danger" : ramUsedGb > 12 ? " bg-warning" : " bg-primary");
    }
    if (ramText) ramText.textContent = ramUsedGb.toFixed(1) + " / " + ramTotalGb.toFixed(1) + " GB";
}

function updateStorage(data) {
    const total = data.total_size || 1;
    const used = data.used_size || 0;
    const free = data.free_size || 0;
    const pct = Math.round((used / total) * 100);
    const usedGb = used / 1073741824;

    const bar = document.getElementById("storage-bar");
    bar.style.width = pct + "%";
    bar.className = "progress-bar" + (usedGb > 23 ? " bg-danger" : usedGb > 20 ? " bg-warning" : " bg-success");

    const gb = (b) => (b / 1073741824).toFixed(1);
    document.getElementById("storage-text").textContent =
        gb(used) + " / " + gb(total) + " GB (" + gb(free) + " GB free)";
}

function updateCounters(data) {
    const kbs = (v) => v !== undefined ? (v / 1024).toFixed(1) : "--";
    document.getElementById("rate-video").textContent = kbs(data.video_bytes_per_sec);
    document.getElementById("rate-audio").textContent = kbs(data.audio_bytes_per_sec);
    document.getElementById("rate-gps").textContent =
        data.gps_records_per_sec !== undefined ? data.gps_records_per_sec.toFixed(1) : "--";

    const dropped = data.video_frames_dropped || 0;
    const written = data.video_frames_written || 1;
    document.getElementById("rate-drops").textContent =
        dropped + " (" + (dropped / written * 100).toFixed(2) + "%)";
}

// ── RSSI (Cellular Signal) ─────────────────────────────────────────
function updateRSSI(data) {
    var bars = data.signal_bars || 0;
    var dbm = data.rssi_dbm;
    var container = document.getElementById("rssi-bars");
    var valEl = document.getElementById("rssi-value");
    if (!container) return;

    var color = bars >= 4 ? "#28a745" : bars >= 2 ? "#ffc107" : "#dc3545";
    var html = "";
    for (var i = 0; i < 5; i++) {
        var h = 4 + i * 2; // heights: 4,6,8,10,12 px
        var active = i < bars;
        html += '<div style="display:inline-block;width:4px;height:' + h +
            'px;background:' + (active ? color : "#dee2e6") +
            ';border-radius:1px;"></div>';
    }
    container.innerHTML = html;
    if (valEl) valEl.textContent = (dbm !== undefined && dbm !== 0) ? dbm + " dBm" : "-- dBm";
}

// ── GPS Map ────────────────────────────────────────────────────────

var map = null;
var gpsMarker = null;
var gpsTrack = [];
var gpsPolyline = null;
const MAX_TRACK_POINTS = 1500;
var _gpsBlinking = false;
var _gpsBlinkRAF = null;
var _gpsLastTs = 0;
var _gpsStaleTimer = null;

function setGpsBlinking(on) {
    if (!gpsMarker) return;
    if (on) {
        if (_gpsBlinking) return;
        _gpsBlinking = true;
        var start = performance.now();
        function blinkFrame(now) {
            if (!_gpsBlinking) return;
            var phase = ((now - start) % 1000) / 1000; /* 0..1 over 1s */
            var opacity = 0.15 + 0.75 * (0.5 + 0.5 * Math.cos(phase * 2 * Math.PI));
            gpsMarker.setStyle({ fillOpacity: opacity, fillColor: "#dc3545" });
            _gpsBlinkRAF = requestAnimationFrame(blinkFrame);
        }
        _gpsBlinkRAF = requestAnimationFrame(blinkFrame);
    } else {
        _gpsBlinking = false;
        if (_gpsBlinkRAF) { cancelAnimationFrame(_gpsBlinkRAF); _gpsBlinkRAF = null; }
        gpsMarker.setStyle({ fillOpacity: 0.9, fillColor: "#dc3545" });
    }
}

function initMap() {
    map = L.map("map");
    // Public OSM tiles are for light use only; point this at your own tile
    // server for production (https://operations.osmfoundation.org/policies/tiles/).
    L.tileLayer("https://tile.openstreetmap.org/{z}/{x}/{y}.png", {
        attribution: '&copy; <a href="https://www.openstreetmap.org/copyright">OpenStreetMap</a> contributors',
        maxZoom: 19,
    }).addTo(map);

    // Dynamic bus (red — gets GPS updates)
    var dynamicPos = [46.0504, 14.5053];
    gpsMarker = L.circleMarker(dynamicPos, {
        radius: 8, fillColor: "#dc3545", fillOpacity: 0.9, color: "#fff", weight: 2
    }).bindTooltip("Operator: Example Transit<br>Bus ID: DEMO-001", {direction: "top"})
      .addTo(map);
    gpsPolyline = L.polyline([], { color: "#0d6efd", weight: 2, opacity: 0.7 }).addTo(map);

    // Static buses scattered around the area (mustard / #C8A415, black border)
    var staticBuses = [
        {lat:46.0581, lon:14.4968, id:"DEMO-002"},
        {lat:46.0537, lon:14.5151, id:"DEMO-003"},
        {lat:46.0490, lon:14.4905, id:"DEMO-004"},
        {lat:46.0446, lon:14.5108, id:"DEMO-005"},
        {lat:46.0422, lon:14.4976, id:"DEMO-006"},
        {lat:46.0554, lon:14.5208, id:"DEMO-007"},
    ];
    var allPositions = [dynamicPos];
    staticBuses.forEach(function(b) {
        L.circleMarker([b.lat, b.lon], {
            radius: 7, fillColor: "#C8A415", fillOpacity: 0.9, color: "#222", weight: 2
        }).bindTooltip("Operator: Example Transit<br>Bus ID: " + b.id, {direction: "top"})
          .addTo(map);
        allPositions.push([b.lat, b.lon]);
    });

    // Fit view to show all buses
    map.fitBounds(L.latLngBounds(allPositions).pad(0.15));

    // Speed overlay (bottom-left corner of map)
    var speedControl = L.control({ position: "bottomleft" });
    speedControl.onAdd = function() {
        var div = L.DomUtil.create("div", "leaflet-speed-overlay");
        div.id = "map-speed-overlay";
        div.innerHTML = '<span id="map-speed-val">--</span> <small>km/h</small>';
        return div;
    };
    speedControl.addTo(map);
}

function updateGPS(data) {
    const lat = data.latitude;
    const lon = data.longitude;
    if (lat === undefined || lon === undefined) return;
    if (!gpsMarker) return; /* map not yet initialized */

    /* Reset stale timer on each GPS update */
    _gpsLastTs = Date.now();
    /* No stale greying — marker stays red or blinks (incident) */
    if (!_gpsBlinking) {
        gpsMarker.setStyle({ fillOpacity: 0.9, fillColor: "#dc3545" });
    }

    const pos = [lat, lon];
    gpsMarker.setLatLng(pos);

    gpsTrack.push(pos);
    if (gpsTrack.length > MAX_TRACK_POINTS) gpsTrack.shift();
    gpsPolyline.setLatLngs(gpsTrack);

    if (gpsTrack.length <= 2) map.setView(pos, 14);

    document.getElementById("gps-lat").textContent = lat.toFixed(6);
    document.getElementById("gps-lon").textContent = lon.toFixed(6);
    var speedStr = data.speed !== undefined ? data.speed.toFixed(1) : "--";
    document.getElementById("gps-speed").textContent = speedStr;
    var mapSpd = document.getElementById("map-speed-val");
    if (mapSpd) mapSpd.textContent = data.speed !== undefined ? Math.round(data.speed) : "--";
    document.getElementById("gps-alt").textContent =
        data.altitude !== undefined ? data.altitude.toFixed(1) : "--";
    document.getElementById("gps-sats").textContent =
        data.satellites !== undefined ? data.satellites : "--";

    var elCourse = document.getElementById("gps-course");
    if (elCourse) elCourse.textContent =
        data.course !== undefined ? data.course.toFixed(1) + "\u00B0" : "--";
    var elFix = document.getElementById("gps-fix");
    if (elFix) elFix.textContent =
        data.fix_type !== undefined ? ["None","","2D","3D","DR"][data.fix_type] || data.fix_type : "--";
    var elHacc = document.getElementById("gps-hacc");
    if (elHacc) elHacc.textContent =
        data.h_accuracy !== undefined ? data.h_accuracy.toFixed(1) + " m" : "--";
}

// ── Telemetry: Sensors & CAN ───────────────────────────────────────

var accelChartXY = null;
var accelChartZ = null;
const ACCEL_MAX_POINTS = 60;
const accelData = { x: [], y: [], z: [], labels: [] };

function initAccelChart() {
    try {
        var ctxXY = document.getElementById("accel-chart-xy");
        if (ctxXY) {
            accelChartXY = new Chart(ctxXY, {
                type: "line",
                data: {
                    labels: accelData.labels,
                    datasets: [
                        { label: "X (g)", data: accelData.x, borderColor: "#dc3545", borderWidth: 1.5, pointRadius: 0, tension: 0.3 },
                        { label: "Y (g)", data: accelData.y, borderColor: "#198754", borderWidth: 1.5, pointRadius: 0, tension: 0.3 },
                    ],
                },
                options: {
                    responsive: true, maintainAspectRatio: false, animation: false,
                    scales: {
                        x: { display: false },
                        y: { min: -1, max: 1, ticks: { font: { size: 9 }, stepSize: 0.5, autoSkip: false } },
                    },
                    plugins: { legend: { display: true, position: "bottom", labels: { boxWidth: 12, font: { size: 9 } } } },
                },
            });
        }
        var ctxZ = document.getElementById("accel-chart-z");
        if (ctxZ) {
            accelChartZ = new Chart(ctxZ, {
                type: "line",
                data: {
                    labels: accelData.labels,
                    datasets: [
                        { label: "Z\u0394g", data: accelData.z, borderColor: "#0d6efd", borderWidth: 1.5, pointRadius: 0, tension: 0.3 },
                    ],
                },
                options: {
                    responsive: true, maintainAspectRatio: false, animation: false,
                    scales: {
                        x: { display: false },
                        y: { min: -0.3, max: 0.3, ticks: { font: { size: 9 }, stepSize: 0.1, autoSkip: false } },
                    },
                    plugins: { legend: { display: true, position: "bottom", labels: { boxWidth: 12, font: { size: 9 } } } },
                },
            });
        }
    } catch (e) {
        /* Chart.js init failed — silent (chart hidden) */
        accelChartXY = null;
        accelChartZ = null;
    }
}

function updateSensors(data) {
    document.getElementById("val-temp").textContent =
        (data.temperature !== undefined ? data.temperature.toFixed(1) : "--") + " \u00B0C";
    document.getElementById("val-humidity").textContent =
        (data.humidity !== undefined ? data.humidity.toFixed(1) : "--") + " %";
    document.getElementById("val-pressure").textContent =
        (data.pressure !== undefined ? data.pressure.toFixed(1) : "--") + " hPa";

    if (accelChartXY || accelChartZ) {
        try {
            accelData.x.push((data.acceleration_x || 0) / 9.81);  // m/s² → g
            accelData.y.push((data.acceleration_y || 0) / 9.81);  // m/s² → g
            accelData.z.push(((data.acceleration_z || 0) - 9.81) / 9.81);  // Δg from 1g
            accelData.labels.push("");
            if (accelData.x.length > ACCEL_MAX_POINTS) {
                accelData.x.shift(); accelData.y.shift(); accelData.z.shift(); accelData.labels.shift();
            }
            if (accelChartXY) accelChartXY.update();
            if (accelChartZ) accelChartZ.update();
        } catch (e) {
            /* chart update error — silent */
        }
    }
}

/* Decode 40-byte binary CAN snapshot (J1939, packed struct, little-endian):
 * u32 timestamp_ms, f32 speed_kmh, f32 rpm, f32 throttle_pct,
 * f32 brake_pct, f32 fuel_pct, f32 coolant_temp_c, f32 oil_temp_c,
 * f32 steering_angle_deg, u8 turn_signals, u8 door_status, u16 valid_mask */
function decodeCanBinary(buf) {
    if (!buf || buf.length < 40) return null;
    const dv = new DataView(buf.buffer || buf, buf.byteOffset || 0);
    return {
        speed_kmh:          dv.getFloat32(4,  true),
        rpm:                dv.getFloat32(8,  true),
        throttle_pct:       dv.getFloat32(12, true),
        brake_pct:          dv.getFloat32(16, true),
        fuel_pct:           dv.getFloat32(20, true),
        coolant_temp:       dv.getFloat32(24, true),
        oil_temp:           dv.getFloat32(28, true),
        steering_angle:     dv.getFloat32(32, true),
        turn_signals:       dv.getUint8(36),
        door_status:        dv.getUint8(37),
        valid_mask:         dv.getUint16(38, true)
    };
}

/* ── CAN Gauge helpers ────────────────────────────────────────────── */

/* SVG arc total length for the gauge (270° arc, radius 50) */
var CAN_GAUGE_ARC_LEN = Math.PI * 50 * 270 / 180;  /* ~235.6 */

function setGauge(svgId, value, minVal, maxVal, warnThresh, critThresh) {
    var svg = document.getElementById(svgId);
    if (!svg) return;
    var ratio = Math.max(0, Math.min(1, (value - minVal) / (maxVal - minVal)));
    var arcFill = ratio * CAN_GAUGE_ARC_LEN;
    var arc = svg.querySelector(".gauge-arc");
    if (arc) {
        arc.setAttribute("stroke-dasharray", arcFill + " " + (CAN_GAUGE_ARC_LEN - arcFill));
        /* Use per-gauge color from parent data-color; override only on warn/crit */
        var wrap = svg.closest(".can-gauge-wrap");
        var baseColor = (wrap && wrap.dataset.color) || "#6c757d";
        var color = baseColor;
        if (critThresh !== undefined && value >= critThresh) color = "#dc3545";
        else if (warnThresh !== undefined && value >= warnThresh) color = "#ffc107";
        arc.setAttribute("stroke", color);
    }
    /* Needle: -135° (min) to +135° (max) */
    var angle = -135 + ratio * 270;
    var needle = svg.querySelector(".gauge-needle");
    if (needle) needle.setAttribute("transform", "rotate(" + angle + " 60 60)");
}

function updateCAN(data) {
    var speed = data.speed_kmh || 0;
    var rpm = data.rpm || 0;
    var coolant = data.coolant_temp || 0;
    var oil = data.oil_temp || 0;
    var fuel = data.fuel_pct || 0;
    var throttle = data.throttle_pct || 0;
    var brake = data.brake_pct || 0;
    var steer = data.steering_angle || 0;
    var turn = data.turn_signals || 0;
    var doors = data.door_status || 0;

    /* Gauges */
    setGauge("gauge-speed", speed, 0, 120, 80, 100);
    setGauge("gauge-rpm", rpm, 0, 4000, 3000, 3500);
    setGauge("gauge-coolant", coolant, 0, 150, 95, 105);
    setGauge("gauge-oil", oil, 0, 150, 110, 130);
    setGauge("gauge-fuel", fuel, 0, 100);

    /* Gauge numeric values */
    var el;
    el = document.getElementById("val-speed-can"); if (el) el.textContent = speed.toFixed(0);
    el = document.getElementById("val-rpm"); if (el) el.textContent = Math.round(rpm);
    el = document.getElementById("val-coolant"); if (el) { el.textContent = coolant.toFixed(0); el.style.color = coolant > 100 ? "#dc3545" : ""; }
    el = document.getElementById("val-oil-temp"); if (el) { el.textContent = oil.toFixed(0); el.style.color = oil > 110 ? "#dc3545" : ""; }
    el = document.getElementById("val-fuel"); if (el) { el.textContent = fuel.toFixed(0); el.style.color = fuel < 15 ? "#ffc107" : ""; }

    /* Steering wheel rotation */
    var wheel = document.getElementById("steering-wheel");
    if (wheel) wheel.style.transform = "rotate(" + steer + "deg)";
    el = document.getElementById("val-steering"); if (el) el.textContent = steer.toFixed(1) + "\u00B0";

    /* Throttle & Brake progress bars */
    var setPct = function(id, val) {
        var pct = Math.max(0, Math.min(100, Math.round(val)));
        var bar = document.getElementById(id);
        if (bar) { bar.style.width = pct + "%"; bar.textContent = pct + "%"; }
    };
    setPct("can-throttle", throttle);
    setPct("can-brake", brake);

    /* Brake light in steering wheel center */
    var brakeLight = document.getElementById("brake-light");
    if (brakeLight) {
        if (brake > 5) {
            brakeLight.setAttribute("fill", "#ff2222");
            brakeLight.setAttribute("opacity", String(0.5 + Math.min(brake, 100) / 200));
        } else {
            brakeLight.setAttribute("fill", "#4a1a1a");
            brakeLight.setAttribute("opacity", "0.5");
        }
    }

    /* Turn signals — blink arrows */
    var leftEl = document.getElementById("turn-left");
    var rightEl = document.getElementById("turn-right");
    if (leftEl) {
        var leftOn = (turn === 1 || turn === 3);
        leftEl.classList.toggle("active", leftOn);
        leftEl.classList.toggle("blink", leftOn);
    }
    if (rightEl) {
        var rightOn = (turn === 2 || turn === 3);
        rightEl.classList.toggle("active", rightOn);
        rightEl.classList.toggle("blink", rightOn);
    }

    /* Doors — 3 indicators (bit 0=front, bit 1=middle, bit 2=rear) */
    var doorIds = ["door-front", "door-middle", "door-rear"];
    for (var i = 0; i < 3; i++) {
        el = document.getElementById(doorIds[i]);
        if (el) {
            var isOpen = (doors >> i) & 1;
            el.classList.toggle("open", !!isOpen);
        }
    }

    /* GPS marker blink on hazard — only for emergency/incident, not regular stops */
    if (typeof setGpsBlinking === "function") {
        setGpsBlinking(turn === 3 && speed < 1);
    }
}

// ── Export ──────────────────────────────────────────────────────────

var lastExportTime = 0;

function initExportForm() {
    const sel = document.getElementById("exp-cam");
    for (let i = 1; i <= 20; i++) {
        const opt = document.createElement("option");
        opt.value = i;
        opt.textContent = "Camera " + i;
        sel.appendChild(opt);
    }

    const now = new Date();
    const start = new Date(now.getTime() - 60000);
    document.getElementById("exp-end").value = toLocalISO(now);
    document.getElementById("exp-start").value = toLocalISO(start);

    loadExportFiles();
}

function toLocalISO(d) {
    const off = d.getTimezoneOffset();
    const local = new Date(d.getTime() - off * 60000);
    return local.toISOString().slice(0, 19);
}

function requestExport() {
    if (!mqttClient || !mqttClient.connected) {
        alert("MQTT not connected");
        return;
    }

    if (Date.now() - lastExportTime < 3000) { alert("Please wait..."); return; }
    lastExportTime = Date.now();

    const cam = parseInt(document.getElementById("exp-cam").value);
    const startStr = document.getElementById("exp-start").value;
    const endStr = document.getElementById("exp-end").value;
    const codec = document.getElementById("exp-codec").value;
    const crf = parseInt(document.getElementById("exp-crf").value);

    const startMs = new Date(startStr).getTime();
    const endMs = new Date(endStr).getTime();

    if (isNaN(startMs) || isNaN(endMs) || endMs <= startMs) {
        alert("Invalid time range");
        return;
    }

    const request = {
        request_id: "web-" + Date.now(),
        camera_id: cam - 1,
        start_ms: startMs,
        end_ms: endMs,
        codec: codec,
        crf: crf,
        // Destination is configured on the recorder (EXPORT_UPLOAD_*);
        // the request only names the target subdirectory.
        upload: { path: "video_export/" },
    };

    mqttClient.publish(
        "telemetry/" + DEVICE_ID + "/export/request",
        JSON.stringify(request),
        { qos: 1 }
    );

    document.getElementById("export-progress").classList.remove("d-none");
    document.getElementById("export-status-text").textContent = "Request sent...";
    document.getElementById("export-bar").style.width = "5%";
    document.getElementById("export-spinner").classList.remove("d-none");
    document.getElementById("btn-export").disabled = true;

    /* Safety timeout: if no result arrives within 3 min, reset UI with error */
    if (exportTimeoutId) clearTimeout(exportTimeoutId);
    exportTimeoutId = setTimeout(function() {
        exportTimeoutId = null;
        document.getElementById("export-spinner").classList.add("d-none");
        document.getElementById("btn-export").disabled = false;
        document.getElementById("export-status-text").textContent = "Error: export timeout (no response in 3 min)";
        document.getElementById("export-bar").classList.add("bg-danger");
        document.getElementById("export-bar").style.width = "100%";
        setTimeout(resetExportUI, 8000);
    }, 180000);
}

function updateExportStatus(data) {
    const statusMap = { queued: 0, accepted: 10, exporting: 30, uploading: 70 };
    const pct = statusMap[data.status] || 0;

    document.getElementById("export-progress").classList.remove("d-none");
    var label = data.status === "queued"
        ? "Queued — waiting for current export to finish..."
        : "Status: " + data.status;
    document.getElementById("export-status-text").textContent = label;
    document.getElementById("export-bar").style.width = pct + "%";
    if (data.status === "queued") {
        document.getElementById("export-bar").className = "progress-bar progress-bar-striped progress-bar-animated";
    }
}

function updateExportResult(data) {
    if (exportTimeoutId) { clearTimeout(exportTimeoutId); exportTimeoutId = null; }
    document.getElementById("export-spinner").classList.add("d-none");
    document.getElementById("btn-export").disabled = false;

    if (data.status === "completed") {
        let info = data.file_name + " (" + (data.file_size_bytes / 1048576).toFixed(1) + " MB";
        if (data.duration_sec) info += ", " + data.duration_sec.toFixed(0) + "s fragment";
        if (data.export_time_sec) info += ", export " + data.export_time_sec.toFixed(1) + "s";
        info += ")";
        document.getElementById("export-status-text").textContent = "Completed: " + info;
        document.getElementById("export-bar").style.width = "100%";
        document.getElementById("export-bar").classList.add("bg-success");
        loadExportFiles();
    } else {
        document.getElementById("export-status-text").textContent = "Error: " + (data.error || "unknown");
        document.getElementById("export-bar").classList.add("bg-danger");
    }
    // Auto-hide export progress after 5 seconds
    setTimeout(resetExportUI, 5000);
}

function resetExportUI() {
    var bar = document.getElementById("export-bar");
    if (bar) { bar.style.width = "0%"; bar.className = "progress-bar"; }
    var text = document.getElementById("export-status-text");
    if (text) text.textContent = "";
    var spinner = document.getElementById("export-spinner");
    if (spinner) spinner.classList.add("d-none");
}

function deleteExport(name) {
    if (!confirm("Delete " + name + "?")) return;
    fetch("api/exports/" + encodeURIComponent(name), {
        method: "DELETE",
        headers: { "X-Requested-With": "XMLHttpRequest" }
    })
        .then(r => {
            if (!r.ok) throw new Error("delete failed");
            loadExportFiles();
        })
        .catch(e => alert("Delete error: " + e.message));
}

function escHtml(s) {
    return String(s).replace(/&/g,"&amp;").replace(/</g,"&lt;")
                    .replace(/>/g,"&gt;").replace(/"/g,"&quot;");
}

function loadExportFiles() {
    fetch("api/exports")
        .then(r => r.json())
        .then(files => {
            const container = document.getElementById("export-files");
            if (files.length === 0) {
                container.innerHTML = '<small class="text-muted">No exported files yet</small>';
                return;
            }
            container.innerHTML = files.map(f => {
                const name = escHtml(f.name);
                const size = escHtml(f.size_mb);
                return '<div class="export-file-item">' +
                    '<span>' + name + ' <small class="text-muted">(' + size + ' MB)</small></span>' +
                    '<div class="d-flex gap-1">' +
                    '<a href="exports/video_export/' + encodeURIComponent(f.name) + '" class="btn btn-sm btn-outline-primary">Download</a>' +
                    '<button class="btn btn-sm btn-outline-danger" data-filename="' + name.replace(/"/g, '&quot;') + '" onclick="deleteExport(this.dataset.filename)">Delete</button>' +
                    '</div></div>';
            }).join("");
        })
        .catch(() => {});
}

// ── System Control ──────────────────────────────────────────────────

var _sysCtrlBusy = false;
var _sysLogTimer = null;

var PROCESS_LABELS = {
    "emitter_video_gui": "Video Emitter",
    "emitter_telemetry": "Telemetry Emitter",
    "emitter_depth": "Depth Emitter",
    "telemetry_poc": "Daemon",
    "drm_manager": "DRM Manager",
    "mqtt_export_service": "MQTT Export",
    "passenger_counter": "Passenger Counter"
};

function showSysLog(actions) {
    var existing = document.getElementById("sys-log-overlay");
    if (existing) existing.remove();

    var overlay = document.createElement("div");
    overlay.id = "sys-log-overlay";
    overlay.style.cssText = "position:fixed;bottom:20px;right:20px;z-index:9999;" +
        "background:#1a1a2e;color:#e0e0e0;border-radius:8px;padding:12px 16px;" +
        "font-family:monospace;font-size:13px;min-width:280px;max-width:400px;" +
        "box-shadow:0 4px 20px rgba(0,0,0,0.4);opacity:0;transition:opacity 0.3s";
    document.body.appendChild(overlay);
    setTimeout(function() { overlay.style.opacity = "1"; }, 10);

    if (!actions || actions.length === 0) {
        overlay.innerHTML = "<div style='color:#6c6'>Done</div>";
        _scheduleLogClose(overlay, 2000);
        return;
    }

    // Show actions one by one with delay
    var idx = 0;
    function showNext() {
        if (idx >= actions.length) {
            _scheduleLogClose(overlay, 2000);
            return;
        }
        var a = actions[idx];
        var label = PROCESS_LABELS[a.name] || a.name;
        var line = document.createElement("div");
        line.style.cssText = "padding:2px 0;opacity:0;transition:opacity 0.2s";

        var icon, color;
        if (a.action === "started") { icon = "\u25B6"; color = "#6c6"; }
        else if (a.action === "stopped") { icon = "\u25A0"; color = "#f66"; }
        else if (a.action === "already_running") { icon = "\u2713"; color = "#999"; }
        else { icon = "\u2014"; color = "#666"; }

        line.innerHTML = '<span style="color:' + color + '">' + icon + '</span> ' +
            '<span style="color:' + color + '">' + escHtml(label) + '</span> ' +
            '<small style="color:#888">' + escHtml(a.action.replace(/_/g, " ")) + '</small>';
        overlay.appendChild(line);
        setTimeout(function() { line.style.opacity = "1"; }, 10);

        idx++;
        setTimeout(showNext, 120);
    }
    showNext();
}

function _scheduleLogClose(overlay, delay) {
    if (_sysLogTimer) clearTimeout(_sysLogTimer);
    _sysLogTimer = setTimeout(function() {
        overlay.style.opacity = "0";
        setTimeout(function() {
            if (overlay.parentNode) overlay.remove();
            // Restore buttons after overlay closes
            var startBtn = document.getElementById("btn-sys-start");
            var stopBtn = document.getElementById("btn-sys-stop");
            if (startBtn) { startBtn.textContent = "Start"; startBtn.disabled = false; }
            if (stopBtn) { stopBtn.textContent = "Stop"; stopBtn.disabled = false; }
            _sysCtrlBusy = false;
        }, 300);
    }, delay);
}

function updateSysCtrlUI(data) {
    var statusEl = document.getElementById("sys-ctrl-status");
    var startBtn = document.getElementById("btn-sys-start");
    var stopBtn = document.getElementById("btn-sys-stop");
    if (!statusEl) return;

    // Show action log if present
    if (data.actions && data.actions.length > 0) {
        showSysLog(data.actions);
    }

    if (data.error) {
        statusEl.textContent = "Error";
        // On error: restore immediately (no overlay)
        startBtn.textContent = "Start"; startBtn.disabled = false;
        stopBtn.textContent = "Stop"; stopBtn.disabled = false;
        _sysCtrlBusy = false;
        return;
    }

    if (data.state === "running") {
        statusEl.textContent = "Started";
    } else {
        statusEl.textContent = "Stopped";
        var procBadge = document.getElementById("proc-count-badge");
        if (procBadge) procBadge.textContent = "--";
    }
    // If overlay is active, buttons stay locked until overlay closes.
    // Otherwise (periodic status check, page load) — restore immediately.
    var overlayActive = document.getElementById("sys-log-overlay");
    if (!overlayActive && !_sysCtrlBusy) {
        startBtn.textContent = "Start"; startBtn.disabled = false;
        stopBtn.textContent = "Stop"; stopBtn.disabled = false;
    }
}

function checkSystemStatus() {
    fetch("api/system/status")
        .then(function(r) { return r.json(); })
        .then(updateSysCtrlUI)
        .catch(function(e) {
            /* status check failed — silent (will retry) */
            var el = document.getElementById("sys-ctrl-status");
            if (el) { el.textContent = "N/A"; }
            document.getElementById("btn-sys-start").disabled = false;
            document.getElementById("btn-sys-stop").disabled = false;
        });
}

function systemStart() {
    if (_sysCtrlBusy) return;
    _sysCtrlBusy = true;
    var statusEl = document.getElementById("sys-ctrl-status");
    statusEl.textContent = "Starting...";
    var startBtn = document.getElementById("btn-sys-start");
    var stopBtn = document.getElementById("btn-sys-stop");
    startBtn.disabled = true;
    startBtn.textContent = "Waiting...";
    stopBtn.disabled = true;

    fetch("api/system/start", {
        method: "POST",
        headers: { "X-Requested-With": "XMLHttpRequest" }
    })
        .then(function(r) { return r.json(); })
        .then(function(data) {
            updateSysCtrlUI(data);
            /* Re-check after 5s — some processes start slowly */
            setTimeout(checkSystemStatus, 5000);
        })
        .catch(function(e) {
            alert("Start failed: " + e.message);
            document.getElementById("btn-sys-start").textContent = "Start";
            document.getElementById("btn-sys-stop").textContent = "Stop";
            _sysCtrlBusy = false;
            checkSystemStatus();
        });
}

function systemStop() {
    if (_sysCtrlBusy) return;
    if (!confirm("Stop all system processes?")) return;
    _sysCtrlBusy = true;
    var statusEl = document.getElementById("sys-ctrl-status");
    statusEl.textContent = "Stopping...";
    var startBtn = document.getElementById("btn-sys-start");
    var stopBtn = document.getElementById("btn-sys-stop");
    stopBtn.disabled = true;
    stopBtn.textContent = "Waiting...";
    startBtn.disabled = true;

    fetch("api/system/stop", {
        method: "POST",
        headers: { "X-Requested-With": "XMLHttpRequest" }
    })
        .then(function(r) { return r.json(); })
        .then(function(data) {
            updateSysCtrlUI(data);
            resetAllTelemetry();
        })
        .catch(function(e) {
            alert("Stop failed: " + e.message);
            document.getElementById("btn-sys-start").textContent = "Start";
            document.getElementById("btn-sys-stop").textContent = "Stop";
            _sysCtrlBusy = false;
            checkSystemStatus();
        });
}

// ── Disk status check + format modal ───────────────────────────────

var _diskStatusChecked = false;
var _formatModalShown = false;

function checkDiskStatus() {
    fetch("api/system/disk-status")
        .then(function(r) { return r.json(); })
        .then(function(data) {
            _diskStatusChecked = true;
            if (data.status === "invalid" && !_formatModalShown) {
                showFormatModal(data.reason || "Storage disk requires formatting");
            }
        })
        .catch(function(e) {
            /* disk status check failed — silent (will retry) */
        });
}

function showFormatModal(reason) {
    _formatModalShown = true;
    var reasonEl = document.getElementById("format-modal-reason");
    if (reasonEl) reasonEl.textContent = reason;
    document.getElementById("format-password").value = "";
    document.getElementById("format-pwd-error").style.display = "none";
    document.getElementById("format-progress").style.display = "none";
    document.getElementById("format-result").style.display = "none";
    document.getElementById("format-result").innerHTML = "";
    document.getElementById("btn-format-confirm").disabled = false;
    document.getElementById("format-modal-footer").style.display = "";
    var modal = new bootstrap.Modal(document.getElementById("formatModal"));
    modal.show();
    // Allow re-trigger after modal is closed
    document.getElementById("formatModal").addEventListener("hidden.bs.modal", function() {
        _formatModalShown = false;
    }, { once: true });
}

function doFormatStorage() {
    var pwd = document.getElementById("format-password").value;
    if (!pwd) {
        document.getElementById("format-pwd-error").textContent = "Enter password";
        document.getElementById("format-pwd-error").style.display = "";
        return;
    }
    document.getElementById("format-pwd-error").style.display = "none";
    document.getElementById("btn-format-confirm").disabled = true;
    document.getElementById("format-progress").style.display = "";

    fetch("api/system/format-storage", {
        method: "POST",
        headers: {
            "X-Requested-With": "XMLHttpRequest",
            "Content-Type": "application/json"
        },
        body: JSON.stringify({ password: pwd })
    })
        .then(function(r) { return r.json(); })
        .then(function(data) {
            document.getElementById("format-progress").style.display = "none";
            var resultEl = document.getElementById("format-result");
            resultEl.style.display = "";
            if (data.error === "wrong_password") {
                document.getElementById("format-pwd-error").textContent = "Wrong password";
                document.getElementById("format-pwd-error").style.display = "";
                document.getElementById("btn-format-confirm").disabled = false;
                resultEl.style.display = "none";
                return;
            }
            if (data.status === "formatted") {
                resultEl.innerHTML = '<div class="text-success fw-bold">Disk formatted successfully. Press Start to launch the system.</div>';
                document.getElementById("format-modal-footer").style.display = "none";
                // Auto-close after 3s
                setTimeout(function() {
                    var modalEl = document.getElementById("formatModal");
                    var bsModal = bootstrap.Modal.getInstance(modalEl);
                    if (bsModal) bsModal.hide();
                    var statusEl = document.getElementById("sys-ctrl-status");
                    if (statusEl) statusEl.textContent = "Formatted";
                    document.getElementById("btn-sys-start").disabled = false;
                }, 3000);
            } else {
                resultEl.innerHTML = '<div class="text-danger">Error: ' + (data.error || "unknown") + '</div>';
                document.getElementById("btn-format-confirm").disabled = false;
            }
        })
        .catch(function(e) {
            document.getElementById("format-progress").style.display = "none";
            document.getElementById("btn-format-confirm").disabled = false;
            var resultEl = document.getElementById("format-result");
            resultEl.style.display = "";
            resultEl.innerHTML = '<div class="text-danger">Error: ' + e.message + '</div>';
        });
}

// ── Operator & Bus ID dropdowns ────────────────────────────────────

function checkFleetReady() {
    var overlay = document.getElementById("no-data-overlay");
    var content = document.getElementById("mainTabContent");
    if (selectedOperator && selectedBusId) {
        if (overlay) overlay.style.display = "none";
        if (content) content.style.display = "";
        // Leaflet needs invalidateSize after container becomes visible
        if (map) setTimeout(function() { map.invalidateSize(); }, 100);
    } else {
        if (overlay) overlay.style.display = "flex";
        if (content) content.style.display = "none";
    }
}

function initDropdowns() {
    // Populate bus dropdown menu from ALL_BUS_IDS
    var busMenu = document.getElementById("bus-menu");
    if (!busMenu) return;
    busMenu.innerHTML = "";
    ALL_BUS_IDS.forEach(function(b) {
        var li = document.createElement("li");
        var a = document.createElement("a");
        a.className = "dropdown-item" + (b.active ? "" : " bus-inactive");
        a.href = "#";
        var chk = '<span class="bus-chk ' + (b.active ? "bus-chk-ok" : "bus-chk-off") + '">\u2713</span>';
        a.innerHTML = chk + b.id;
        a.addEventListener("click", function(e) {
            e.preventDefault();
            if (!b.active) return;
            selectedBusId = b.id;
            document.getElementById("bus-dropdown").innerHTML = 'Bus ID: <b>' + b.id + '</b>';
            checkFleetReady();
        });
        li.appendChild(a);
        busMenu.appendChild(li);
    });

    // Preselect from the URL, e.g. /?operator=Example%20Transit&bus=DEMO-001
    // (scripts/demo.sh prints such a link).
    var params = new URLSearchParams(window.location.search);
    var wantBus = params.get("bus");
    var wantOp = params.get("operator");
    ALL_BUS_IDS.forEach(function(b) {
        if (wantBus && b.id === wantBus && b.active) {
            selectedBusId = b.id;
            document.getElementById("bus-dropdown").innerHTML = 'Bus ID: <b>' + b.id + '</b>';
        }
    });
    document.querySelectorAll(".op-item").forEach(function(el) {
        if (wantOp && el.dataset.op === wantOp && !el.classList.contains("op-inactive")) {
            selectedOperator = wantOp;
            document.getElementById("operator-dropdown").innerHTML = 'Operator: <b>' + wantOp + '</b>';
        }
    });
    checkFleetReady();

    // Operator dropdown click handlers
    document.querySelectorAll(".op-item").forEach(function(el) {
        el.addEventListener("click", function(e) {
            e.preventDefault();
            if (el.classList.contains("op-inactive")) return;
            var name = el.dataset.op;
            if (name) {
                selectedOperator = name;
                document.getElementById("operator-dropdown").innerHTML = 'Operator: <b>' + name + '</b>';
                checkFleetReady();
            }
        });
    });
}

// ── Init ───────────────────────────────────────────────────────────

document.addEventListener("DOMContentLoaded", () => {
    try { initMap(); } catch (e) { /* initMap failed — silent */ }
    try { initAccelChart(); } catch (e) { /* silent */ }
    try { initExportForm(); } catch (e) { /* silent */ }
    try { initDropdowns(); } catch (e) { /* silent */ }
    connectMQTT();

    /* Header clock. Time zone of the displayed clock; any IANA name works,
       e.g. "Europe/Berlin". Timestamps in data and exports are not affected. */
    var CLOCK_TIMEZONE = "UTC";
    var clockEl = document.getElementById("local-clock");
    function updateClock() {
        if (!clockEl) return;
        var now = new Date();
        var s = now.toLocaleTimeString("en-GB", {
            timeZone: CLOCK_TIMEZONE,
            hour12: false,
            hour: "2-digit",
            minute: "2-digit",
            second: "2-digit"
        });
        clockEl.textContent = s;
    }
    updateClock();
    setInterval(updateClock, 1000);

    /* Owner status: owner-only controls (storage format) depend on it */
    fetch("api/auth/check").then(r => r.json()).then(d => {
        IS_OWNER = !!d.owner;
    }).catch(() => { IS_OWNER = false; });

    /* Init DRM module (drm.js) — start animation loop */
    if (typeof initDRM === "function") initDRM();

    /* Fix Leaflet map when switching tabs (hidden map doesn't render correctly) */
    const telTab = document.getElementById("tab-btn-telemetry");
    if (telTab) {
        telTab.addEventListener("shown.bs.tab", () => {
            if (map) setTimeout(() => map.invalidateSize(), 100);
        });
    }

    setInterval(loadExportFiles, 30000);

    /* System control — check status on load + periodic refresh */
    checkSystemStatus();
    setInterval(checkSystemStatus, 10000);

    /* Disk status — auto-detect invalid/new disk and show format modal */
    checkDiskStatus();
    setInterval(checkDiskStatus, 30000);

});

