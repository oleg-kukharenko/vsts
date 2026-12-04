// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'drm_log_entry.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$DrmLogEntryImpl _$$DrmLogEntryImplFromJson(Map<String, dynamic> json) =>
    _$DrmLogEntryImpl(
      timestamp: (json['timestamp'] as num?)?.toDouble() ?? 0,
      message: json['message'] as String? ?? '',
    );

Map<String, dynamic> _$$DrmLogEntryImplToJson(_$DrmLogEntryImpl instance) =>
    <String, dynamic>{
      'timestamp': instance.timestamp,
      'message': instance.message,
    };
