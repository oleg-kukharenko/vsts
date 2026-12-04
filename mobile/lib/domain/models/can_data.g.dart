// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'can_data.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$CanDataImpl _$$CanDataImplFromJson(Map<String, dynamic> json) =>
    _$CanDataImpl(
      speedKmh: (json['speed_kmh'] as num?)?.toDouble() ?? 0,
      rpm: (json['rpm'] as num?)?.toDouble() ?? 0,
      throttlePct: (json['throttle_pct'] as num?)?.toDouble() ?? 0,
      brakePct: (json['brake_pct'] as num?)?.toDouble() ?? 0,
      fuelPct: (json['fuel_pct'] as num?)?.toDouble() ?? 0,
      coolantTemp: (json['coolant_temp'] as num?)?.toDouble() ?? 0,
      oilTemp: (json['oil_temp'] as num?)?.toDouble() ?? 0,
      steeringAngle: (json['steering_angle'] as num?)?.toDouble() ?? 0,
      turnSignals: (json['turn_signals'] as num?)?.toInt() ?? 0,
      doorStatus: (json['door_status'] as num?)?.toInt() ?? 0,
      validMask: (json['valid_mask'] as num?)?.toInt() ?? 0,
      timestamp: (json['timestamp'] as num?)?.toDouble() ?? 0,
    );

Map<String, dynamic> _$$CanDataImplToJson(_$CanDataImpl instance) =>
    <String, dynamic>{
      'speed_kmh': instance.speedKmh,
      'rpm': instance.rpm,
      'throttle_pct': instance.throttlePct,
      'brake_pct': instance.brakePct,
      'fuel_pct': instance.fuelPct,
      'coolant_temp': instance.coolantTemp,
      'oil_temp': instance.oilTemp,
      'steering_angle': instance.steeringAngle,
      'turn_signals': instance.turnSignals,
      'door_status': instance.doorStatus,
      'valid_mask': instance.validMask,
      'timestamp': instance.timestamp,
    };
