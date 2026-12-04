// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'drm_process.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$DrmProcessImpl _$$DrmProcessImplFromJson(Map<String, dynamic> json) =>
    _$DrmProcessImpl(
      pid: (json['pid'] as num?)?.toInt() ?? 0,
      name: json['name'] as String? ?? '',
      priority: (json['priority_num'] as num?)?.toInt() ?? 0,
      cpuPercent: (json['cpu_pct'] as num?)?.toDouble() ?? 0,
      gpuPercent: (json['gpu_pct'] as num?)?.toDouble() ?? 0,
      ioPercent: (json['io_mbps'] as num?)?.toDouble() ?? 0,
      ramMb: (json['mem_mb'] as num?)?.toDouble() ?? 0,
    );

Map<String, dynamic> _$$DrmProcessImplToJson(_$DrmProcessImpl instance) =>
    <String, dynamic>{
      'pid': instance.pid,
      'name': instance.name,
      'priority_num': instance.priority,
      'cpu_pct': instance.cpuPercent,
      'gpu_pct': instance.gpuPercent,
      'io_mbps': instance.ioPercent,
      'mem_mb': instance.ramMb,
    };

_$DrmProcessesImpl _$$DrmProcessesImplFromJson(Map<String, dynamic> json) =>
    _$DrmProcessesImpl(
      processes: (json['processes'] as List<dynamic>)
          .map((e) => DrmProcess.fromJson(e as Map<String, dynamic>))
          .toList(),
      systemCpu: (json['system_cpu'] as num?)?.toDouble() ?? 0,
      systemGpu: (json['system_gpu'] as num?)?.toDouble() ?? 0,
    );

Map<String, dynamic> _$$DrmProcessesImplToJson(_$DrmProcessesImpl instance) =>
    <String, dynamic>{
      'processes': instance.processes,
      'system_cpu': instance.systemCpu,
      'system_gpu': instance.systemGpu,
    };
