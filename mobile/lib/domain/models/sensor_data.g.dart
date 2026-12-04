// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'sensor_data.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$SensorDataImpl _$$SensorDataImplFromJson(Map<String, dynamic> json) =>
    _$SensorDataImpl(
      accelX: (json['acceleration_x'] as num?)?.toDouble() ?? 0,
      accelY: (json['acceleration_y'] as num?)?.toDouble() ?? 0,
      accelZ: (json['acceleration_z'] as num?)?.toDouble() ?? 0,
      temp: (json['temperature'] as num?)?.toDouble() ?? 0,
      humidity: (json['humidity'] as num?)?.toDouble() ?? 0,
      pressure: (json['pressure'] as num?)?.toDouble() ?? 0,
      timestamp: (json['timestamp'] as num?)?.toDouble() ?? 0,
    );

Map<String, dynamic> _$$SensorDataImplToJson(_$SensorDataImpl instance) =>
    <String, dynamic>{
      'acceleration_x': instance.accelX,
      'acceleration_y': instance.accelY,
      'acceleration_z': instance.accelZ,
      'temperature': instance.temp,
      'humidity': instance.humidity,
      'pressure': instance.pressure,
      'timestamp': instance.timestamp,
    };
