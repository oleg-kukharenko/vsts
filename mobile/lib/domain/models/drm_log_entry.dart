import 'package:freezed_annotation/freezed_annotation.dart';

part 'drm_log_entry.freezed.dart';
part 'drm_log_entry.g.dart';

@freezed
class DrmLogEntry with _$DrmLogEntry {
  const factory DrmLogEntry({
    @Default(0) double timestamp,
    @Default('') String message,
  }) = _DrmLogEntry;

  factory DrmLogEntry.fromJson(Map<String, dynamic> json) =>
      _$DrmLogEntryFromJson(json);
}
