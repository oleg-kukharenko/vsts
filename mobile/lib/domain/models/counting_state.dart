import 'package:freezed_annotation/freezed_annotation.dart';

part 'counting_state.freezed.dart';
part 'counting_state.g.dart';

@freezed
class CountingState with _$CountingState {
  const factory CountingState({
    @JsonKey(name: 'timestamp_us') required int timestampUs,
    @JsonKey(name: 'frame_number') required int frameNumber,
    @JsonKey(name: 'total_in') required int totalIn,
    @JsonKey(name: 'total_out') required int totalOut,
    @JsonKey(name: 'salon_count') required int salonCount,
    @JsonKey(name: 'gt_total_in') required int gtTotalIn,
    @JsonKey(name: 'gt_total_out') required int gtTotalOut,
    @JsonKey(name: 'gt_salon_count') required int gtSalonCount,
    @JsonKey(name: 'detection_rate') required double detectionRate,
    required double accuracy,
    @JsonKey(name: 'blob_count') required int blobCount,
    @JsonKey(name: 'track_count') required int trackCount,
    @JsonKey(name: 'in_error') required int inError,
    @JsonKey(name: 'out_error') required int outError,
    required double fps,
  }) = _CountingState;

  factory CountingState.fromJson(Map<String, dynamic> json) =>
      _$CountingStateFromJson(json);
}
