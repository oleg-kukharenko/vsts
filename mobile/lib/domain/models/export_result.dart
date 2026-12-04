import 'package:freezed_annotation/freezed_annotation.dart';

part 'export_result.freezed.dart';
part 'export_result.g.dart';

@freezed
class ExportResult with _$ExportResult {
  const factory ExportResult({
    @JsonKey(name: 'request_id') @Default('') String requestId,
    @Default('') String status,
    @JsonKey(name: 'file_name') @Default('') String filename,
    @JsonKey(name: 'file_size_bytes') @Default(0) int sizeBytes,
    @JsonKey(name: 'duration_sec') @Default(0) double durationSec,
    @JsonKey(name: 'export_time_sec') @Default(0) double exportTimeSec,
    @JsonKey(name: 'remote_path') @Default('') String remotePath,
    String? error,
  }) = _ExportResult;

  factory ExportResult.fromJson(Map<String, dynamic> json) =>
      _$ExportResultFromJson(json);
}
