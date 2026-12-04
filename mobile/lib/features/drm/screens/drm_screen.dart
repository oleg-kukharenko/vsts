import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:telemetry_mobile/core/widgets/connection_banner.dart';
import 'package:telemetry_mobile/domain/models/drm_process.dart';
import 'package:telemetry_mobile/features/drm/providers/drm_provider.dart';

// Process colors matching the web dashboard
const _processColors = <String, Color>{
  'daemon': Color(0xFF0d6efd),
  'counting': Color(0xFFdc3545),
  'payment': Color(0xFFfd7e14),
  'pose': Color(0xFF6f42c1),
  'incident': Color(0xFFe83e8c),
  'export': Color(0xFF20c997),
  'emitter': Color(0xFFffc107),
  'video_emu': Color(0xFFe6b800),
  'depth_emu': Color(0xFFffda6a),
  'test_client': Color(0xFF6c757d),
  'drm': Color(0xFF17a2b8),
  'mqtt': Color(0xFF198754),
  'report': Color(0xFF9775c7),
  'system': Color(0xFFadb5bd),
};

const _totalCores = 8.0;

// Fixed display order matching web dashboard
const _procOrderReal = ['system', 'daemon', 'export', 'emitter', 'video_emu', 'depth_emu', 'test_client', 'drm', 'mqtt', 'counting', 'report'];
const _procOrderSim = ['payment', 'pose', 'incident'];

class DrmScreen extends ConsumerWidget {
  const DrmScreen({super.key});

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final processesAsync = ref.watch(drmProcessesProvider);
    final theme = Theme.of(context);

