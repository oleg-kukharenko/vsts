// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'gps_data.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$GpsDataImpl _$$GpsDataImplFromJson(Map<String, dynamic> json) =>
    _$GpsDataImpl(
      lat: (json['latitude'] as num?)?.toDouble() ?? 0,
      lon: (json['longitude'] as num?)?.toDouble() ?? 0,
      alt: (json['altitude'] as num?)?.toDouble() ?? 0,
      speed: (json['speed'] as num?)?.toDouble() ?? 0,
      sats: (json['satellites'] as num?)?.toInt() ?? 0,
      timestamp: (json['timestamp'] as num?)?.toDouble() ?? 0,
      course: (json['course'] as num?)?.toDouble() ?? 0,
      hAccuracy: (json['h_accuracy'] as num?)?.toDouble() ?? 0,
      fixType: (json['fix_type'] as num?)?.toInt() ?? 0,
    );

Map<String, dynamic> _$$GpsDataImplToJson(_$GpsDataImpl instance) =>
    <String, dynamic>{
      'latitude': instance.lat,
      'longitude': instance.lon,
      'altitude': instance.alt,
      'speed': instance.speed,
      'satellites': instance.sats,
      'timestamp': instance.timestamp,
      'course': instance.course,
      'h_accuracy': instance.hAccuracy,
      'fix_type': instance.fixType,
    };
