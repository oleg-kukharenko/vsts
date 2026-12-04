import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:intl/intl.dart';
import 'package:telemetry_mobile/core/widgets/connection_banner.dart';
import 'package:telemetry_mobile/features/export/providers/export_provider.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';
import 'package:share_plus/share_plus.dart';
import 'package:telemetry_mobile/features/export/screens/video_player_screen.dart';

class ExportListScreen extends ConsumerStatefulWidget {
  const ExportListScreen({super.key});

  @override
  ConsumerState<ExportListScreen> createState() => _ExportListScreenState();
}

class _ExportListScreenState extends ConsumerState<ExportListScreen> {
  @override
  Widget build(BuildContext context) {
    final filesAsync = ref.watch(exportFileListProvider);
    final theme = Theme.of(context);

    return Column(
      children: [
        const ConnectionBanner(),
        // New export request card
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 4),
          child: Card(
            child: Padding(
              padding: const EdgeInsets.all(12),
              child: _ExportRequestForm(),
            ),
          ),
        ),

        Expanded(
          child: filesAsync.when(
            data: (files) {
              if (files.isEmpty) {
                return Center(
                  child: Column(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      const Icon(Icons.video_library_outlined, size: 64),
                      const SizedBox(height: 16),
                      Text(
                        'No exports yet',
                        style: theme.textTheme.bodyLarge,
                      ),
                    ],
                  ),
                );
              }
              return ListView.builder(
                padding: const EdgeInsets.all(8),
                itemCount: files.length,
                itemBuilder: (context, i) {
                  final file = files[i];
                  return Card(
                    child: ListTile(
                      leading: const Icon(Icons.movie),
                      title: Text(
                        file.filename,
                        overflow: TextOverflow.ellipsis,
                      ),
                      subtitle: Text(
                        '${file.sizeMb.toStringAsFixed(1)} MB  |  ${file.mtimeFormatted}',
                      ),
                      onTap: () => _playVideo(context, file.filename),
                      trailing: Row(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          IconButton(
                            icon: const Icon(Icons.share),
                            tooltip: 'Share',
                            onPressed: () => _shareExport(file.filename),
                          ),
                          IconButton(
                            icon: const Icon(Icons.delete_outline),
                            tooltip: 'Delete',
                            onPressed: () =>
                                _confirmDelete(context, file.filename),
                          ),
                        ],
                      ),
                    ),
                  );
                },
              );
            },
            loading: () => const Center(child: CircularProgressIndicator()),
            error: (e, _) => Center(child: Text('$e')),
          ),
        ),
      ],
    );
  }

  void _playVideo(BuildContext context, String filename) {
    final url = ref.read(apiServiceProvider).getExportUrl(filename);
    Navigator.of(context).push(
      MaterialPageRoute<void>(
        builder: (_) => VideoPlayerScreen(url: url, title: filename),
      ),
    );
  }

  void _shareExport(String filename) {
    final url = ref.read(apiServiceProvider).getExportUrl(filename);
    Share.share(url, subject: filename);
  }

  void _confirmDelete(BuildContext context, String filename) {
    showDialog<void>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('Delete export?'),
        content: Text('Delete "$filename"?'),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(ctx),
            child: const Text('Cancel'),
          ),
          FilledButton(
            onPressed: () async {
              Navigator.pop(ctx);
              await ref.read(exportCommandProvider).deleteExport(filename);
              ref.invalidate(exportFileListProvider);
            },
            child: const Text('Delete'),
          ),
        ],
      ),
    );
  }
}

class _ExportRequestForm extends ConsumerStatefulWidget {
  @override
  ConsumerState<_ExportRequestForm> createState() => _ExportRequestFormState();
}

class _ExportRequestFormState extends ConsumerState<_ExportRequestForm> {
  static final _dtFmt = DateFormat('yyyy-MM-dd HH:mm');

  int _camera = 1;
  late DateTime _start;
  late DateTime _end;

  @override
  void initState() {
    super.initState();
    _end = DateTime.now();
    _start = _end.subtract(const Duration(minutes: 5));
  }

  Future<void> _pickDateTime({required bool isStart}) async {
    final initial = isStart ? _start : _end;

    final date = await showDatePicker(
      context: context,
      initialDate: initial,
      firstDate: DateTime(2024),
      lastDate: DateTime.now(),
    );
    if (date == null || !mounted) return;

    final time = await showTimePicker(
      context: context,
      initialTime: TimeOfDay.fromDateTime(initial),
    );
    if (time == null || !mounted) return;

    final picked =
        DateTime(date.year, date.month, date.day, time.hour, time.minute);
    setState(() {
      if (isStart) {
        _start = picked;
      } else {
        _end = picked;
      }
    });
  }

