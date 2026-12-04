import 'package:freezed_annotation/freezed_annotation.dart';

part 'drm_state.freezed.dart';

const _motionLabels = ['STOPPED', 'MOVING', 'IDLE'];

@Freezed(fromJson: false, toJson: false)
class DrmState with _$DrmState {
  const factory DrmState({
    @Default(0) int uptime,
    @Default(false) bool doorsOpen,
    @Default('STOPPED') String motionState,
    @Default(0) double speed,
    @Default(0) int incidents,
  }) = _DrmState;

  factory DrmState.fromJson(Map<String, dynamic> json) {
    final ctx = json['context'] as Map<String, dynamic>? ?? {};
    final motion = (ctx['motion_state'] as num?)?.toInt() ?? 0;
    return DrmState(
      uptime: (json['uptime_sec'] as num?)?.toInt() ?? 0,
      doorsOpen: (ctx['doors_open'] as num?)?.toInt() == 1,
      motionState: _motionLabels[motion.clamp(0, _motionLabels.length - 1)],
      speed: (ctx['speed_kmh'] as num?)?.toDouble() ?? 0,
      incidents: (json['incident_count'] as num?)?.toInt() ?? 0,
    );
  }
}
