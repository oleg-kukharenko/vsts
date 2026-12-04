import 'dart:collection';
import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:fl_chart/fl_chart.dart';
import 'package:telemetry_mobile/core/constants/app_colors.dart';
import 'package:telemetry_mobile/core/utils/formatters.dart';
import 'package:telemetry_mobile/core/widgets/connection_banner.dart';
import 'package:telemetry_mobile/core/widgets/metric_card.dart';
import 'package:telemetry_mobile/core/providers/fleet_selection_provider.dart';
import 'package:telemetry_mobile/features/dashboard/providers/dashboard_provider.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';
import 'package:telemetry_mobile/features/dashboard/widgets/health_grid.dart';
import 'package:telemetry_mobile/features/dashboard/widgets/storage_bar.dart';

class DashboardScreen extends ConsumerWidget {
  const DashboardScreen({super.key});

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final selection = ref.watch(fleetSelectionProvider);
    final fleetReady = selection.operator_ != null && selection.busId != null;
    final statusAsync = ref.watch(statusProvider);
    final countersAsync = ref.watch(countersProvider);
    final sensorsAsync = ref.watch(sensorsProvider);
    final canAsync = ref.watch(dashCanProvider);
    final rssiAsync = ref.watch(rssiProvider);
    final theme = Theme.of(context);

