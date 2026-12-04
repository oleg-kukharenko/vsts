import 'package:freezed_annotation/freezed_annotation.dart';

part 'storage_info.freezed.dart';
part 'storage_info.g.dart';

@freezed
class StorageInfo with _$StorageInfo {
  const factory StorageInfo({
    @JsonKey(name: 'total_size') required int totalBytes,
    @JsonKey(name: 'used_size') required int usedBytes,
    @JsonKey(name: 'free_size') required int freeBytes,
    @JsonKey(name: 'video_bytes') @Default(0) int videoBytes,
    @JsonKey(name: 'audio_bytes') @Default(0) int audioBytes,
    @JsonKey(name: 'telemetry_bytes') @Default(0) int telemetryBytes,
    @JsonKey(name: 'syslog_bytes') @Default(0) int syslogBytes,
  }) = _StorageInfo;

  factory StorageInfo.fromJson(Map<String, dynamic> json) =>
      _$StorageInfoFromJson(json);
}
