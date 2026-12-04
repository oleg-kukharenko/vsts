import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:telemetry_mobile/domain/models/can_data.dart';
import 'package:telemetry_mobile/domain/models/counters_data.dart';
import 'package:telemetry_mobile/domain/models/health_data.dart';
import 'package:telemetry_mobile/domain/models/rssi_data.dart';
import 'package:telemetry_mobile/domain/models/sensor_data.dart';
import 'package:telemetry_mobile/domain/models/storage_info.dart';
import 'package:telemetry_mobile/domain/models/telemetry_status.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';

final statusProvider = StreamProvider<TelemetryStatus>((ref) {
  return ref.watch(mqttServiceProvider).status;
});

final healthProvider = StreamProvider<HealthData>((ref) {
  return ref.watch(mqttServiceProvider).health;
});

final storageProvider = StreamProvider<StorageInfo>((ref) {
  return ref.watch(mqttServiceProvider).storage;
});

final countersProvider = StreamProvider<CountersData>((ref) {
  return ref.watch(mqttServiceProvider).counters;
});

final sensorsProvider = StreamProvider<SensorData>((ref) {
  return ref.watch(mqttServiceProvider).sensors;
});

final dashCanProvider = StreamProvider<CanData>((ref) {
  return ref.watch(mqttServiceProvider).can;
});

final rssiProvider = StreamProvider<RssiData>((ref) {
  return ref.watch(mqttServiceProvider).rssi;
});

final mqttMsgRateProvider = StreamProvider<int>((ref) {
  return ref.watch(mqttServiceProvider).msgRate;
});
