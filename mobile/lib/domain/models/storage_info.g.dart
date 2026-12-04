// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'storage_info.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$StorageInfoImpl _$$StorageInfoImplFromJson(Map<String, dynamic> json) =>
    _$StorageInfoImpl(
      totalBytes: (json['total_size'] as num).toInt(),
      usedBytes: (json['used_size'] as num).toInt(),
      freeBytes: (json['free_size'] as num).toInt(),
      videoBytes: (json['video_bytes'] as num?)?.toInt() ?? 0,
      audioBytes: (json['audio_bytes'] as num?)?.toInt() ?? 0,
      telemetryBytes: (json['telemetry_bytes'] as num?)?.toInt() ?? 0,
      syslogBytes: (json['syslog_bytes'] as num?)?.toInt() ?? 0,
    );

Map<String, dynamic> _$$StorageInfoImplToJson(_$StorageInfoImpl instance) =>
    <String, dynamic>{
      'total_size': instance.totalBytes,
      'used_size': instance.usedBytes,
      'free_size': instance.freeBytes,
      'video_bytes': instance.videoBytes,
      'audio_bytes': instance.audioBytes,
      'telemetry_bytes': instance.telemetryBytes,
      'syslog_bytes': instance.syslogBytes,
    };