    return Column(
      children: [
        const ConnectionBanner(),
        Expanded(
          child: ListView(
            padding: const EdgeInsets.all(8),
            children: [
              // Stacked CPU bar (full width, 0-800%)
              processesAsync.when(
                data: (data) {
                  final sorted = _sortProcesses(data).sorted;
                  final totalCpu = sorted.fold<double>(
                    0,
                    (sum, p) => sum + p.cpuPercent,
                  );
                  final coresUsed =
                      (totalCpu / 100).clamp(0, _totalCores).toStringAsFixed(1);

                  return Card(
                    child: Padding(
                      padding: const EdgeInsets.all(12),
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        children: [
                          Row(
                            mainAxisAlignment: MainAxisAlignment.spaceBetween,
                            children: [
                              Text('CPU', style: theme.textTheme.labelMedium),
                              Text(
                                '$coresUsed / ${_totalCores.toInt()} cores',
                                style: theme.textTheme.bodySmall,
                              ),
                            ],
                          ),
                          const SizedBox(height: 4),
                          _StackedBar(
                            segments: sorted
                                .map(
                                  (p) => _BarSegment(
                                    name: p.name,
                                    value: p.cpuPercent,
                                    color:
                                        _processColors[p.name] ?? Colors.grey,
                                  ),
                                )
                                .toList(),
                            maxValue: _totalCores * 100,
                          ),
                        ],
                      ),
                    ),
                  );
                },
                loading: SizedBox.shrink,
                error: (_, __) => const SizedBox.shrink(),
              ),

              // GPU bar (full width, 0-100%)
              processesAsync.when(
                data: (data) {
                  final sorted = _sortProcesses(data).sorted;
                  final totalGpu = sorted.fold<double>(
                    0,
                    (sum, p) => sum + p.gpuPercent,
                  );

                  return Card(
                    child: Padding(
                      padding: const EdgeInsets.all(12),
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        children: [
                          Row(
                            mainAxisAlignment: MainAxisAlignment.spaceBetween,
                            children: [
                              Text('GPU', style: theme.textTheme.labelMedium),
                              Text(
                                '${totalGpu.toStringAsFixed(1)}%',
                                style: theme.textTheme.bodySmall,
                              ),
                            ],
                          ),
                          const SizedBox(height: 4),
                          _StackedBar(
                            segments: sorted
                                .map(
                                  (p) => _BarSegment(
                                    name: p.name,
                                    value: p.gpuPercent,
                                    color:
                                        _processColors[p.name] ?? Colors.grey,
                                  ),
                                )
                                .toList(),
                            maxValue: 100,
                          ),
                        ],
                      ),
                    ),
                  );
                },
                loading: SizedBox.shrink,
                error: (_, __) => const SizedBox.shrink(),
              ),
              const SizedBox(height: 8),

              // Process table: system on top, divider between real/virtual
              processesAsync.when(
                data: (data) => _buildProcessTable(data, theme),
                loading: () => const Card(
                  child: SizedBox(
                    height: 200,
                    child: Center(child: CircularProgressIndicator()),
                  ),
                ),
                error: (e, _) => Card(child: Text('$e')),
              ),
            ],
          ),
        ),
      ],
    );
  }

  /// Sort processes in fixed order matching web dashboard:
  /// real (system, daemon, export, emitter, test_client, drm, mqtt, counting)
  /// then simulated (payment, pose, incident, report)
  static ({
    List<DrmProcess> real,
    List<DrmProcess> simulated,
    List<DrmProcess> sorted,
  }) _sortProcesses(DrmProcesses data) {
    final byName = <String, DrmProcess>{};
    for (final p in data.processes) {
      byName[p.name] = p;
    }

    final real = <DrmProcess>[];
    final sim = <DrmProcess>[];

    // Real processes in fixed order
    for (final name in _procOrderReal) {
      if (byName.containsKey(name)) real.add(byName[name]!);
    }
    // Simulated processes in fixed order
    for (final name in _procOrderSim) {
      if (byName.containsKey(name)) sim.add(byName[name]!);
    }

    return (
      real: real,
      simulated: sim,
      sorted: [...real, ...sim],
    );
  }

  Widget _buildProcessTable(DrmProcesses data, ThemeData theme) {
    final groups = _sortProcesses(data);

    // Build all rows in a single DataTable so columns align perfectly.
    final rows = <DataRow>[
      ...groups.real.map(_buildProcessRow),
      // Divider row between real and simulated
      if (groups.real.isNotEmpty && groups.simulated.isNotEmpty)
        DataRow(
          cells: [
            const DataCell(SizedBox.shrink()),
            DataCell(Text(
              '— sim —',
              style: theme.textTheme.labelSmall?.copyWith(
                color: Colors.grey,
              ),
            )),
            const DataCell(SizedBox.shrink()),
            const DataCell(SizedBox.shrink()),
            const DataCell(SizedBox.shrink()),
            const DataCell(SizedBox.shrink()),
            const DataCell(SizedBox.shrink()),
          ],
        ),
      ...groups.simulated.map(_buildProcessRow),
    ];

    return Card(
      child: Padding(
        padding: const EdgeInsets.all(8),
        child: SingleChildScrollView(
          scrollDirection: Axis.horizontal,
          child: DataTable(
            columnSpacing: 10,
            horizontalMargin: 8,
            headingRowHeight: 36,
            dataRowMinHeight: 32,
            dataRowMaxHeight: 36,
            columns: [
              const DataColumn(label: SizedBox.shrink()),
              DataColumn(label: SizedBox(
                width: 64,
                child: const Text('Name'),
              )),
              const DataColumn(label: Text('PID'), numeric: true),
              DataColumn(label: SizedBox(
                width: 72,
                child: const Text('CPU%'),
              )),
              DataColumn(label: SizedBox(
                width: 72,
                child: const Text('GPU%'),
              )),
              DataColumn(label: SizedBox(
                width: 72,
                child: const Text('RAM'),
              )),
              DataColumn(label: SizedBox(
                width: 64,
                child: const Text('I/O MB/s', textAlign: TextAlign.right),
              ), numeric: true),
            ],
            rows: rows,
          ),
        ),
      ),
    );
  }

  DataRow _buildProcessRow(DrmProcess p) {
    final color = _processColors[p.name] ?? Colors.grey;
    return DataRow(
      cells: [
        DataCell(
          Container(
            width: 10,
            height: 10,
            decoration: BoxDecoration(
              color: color,
              borderRadius: BorderRadius.circular(2),
            ),
          ),
        ),
        DataCell(SizedBox(
          width: 64,
          child: Text(p.name, overflow: TextOverflow.ellipsis),
        )),
        DataCell(Text('${p.pid}')),
        DataCell(_MiniLoadBar(
          value: p.cpuPercent,
          maxValue: _totalCores * 100 / 12, // per-process scale ~66%
          color: color,
          label: p.cpuPercent.toStringAsFixed(1),
          width: 72,
        )),
        DataCell(_MiniLoadBar(
          value: p.gpuPercent,
          maxValue: 100,
          color: color,
          label: p.gpuPercent.toStringAsFixed(1),
          width: 72,
        )),
        DataCell(_MiniLoadBar(
          value: p.ramMb,
          maxValue: 2048, // 2 GB scale
          color: color,
          label: p.ramMb.toStringAsFixed(0),
          width: 72,
        )),
        DataCell(SizedBox(
          width: 64,
          child: Text(p.ioPercent.toStringAsFixed(1), textAlign: TextAlign.right),
        )),
      ],
    );
  }
}

