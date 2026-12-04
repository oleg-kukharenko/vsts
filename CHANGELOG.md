# Changelog

## 0.9.0 — first public release (internal build 2.6.9)

- Recorder daemon, raw storage with timeline, black box, export, MQTT bridge,
  resource manager, passenger-counting prototype, emulators, Go dashboard and
  Flutter app, as described in the README.
- One-command demo on x86-64 (`scripts/demo.sh`), Docker image
  (`deploy/docker/`), integration test (`scripts/test_integration.sh`).
- Status: MVP on a bench with emulated sources; not run on a bus or on the
  target Jetson board.
