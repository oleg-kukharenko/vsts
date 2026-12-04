# Development

## Build

```bash
make build        # CMake + Ninja (C/C++) and the Go server into build/
make test         # ctest (timeline self-test) and go vet / go test
make test-integration   # demo with 2 cameras and end-to-end checks (sudo for vcan0, setcap)
```

The same by hand:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build
(cd src/web_server_go && CGO_ENABLED=0 go build -o ../../build/telemetry_web_server .)
```

CMake options:

| Option | Default | Effect |
|---|---|---|
| `CMAKE_BUILD_TYPE` | — | `Release` for normal use |
| `VSTS_NATIVE_OPT` | `OFF` | `-O3 -march=x86-64-v3` for the export library (needs AVX2 on the machine that runs it) |

`video_export_gui` and `emitter_video_gui` are built only when Qt 6 Widgets is
found. `passenger_counter` publishes to MQTT only when libmosquitto is found.
Rebuilding `drm_manager` drops its file capabilities; the build tries
`sudo -n setcap` as a post-build step and prints the command to run if that
needs a password.

The mobile app is built separately, see [mobile/README.md](../mobile/README.md).

## Layout

```
config/            system.yaml, network.env.example
deploy/            Docker demo, Mosquitto, nginx, systemd examples
docs/              this documentation
mobile/            Flutter app
scripts/           demo, tests, installation, deployment
src/c/core/        recorder daemon
src/c/drm/         resource manager
src/c/mqtt_export/ MQTT bridge, scenarios
src/c/tools/       black-box tools
src/c/tests/       timeline self-test, daemon status monitor
src/cpp/           export, emulators, passenger counting
src/web_server_go/ dashboard server and frontend
vendor/cJSON/      vendored JSON parser
```

Every directory with code has a short README.

## Configuration in code

`config/system.yaml` is parsed by `src/c/core/telemetry_config.c` (flat keys
such as `storage.index_divisor`) into `g_cfg`; the C++ tools read the same file
through `src/cpp/core/video_export_lib.cpp`. A key that is missing keeps its
default from `telemetry_config.c`. Compile-time constants that are not in the
file: `MAX_CAMERAS` (30), `TIMELINE_SLOT_MS` (10), the event recorder sizes
(`src/c/include/common.h`).

## Conventions

- C11 for C, C++17 for C++, Go formatted with `gofmt`.
- Log through `log_info` / `log_warn` / `log_error` (`src/c/core/logger.c`)
  in the daemon; the other C programs print to stderr, which
  `telemetry-autostart.sh` redirects to `logs/`.
- Error codes are the negative values in `src/c/include/errors.h`.
- Commit messages in English, imperative mood.

## Secret scanning

`.pre-commit-config.yaml` runs gitleaks before every commit:

```bash
pip install pre-commit && pre-commit install
```

CI runs the same scan over the whole history.

## CI

`.github/workflows/ci.yml` on `ubuntu-24.04`:

| Job | What |
|---|---|
| Build and unit tests | build with `-Wall -Wextra` (warnings reported, not fatal), `ctest`, `gofmt`, `go vet`, `go test`, Go build |
| Integration | `scripts/test_integration.sh`; skipped with a warning when the runner has no `vcan` module |
| Secret scan | gitleaks over the history |
| Flutter analyze | `flutter analyze` on the app |

What CI cannot run is listed in [testing.md](testing.md#not-covered-by-ci).
