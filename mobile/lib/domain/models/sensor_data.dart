import 'package:freezed_annotation/freezed_annotation.dart';

part 'sensor_data.freezed.dart';
part 'sensor_data.g.dart';

@freezed
class SensorData with _$SensorData {
  const factory SensorData({
    @JsonKey(name: 'acceleration_x') @Default(0) double accelX,
    @JsonKey(name: 'acceleration_y') @Default(0) double accelY,
    @JsonKey(name: 'acceleration_z') @Default(0) double accelZ,
    @JsonKey(name: 'temperature') @Default(0) double temp,
    @Default(0) double humidity,
    @Default(0) double pressure,
    @Default(0) double timestamp,
  }) = _SensorData;

  factory SensorData.fromJson(Map<String, dynamic> json) =>
      _$SensorDataFromJson(json);
}
