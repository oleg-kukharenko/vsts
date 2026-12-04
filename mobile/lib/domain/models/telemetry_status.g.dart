// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'telemetry_status.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$TelemetryStatusImpl _$$TelemetryStatusImplFromJson(
        Map<String, dynamic> json) =>
    _$TelemetryStatusImpl(
      uptime: (json['uptime'] as num?)?.toInt() ?? 0,
      activeCameras: (json['active_cameras'] as num?)?.toInt() ?? 0,
      systemHealth: (json['system_health'] as num?)?.toInt() ?? 0,
      freeSpaceMb: (json['free_space_mb'] as num?)?.toInt() ?? 0,
      totalErrors: (json['total_errors'] as num?)?.toInt() ?? 0,
      maintenanceMode: (json['maintenance_mode'] as num?)?.toInt() ?? 0,
      cameraActiveMask: (json['camera_active_mask'] as num?)?.toInt() ?? 0,
      depthActive: json['depth_active'] as bool? ?? false,
    );

Map<String, dynamic> _$$TelemetryStatusImplToJson(
        _$TelemetryStatusImpl instance) =>
    <String, dynamic>{
      'uptime': instance.uptime,
      'active_cameras': instance.activeCameras,
      'system_health': instance.systemHealth,
      'free_space_mb': instance.freeSpaceMb,
      'total_errors': instance.totalErrors,
      'maintenance_mode': instance.maintenanceMode,
      'camera_active_mask': instance.cameraActiveMask,
      'depth_active': instance.depthActive,
    };
