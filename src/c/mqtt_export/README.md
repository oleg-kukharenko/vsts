# src/c/mqtt_export — MQTT bridge

`mqtt_export_service` connects the recorder to the broker:

- publishes live telemetry, health, storage and counters from the daemon
  (`mqtt_telemetry_publisher.c`);
- runs export requests from the dashboard and the app through `video_export`,
  and moves or uploads the result (`mqtt_export_handler.c`);
- registers running processes with the resource manager and publishes its
  state (`drm_mqtt_publisher.c`);
- plays the four resource-manager scenarios (`drm_scenario_engine.c`).

Also built here: `event_query` and `incident_report` (`src/c/tools/`).

Environment: `MQTT_HOST`, `MQTT_PORT` (default `localhost:1884`),
`MQTT_DEVICE_ID`, `EXPORT_LOCAL_DIR`, `EXPORT_UPLOAD_HOST`, `EXPORT_UPLOAD_USER`,
`EXPORT_UPLOAD_KEY`, `EXPORT_UPLOAD_DIR`, `TL_EXPORT_TMP_DIR`.

Build: `ninja -C build mqtt_export_service` (needs `libmosquitto-dev`).
Check: `mosquitto_sub -p 1884 -t 'telemetry/#' -v` while the demo runs.
Topics: [docs/mqtt-topics.md](../../../docs/mqtt-topics.md).
