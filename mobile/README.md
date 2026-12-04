# mobile — VSTS app (Flutter)

Shows the same live data as the dashboard: map with track, gauges, cameras,
passenger counting, resource-manager processes and scenarios, exports.

Build (Flutter 3.27 or newer):

```bash
cd mobile
flutter pub get
flutter analyze
flutter build apk --release \
  --dart-define=VSTS_HOST=dashboard.example.org \
  --dart-define=VSTS_ACCESS_CODE=<the server's VSTS_GATE_CODE> \
  --dart-define=VSTS_DEVICE_ID=<optional: preferred recorder>
```

The host and the access code are compiled into the app
(`lib/core/constants/server_defaults.dart`). The app connects to
`wss://<host>/telemetry/ws` and to the dashboard server's HTTP API.

Layout: `lib/core` (constants, theme, widgets), `lib/data` (MQTT and HTTP
services, models), `lib/features/*` (screens: dashboard, map, counting, drm,
export, settings, about, login).

`flutter test` runs one widget test. `scripts/deploy.sh` builds the Android
APK; the iOS project is included but was not built for this release.
