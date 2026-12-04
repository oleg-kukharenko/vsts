import 'package:flutter/material.dart';
import 'package:flutter_svg/flutter_svg.dart';
import 'package:package_info_plus/package_info_plus.dart';
import 'package:telemetry_mobile/core/constants/app_strings.dart';

class AboutScreen extends StatelessWidget {
  const AboutScreen({super.key});

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);

    return Scaffold(
      appBar: AppBar(title: const Text('About')),
      body: FutureBuilder<PackageInfo>(
        future: PackageInfo.fromPlatform(),
        builder: (context, snap) {
          final version = snap.data?.version ?? '...';
          final build = snap.data?.buildNumber ?? '';

          return ListView(
            padding: const EdgeInsets.all(24),
            children: [
              // Logo + name + version
              Center(
                child: SvgPicture.asset('assets/logo.svg', width: 96, height: 96),
              ),
              const SizedBox(height: 16),
              Center(
                child: Text(
                  AppStrings.appName,
                  style: theme.textTheme.headlineSmall?.copyWith(
                    fontWeight: FontWeight.bold,
                  ),
                ),
              ),
              const SizedBox(height: 4),
              Center(
                child: Text(
                  'v$version build $build',
                  style: theme.textTheme.bodyMedium?.copyWith(
                    color: theme.colorScheme.onSurfaceVariant,
                  ),
                ),
              ),
              const SizedBox(height: 24),

              _Section(
                title: 'What is VSTS?',
                body: '**VSTS (Video Surveillance and Telemetry System)** is a '
                    'real-time telemetry and video surveillance platform '
                    'designed for public transit buses. It collects GPS, IMU, '
                    'passenger counting, camera feeds, and system health data '
                    'from onboard hardware and streams it to this app via MQTT.',
              ),

              _Section(
                title: 'Operator & Bus Selection',
                body: 'Use the **Operator** and **Bus ID** dropdown buttons in '
                    'the header bar to select the fleet operator and vehicle. '
                    'Currently only **Example Transit / DEMO-001** is active '
                    '(connected to the demo stand). Other operators and buses '
                    'are shown as inactive placeholders for future fleet expansion.',
              ),

              _Section(
                title: 'Starting / Stopping the System',
                body: 'Use the **Start** / **Stop** buttons in the header bar. '
                    'Starting launches onboard processes in dependency order: '
                    'emitters \u2192 daemon \u2192 DRM manager & MQTT export. '
                    'The button shows **Waiting\u2026** during the operation and '
                    'restores after the process log overlay closes. Stopping kills '
                    'all processes and cleans up sockets, locks, and DRM state files. '
                    'SSH commands are verified against the expected hostname to '
                    'prevent accidental execution on the wrong machine.',
              ),

              _Section(
                title: 'Data Emitters',
                body: 'Emitters are onboard services that generate and publish '
                    'real-time data streams via the daemon:\n'
                    '\u2022 **Video Emitter** \u2014 emulates up to 30 IP cameras, '
                    'streaming H.264/H.265 video via RTP to the daemon\u2019s '
                    'TCP ports (8554\u20138583). The daemon receives and records '
                    'the data.\n'
                    '\u2022 **Telemetry Emitter** \u2014 generates synchronized '
                    'telemetry: GPS (UBX-NAV-PVT, 10\u00A0Hz) is the master clock '
                    '\u2014 CAN signals (speed, RPM, steering, doors, turn signals) '
                    'and sensors (IMU, temperature, humidity, CO2) all derive from '
                    'GPS speed and heading. Turn signals activate at \u00B110\u00B0 '
                    'steering; hazard only during incidents.\n'
                    '\u2022 **Depth Emitter** \u2014 simulates an Intel D457 depth '
                    'camera at 640\u00d7480 @ 15\u00A0fps for the passenger counter.\n'
                    '\u2022 **System Monitor** \u2014 reports CPU, RAM, disk, '
                    'temperature, and network metrics for the health panel.',
              ),

              _Section(
                title: 'Passenger Counter',
                body: 'Uses a depth camera (**D457**) mounted above the door. '
                    'The pipeline: depth frames \u2192 foreground segmentation '
                    '\u2192 blob detection (**Union-Find**) \u2192 centroid '
                    'tracking (**greedy matching + EMA** smoothing) \u2192 '
                    'line-crossing detection (**hysteresis**). IN/OUT counts '
                    'and salon occupancy are displayed in the **Counting** tab '
                    'and on the map popup.\n\n'
                    'In demo mode the counter reads a synthesized depth stream '
                    'from the **Depth Emitter**, which generates centroid '
                    'trajectories on a virtual Intel D435 camera. The stream '
                    'uses the native **Z16** pixel format (16-bit depth per '
                    'pixel), fully matching the real sensor data format.',
              ),

              _Section(
                title: 'Camera Surveillance',
                body: 'Up to 30 IP cameras stream H.264/H.265 video. The Video '
                    'Emitter sends **RTP packets** to the Video Surveillance '
                    'Daemon\u2019s TCP ports (8554\u20138583). The daemon writes '
                    'to **RAW storage on an unformatted block device** \u2014 '
                    'all data areas (video, audio, telemetry) operate as ring '
                    'buffers that automatically overwrite the oldest data when '
                    'full. Each packet is indexed with **triple-redundant index '
                    'tables** (A/B/C checkpoint). The **Timeline (TL)** '
                    'maintains a bitwise data-presence map at 10\u00A0ms '
                    'granularity for fast random-access retrieval.\n\n'
                    'Each camera indicator shows a live snapshot updated every '
                    'few seconds. Clicking a camera toggles the corresponding '
                    'video stream on the emitter. Cameras can be enabled/disabled '
                    'individually or all at once via the **Cameras** panel.',
              ),

              _Section(
                title: 'DRM \u2014 Dynamic Resource Manager',
                body: 'DRM is a dynamic resource manager that distributes '
                    'system resources between onboard processes based on their '
                    'priority according to system event triggers: vehicle '
                    'stop/movement, door open/close, incident detection, '
                    'driver panic button, etc. The maximum system load is '
                    'maintained at **7.5 out of 8 CPU cores**, leaving headroom '
                    'for the OS and critical services.\n\n'
                    'DRM manages two types of processes:\n'
                    '\u2022 **Real processes** \u2014 actual running services '
                    '(Video Surveillance Daemon, video/telemetry/depth emitters, '
                    'passenger counter, MQTT export). Their CPU and memory usage '
                    'is measured directly from the OS.\n'
                    '\u2022 **Virtual processes** \u2014 placeholders for external '
                    'or planned services not managed by DRM directly. '
                    'Resources are allocated to virtual processes according '
                    'to their **estimated consumption**, ensuring accurate budget '
                    'accounting even when the process runs outside DRM '
                    'supervision.\n\n'
                    'The **DRM** tab shows all processes (real and virtual) with '
                    'CPU/memory usage, uptime, and restart counts.',
              ),

              _Section(
                title: 'DRM Scenarios',
                body: 'Scenario buttons simulate real-world '
                    'events to test resource reallocation:\n'
                    '\u2022 **City Route** \u2014 regular 10-stop route with door '
                    'openings, passenger boarding, and travel intervals.\n'
                    '\u2022 **Incident** \u2014 emergency event (severity 2\u20134) '
                    'that triggers camera priority boost, recording '
                    'escalation, and telemetry rate increase.\n'
                    '\u2022 **Rush Hour** \u2014 frequent stops with high passenger '
                    'load, stressing the counting pipeline and video streams.\n'
                    '\u2022 **Road Accident** \u2014 20-minute scenario simulating a '
                    'frontal collision at 5:00. At impact a **1.5g acceleration spike** '
                    'triggers the onboard **event recorder** (black box), which '
                    'captures 3-axis accelerometer, gyroscope, speed, and timestamp '
                    'at 10\u00A0Hz (30s pre + 20s post, 50s total). After the collision the vehicle stops, '
                    'hazard lights activate, doors open for passenger evacuation, '
                    'and an **incident report (CSV/XLSX)** is generated. The **Report** '
                    'button opens interactive charts (acceleration, angular velocity, '
                    'speed vs. time) with a vertical trigger line. Incident camera '
                    'recordings can be exported as MKV videos.\n\n'
                    'The **Depth Emitter** generates a unique centroid trajectory '
                    'pattern for each scenario, varying the number and speed of '
                    'virtual passengers to match the expected conditions.',
              ),

              _Section(
                title: 'Incident Workflow',
                body: 'When a collision or panic-button event occurs, the system '
                    'follows a multi-stage incident pipeline:\n\n'
                    '**1. Collision detection** \u2014 the onboard **Event Recorder** '
                    '(black box) continuously monitors 3-axis accelerometer and '
                    'gyroscope data at 10\u00A0Hz. Five trigger types: hard braking '
                    '(0.6g), collision (1.0g), hard acceleration (0.6g), rollover '
                    '(30\u00B0), and manual. When triggered, the recorder saves '
                    '**30\u00A0s of pre-trigger** and **20\u00A0s of post-trigger** '
                    'data (accel XYZ, gyro XYZ, speed, timestamp) \u2014 50\u00A0s '
                    'total per event. Up to 20 events in a circular buffer (~320\u00A0KB). '
                    'Minimum 30\u00A0s debounce between triggers.\n\n'
                    '**2. Incident report generation** \u2014 after post-capture '
                    'completes, the daemon signals the DRM scenario engine, which '
                    'spawns **incident_report** to generate a timestamped CSV report '
                    'from the recorded event block. The Go web server converts this '
                    'to an XLSX spreadsheet with formatted acceleration/speed charts.\n\n'
                    '**3. Dashboard notification** \u2014 the GPS marker blinks red on '
                    'the map. The **Alarm** indicator under the logo in the app header '
                    'turns red and starts blinking. The web map marker pulses red.\n\n'
                    '**4. Interactive report** \u2014 tap the **Reports** button in the '
                    'Counting screen to open the report viewer. Select an event from '
                    'the dropdown to see interactive charts: acceleration (g), angular '
                    'velocity (\u00B0/s), and speed (km/h) vs. time. A vertical red '
                    'trigger line marks the collision moment.\n\n'
                    '**5. Incident video export** \u2014 from the report view, tap the '
                    'camera icon in the top bar to select cameras (1\u201320) and export '
                    'MKV clips covering the collision window. The server extracts raw '
                    'video from the recording archive, decodes with FFmpeg, and muxes '
                    'into MKV. Progress is shown in real time.\n\n'
                    '**6. Save & share** \u2014 CSV/XLSX reports and MKV videos can be '
                    'downloaded, deleted, or shared via the system share sheet.\n\n'
                    'In the **Road Accident** demo scenario, the collision occurs at '
                    '~5:00 with a 6g acceleration spike. After impact the vehicle stops, '
                    'hazard lights activate, doors open for evacuation, and the full '
                    'incident pipeline runs automatically.',
              ),

              _Section(
                title: 'RSSI \u2014 Cellular Signal',
                body: 'Real-time cellular signal strength is displayed in the '
                    'dashboard header. The onboard system polls the cellular '
                    'modem (AT+CSQ) at 1\u00A0Hz via **/dev/ttyUSB2** and '
                    'publishes RSSI data over MQTT. Signal quality is shown '
                    'as **dBm** with a color-coded icon:\n'
                    '\u2022 **Green** (4+ bars) \u2014 strong signal (> \u221265 dBm)\n'
                    '\u2022 **Yellow** (2\u20133 bars) \u2014 moderate (\u221265 to \u221285 dBm)\n'
                    '\u2022 **Red** (0\u20131 bar) \u2014 weak or no signal (< \u221285 dBm)\n\n'
                    'In demo mode the RSSI emulator reads values from a JSON '
                    'file (/tmp/telemetry_rssi.json) to simulate signal '
                    'fluctuations along the route.',
              ),

              _Section(
                title: 'Map & GPS',
                body: 'The map shows the bus position in real time with a trail '
                    'of up to 1500 recent points. GPS is the master timing '
                    'source \u2014 all CAN and sensor data are synchronized to GPS '
                    'speed. In production, GPS data comes from a u-blox GNSS '
                    'receiver (DGPS); on the demo stand, from the Telemetry '
                    'Emitter. The **D457** indicator in the camera grid shows '
                    'the depth emitter status \u2014 tap to toggle on/off. During '
                    'a Road Accident scenario the marker blinks red.',
              ),

              _Section(
                title: 'Timelapse Video Export',
                body: 'The **Export** tab lets you create time-compressed '
                    'timelapse videos from any onboard camera for a given time '
                    'range. Select camera, start/end timestamps, and speed '
                    'multiplier (2\u00d7\u20139\u00d7). The server fetches raw '
                    'H.265 chunks from the recording archive, decodes them with '
                    'multi-threaded FFmpeg (up to 6 threads) using GPU '
                    'acceleration, re-encodes at the target speed via VAAPI, '
                    'and muxes into an **MKV** (H.265 video + Opus audio + ASS '
                    'telemetry subtitles). Progress is streamed back in real '
                    'time. Completed videos can be played back inline or shared '
                    'directly from the app.',
              ),

              _Section(
                title: 'Updates',
                body: 'The app checks for new versions automatically. When an '
                    'update is available, go to **Settings \u2192 Update** to '
                    'download and install the latest APK directly from the '
                    'VSTS server.',
              ),

              const SizedBox(height: 12),
              const Divider(),
              const SizedBox(height: 12),

            ],
          );
        },
      ),
    );
  }
}

class _Section extends StatelessWidget {
  const _Section({required this.title, required this.body});

  final String title;
  final String body;

  /// Parses **bold** markers into TextSpans.
  static List<TextSpan> _parseBold(String text, TextStyle? base) {
    final spans = <TextSpan>[];
    final bold = base?.copyWith(fontWeight: FontWeight.bold);
    final parts = text.split('**');
    for (var i = 0; i < parts.length; i++) {
      if (parts[i].isEmpty) continue;
      spans.add(TextSpan(text: parts[i], style: i.isOdd ? bold : base));
    }
    return spans;
  }

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final base = theme.textTheme.bodyMedium;
    return Padding(
      padding: const EdgeInsets.only(bottom: 20),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Text(
            title,
            style: theme.textTheme.titleSmall?.copyWith(
              color: theme.colorScheme.primary,
              fontWeight: FontWeight.w600,
            ),
          ),
          const SizedBox(height: 6),
          Text.rich(TextSpan(children: _parseBold(body, base))),
        ],
      ),
    );
  }
}

