import 'package:freezed_annotation/freezed_annotation.dart';

part 'counting_event.freezed.dart';
part 'counting_event.g.dart';

@freezed
class CountingEvent with _$CountingEvent {
  const factory CountingEvent({
    @JsonKey(name: 'track_id') required int trackId,
    required String direction,
    @JsonKey(name: 'x_mm') required double xMm,
    @JsonKey(name: 'y_mm') required double yMm,
    @JsonKey(name: 'timestamp_us') required int timestampUs,
  }) = _CountingEvent;

  factory CountingEvent.fromJson(Map<String, dynamic> json) =>
      _$CountingEventFromJson(json);
}
