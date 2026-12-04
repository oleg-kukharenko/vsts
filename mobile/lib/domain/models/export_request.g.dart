// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'export_request.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$ExportRequestImpl _$$ExportRequestImplFromJson(Map<String, dynamic> json) =>
    _$ExportRequestImpl(
      camera: (json['camera'] as num).toInt(),
      startTime: (json['start_time'] as num).toInt(),
      endTime: (json['end_time'] as num).toInt(),
      codec: json['codec'] as String,
    );

Map<String, dynamic> _$$ExportRequestImplToJson(_$ExportRequestImpl instance) =>
    <String, dynamic>{
      'camera': instance.camera,
      'start_time': instance.startTime,
      'end_time': instance.endTime,
      'codec': instance.codec,
    };
