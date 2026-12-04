// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'counting_event.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$CountingEventImpl _$$CountingEventImplFromJson(Map<String, dynamic> json) =>
    _$CountingEventImpl(
      trackId: (json['track_id'] as num).toInt(),
      direction: json['direction'] as String,
      xMm: (json['x_mm'] as num).toDouble(),
      yMm: (json['y_mm'] as num).toDouble(),
      timestampUs: (json['timestamp_us'] as num).toInt(),
    );

Map<String, dynamic> _$$CountingEventImplToJson(_$CountingEventImpl instance) =>
    <String, dynamic>{
      'track_id': instance.trackId,
      'direction': instance.direction,
      'x_mm': instance.xMm,
      'y_mm': instance.yMm,
      'timestamp_us': instance.timestampUs,
    };