class _BarSegment {
  const _BarSegment({
    required this.name,
    required this.value,
    required this.color,
  });

  final String name;
  final double value;
  final Color color;
}

class _StackedBar extends StatelessWidget {
  const _StackedBar({required this.segments, required this.maxValue});

  final List<_BarSegment> segments;
  final double maxValue;

  @override
  Widget build(BuildContext context) {
    return ClipRRect(
      borderRadius: BorderRadius.circular(4),
      child: SizedBox(
        height: 16,
        child: ColoredBox(
          color: Colors.grey.shade200,
          child: LayoutBuilder(
            builder: (context, constraints) {
              final totalWidth = constraints.maxWidth;
              double cumLeft = 0;
              final children = <Widget>[];

              for (final seg in segments) {
                if (seg.value <= 0.05) continue;
                final w =
                    (seg.value / maxValue).clamp(0.0, 1.0) * totalWidth;
                children.add(
                  AnimatedPositioned(
                    key: ValueKey(seg.name),
                    duration: const Duration(milliseconds: 400),
                    curve: Curves.easeInOutCubic,
                    left: cumLeft,
                    top: 0,
                    bottom: 0,
                    width: w.clamp(0, totalWidth),
                    child: ColoredBox(
                      color: seg.color,
                      child: const SizedBox.expand(),
                    ),
                  ),
                );
                cumLeft += w;
              }

              return Stack(
                clipBehavior: Clip.hardEdge,
                children: children,
              );
            },
          ),
        ),
      ),
    );
  }
}

class _MiniLoadBar extends StatelessWidget {
  const _MiniLoadBar({
    required this.value,
    required this.maxValue,
    required this.color,
    required this.label,
    required this.width,
  });

  final double value;
  final double maxValue;
  final Color color;
  final String label;
  final double width;

  @override
  Widget build(BuildContext context) {
    final fraction = (value / maxValue).clamp(0.0, 1.0);
    return SizedBox(
      width: width,
      height: 18,
      child: Stack(
        children: [
          // Background
          Container(
            decoration: BoxDecoration(
              color: Colors.grey.shade200,
              borderRadius: BorderRadius.circular(3),
            ),
          ),
          // Filled bar
          AnimatedFractionallySizedBox(
            duration: const Duration(milliseconds: 400),
            curve: Curves.easeInOutCubic,
            alignment: Alignment.centerLeft,
            widthFactor: fraction,
            child: Container(
              decoration: BoxDecoration(
                color: color.withValues(alpha: 0.7),
                borderRadius: BorderRadius.circular(3),
              ),
            ),
          ),
          // Label text
          Center(
            child: Text(
              label,
              style: const TextStyle(
                fontSize: 10,
                fontWeight: FontWeight.w600,
                color: Colors.black87,
              ),
            ),
          ),
        ],
      ),
    );
  }
}

