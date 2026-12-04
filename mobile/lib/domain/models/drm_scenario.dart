import 'package:freezed_annotation/freezed_annotation.dart';

part 'drm_scenario.freezed.dart';
part 'drm_scenario.g.dart';

@freezed
class DrmScenario with _$DrmScenario {
  const factory DrmScenario({
    @JsonKey(name: 'running') @Default(false) bool active,
    @JsonKey(name: 'scenario_id') @Default(0) int scenarioId,
    @JsonKey(name: 'name') @Default('') String scenarioName,
    @JsonKey(name: 'elapsed_sec') @Default(0) int elapsedS,
    @JsonKey(name: 'total_sec') @Default(0) int totalSec,
    @JsonKey(name: 'accident_triggered') @Default(false) bool accidentTriggered,
  }) = _DrmScenario;

  factory DrmScenario.fromJson(Map<String, dynamic> json) =>
      _$DrmScenarioFromJson(json);
}
