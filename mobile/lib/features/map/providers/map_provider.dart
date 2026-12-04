import 'dart:math';

import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:telemetry_mobile/domain/models/can_data.dart';
import 'package:telemetry_mobile/domain/models/gps_data.dart';
import 'package:telemetry_mobile/domain/models/sensor_data.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';

final gpsProvider = StreamProvider<GpsData>((ref) {
  return ref.watch(mqttServiceProvider).gps;
});

final sensorProvider = StreamProvider<SensorData>((ref) {
  return ref.watch(mqttServiceProvider).sensors;
});

final canProvider = StreamProvider<CanData>((ref) {
  return ref.watch(mqttServiceProvider).can;
});

// Track history (last 500 points) with GPS jump filtering
final trackHistoryProvider =
    StateNotifierProvider<TrackHistoryNotifier, List<GpsData>>(
  (ref) {
    final notifier = TrackHistoryNotifier();
    ref.listen(gpsProvider, (_, next) {
      next.whenData(notifier.add);
    });
    return notifier;
  },
);

class TrackHistoryNotifier extends StateNotifier<List<GpsData>> {
  TrackHistoryNotifier() : super([]);

  static const _maxPoints = 500;
  static const _maxJumpMeters = 500.0;

  void add(GpsData point) {
    // Skip invalid positions (near 0,0)
    if (point.lat.abs() < 0.01 && point.lon.abs() < 0.01) return;

    // Skip GPS jumps (> 500m from last point)
    if (state.isNotEmpty) {
      final last = state.last;
      final dist = _haversineMeters(last.lat, last.lon, point.lat, point.lon);
      if (dist > _maxJumpMeters) return;
    }

    state = [...state, point];
    if (state.length > _maxPoints) {
      state = state.sublist(state.length - _maxPoints);
    }
  }

  void clear() => state = [];

  static double _haversineMeters(
    double lat1,
    double lon1,
    double lat2,
    double lon2,
  ) {
    const r = 6371000.0;
    final dLat = (lat2 - lat1) * pi / 180;
    final dLon = (lon2 - lon1) * pi / 180;
    final a = sin(dLat / 2) * sin(dLat / 2) +
        cos(lat1 * pi / 180) *
            cos(lat2 * pi / 180) *
            sin(dLon / 2) *
            sin(dLon / 2);
    return r * 2 * atan2(sqrt(a), sqrt(1 - a));
  }
}
