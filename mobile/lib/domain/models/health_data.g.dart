// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'health_data.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$HealthDataImpl _$$HealthDataImplFromJson(Map<String, dynamic> json) =>
    _$HealthDataImpl(
      storageHealth: (json['storage_health'] as num?)?.toDouble() ?? 0,
      memoryHealth: (json['memory_health'] as num?)?.toDouble() ?? 0,
      cpuHealth: (json['cpu_health'] as num?)?.toDouble() ?? 0,
      networkHealth: (json['network_health'] as num?)?.toDouble() ?? 0,
      temperatureHealth: (json['temperature_health'] as num?)?.toDouble() ?? 0,
      gpuHealth: (json['gpu_health'] as num?)?.toDouble() ?? 0,
      netHealth: (json['net_health'] as num?)?.toDouble() ?? 0,
      overallHealth: (json['overall_health'] as num?)?.toDouble() ?? 0,
      cpuUsagePct: (json['cpu_usage_pct'] as num?)?.toDouble() ?? 0,
      cpuCores: (json['cpu_cores'] as num?)?.toInt() ?? 8,
      gpuUsagePct: (json['gpu_usage_pct'] as num?)?.toDouble() ?? 0,
      ramTotalBytes: (json['ram_total_bytes'] as num?)?.toInt() ?? 0,
      ramUsedBytes: (json['ram_used_bytes'] as num?)?.toInt() ?? 0,
    );

Map<String, dynamic> _$$HealthDataImplToJson(_$HealthDataImpl instance) =>
    <String, dynamic>{
      'storage_health': instance.storageHealth,
      'memory_health': instance.memoryHealth,
      'cpu_health': instance.cpuHealth,
      'network_health': instance.networkHealth,
      'temperature_health': instance.temperatureHealth,
      'gpu_health': instance.gpuHealth,
      'net_health': instance.netHealth,
      'overall_health': instance.overallHealth,
      'cpu_usage_pct': instance.cpuUsagePct,
      'cpu_cores': instance.cpuCores,
      'gpu_usage_pct': instance.gpuUsagePct,
      'ram_total_bytes': instance.ramTotalBytes,
      'ram_used_bytes': instance.ramUsedBytes,
    };
