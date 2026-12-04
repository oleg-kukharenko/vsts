# examples/

Output of the demo with synthetic data, so the formats can be seen without
running anything. All values come from the emulators.

| File | What | Produced by |
|---|---|---|
| `incident_road_accident.csv` | black-box event of the Road Accident scenario: 30 s before and 20 s after a 1.5 g frontal collision, IMU and speed samples, summary | `incident_report` (started by the scenario) |
| `incident_road_accident.xlsx` | the same event as a spreadsheet with acceleration, gyroscope and speed charts | dashboard server, `GET /api/events/0/excel` |
| `export_cam1.mkv.metrics.json` | timing of a one-minute CPU export of camera 1: per-chunk decode, overlay, encode and write times | `video_export tl-mjpeg` |
| `candump_vcan0.txt` | 40 J1939 frames from the CAN emulator (`candump -tA vcan0`) | `emitter_telemetry` |

The CAN identifiers are the nine parameter groups listed in
`config/system.yaml` (`telemetry.can_filter_ids`); decoding is in
`src/c/core/can_signals.c`.

A frame of an export with GPS, sensor and CAN values drawn on it is in
[docs/img/export_frame.jpg](../docs/img/export_frame.jpg).
