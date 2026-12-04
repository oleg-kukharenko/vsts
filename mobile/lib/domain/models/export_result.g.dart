// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'export_result.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$ExportResultImpl _$$ExportResultImplFromJson(Map<String, dynamic> json) =>
    _$ExportResultImpl(
      requestId: json['request_id'] as String? ?? '',
      status: json['status'] as String? ?? '',
      filename: json['file_name'] as String? ?? '',
      sizeBytes: (json['file_size_bytes'] as num?)?.toInt() ?? 0,
      durationSec: (json['duration_sec'] as num?)?.toDouble() ?? 0,
      exportTimeSec: (json['export_time_sec'] as num?)?.toDouble() ?? 0,
      remotePath: json['remote_path'] as String? ?? '',
      error: json['error'] as String?,
    );

Map<String, dynamic> _$$ExportResultImplToJson(_$ExportResultImpl instance) =>
    <String, dynamic>{
      'request_id': instance.requestId,
      'status': instance.status,
      'file_name': instance.filename,
      'file_size_bytes': instance.sizeBytes,
      'duration_sec': instance.durationSec,
      'export_time_sec': instance.exportTimeSec,
      'remote_path': instance.remotePath,
      'error': instance.error,
    };
