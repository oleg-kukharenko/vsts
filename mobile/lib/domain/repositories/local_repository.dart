import 'package:telemetry_mobile/domain/models/counting_event.dart';
import 'package:telemetry_mobile/domain/models/counting_state.dart';
import 'package:telemetry_mobile/domain/models/drm_log_entry.dart';
import 'package:telemetry_mobile/domain/models/gps_data.dart';

abstract interface class LocalRepository {
  // GPS history
  Future<void> saveGpsPoint(GpsData data);
  Future<List<GpsData>> getGpsHistory({required Duration maxAge});

  // Counting
  Future<void> saveCountingState(CountingState state);
  Future<void> saveCountingEvent(CountingEvent event);
  Future<List<CountingEvent>> getCountingEvents({required Duration maxAge});

  // DRM log
  Future<void> saveDrmLogEntry(DrmLogEntry entry);
  Future<List<DrmLogEntry>> getDrmLog({int limit = 1000});

  // Latest state cache (key-value)
  Future<void> saveLatestState(String topic, String jsonPayload);
  Future<String?> getLatestState(String topic);

  // Cleanup
  Future<void> pruneOldData();
  Future<int> getDatabaseSizeBytes();
  Future<void> clearAll();
}
