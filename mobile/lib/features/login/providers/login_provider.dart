import 'package:telemetry_mobile/core/constants/server_defaults.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:telemetry_mobile/data/services/api_service.dart';
import 'package:telemetry_mobile/data/services/mqtt_service.dart';
import 'package:telemetry_mobile/domain/models/mqtt_connection_state.dart';
import 'package:telemetry_mobile/domain/models/server_config.dart';

// ─── Server config (set at build time, see ServerDefaults) ─

const _defaultHost = ServerDefaults.host;
const _defaultPort = 9001;

// ─── Core singletons ────────────────────────────────────

final mqttServiceProvider = Provider<MqttService>((ref) {
  final service = MqttService();
  ref.onDispose(service.dispose);
  return service;
});

final apiServiceProvider = Provider<ApiService>((ref) {
  return ApiService(baseUrl: ServerConfig.apiBaseUrl(_defaultHost));
});

// ─── Connection state ───────────────────────────────────

final connectionStateProvider = StreamProvider<AppConnectionState>((ref) {
  return ref.watch(mqttServiceProvider).connectionState;
});

// ─── Server config (hardcoded + auto-connect MQTT) ──────

final serverConfigProvider = FutureProvider<ServerConfig?>((ref) async {
  const config = ServerConfig(host: _defaultHost);

  // Auto-connect MQTT on app start
  final mqttService = ref.read(mqttServiceProvider);
  await mqttService.connect(
    host: _defaultHost,
    port: _defaultPort,
  );

  return config;
});