    return Column(
      children: [
        const ConnectionBanner(),
        Expanded(
          child: !fleetReady || !statusAsync.hasValue
              ? Center(
                  child: Column(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      Icon(
                        Icons.cloud_off,
                        size: 64,
                        color: Colors.grey.shade400,
                      ),
                      const SizedBox(height: 16),
                      Text(
                        'No Data',
                        style: theme.textTheme.headlineSmall,
                      ),
                      const SizedBox(height: 8),
                      Text(
                        'Select Operator and Bus ID',
                        style: theme.textTheme.bodySmall?.copyWith(
                          color: Colors.white,
                        ),
                        textAlign: TextAlign.center,
                      ),
                    ],
                  ),
                )
              : RefreshIndicator(
                  onRefresh: () async {
                    ref.invalidate(statusProvider);
                  },
                  child: ListView(
                    padding: const EdgeInsets.all(8),
                    children: [
                      // System status
                      IntrinsicHeight(
                        child: Row(
                          crossAxisAlignment: CrossAxisAlignment.stretch,
                          children: [
                            Expanded(
                              child: MetricCard(
                                title: 'Uptime',
                                value: Formatters.duration(
                                  statusAsync.value!.uptime,
                                ),
                                icon: Icons.timer,
                                compact: true,
                              ),
                            ),
                            Expanded(
                              child: MetricCard(
                                title: 'Cameras',
                                value: '${statusAsync.value!.cameraCount}',
                                icon: Icons.videocam,
                                compact: true,
                              ),
                            ),
                            Expanded(
                              child: MetricCard(
                                title: 'Status',
                                value: statusAsync.value!.overallStatus,
                                icon: Icons.monitor_heart,
                                color: _statusColor(
                                  statusAsync.value!.overallStatus,
                                ),
                                compact: true,
                              ),
                            ),
                            Expanded(
                              child: MetricCard(
                                title: 'Signal',
                                value: rssiAsync.hasValue
                                    ? '${rssiAsync.value!.rssiDbm} dBm'
                                    : '—',
                                icon: _signalIcon(rssiAsync.valueOrNull?.signalBars ?? 0),
                                color: _signalColor(rssiAsync.valueOrNull?.signalBars ?? 0),
                                compact: true,
                              ),
                            ),
                          ],
                        ),
                      ),

                      const SizedBox(height: 8),

                      // Health grid
                      const HealthGrid(),

                      const SizedBox(height: 8),

                      // Storage bar
                      const StorageBar(),

                      const SizedBox(height: 2),

                      // CPU, GPU, RAM bars
                      const _CpuRamBars(),

                      const SizedBox(height: 8),

                      // Counters
                      Row(
                        children: [
                          Expanded(
                            child: MetricCard(
                              title: 'Data Rate',
                              value: countersAsync.hasValue
                                  ? '${(countersAsync.value!.videoBytesPerSec / 1024).toStringAsFixed(0)} KB/s'
                                  : '—',
                              icon: Icons.speed,
                            ),
                          ),
                          Expanded(
                            child: MetricCard(
                              title: 'Frame Drops',
                              value: countersAsync.hasValue
                                  ? countersAsync.value!.videoFramesDropped.toStringAsFixed(0)
                                  : '—',
                              icon: Icons.warning_amber,
                              color:
                                  (countersAsync.valueOrNull
                                              ?.videoFramesDropped ??
                                          0) >
                                      0
                                  ? AppColors.warning
                                  : null,
                            ),
                          ),
                        ],
                      ),

                      const SizedBox(height: 8),

                      // Sensors (temperature, humidity, pressure)
                      Row(
                        children: [
                          Expanded(
                            child: MetricCard(
                              title: 'Temperature',
                              value: sensorsAsync.hasValue
                                  ? '${sensorsAsync.value!.temp.toStringAsFixed(1)}\u00B0C'
                                  : '—',
                              icon: Icons.thermostat,
                            ),
                          ),
                          Expanded(
                            child: MetricCard(
                              title: 'Humidity',
                              value: sensorsAsync.hasValue
                                  ? '${sensorsAsync.value!.humidity.toStringAsFixed(0)}%'
                                  : '—',
                              icon: Icons.water_drop,
                            ),
                          ),
                          Expanded(
                            child: MetricCard(
                              title: 'Pressure',
                              value: sensorsAsync.hasValue
                                  ? '${sensorsAsync.value!.pressure.toStringAsFixed(1)} hPa'
                                  : '—',
                              icon: Icons.speed,
                            ),
                          ),
                        ],
                      ),

                      const SizedBox(height: 8),

                      // CAN bus data — row 1: Speed, RPM, Coolant
                      Row(
                        children: [
                          Expanded(
                            child: MetricCard(
                              title: 'Speed',
                              value: canAsync.hasValue
                                  ? '${(canAsync.value!.speedKmh).toStringAsFixed(0)} km/h'
                                  : '—',
                              icon: Icons.speed,
                            ),
                          ),
                          Expanded(
                            child: MetricCard(
                              title: 'RPM',
                              value: canAsync.hasValue
                                  ? '${canAsync.value!.rpm.toStringAsFixed(0)}'
                                  : '—',
                              icon: Icons.autorenew,
                            ),
                          ),
                          Expanded(
                            child: MetricCard(
                              title: 'Coolant',
                              value: canAsync.hasValue
                                  ? '${canAsync.value!.coolantTemp.toStringAsFixed(0)}\u00B0C'
                                  : '—',
                              icon: Icons.thermostat,
                              color:
                                  (canAsync.valueOrNull?.coolantTemp ?? 0) > 100
                                      ? AppColors.warning
                                      : null,
                            ),
                          ),
                        ],
                      ),

                      const SizedBox(height: 4),

                      // CAN bus data — row 2: Fuel, Brake, Turn/Doors
                      Row(
                        children: [
                          Expanded(
                            child: MetricCard(
                              title: 'Fuel',
                              value: canAsync.hasValue
                                  ? '${canAsync.value!.fuelPct.toStringAsFixed(0)}%'
                                  : '—',
                              icon: Icons.local_gas_station,
                              color:
                                  (canAsync.valueOrNull?.fuelPct ?? 100) < 15
                                      ? AppColors.warning
                                      : null,
                            ),
                          ),
                          Expanded(
                            child: MetricCard(
                              title: 'Brake',
                              value: canAsync.hasValue
                                  ? '${canAsync.value!.brakePct > 5 ? 'ON' : 'OFF'}'
                                  : '—',
                              icon: Icons.pan_tool,
                              color:
                                  (canAsync.valueOrNull?.brakePct ?? 0) > 5
                                      ? AppColors.warning
                                      : null,
                            ),
                          ),
                          Expanded(
                            child: MetricCard(
                              title: 'Doors',
                              value: canAsync.hasValue
                                  ? (canAsync.value!.doorStatus > 0 ? 'OPEN' : 'CLOSED')
                                  : '—',
                              icon: Icons.door_front_door,
                            ),
                          ),
                        ],
                      ),

                      const SizedBox(height: 8),

                      // Real-time acceleration chart
                      const _AccelerationChart(),

                      const SizedBox(height: 8),

                      // MQTT msg/s counter
                      const _MqttMsgCounter(),

                      const SizedBox(height: 8),

                      // Camera grid 6x5 + depth
                      _CameraGrid(
                        activeMask: statusAsync.value!.cameraActiveMask,
                        depthActive: statusAsync.value!.depthActive,
                      ),
                    ],
                  ),
                ),
        ),
      ],
    );
  }

  Color _statusColor(String status) {
    return switch (status.toUpperCase()) {
      'OK' => AppColors.success,
      'WARN' => AppColors.warning,
      _ => AppColors.error,
    };
  }

  IconData _signalIcon(int bars) {
    return switch (bars) {
      0 => Icons.signal_cellular_0_bar,
      1 => Icons.signal_cellular_alt_1_bar,
      2 => Icons.signal_cellular_alt_2_bar,
      3 => Icons.signal_cellular_alt,
      _ => Icons.signal_cellular_4_bar,
    };
  }

  Color _signalColor(int bars) {
    if (bars >= 4) return AppColors.success;
    if (bars >= 2) return AppColors.warning;
    return AppColors.error;
  }
}