  void _requestExport() {
    final startUnix = _start.millisecondsSinceEpoch ~/ 1000;
    final endUnix = _end.millisecondsSinceEpoch ~/ 1000;

    if (endUnix <= startUnix) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('End time must be after start time')),
      );
      return;
    }

    ref.read(exportCommandProvider).requestExport(
          camera: _camera,
          startTime: startUnix,
          endTime: endUnix,
        );

    final dur = _end.difference(_start);
    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: Text('Export requested: cam $_camera, '
            '${dur.inMinutes} min, H.265 MKV'),
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);

    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text('New Export (H.265 MKV)', style: theme.textTheme.titleSmall),
        const SizedBox(height: 8),
        // Camera selector (full width, no codec dropdown)
        DropdownButtonFormField<int>(
          value: _camera,
          decoration: const InputDecoration(
            labelText: 'Camera',
            isDense: true,
            contentPadding:
                EdgeInsets.symmetric(horizontal: 8, vertical: 8),
          ),
          items: List.generate(
            20,
            (i) => DropdownMenuItem(
              value: i + 1,
              child: Text('Cam ${i + 1}'),
            ),
          ),
          onChanged: (v) => setState(() => _camera = v ?? 1),
        ),
        const SizedBox(height: 8),
        // Start / End time pickers
        Row(
          children: [
            Expanded(
              child: InkWell(
                onTap: () => _pickDateTime(isStart: true),
                child: InputDecorator(
                  decoration: const InputDecoration(
                    labelText: 'Start',
                    isDense: true,
                    contentPadding:
                        EdgeInsets.symmetric(horizontal: 8, vertical: 8),
                  ),
                  child: Text(
                    _dtFmt.format(_start),
                    style: theme.textTheme.bodySmall,
                  ),
                ),
              ),
            ),
            const SizedBox(width: 8),
            Expanded(
              child: InkWell(
                onTap: () => _pickDateTime(isStart: false),
                child: InputDecorator(
                  decoration: const InputDecoration(
                    labelText: 'End',
                    isDense: true,
                    contentPadding:
                        EdgeInsets.symmetric(horizontal: 8, vertical: 8),
                  ),
                  child: Text(
                    _dtFmt.format(_end),
                    style: theme.textTheme.bodySmall,
                  ),
                ),
              ),
            ),
          ],
        ),
        const SizedBox(height: 8),
        const _ExportProgress(),
        const SizedBox(height: 8),
        SizedBox(
          width: double.infinity,
          child: FilledButton.icon(
            onPressed: _requestExport,
            icon: const Icon(Icons.video_call),
            label: const Text('Request Export'),
          ),
        ),
      ],
    );
  }
}

class _ExportProgress extends ConsumerStatefulWidget {
  const _ExportProgress();

  @override
  ConsumerState<_ExportProgress> createState() => _ExportProgressState();
}

class _ExportProgressState extends ConsumerState<_ExportProgress> {
  bool _resultDismissed = false;
  String _lastResultId = '';
  bool _timerActive = false;

  void _scheduleDismiss() {
    if (_timerActive) return;
    _timerActive = true;
    Future.delayed(const Duration(seconds: 5), () {
      if (mounted) {
        setState(() {
          _resultDismissed = true;
          _timerActive = false;
        });
      }
    });
  }

  @override
  Widget build(BuildContext context) {
    final statusAsync = ref.watch(exportStatusProvider);
    final resultAsync = ref.watch(exportResultProvider);

    // Reset dismissed state when a new export starts
    ref.listen(exportStatusProvider, (prev, next) {
      final status = next.valueOrNull;
      if (status != null &&
          status.state != 'idle' &&
          _resultDismissed &&
          status.requestId != _lastResultId) {
        setState(() => _resultDismissed = false);
      }
    });

    // Auto-dismiss result after 5 seconds on new result
    ref.listen(exportResultProvider, (prev, next) {
      final result = next.valueOrNull;
      if (result == null) return;
      if ((result.status == 'completed' || result.status == 'error') &&
          result.requestId != _lastResultId) {
        _lastResultId = result.requestId;
        _timerActive = false;
        setState(() => _resultDismissed = false);
        _scheduleDismiss();
      }
    });

    final resultDone = resultAsync.valueOrNull;
    final isComplete = !_resultDismissed &&
        resultDone != null &&
        (resultDone.status == 'completed' || resultDone.status == 'error');

    // Handle widget rebuild with stale completed result (e.g. after tab switch)
    if (isComplete && !_timerActive) {
      _lastResultId = resultDone!.requestId;
      _scheduleDismiss();
    }

    // After result is dismissed, ignore stale status from previous export
    final isExporting = !_resultDismissed &&
        statusAsync.hasValue &&
        statusAsync.value!.state != 'idle' &&
        !isComplete;

    final progress = isComplete
        ? 1.0
        : (isExporting && statusAsync.value!.progress > 0)
            ? statusAsync.value!.progress / 100
            : 0.0;

    final Color barColor;
    if (isComplete) {
      barColor = resultDone?.status == 'error' ? Colors.red : Colors.green;
    } else if (isExporting) {
      barColor = const Color(0xFF0d6efd);
    } else {
      barColor = const Color(0xFF0d6efd);
    }

    final state = isExporting ? statusAsync.value!.state : '';
    final label = isExporting
        ? (state == 'queued'
            ? 'Queued — waiting for current export...'
            : 'Export: $state ${statusAsync.value!.progress.toStringAsFixed(0)}%')
        : isComplete
            ? (resultDone?.status == 'error'
                ? resultDone?.error ?? 'Export failed'
                : resultDone!.filename)
            : 'Export progress';

    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text(
          label,
          style: Theme.of(context).textTheme.bodySmall?.copyWith(
                fontWeight: FontWeight.w600,
              ),
          overflow: TextOverflow.ellipsis,
        ),
        const SizedBox(height: 4),
        ClipRRect(
          borderRadius: BorderRadius.circular(4),
          child: LinearProgressIndicator(
            value: isExporting && progress == 0.0 ? null : progress,
            minHeight: 8,
            backgroundColor: Colors.grey.shade400,
            valueColor: AlwaysStoppedAnimation<Color>(barColor),
          ),
        ),
      ],
    );
  }
}
