import 'package:telemetry_mobile/domain/models/can_data.dart';
import 'package:telemetry_mobile/domain/models/counters_data.dart';
import 'package:telemetry_mobile/domain/models/counting_event.dart';
import 'package:telemetry_mobile/domain/models/counting_state.dart';
import 'package:telemetry_mobile/domain/models/drm_log_entry.dart';
import 'package:telemetry_mobile/domain/models/drm_process.dart';
import 'package:telemetry_mobile/domain/models/drm_scenario.dart';
import 'package:telemetry_mobile/domain/models/drm_state.dart';
import 'package:telemetry_mobile/domain/models/export_result.dart';
import 'package:telemetry_mobile/domain/models/export_status.dart';
import 'package:telemetry_mobile/domain/models/gps_data.dart';
import 'package:telemetry_mobile/domain/models/health_data.dart';
import 'package:telemetry_mobile/domain/models/mqtt_connection_state.dart';
import 'package:telemetry_mobile/domain/models/sensor_data.dart';
import 'package:telemetry_mobile/domain/models/storage_info.dart';
import 'package:telemetry_mobile/domain/models/telemetry_status.dart';

abstract interface class MqttRepository {
  Future<void> connect({
    required String host,
    required int port,
    String? username,
    String? password,
  });

  Future<void> disconnect();

  Future<void> publish(String topic, String payload);

  Stream<AppConnectionState> get connectionState;
  Stream<TelemetryStatus> get status;
  Stream<HealthData> get health;
  Stream<StorageInfo> get storage;
  Stream<GpsData> get gps;
  Stream<SensorData> get sensors;
  Stream<CanData> get can;
  Stream<CountersData> get counters;
  Stream<CountingState> get countingState;
  Stream<CountingEvent> get countingEvents;
  Stream<DrmState> get drmState;
  Stream<DrmProcesses> get drmProcesses;
  Stream<DrmLogEntry> get drmLog;
  Stream<DrmScenario> get drmScenario;
  Stream<ExportStatus> get exportStatus;
  Stream<ExportResult> get exportResult;
}