class _CameraGrid extends ConsumerWidget {
  const _CameraGrid({required this.activeMask, required this.depthActive});

  final int activeMask;
  final bool depthActive;

  int get _activeCount {
    int count = 0;
    for (int i = 0; i < 20; i++) {
      if ((activeMask & (1 << i)) != 0) count++;
    }
    return count;
  }

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final active = _activeCount;
    final allOn = active == 20;
    final allOff = active == 0;

    return Card(
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(
              'Cameras',
              style: Theme.of(context).textTheme.titleSmall,
            ),
            const SizedBox(height: 6),
            // All ON / All OFF — centered, compact
            Row(
              mainAxisAlignment: MainAxisAlignment.center,
              children: [
                SizedBox(
                  height: 22,
                  child: allOn
                      ? FilledButton(
                          onPressed: () => _cameraBulk(ref, 'on'),
                          style: FilledButton.styleFrom(
                            backgroundColor: AppColors.success,
                            padding: const EdgeInsets.symmetric(horizontal: 10),
                            textStyle: const TextStyle(fontSize: 11),
                          ),
                          child: const Text('All ON'),
                        )
                      : OutlinedButton(
                          onPressed: () => _cameraBulk(ref, 'on'),
                          style: OutlinedButton.styleFrom(
                            padding: const EdgeInsets.symmetric(horizontal: 10),
                            textStyle: const TextStyle(fontSize: 11),
                          ),
                          child: const Text('All ON'),
                        ),
                ),
                const SizedBox(width: 6),
                SizedBox(
                  height: 22,
                  child: allOff
                      ? FilledButton(
                          onPressed: () => _cameraBulk(ref, 'off'),
                          style: FilledButton.styleFrom(
                            backgroundColor: Colors.grey,
                            padding: const EdgeInsets.symmetric(horizontal: 10),
                            textStyle: const TextStyle(fontSize: 11),
                          ),
                          child: const Text('All OFF'),
                        )
                      : OutlinedButton(
                          onPressed: () => _cameraBulk(ref, 'off'),
                          style: OutlinedButton.styleFrom(
                            padding: const EdgeInsets.symmetric(horizontal: 10),
                            textStyle: const TextStyle(fontSize: 11),
                          ),
                          child: const Text('All OFF'),
                        ),
                ),
              ],
            ),
            const SizedBox(height: 6),
            // 4 rows x 5 columns = 20 cameras (equal squares)
            GridView.count(
              crossAxisCount: 5,
              shrinkWrap: true,
              physics: const NeverScrollableScrollPhysics(),
              mainAxisSpacing: 4,
              crossAxisSpacing: 4,
              children: List.generate(20, (i) {
                final active = (activeMask & (1 << i)) != 0;
                return _CameraCell(
                  index: i + 1,
                  active: active,
                  onTap: () => _toggleCamera(ref, i + 1),
                );
              }),
            ),
            const SizedBox(height: 4),
            // Depth camera — full width, blue when active, clickable
            GestureDetector(
              onTap: () => _toggleDepth(ref),
              child: Container(
                width: double.infinity,
                height: 32,
                decoration: BoxDecoration(
                  color: depthActive
                      ? const Color(0xFF0d6efd)
                      : Colors.grey.shade300,
                  borderRadius: BorderRadius.circular(4),
                ),
                child: Center(
                  child: Text(
                    'Intel Depth Camera D457',
                    style: TextStyle(
                      color: depthActive ? Colors.white : Colors.grey.shade600,
                      fontWeight: FontWeight.bold,
                      fontSize: 13,
                    ),
                  ),
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }

  void _toggleCamera(WidgetRef ref, int cameraId) {
    final api = ref.read(apiServiceProvider);
    api.toggleCamera(cameraId);
  }

  void _cameraBulk(WidgetRef ref, String action) {
    final api = ref.read(apiServiceProvider);
    api.cameraBulk(action);
  }

  void _toggleDepth(WidgetRef ref) {
    final api = ref.read(apiServiceProvider);
    api.toggleDepth();
  }
}

class _CameraCell extends StatelessWidget {
  const _CameraCell({
    required this.index,
    required this.active,
    this.label,
    this.onTap,
  });

  final int index;
  final bool active;
  final String? label;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) {
    return GestureDetector(
      onTap: onTap,
      child: Container(
        decoration: BoxDecoration(
          color: active ? AppColors.success : Colors.grey.shade300,
          borderRadius: BorderRadius.circular(4),
        ),
        child: Center(
          child: Text(
            label ?? '$index',
            style: TextStyle(
              color: active ? Colors.white : Colors.grey.shade600,
              fontWeight: FontWeight.bold,
              fontSize: 13,
            ),
          ),
        ),
      ),
    );
  }
}

class _CpuRamBars extends ConsumerWidget {
  const _CpuRamBars();

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final healthAsync = ref.watch(healthProvider);

    return healthAsync.when(
      data: (h) {
        // CPU: usage as fraction of cores (e.g. 3.2/8)
        final cpuCores = h.cpuCores > 0 ? h.cpuCores : 8;
        final cpuLoad = h.cpuUsagePct / 100 * cpuCores;
        final cpuPct = (cpuLoad / cpuCores).clamp(0.0, 1.0);
        final Color cpuColor;
        if (cpuLoad > 7.2) {
          cpuColor = const Color(0xFFDC3545);
        } else if (cpuLoad > 6) {
          cpuColor = const Color(0xFFFFC107);
        } else {
          cpuColor = const Color(0xFF0D6EFD);
        }

        // GPU: usage %
        final gpuPct = (h.gpuUsagePct / 100).clamp(0.0, 1.0);
        final Color gpuColor;
        if (h.gpuUsagePct > 90) {
          gpuColor = const Color(0xFFDC3545);
        } else if (h.gpuUsagePct > 70) {
          gpuColor = const Color(0xFFFFC107);
        } else {
          gpuColor = const Color(0xFF0D6EFD);
        }

        // RAM: used GB
        final ramTotalGb = h.ramTotalBytes / 1073741824;
        final ramUsedGb = h.ramUsedBytes / 1073741824;
        final ramPct = ramTotalGb > 0
            ? (ramUsedGb / ramTotalGb).clamp(0.0, 1.0)
            : 0.0;
        final Color ramColor;
        if (ramUsedGb > 14) {
          ramColor = const Color(0xFFDC3545);
        } else if (ramUsedGb > 12) {
          ramColor = const Color(0xFFFFC107);
        } else {
          ramColor = const Color(0xFF0D6EFD);
        }

        return Column(
          children: [
            _ResourceBar(
              label: 'CPU',
              value: '${cpuLoad.toStringAsFixed(1)} / $cpuCores cores',
              progress: cpuPct,
              color: cpuColor,
            ),
            const SizedBox(height: 2),
            _ResourceBar(
              label: 'GPU',
              value: '${h.gpuUsagePct.toStringAsFixed(0)}%',
              progress: gpuPct,
              color: gpuColor,
            ),
            const SizedBox(height: 2),
            _ResourceBar(
              label: 'RAM',
              value: '${ramUsedGb.toStringAsFixed(1)} / ${ramTotalGb.toStringAsFixed(1)} GB',
              progress: ramPct,
              color: ramColor,
            ),
          ],
        );
      },
      loading: () => const SizedBox.shrink(),
      error: (_, __) => const SizedBox.shrink(),
    );
  }
}

class _ResourceBar extends StatelessWidget {
  const _ResourceBar({
    required this.label,
    required this.value,
    required this.progress,
    required this.color,
  });

