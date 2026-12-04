import 'package:freezed_annotation/freezed_annotation.dart';

part 'can_data.freezed.dart';
part 'can_data.g.dart';

@freezed
class CanData with _$CanData {
  const factory CanData({
    @JsonKey(name: 'speed_kmh') @Default(0) double speedKmh,
    @Default(0) double rpm,
    @JsonKey(name: 'throttle_pct') @Default(0) double throttlePct,
    @JsonKey(name: 'brake_pct') @Default(0) double brakePct,
    @JsonKey(name: 'fuel_pct') @Default(0) double fuelPct,
    @JsonKey(name: 'coolant_temp') @Default(0) double coolantTemp,
    @JsonKey(name: 'oil_temp') @Default(0) double oilTemp,
    @JsonKey(name: 'steering_angle') @Default(0) double steeringAngle,
    @JsonKey(name: 'turn_signals') @Default(0) int turnSignals,
    @JsonKey(name: 'door_status') @Default(0) int doorStatus,
    @JsonKey(name: 'valid_mask') @Default(0) int validMask,
    @Default(0) double timestamp,
  }) = _CanData;

  factory CanData.fromJson(Map<String, dynamic> json) =>
      _$CanDataFromJson(json);
}
