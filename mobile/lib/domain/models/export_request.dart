import 'package:freezed_annotation/freezed_annotation.dart';

part 'export_request.freezed.dart';
part 'export_request.g.dart';

@freezed
class ExportRequest with _$ExportRequest {
  const factory ExportRequest({
    required int camera,
    @JsonKey(name: 'start_time') required int startTime,
    @JsonKey(name: 'end_time') required int endTime,
    required String codec,
  }) = _ExportRequest;

  factory ExportRequest.fromJson(Map<String, dynamic> json) =>
      _$ExportRequestFromJson(json);
}
