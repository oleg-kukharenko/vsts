import 'package:freezed_annotation/freezed_annotation.dart';

part 'counters_data.freezed.dart';
part 'counters_data.g.dart';

@freezed
class CountersData with _$CountersData {
  const factory CountersData({
    @JsonKey(name: 'video_bytes_per_sec') @Default(0) double videoBytesPerSec,
    @JsonKey(name: 'audio_bytes_per_sec') @Default(0) double audioBytesPerSec,
    @JsonKey(name: 'video_frames_written') @Default(0) double videoFramesWritten,
    @JsonKey(name: 'video_frames_dropped') @Default(0) double videoFramesDropped,
  }) = _CountersData;

  factory CountersData.fromJson(Map<String, dynamic> json) =>
      _$CountersDataFromJson(json);
}