  final String label;
  final String value;
  final double progress;
  final Color color;

  @override
  Widget build(BuildContext context) {
    return Card(
      child: Padding(
        padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 4),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(
              mainAxisAlignment: MainAxisAlignment.spaceBetween,
              children: [
                Text(label, style: Theme.of(context).textTheme.titleSmall),
                Text(value, style: Theme.of(context).textTheme.bodySmall),
              ],
            ),
            const SizedBox(height: 2),
            ClipRRect(
              borderRadius: BorderRadius.circular(4),
              child: LinearProgressIndicator(
                value: progress,
                minHeight: 10,
                backgroundColor: Colors.grey.shade300,
                valueColor: AlwaysStoppedAnimation<Color>(color),
              ),
            ),
          ],
        ),
      ),
    );
  }
}

/// Real-time 3-axis acceleration chart (last 10s of data).
class _AccelerationChart extends ConsumerStatefulWidget {
  const _AccelerationChart();

  @override
  ConsumerState<_AccelerationChart> createState() => _AccelerationChartState();
}

class _AccelerationChartState extends ConsumerState<_AccelerationChart> {
  static const _maxPoints = 100; // ~10s at 10 Hz
  final _axBuf = Queue<FlSpot>();
  final _ayBuf = Queue<FlSpot>();
  final _azBuf = Queue<FlSpot>();
  int _tick = 0;

