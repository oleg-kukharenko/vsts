import 'package:freezed_annotation/freezed_annotation.dart';

part 'gps_data.freezed.dart';
part 'gps_data.g.dart';

@freezed
class GpsData with _$GpsData {
  const factory GpsData({
    @JsonKey(name: 'latitude') @Default(0) double lat,
    @JsonKey(name: 'longitude') @Default(0) double lon,
    @JsonKey(name: 'altitude') @Default(0) double alt,
    @Default(0) double speed,
    @JsonKey(name: 'satellites') @Default(0) int sats,
    @Default(0) double timestamp,
    @Default(0) double course,
    @JsonKey(name: 'h_accuracy') @Default(0) double hAccuracy,
    @JsonKey(name: 'fix_type') @Default(0) int fixType,
  }) = _GpsData;

  factory GpsData.fromJson(Map<String, dynamic> json) =>
      _$GpsDataFromJson(json);
}
