// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'drm_scenario.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$DrmScenarioImpl _$$DrmScenarioImplFromJson(Map<String, dynamic> json) =>
    _$DrmScenarioImpl(
      active: json['running'] as bool? ?? false,
      scenarioId: (json['scenario_id'] as num?)?.toInt() ?? 0,
      scenarioName: json['name'] as String? ?? '',
      elapsedS: (json['elapsed_sec'] as num?)?.toInt() ?? 0,
      totalSec: (json['total_sec'] as num?)?.toInt() ?? 0,
      accidentTriggered: json['accident_triggered'] as bool? ?? false,
    );

Map<String, dynamic> _$$DrmScenarioImplToJson(_$DrmScenarioImpl instance) =>
    <String, dynamic>{
      'running': instance.active,
      'scenario_id': instance.scenarioId,
      'name': instance.scenarioName,
      'elapsed_sec': instance.elapsedS,
      'total_sec': instance.totalSec,
      'accident_triggered': instance.accidentTriggered,
    };