  @override
  Widget build(BuildContext context) {
    ref.listen(sensorsProvider, (_, next) {
      if (!next.hasValue) return;
      final s = next.value!;
      final x = _tick.toDouble();
      _tick++;
      _axBuf.addLast(FlSpot(x, s.accelX));
      _ayBuf.addLast(FlSpot(x, s.accelY));
      _azBuf.addLast(FlSpot(x, s.accelZ));
      while (_axBuf.length > _maxPoints) {
        _axBuf.removeFirst();
        _ayBuf.removeFirst();
        _azBuf.removeFirst();
      }
      if (mounted) setState(() {});
    });

    if (_axBuf.isEmpty) {
      return Card(
        child: Padding(
          padding: const EdgeInsets.all(12),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Text('Acceleration (m/s\u00B2)',
                  style: Theme.of(context).textTheme.titleSmall),
              const SizedBox(height: 40),
              const Center(child: Text('Waiting for data...')),
              const SizedBox(height: 40),
            ],
          ),
        ),
      );
    }

    return Card(
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(
              children: [
                Text('Acceleration (m/s\u00B2)',
                    style: Theme.of(context).textTheme.titleSmall),
                const Spacer(),
                _LegendDot(color: Colors.red, label: 'X'),
                const SizedBox(width: 6),
                _LegendDot(color: Colors.green, label: 'Y'),
                const SizedBox(width: 6),
                _LegendDot(color: Colors.blue, label: 'Z'),
              ],
            ),
            const SizedBox(height: 4),
            SizedBox(
              height: 120,
              child: LineChart(
                LineChartData(
                  lineBarsData: [
                    _line(_axBuf, Colors.red),
                    _line(_ayBuf, Colors.green),
                    _line(_azBuf, Colors.blue),
                  ],
                  gridData: const FlGridData(
                      show: true, drawVerticalLine: false),
                  titlesData: const FlTitlesData(
                    bottomTitles: AxisTitles(
                        sideTitles: SideTitles(showTitles: false)),
                    topTitles: AxisTitles(
                        sideTitles: SideTitles(showTitles: false)),
                    rightTitles: AxisTitles(
                        sideTitles: SideTitles(showTitles: false)),
                    leftTitles: AxisTitles(
                      sideTitles: SideTitles(
                        showTitles: true,
                        reservedSize: 32,
                      ),
                    ),
                  ),
                  borderData: FlBorderData(show: false),
                  lineTouchData: const LineTouchData(enabled: false),
                  clipData: const FlClipData.all(),
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }

  LineChartBarData _line(Queue<FlSpot> buf, Color color) {
    return LineChartBarData(
      spots: buf.toList(),
      isCurved: true,
      curveSmoothness: 0.15,
      color: color,
      barWidth: 1.5,
      dotData: const FlDotData(show: false),
      belowBarData: BarAreaData(show: false),
    );
  }
}

class _LegendDot extends StatelessWidget {
  const _LegendDot({required this.color, required this.label});
  final Color color;
  final String label;

  @override
  Widget build(BuildContext context) {
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        Container(width: 8, height: 8,
            decoration: BoxDecoration(color: color, shape: BoxShape.circle)),
        const SizedBox(width: 2),
        Text(label, style: const TextStyle(fontSize: 10)),
      ],
    );
  }
}

/// MQTT messages per second counter.
class _MqttMsgCounter extends ConsumerWidget {
  const _MqttMsgCounter();

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final rateAsync = ref.watch(mqttMsgRateProvider);
    final rate = rateAsync.valueOrNull ?? 0;

    return MetricCard(
      title: 'MQTT msg/s',
      value: '$rate',
      icon: Icons.swap_vert,
      compact: true,
    );
  }
}

