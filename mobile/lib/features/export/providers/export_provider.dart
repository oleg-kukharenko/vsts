import 'dart:convert';

import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:telemetry_mobile/core/constants/mqtt_topics.dart';
import 'package:telemetry_mobile/domain/models/export_file.dart';
import 'package:telemetry_mobile/domain/models/export_result.dart';
import 'package:telemetry_mobile/domain/models/export_status.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';

final exportStatusProvider = StreamProvider<ExportStatus>((ref) {
  return ref.watch(mqttServiceProvider).exportStatus;
});

final exportResultProvider = StreamProvider<ExportResult>((ref) {
  return ref.watch(mqttServiceProvider).exportResult;
});

// Export file list (from REST API, auto-refreshes when export completes)
final exportFileListProvider = FutureProvider<List<ExportFile>>((ref) async {
  // Auto-refresh when an export completes (works regardless of active tab)
  ref.listen(exportResultProvider, (prev, next) {
    final result = next.valueOrNull;
    if (result != null && result.status == 'completed') {
      Future.delayed(const Duration(seconds: 2), () {
        ref.invalidateSelf();
      });
    }
  });

  final apiService = ref.watch(apiServiceProvider);
  try {
    return await apiService.getExports();
  } on Exception {
    return [];
  }
});

// Export request commands
final exportCommandProvider = Provider<ExportCommands>((ref) {
  return ExportCommands(ref);
});

class ExportCommands {
  ExportCommands(this._ref);

  final Ref _ref;

  Future<void> requestExport({
    required int camera,
    required int startTime,
    required int endTime,
  }) async {
    final mqtt = _ref.read(mqttServiceProvider);
    await mqtt.publish(
      MqttTopics.exportRequest(mqtt.deviceId),
      jsonEncode({
        'request_id': 'app-${DateTime.now().millisecondsSinceEpoch}',
        'camera_id': camera - 1, // 0-based
        'start_ms': startTime * 1000, // seconds → milliseconds
        'end_ms': endTime * 1000,
        'codec': 'h265',
        'crf': 36,
        // Destination is configured on the recorder (EXPORT_UPLOAD_*).
        'upload': {'path': 'video_export/'},
      }),
    );
  }

  Future<void> requestIncidentVideoExport({
    required List<int> cameras,
    required int startMs,
    required int endMs,
    required int incidentTime,
  }) async {
    final mqtt = _ref.read(mqttServiceProvider);
    for (final cam in cameras) {
      await mqtt.publish(
        MqttTopics.exportRequest(mqtt.deviceId),
        jsonEncode({
          'request_id':
              'incident-cam$cam-${DateTime.now().millisecondsSinceEpoch}',
          'camera_id': cam - 1, // 0-based
          'start_ms': startMs,
          'end_ms': endMs,
          'codec': 'h265',
          'crf': 28,
          'output_prefix': 'incident_cam',
          'incident_time': incidentTime,
          // Destination is configured on the recorder (EXPORT_UPLOAD_*).
          'upload': {'path': 'incident_video/'},
        }),
      );
    }
  }

  Future<void> deleteExport(String filename) async {
    final apiService = _ref.read(apiServiceProvider);
    await apiService.deleteExport(filename);
  }
}
