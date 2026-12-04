import 'package:freezed_annotation/freezed_annotation.dart';

part 'health_data.freezed.dart';
part 'health_data.g.dart';

@freezed
class HealthData with _$HealthData {
  const factory HealthData({
    @JsonKey(name: 'storage_health') @Default(0) double storageHealth,
    @JsonKey(name: 'memory_health') @Default(0) double memoryHealth,
    @JsonKey(name: 'cpu_health') @Default(0) double cpuHealth,
    @JsonKey(name: 'network_health') @Default(0) double networkHealth,
    @JsonKey(name: 'temperature_health') @Default(0) double temperatureHealth,
    @JsonKey(name: 'gpu_health') @Default(0) double gpuHealth,
    @JsonKey(name: 'net_health') @Default(0) double netHealth,
    @JsonKey(name: 'overall_health') @Default(0) double overallHealth,
    @JsonKey(name: 'cpu_usage_pct') @Default(0) double cpuUsagePct,
    @JsonKey(name: 'cpu_cores') @Default(8) int cpuCores,
    @JsonKey(name: 'gpu_usage_pct') @Default(0) double gpuUsagePct,
    @JsonKey(name: 'ram_total_bytes') @Default(0) int ramTotalBytes,
    @JsonKey(name: 'ram_used_bytes') @Default(0) int ramUsedBytes,
  }) = _HealthData;

  factory HealthData.fromJson(Map<String, dynamic> json) =>
      _$HealthDataFromJson(json);
}
