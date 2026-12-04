import 'package:freezed_annotation/freezed_annotation.dart';

part 'export_status.freezed.dart';
part 'export_status.g.dart';

@freezed
class ExportStatus with _$ExportStatus {
  const factory ExportStatus({
    @JsonKey(name: 'request_id') @Default('') String requestId,
    @JsonKey(name: 'status') @Default('idle') String state,
    @JsonKey(name: 'progress_pct') @Default(0) double progress,
  }) = _ExportStatus;

  factory ExportStatus.fromJson(Map<String, dynamic> json) =>
      _$ExportStatusFromJson(json);
}
