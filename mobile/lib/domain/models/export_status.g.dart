// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'export_status.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$ExportStatusImpl _$$ExportStatusImplFromJson(Map<String, dynamic> json) =>
    _$ExportStatusImpl(
      requestId: json['request_id'] as String? ?? '',
      state: json['status'] as String? ?? 'idle',
      progress: (json['progress_pct'] as num?)?.toDouble() ?? 0,
    );

Map<String, dynamic> _$$ExportStatusImplToJson(_$ExportStatusImpl instance) =>
    <String, dynamic>{
      'request_id': instance.requestId,
      'status': instance.state,
      'progress_pct': instance.progress,
    };
