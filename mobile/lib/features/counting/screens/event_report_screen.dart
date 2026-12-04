import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:fl_chart/fl_chart.dart';
import 'package:intl/intl.dart';
import 'package:share_plus/share_plus.dart';
import 'package:path_provider/path_provider.dart';
import 'package:open_filex/open_filex.dart';
import 'package:telemetry_mobile/core/constants/api_endpoints.dart';
import 'package:telemetry_mobile/features/export/providers/export_provider.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';
import 'package:dio/dio.dart';

class EventReportScreen extends ConsumerStatefulWidget {
  const EventReportScreen({super.key});

  @override
  ConsumerState<EventReportScreen> createState() => _EventReportScreenState();
}

class _EventReportScreenState extends ConsumerState<EventReportScreen> {
  int _eventCount = 0;
  int? _selectedIndex;
  Map<String, dynamic>? _eventData;
  bool _loadingList = true;
  bool _loadingBlock = false;
  String? _error;
  List<Map<String, dynamic>> _reports = [];
  List<Map<String, dynamic>> _videos = [];
  bool _saving = false;
  bool _exportingVideo = false;

  // Cache: index → brief info for dropdown labels
  final Map<int, _EventBrief> _briefCache = {};

  Dio get _dio => ref.read(apiServiceProvider).dio;

  @override
  void initState() {
    super.initState();
    _loadEventList();
  }

  Future<void> _loadEventList() async {
    setState(() {
      _loadingList = true;
      _error = null;
    });
    try {
      final resp =
          await _dio.get<Map<String, dynamic>>(ApiEndpoints.eventList);
      final count = (resp.data?['count'] as int?) ?? 0;
      setState(() {
        _eventCount = count;
        _loadingList = false;
      });
      if (count == 0) {
        setState(() {
          _error =
              'No events recorded yet.\nPanic button or collision trigger will create events.';
        });
        return;
      }
      // Pre-fetch brief info for all events (lightweight headers)
      _fetchBriefs(count);
      _loadReports();
      _loadVideos();
    } catch (e) {
      setState(() {
        _loadingList = false;
        _error = e.toString();
      });
    }
  }

  Future<void> _fetchBriefs(int count) async {
    for (var i = count - 1; i >= 0; i--) {
      if (_briefCache.containsKey(i)) continue;
      try {
        final resp =
            await _dio.get<Map<String, dynamic>>(ApiEndpoints.eventBlock(i));
        final data = resp.data;
        if (data != null && mounted) {
          setState(() {
            _briefCache[i] = _EventBrief(
              index: i,
              triggerType: (data['trigger_type'] as String?) ?? '?',
              severity: (data['severity'] as int?) ?? 0,
              wallSec: (data['trigger_wall_sec'] as int?) ?? 0,
              durationSec: (data['duration_sec'] as num?)?.toDouble() ?? 0,
            );
          });
        }
      } catch (_) {}
    }
  }

  Future<void> _selectEvent(int index) async {
    if (index == _selectedIndex && _eventData != null) return;
    setState(() {
      _selectedIndex = index;
      _eventData = null;
      _loadingBlock = true;
    });
    try {
      final resp =
          await _dio.get<Map<String, dynamic>>(ApiEndpoints.eventBlock(index));
      if (mounted) {
        setState(() {
          _eventData = resp.data;
          _loadingBlock = false;
        });
      }
    } catch (e) {
      if (mounted) {
        setState(() {
          _loadingBlock = false;
          _error = 'Failed to load event $index: $e';
        });
      }
    }
  }

  Future<void> _loadReports() async {
    try {
      final resp =
          await _dio.get<List<dynamic>>(ApiEndpoints.eventReports);
      if (mounted) {
        setState(() {
          _reports = (resp.data ?? []).cast<Map<String, dynamic>>();
        });
      }
    } catch (_) {}
  }

  Future<void> _loadVideos() async {
    try {
      final resp =
          await _dio.get<List<dynamic>>(ApiEndpoints.incidentVideos);
      if (mounted) {
        setState(() {
          _videos = (resp.data ?? []).cast<Map<String, dynamic>>();
        });
      }
    } catch (_) {}
  }

