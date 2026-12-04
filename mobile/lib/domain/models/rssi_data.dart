import 'package:freezed_annotation/freezed_annotation.dart';

part 'rssi_data.freezed.dart';
part 'rssi_data.g.dart';

@freezed
class RssiData with _$RssiData {
  const factory RssiData({
    @JsonKey(name: 'rssi_dbm') @Default(0) int rssiDbm,
    @JsonKey(name: 'signal_bars') @Default(0) int signalBars,
    @Default(0) int csq,
  }) = _RssiData;

  factory RssiData.fromJson(Map<String, dynamic> json) =>
      _$RssiDataFromJson(json);
}
