import 'package:freezed_annotation/freezed_annotation.dart';

part 'server_config.freezed.dart';
part 'server_config.g.dart';

@freezed
class ServerConfig with _$ServerConfig {
  const factory ServerConfig({
    required String host,
    @Default(9001) int mqttPort,
    String? username,
    String? password,
    String? apiToken,
  }) = _ServerConfig;

  factory ServerConfig.fromJson(Map<String, dynamic> json) =>
      _$ServerConfigFromJson(json);

  /// Computed API base URL
  static String apiBaseUrl(String host) => 'https://$host/';

  /// Computed MQTT WebSocket URL
  static String mqttWsUrl(String host, int port) => 'wss://$host:$port';
}