  Future<void> _saveSpreadsheet() async {
    final idx = _selectedIndex;
    if (idx == null) return;
    setState(() => _saving = true);
    try {
      final dir = await getTemporaryDirectory();
      final savePath = '${dir.path}/event_report_$idx.csv';
      await _dio.download(ApiEndpoints.eventExcel(idx), savePath);
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          const SnackBar(content: Text('Report saved')),
        );
        await _loadReports();
      }
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Error: $e')),
        );
      }
    } finally {
      if (mounted) setState(() => _saving = false);
    }
  }

  Future<void> _showCameraSelectionDialog() async {
    final evt = _eventData;
    if (evt == null) return;

    final selected = await showDialog<Set<int>>(
      context: context,
      builder: (ctx) => const _CameraSelectionDialog(),
    );

    if (selected == null || selected.isEmpty || !mounted) return;

    setState(() => _exportingVideo = true);

    final samples = evt['samples'] as List?;
    int startMs, endMs;
    if (samples != null && samples.isNotEmpty) {
      startMs = (samples.first['t'] as num).toInt();
      endMs = (samples.last['t'] as num).toInt();
    } else {
      final triggerMs = (evt['trigger_time_ms'] as num?)?.toInt() ?? 0;
      startMs = triggerMs - 10000;
      endMs = triggerMs + 20000;
    }
    startMs = (startMs ~/ 10) * 10;
    endMs = ((endMs + 9) ~/ 10) * 10;

    final incidentTime = (evt['trigger_wall_sec'] as num?)?.toInt() ?? 0;

    try {
      await ref.read(exportCommandProvider).requestIncidentVideoExport(
        cameras: selected.toList()..sort(),
        startMs: startMs,
        endMs: endMs,
        incidentTime: incidentTime,
      );
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(
              content: Text('Export started for ${selected.length} camera(s)')),
        );
      }
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Error: $e')),
        );
      }
    } finally {
      if (mounted) setState(() => _exportingVideo = false);
    }
  }

  Future<void> _shareReport(String filename) async {
    try {
      final dir = await getTemporaryDirectory();
      final savePath = '${dir.path}/$filename';
      await _dio.download('exports/incident_reports/$filename', savePath);
      await Share.shareXFiles([XFile(savePath)], text: 'Event Report');
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Error: $e')),
        );
      }
    }
  }

  Future<void> _deleteReport(String filename) async {
    try {
      await _dio.delete<void>(
        ApiEndpoints.deleteEventReport(filename),
        options: Options(
          headers: {'X-Requested-With': 'XMLHttpRequest'},
        ),
      );
      await _loadReports();
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Error: $e')),
        );
      }
    }
  }

  Future<void> _deleteVideo(String filename) async {
    try {
      await _dio.delete<void>(
        ApiEndpoints.deleteIncidentVideo(filename),
        options: Options(
          headers: {'X-Requested-With': 'XMLHttpRequest'},
        ),
      );
      await _loadVideos();
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Error: $e')),
        );
      }
    }
  }

  Future<void> _previewVideo(String filename) async {
    try {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('Downloading video...')),
      );
      final dir = await getTemporaryDirectory();
      final savePath = '${dir.path}/$filename';
      await _dio.download(
        'exports/incident_video/$filename',
        savePath,
      );
      if (!mounted) return;
      ScaffoldMessenger.of(context).hideCurrentSnackBar();
      await OpenFilex.open(savePath, type: 'video/*');
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Error: $e')),
        );
      }
    }
  }

  Future<void> _shareVideo(String filename) async {
    try {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('Downloading video...')),
      );
      final dir = await getTemporaryDirectory();
      final savePath = '${dir.path}/$filename';
      await _dio.download(
        'exports/incident_video/$filename',
        savePath,
      );
      if (!mounted) return;
      ScaffoldMessenger.of(context).hideCurrentSnackBar();
      await Share.shareXFiles([XFile(savePath)], text: 'Incident Video');
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Error: $e')),
        );
      }
    }
  }

  Future<void> _previewReport(String filename) async {
    try {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('Downloading report...')),
      );
      final dir = await getTemporaryDirectory();
      final savePath = '${dir.path}/$filename';
      await _dio.download(
        'exports/incident_reports/$filename',
        savePath,
      );
      if (!mounted) return;
      ScaffoldMessenger.of(context).hideCurrentSnackBar();
      // Use explicit MIME type so Android offers spreadsheet apps
      // (Google Sheets, etc.) instead of PDF viewers
      final mimeType = filename.endsWith('.xlsx')
          ? 'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet'
          : filename.endsWith('.csv')
              ? 'text/csv'
              : 'application/*';
      await OpenFilex.open(savePath, type: mimeType);
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Error: $e')),
        );
      }
    }
  }

  String _formatBrief(_EventBrief b) {
    final type = b.triggerType;
    if (b.wallSec > 0) {
      final dt = DateTime.fromMillisecondsSinceEpoch(b.wallSec * 1000);
      final ts = DateFormat('dd.MM HH:mm:ss').format(dt);
      return '#${b.index} $type  $ts  ${b.durationSec.toStringAsFixed(1)}s';
    }
    return '#${b.index} $type  sev ${b.severity}  ${b.durationSec.toStringAsFixed(1)}s';
  }

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);

    return Scaffold(
      appBar: AppBar(
        title: const Text('Event Report'),
        actions: [
          IconButton(
            icon: _exportingVideo
                ? const SizedBox(
                    width: 20,
                    height: 20,
                    child: CircularProgressIndicator(strokeWidth: 2))
                : const Icon(Icons.videocam),
            onPressed: (_exportingVideo || _eventData == null)
                ? null
                : _showCameraSelectionDialog,
            tooltip: 'Export Incident Video',
          ),
          IconButton(
            icon: _saving
                ? const SizedBox(
                    width: 20,
                    height: 20,
                    child: CircularProgressIndicator(strokeWidth: 2))
                : const Icon(Icons.save_alt),
            onPressed: (_saving || _selectedIndex == null) ? null : _saveSpreadsheet,
            tooltip: 'Save Spreadsheet',
          ),
        ],
      ),
      body: _loadingList
          ? const Center(child: CircularProgressIndicator())
          : _eventCount == 0
              ? ListView(
                  padding: const EdgeInsets.all(12),
                  children: [
                    Center(
                      child: Column(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          Icon(Icons.warning_amber,
                              size: 48, color: theme.colorScheme.error),
                          const SizedBox(height: 8),
                          Text(
                            _error ?? 'No events recorded',
                            style: theme.textTheme.bodyLarge,
                            textAlign: TextAlign.center,
                          ),
                          const SizedBox(height: 16),
                          ElevatedButton(
                            onPressed: _loadEventList,
                            child: const Text('Refresh'),
                          ),
                        ],
                      ),
                    ),
                  ],
                )
              : _buildBody(theme),
    );
  }

  Widget _buildBody(ThemeData theme) {
    return ListView(
      padding: const EdgeInsets.all(12),
      children: [
        // Event selector dropdown
        _buildEventSelector(theme),
        const SizedBox(height: 12),

        // Charts (only if an event is selected and loaded)
        if (_loadingBlock)
          const Padding(
            padding: EdgeInsets.symmetric(vertical: 32),
            child: Center(child: CircularProgressIndicator()),
          )
        else if (_eventData != null)
          ..._buildCharts(theme),

        // Incident videos section
        if (_videos.isNotEmpty) ...[
          const SizedBox(height: 16),
          Row(
            children: [
              Text('Incident Videos', style: theme.textTheme.titleSmall),
              const Spacer(),
              IconButton(
                icon: const Icon(Icons.refresh, size: 16),
                onPressed: _loadVideos,
                visualDensity: VisualDensity.compact,
              ),
            ],
          ),
          const SizedBox(height: 4),
          ...(_videos.map((v) => ListTile(
                dense: true,
                leading: IconButton(
                  icon: const Icon(Icons.videocam, size: 18),
                  onPressed: () => _previewVideo(v['name'] as String),
                  tooltip: 'Preview',
                  padding: EdgeInsets.zero,
                  constraints: const BoxConstraints(),
                ),
                title: Text(v['name'] as String,
                    style: const TextStyle(fontSize: 12),
                    overflow: TextOverflow.ellipsis),
                subtitle: Text('${v['size_mb']} MB'),
                trailing: Row(
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    IconButton(
                      icon: const Icon(Icons.share, size: 18),
                      onPressed: () => _shareVideo(v['name'] as String),
                    ),
                    IconButton(
                      icon: const Icon(Icons.delete, size: 18),
                      onPressed: () => _deleteVideo(v['name'] as String),
                    ),
                  ],
                ),
              ))),
        ],

        // Saved reports
        if (_reports.isNotEmpty) ...[
          const SizedBox(height: 16),
          Text('Saved Reports', style: theme.textTheme.titleSmall),
          const SizedBox(height: 4),
          ...(_reports.map((r) => ListTile(
                dense: true,
                leading: IconButton(
                  icon: const Icon(Icons.description, size: 18),
                  onPressed: () => _previewReport(r['name'] as String),
                  tooltip: 'Preview',
                  padding: EdgeInsets.zero,
                  constraints: const BoxConstraints(),
                ),
                title: Text(r['name'] as String,
                    style: const TextStyle(fontSize: 12)),
                subtitle: Text('${r['size_mb']} MB'),
                trailing: Row(
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    IconButton(
                      icon: const Icon(Icons.share, size: 18),
                      onPressed: () => _shareReport(r['name'] as String),
                    ),
                    IconButton(
                      icon: const Icon(Icons.delete, size: 18),
                      onPressed: () => _deleteReport(r['name'] as String),
                    ),
                  ],
                ),
              ))),
        ],
      ],
    );
  }

  Widget _buildEventSelector(ThemeData theme) {
    // Build dropdown items from cached briefs (newest first)
    final indices = List.generate(_eventCount, (i) => i).reversed.toList();

    return Card(
      child: Padding(
        padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 8),
        child: DropdownButtonFormField<int>(
          value: _selectedIndex,
          decoration: const InputDecoration(
            labelText: 'Select event',
            border: OutlineInputBorder(),
            contentPadding: EdgeInsets.symmetric(horizontal: 12, vertical: 8),
          ),
          isExpanded: true,
          items: indices.map((idx) {
            final brief = _briefCache[idx];
            final label = brief != null
                ? _formatBrief(brief)
                : '#$idx (loading...)';
            return DropdownMenuItem(
              value: idx,
              child: Text(label, style: const TextStyle(fontSize: 13)),
            );
          }).toList(),
          onChanged: (idx) {
            if (idx != null) _selectEvent(idx);
          },
        ),
      ),
    );
  }

  List<Widget> _buildCharts(ThemeData theme) {
    final evt = _eventData!;
    final samples = (evt['samples'] as List).cast<Map<String, dynamic>>();
    final preSamples = (evt['pre_samples'] as int?) ?? 0;
    final sampleRate = (evt['sample_rate_hz'] as int?) ?? 100;

    final step = (samples.length / 300).ceil().clamp(1, samples.length);

    final List<double> times = [];
    final List<double> ax = [], ay = [], az = [];
    final List<double> gx = [], gy = [], gz = [];
    final List<double> speed = [];

    for (var i = 0; i < samples.length; i += step) {
      final s = samples[i];
      final offset = (i - preSamples) / sampleRate;
      times.add(offset);
      ax.add((s['ax'] as num).toDouble() / 9.81);
      ay.add((s['ay'] as num).toDouble() / 9.81);
      az.add(((s['az'] as num).toDouble() - 9.81) / 9.81);
      gx.add((s['gx'] as num).toDouble());
      gy.add((s['gy'] as num).toDouble());
      gz.add((s['gz'] as num).toDouble());
      speed.add((s['speed'] as num).toDouble() * 1.60934);
    }

    return [
      // Summary chips
      Wrap(
        spacing: 12,
        runSpacing: 4,
        children: [
          Chip(
            label: Text((evt['trigger_type'] as String?) ?? '--'),
            backgroundColor: theme.colorScheme.errorContainer,
            labelStyle: TextStyle(
                color: theme.colorScheme.onErrorContainer,
                fontWeight: FontWeight.bold),
          ),
          _infoChip('Sev', '${evt['severity']}', theme),
          _infoChip(
              'Duration',
              '${(evt['duration_sec'] as num?)?.toStringAsFixed(1)}s',
              theme),
          _infoChip('Pre', '${evt['pre_samples']}', theme),
          _infoChip('Post', '${evt['post_samples']}', theme),
          _infoChip('Rate', '${evt['sample_rate_hz']} Hz', theme),
        ],
      ),
      const SizedBox(height: 12),

      // Action buttons — save report & export video
      Row(
        children: [
          Expanded(
            child: FilledButton.icon(
              onPressed: _saving ? null : _saveSpreadsheet,
              icon: _saving
                  ? const SizedBox(
                      width: 16,
                      height: 16,
                      child: CircularProgressIndicator(
                          strokeWidth: 2, color: Colors.white))
                  : const Icon(Icons.save_alt, size: 18),
              label: const Text('Save XLSX Report'),
            ),
          ),
          const SizedBox(width: 8),
          Expanded(
            child: FilledButton.icon(
              onPressed: _exportingVideo ? null : _showCameraSelectionDialog,
              icon: _exportingVideo
                  ? const SizedBox(
                      width: 16,
                      height: 16,
                      child: CircularProgressIndicator(
                          strokeWidth: 2, color: Colors.white))
                  : const Icon(Icons.videocam, size: 18),
              label: const Text('Export Video'),
              style: FilledButton.styleFrom(
                backgroundColor: Colors.teal,
              ),
            ),
          ),
        ],
      ),
      const SizedBox(height: 16),

      _chartCard('Acceleration (g)', theme, [
        _lineData('X', times, ax, Colors.red),
        _lineData('Y', times, ay, Colors.green),
        _lineData('Z', times, az, Colors.blue),
      ], 200),
      const SizedBox(height: 8),

      _chartCard('Angular Velocity (\u00b0/s)', theme, [
        _lineData('X', times, gx, Colors.orange),
        _lineData('Y', times, gy, Colors.cyan),
        _lineData('Z', times, gz, Colors.purple),
      ], 150),
      const SizedBox(height: 8),

      _chartCard('Speed (km/h)', theme, [
        _lineData('Speed', times, speed, Colors.yellow),
      ], 120),
    ];
  }

  Widget _infoChip(String label, String value, ThemeData theme) {
    return Chip(
      label: Text('$label: $value'),
      backgroundColor: theme.colorScheme.surfaceContainerHighest,
      labelStyle: theme.textTheme.bodySmall,
      padding: EdgeInsets.zero,
      visualDensity: VisualDensity.compact,
    );
  }

  Widget _chartCard(
      String title, ThemeData theme, List<LineChartBarData> lines, double height) {
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(8),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(title, style: theme.textTheme.labelMedium),
            const SizedBox(height: 4),
            SizedBox(
              height: height,
              child: LineChart(
                LineChartData(
                  lineBarsData: lines,
                  gridData: const FlGridData(
                      show: true, drawVerticalLine: false),
                  titlesData: FlTitlesData(
                    bottomTitles: AxisTitles(
                      sideTitles: SideTitles(
                        showTitles: true,
                        reservedSize: 22,
                        getTitlesWidget: (v, _) => Text(
                          '${v.toStringAsFixed(0)}s',
                          style: const TextStyle(
                              fontSize: 8, color: Colors.grey),
                        ),
                      ),
                    ),
                    leftTitles: AxisTitles(
                      sideTitles: SideTitles(
                        showTitles: true,
                        reservedSize: 36,
                        getTitlesWidget: (v, _) => Text(
                          v.toStringAsFixed(1),
                          style: const TextStyle(
                              fontSize: 8, color: Colors.grey),
                        ),
                      ),
                    ),
                    topTitles: const AxisTitles(
                        sideTitles: SideTitles(showTitles: false)),
                    rightTitles: const AxisTitles(
                        sideTitles: SideTitles(showTitles: false)),
                  ),
                  borderData: FlBorderData(show: false),
                  lineTouchData: const LineTouchData(enabled: false),
                  extraLinesData: ExtraLinesData(verticalLines: [
                    VerticalLine(
                        x: 0,
                        color: Colors.red.withAlpha(150),
                        strokeWidth: 2),
                  ]),
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }

  LineChartBarData _lineData(
      String label, List<double> x, List<double> y, Color color) {
    return LineChartBarData(
      spots: [for (var i = 0; i < x.length; i++) FlSpot(x[i], y[i])],
      isCurved: true,
      curveSmoothness: 0.1,
      color: color,
      barWidth: 1.5,
      dotData: const FlDotData(show: false),
      belowBarData: BarAreaData(show: false),
    );
  }
}

class _EventBrief {
  final int index;
  final String triggerType;
  final int severity;
  final int wallSec;
  final double durationSec;

  const _EventBrief({
    required this.index,
    required this.triggerType,
    required this.severity,
    required this.wallSec,
    required this.durationSec,
  });
}

/// Dialog with a 4x5 grid of 20 camera toggle buttons.
class _CameraSelectionDialog extends StatefulWidget {
  const _CameraSelectionDialog();

  @override
  State<_CameraSelectionDialog> createState() => _CameraSelectionDialogState();
}

class _CameraSelectionDialogState extends State<_CameraSelectionDialog> {
  final _selected = <int>{};

  @override
  Widget build(BuildContext context) {
    return AlertDialog(
      title: const Text('Select Cameras'),
      content: SizedBox(
        width: 280,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            for (var row = 0; row < 4; row++)
              Padding(
                padding: const EdgeInsets.symmetric(vertical: 2),
                child: Row(
                  mainAxisAlignment: MainAxisAlignment.center,
                  children: [
                    for (var col = 0; col < 5; col++)
                      _camButton(row * 5 + col + 1),
                  ],
                ),
              ),
            const SizedBox(height: 8),
            Row(
              mainAxisAlignment: MainAxisAlignment.center,
              children: [
                TextButton(
                  onPressed: () {
                    setState(() {
                      if (_selected.length == 20) {
                        _selected.clear();
                      } else {
                        _selected.addAll(List.generate(20, (i) => i + 1));
                      }
                    });
                  },
                  child: Text(
                      _selected.length == 20 ? 'Deselect All' : 'Select All'),
                ),
              ],
            ),
          ],
        ),
      ),
      actions: [
        TextButton(
          onPressed: () => Navigator.pop(context),
          child: const Text('Cancel'),
        ),
        FilledButton(
          onPressed: _selected.isEmpty
              ? null
              : () => Navigator.pop(context, _selected),
          child: Text('Export (${_selected.length})'),
        ),
      ],
    );
  }

  Widget _camButton(int cam) {
    final on = _selected.contains(cam);
    return Padding(
      padding: const EdgeInsets.all(2),
      child: SizedBox(
        width: 48,
        height: 36,
        child: OutlinedButton(
          style: OutlinedButton.styleFrom(
            padding: EdgeInsets.zero,
            backgroundColor: on ? Colors.blue : null,
            foregroundColor: on ? Colors.white : null,
            side: BorderSide(
              color: on ? Colors.blue : Colors.grey.shade400,
            ),
          ),
          onPressed: () {
            setState(() {
              if (on) {
                _selected.remove(cam);
              } else {
                _selected.add(cam);
              }
            });
          },
          child: Text('$cam', style: const TextStyle(fontSize: 12)),
        ),
      ),
    );
  }
}

