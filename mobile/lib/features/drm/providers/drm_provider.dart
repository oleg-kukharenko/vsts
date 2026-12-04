import 'dart:async';
import 'dart:convert';

import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:telemetry_mobile/core/constants/mqtt_topics.dart';
import 'package:telemetry_mobile/domain/models/drm_log_entry.dart';
import 'package:telemetry_mobile/domain/models/drm_process.dart';
import 'package:telemetry_mobile/domain/models/drm_scenario.dart';
import 'package:telemetry_mobile/domain/models/drm_state.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';

/// Stale data timeout: if no MQTT message arrives within this duration,
/// emit empty/default state so the UI doesn't show stale values.
const _staleTimeout = Duration(seconds: 10);

final drmProcessesProvider = StreamProvider<DrmProcesses>((ref) {
  return ref.watch(mqttServiceProvider).drmProcesses.timeout(
    _staleTimeout,
    onTimeout: (sink) => sink.add(const DrmProcesses(processes: [])),
  );
});

final drmStateProvider = StreamProvider<DrmState>((ref) {
  return ref.watch(mqttServiceProvider).drmState.timeout(
    _staleTimeout,
    onTimeout: (sink) => sink.add(const DrmState()),
  );
});

final drmLogProvider = StreamProvider<DrmLogEntry>((ref) {
  return ref.watch(mqttServiceProvider).drmLog;
});

final drmScenarioProvider = StreamProvider<DrmScenario>((ref) {
  return ref.watch(mqttServiceProvider).drmScenario;
});

// DRM log history (last 200 entries)
final drmLogListProvider =
    StateNotifierProvider<DrmLogListNotifier, List<DrmLogEntry>>(
  (ref) {
    final notifier = DrmLogListNotifier();
    ref.listen(drmLogProvider, (_, next) {
      next.whenData(notifier.add);
    });
    return notifier;
  },
);

class DrmLogListNotifier extends StateNotifier<List<DrmLogEntry>> {
  DrmLogListNotifier() : super([]);

  static const _maxEntries = 200;

  void add(DrmLogEntry entry) {
    state = [entry, ...state];
    if (state.length > _maxEntries) {
      state = state.sublist(0, _maxEntries);
    }
  }
}

// Scenario commands
final scenarioCommandProvider = Provider<ScenarioCommands>((ref) {
  return ScenarioCommands(ref);
});

class ScenarioCommands {
  ScenarioCommands(this._ref);

  final Ref _ref;

  Future<void> startScenario(int scenarioId) async {
    final mqtt = _ref.read(mqttServiceProvider);
    await mqtt.publish(
      MqttTopics.scenarioStart(mqtt.deviceId),
      jsonEncode({'scenario_id': scenarioId}),
    );
  }

  Future<void> stopScenario() async {
    final mqtt = _ref.read(mqttServiceProvider);
    await mqtt.publish(MqttTopics.scenarioStop(mqtt.deviceId), '{}');
  }
}
