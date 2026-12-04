import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:telemetry_mobile/features/counting/providers/counting_provider.dart';
import 'package:telemetry_mobile/features/dashboard/providers/dashboard_provider.dart';
import 'package:telemetry_mobile/features/drm/providers/drm_provider.dart';
import 'package:telemetry_mobile/features/export/providers/export_provider.dart';
import 'package:telemetry_mobile/features/login/providers/login_provider.dart';
import 'package:telemetry_mobile/features/map/providers/map_provider.dart';

enum SystemState { unknown, checking, running, stopped, starting, stopping, error }

class ProcessStatus {
  const ProcessStatus({required this.name, required this.running});

  final String name;
  final bool running;
}

class ActionInfo {
  const ActionInfo({required this.name, required this.action});

  final String name;
  final String action; // started, stopped, already_running, already_stopped
}

class SystemStatus {
  const SystemStatus({
    this.state = SystemState.unknown,
    this.processes = const [],
    this.actions = const [],
    this.errorMessage,
  });

  final SystemState state;
  final List<ProcessStatus> processes;
  final List<ActionInfo> actions;
  final String? errorMessage;

  bool get isRunning => state == SystemState.running;
  bool get isStopped => state == SystemState.stopped;
  bool get isBusy =>
      state == SystemState.checking ||
      state == SystemState.starting ||
      state == SystemState.stopping;

  int get runningCount => processes.where((p) => p.running).length;
}

final systemStatusProvider =
    StateNotifierProvider<SystemStatusNotifier, SystemStatus>((ref) {
  return SystemStatusNotifier(ref);
});

class SystemStatusNotifier extends StateNotifier<SystemStatus> {
  SystemStatusNotifier(this._ref) : super(const SystemStatus());

  final Ref _ref;

  Future<void> checkStatus() async {
    state = const SystemStatus(state: SystemState.checking);

    try {
      final api = _ref.read(apiServiceProvider);
      final data = await api.getSystemStatus();
      state = _parseResponse(data);
    } on Object catch (e) {
      state = SystemStatus(
        state: SystemState.error,
        errorMessage: e.toString(),
      );
    }
  }

  Future<void> startSystem() async {
    state = const SystemStatus(state: SystemState.starting);

    try {
      final api = _ref.read(apiServiceProvider);
      final data = await api.startSystem();
      state = _parseResponse(data);
      _scheduleRecheck();
    } on Object catch (e) {
      state = SystemStatus(
        state: SystemState.error,
        errorMessage: e.toString(),
      );
    }
  }

  Future<void> stopSystem() async {
    state = const SystemStatus(state: SystemState.stopping);

    try {
      final api = _ref.read(apiServiceProvider);
      final data = await api.stopSystem();
      state = _parseResponse(data);
      _invalidateAllScreens();
      _scheduleRecheck();
    } on Object catch (e) {
      state = SystemStatus(
        state: SystemState.error,
        errorMessage: e.toString(),
      );
    }
  }

  /// Clear all telemetry/DRM/counting data so screens show empty state.
  void _invalidateAllScreens() {
    // Dashboard
    _ref.invalidate(statusProvider);
    _ref.invalidate(healthProvider);
    _ref.invalidate(storageProvider);
    _ref.invalidate(countersProvider);
    _ref.invalidate(sensorsProvider);
    _ref.invalidate(dashCanProvider);
    _ref.invalidate(rssiProvider);
    // DRM
    _ref.invalidate(drmProcessesProvider);
    _ref.invalidate(drmStateProvider);
    _ref.invalidate(drmLogProvider);
    _ref.invalidate(drmScenarioProvider);
    _ref.invalidate(drmLogListProvider);
    // Map / GPS
    _ref.invalidate(gpsProvider);
    _ref.invalidate(trackHistoryProvider);
    // Counting
    _ref.invalidate(countingStateProvider);
    _ref.invalidate(countingEventProvider);
    _ref.invalidate(countingEventsListProvider);
    // Export
    _ref.invalidate(exportStatusProvider);
    _ref.invalidate(exportResultProvider);
  }

  /// Re-check status after 3s to get accurate process count.
  void _scheduleRecheck() {
    Future.delayed(const Duration(seconds: 3), () {
      if (mounted) checkStatus();
    });
  }

  SystemStatus _parseResponse(Map<String, dynamic> data) {
    final processList = (data['processes'] as List<dynamic>?)
            ?.map(
              (p) => ProcessStatus(
                name: (p as Map<String, dynamic>)['name'] as String? ?? '',
                running: p['running'] as bool? ?? false,
              ),
            )
            .toList() ??
        [];

    final actionsList = (data['actions'] as List<dynamic>?)
            ?.map(
              (a) => ActionInfo(
                name: (a as Map<String, dynamic>)['name'] as String? ?? '',
                action: a['action'] as String? ?? '',
              ),
            )
            .toList() ??
        [];

    final error = data['error'] as String?;

    if (error != null && error.isNotEmpty) {
      return SystemStatus(
        state: SystemState.error,
        processes: processList,
        actions: actionsList,
        errorMessage: error,
      );
    }

    final running = processList.any((p) => p.running);
    return SystemStatus(
      state: running ? SystemState.running : SystemState.stopped,
      processes: processList,
      actions: actionsList,
    );
  }
}
