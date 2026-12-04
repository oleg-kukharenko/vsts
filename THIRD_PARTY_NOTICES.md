# Third-party notices

VSTS is licensed under the Apache License 2.0 (see `LICENSE`). This file lists
code by others that is included in the repository, and the libraries and
programs the build uses from the system. Versions are those in the repository
or, for system packages, those of Ubuntu 24.04 at the time of writing.

## Included in this repository

| Component | Version | License | Location |
|---|---|---|---|
| cJSON | 1.7.19 | MIT, Copyright (c) 2009-2017 Dave Gamble and cJSON contributors | `vendor/cJSON/` (licence text in `vendor/cJSON/LICENSE`); compiled into `mqtt_export_service` |
| Bootstrap | 5.3.0 | MIT, Copyright 2011-2023 The Bootstrap Authors | `src/web_server_go/static/vendor/bootstrap.*` |
| Chart.js | 4.4.0 | MIT, Copyright (c) 2023 Chart.js Contributors | `src/web_server_go/static/vendor/chart.umd.min.js` |
| Leaflet | 1.9.4 | BSD-2-Clause, Copyright (c) 2010-2023 Vladimir Agafonkin, (c) 2010-2011 CloudMade | `src/web_server_go/static/vendor/leaflet.*`, `vendor/images/` |
| pako | 2.1.0 | MIT AND Zlib | `src/web_server_go/static/vendor/pako.min.js` |
| MQTT.js | 5.x (browser bundle, includes buffer, punycode, debug, readable-stream) | MIT | `src/web_server_go/static/vendor/mqtt.min.js` |
| QRCode.js (davidshimjs/qrcodejs) | — | MIT | `src/web_server_go/static/vendor/qrcode.min.js` |

The minified MQTT.js and QRCode.js files carry no licence header; their
upstream projects are MIT-licensed.

Fonts: the export overlay uses a built-in 5×7 bitmap font written for this
project in the style of common character-LCD fonts
(`src/cpp/core/tl_export_tlmjpeg.cpp`); the depth and counter viewers use
built-in 3×5 bitmap fonts. No font files are included. The `ffmpeg` drawtext
filter and the SDL status monitor use the system DejaVu fonts
(`fonts-dejavu-core`, Bitstream Vera licence).

Images in `mobile/assets/` were made for this project.

## Linked from the system (C and C++)

All system libraries are linked dynamically; nothing is linked statically
except the project's own libraries.

| Library | Used by | License |
|---|---|---|
| glibc (pthread, libm, librt) | all | LGPL-2.1+ |
| libyaml | daemon, export, camera emulator | MIT |
| ALSA (libasound) | daemon | LGPL-2.1+ |
| libmosquitto | MQTT bridge, passenger counter | EPL-2.0 or EDL-1.0 |
| zlib | MQTT bridge | Zlib |
| FFmpeg libavcodec, libavformat, libavutil, libswscale | export (decoding) | LGPL-2.1+; GPL-2.0+ when FFmpeg is built with GPL parts, as Ubuntu's is |
| libjpeg-turbo (TurboJPEG) | export | BSD-3-Clause, IJG, Zlib |
| GStreamer, gst-rtsp-server, GLib | camera emulator | LGPL-2.1+ |
| Qt 6 (Core, Gui, Widgets) | camera emulator, export GUI | LGPL-3.0 (or GPL / commercial) |
| SDL2, SDL2_ttf | depth emulator and viewer, counter viewer, daemon status monitor | Zlib |

No Qt module that is available only under the GPL is used.

## Programs run at run time

| Program | Used for | License |
|---|---|---|
| `ffmpeg` | encoding exports (libx265, libx264, VAAPI, MJPEG, Opus, AAC), generating demo clips | GPL-2.0+ as built by Ubuntu (libx264 and libx265 are GPL) |
| `gst-launch-1.0` with rtspsrc, rtph264depay/rtph265depay, h264parse/h265parse, tcpclientsink | per-camera RTSP client of the daemon | LGPL-2.1+ |
| Mosquitto | MQTT broker | EPL-2.0 or EDL-1.0 |

A binary of this project built against Ubuntu's FFmpeg and distributed falls
under the GPL. The repository contains source code only.

## Go modules (dashboard server)

| Module | License |
|---|---|
| golang.org/x/crypto, x/net, x/sys, x/text | BSD-3-Clause |
| github.com/xuri/excelize/v2, github.com/xuri/efp, github.com/xuri/nfp | BSD-3-Clause |
| github.com/richardlehane/mscfb, github.com/richardlehane/msoleps | Apache-2.0 |
| github.com/tiendc/go-deepcopy | MIT |

Exact versions are in `src/web_server_go/go.mod` and `go.sum`.

## Flutter packages (mobile app)

Direct dependencies from `mobile/pubspec.yaml` (resolved versions in
`pubspec.lock`): chewie, connectivity_plus, cupertino_icons, dio, drift,
fl_chart, flutter_map, flutter_riverpod, flutter_secure_storage,
flutter_svg, freezed_annotation, go_router, intl, json_annotation, latlong2,
mqtt_client, open_filex, package_info_plus, path, path_provider,
permission_handler, riverpod_annotation, share_plus, shared_preferences,
sqlite3_flutter_libs (bundles SQLite, public domain), url_launcher,
video_player. They are published on pub.dev under BSD-3-Clause, MIT or
Apache-2.0; the licence of each is shown on its pub.dev page and, in the
built app, under Settings → About → View licenses. The
app uses Material Icons (Apache-2.0).

## Data and protocols

- **J1939**: the CAN code uses PGN and SPN numbers, scaling and offsets for
  nine parameter groups (CCVS, EEC1, EEC2, EBC1, DD, ET1, VDC2, lighting,
  door control; 11 SPNs), taken from publicly available sources. The
  repository contains no extract of the SAE J1939 Digital Annex.
- **Maps**: the dashboard and the app load tiles from OpenStreetMap
  (© OpenStreetMap contributors, ODbL). The public tile servers are for light
  use only (https://operations.osmfoundation.org/policies/tiles/); use your
  own tile server in production.
- **H.264 and H.265** may require patent licences for commercial use.
