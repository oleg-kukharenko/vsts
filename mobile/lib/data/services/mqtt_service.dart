import 'package:telemetry_mobile/core/constants/server_defaults.dart';
import 'dart:async';
import 'dart:convert';
import 'dart:io' show ZLibDecoder;
import 'dart:typed_data';

import 'package:mqtt_client/mqtt_client.dart';
import 'package:mqtt_client/mqtt_server_client.dart';

import 'package:telemetry_mobile/core/constants/mqtt_topics.dart';
import 'package:telemetry_mobile/domain/models/can_data.dart';
import 'package:telemetry_mobile/domain/models/counters_data.dart';
import 'package:telemetry_mobile/domain/models/counting_event.dart';
import 'package:telemetry_mobile/domain/models/counting_state.dart';
import 'package:telemetry_mobile/domain/models/drm_log_entry.dart';
import 'package:telemetry_mobile/domain/models/drm_process.dart';
import 'package:telemetry_mobile/domain/models/drm_scenario.dart';
import 'package:telemetry_mobile/domain/models/drm_state.dart';
import 'package:telemetry_mobile/domain/models/export_result.dart';
import 'package:telemetry_mobile/domain/models/export_status.dart';
import 'package:telemetry_mobile/domain/models/gps_data.dart';
import 'package:telemetry_mobile/domain/models/health_data.dart';
import 'package:telemetry_mobile/domain/models/rssi_data.dart';
import 'package:telemetry_mobile/domain/models/mqtt_connection_state.dart';
import 'package:telemetry_mobile/domain/models/sensor_data.dart';
import 'package:telemetry_mobile/domain/models/storage_info.dart';
import 'package:telemetry_mobile/domain/models/telemetry_status.dart';

class MqttService {
  MqttService();

  MqttServerClient? _client;
  Timer? _reconnectTimer;
  int _reconnectAttempt = 0;
  bool _intentionalDisconnect = false;

  String? _host;
  late int _port;
  String? _username;
  String? _password;

  /// Auto-detected device ID from incoming MQTT messages.
  /// Prefer the recorder's device ID (its hostname, or MQTT_DEVICE_ID of
  /// mqtt_export_service) over other publishers. Set at build time with
  /// --dart-define=VSTS_DEVICE_ID=<id>; empty = first device seen.
  static const _preferredDevice = String.fromEnvironment('VSTS_DEVICE_ID');
  String? _deviceId;

  // MQTT msg/s counter
  int _msgCount = 0;
  Timer? _msgRateTimer;
  final _msgRateController = StreamController<int>.broadcast();
  Stream<int> get msgRate => _msgRateController.stream;

  // Connection state
  final _connectionStateController =
      StreamController<AppConnectionState>.broadcast();
  Stream<AppConnectionState> get connectionState =>
      _connectionStateController.stream;

  // Topic stream controllers
  final _statusController = StreamController<TelemetryStatus>.broadcast();
  final _healthController = StreamController<HealthData>.broadcast();
  final _storageController = StreamController<StorageInfo>.broadcast();
  final _gpsController = StreamController<GpsData>.broadcast();
  final _sensorController = StreamController<SensorData>.broadcast();
  final _canController = StreamController<CanData>.broadcast();
  final _countersController = StreamController<CountersData>.broadcast();
  final _countingStateController = StreamController<CountingState>.broadcast();
  final _countingEventController = StreamController<CountingEvent>.broadcast();
  final _drmStateController = StreamController<DrmState>.broadcast();
  final _drmProcessesController = StreamController<DrmProcesses>.broadcast();
  final _drmLogController = StreamController<DrmLogEntry>.broadcast();
  final _drmScenarioController = StreamController<DrmScenario>.broadcast();
  final _exportStatusController = StreamController<ExportStatus>.broadcast();
  final _rssiController = StreamController<RssiData>.broadcast();
  final _exportResultController = StreamController<ExportResult>.broadcast();

  // Public streams
  Stream<TelemetryStatus> get status => _statusController.stream;
  Stream<HealthData> get health => _healthController.stream;
  Stream<StorageInfo> get storage => _storageController.stream;
  Stream<GpsData> get gps => _gpsController.stream;
  Stream<SensorData> get sensors => _sensorController.stream;
  Stream<CanData> get can => _canController.stream;
  Stream<CountersData> get counters => _countersController.stream;
  Stream<RssiData> get rssi => _rssiController.stream;
  Stream<CountingState> get countingState => _countingStateController.stream;
  Stream<CountingEvent> get countingEvents => _countingEventController.stream;
  Stream<DrmState> get drmState => _drmStateController.stream;
  Stream<DrmProcesses> get drmProcesses => _drmProcessesController.stream;
  Stream<DrmLogEntry> get drmLog => _drmLogController.stream;
  Stream<DrmScenario> get drmScenario => _drmScenarioController.stream;
  Stream<ExportStatus> get exportStatus => _exportStatusController.stream;
  Stream<ExportResult> get exportResult => _exportResultController.stream;

  Future<void> connect({
    required String host,
    required int port,
    String? username,
    String? password,
  }) async {
    _host = host;
    _port = port;
    _username = username;
    _password = password;
    _intentionalDisconnect = false;
    _reconnectAttempt = 0;

    await _doConnect();
  }

  Future<void> _doConnect() async {
    _connectionStateController.add(const AppConnecting());

    // WebSocket via nginx reverse proxy (wss:// on port 443).
    // HTTP Basic Auth with the access code as password, if one is set.
    final auth = ServerDefaults.hasAccessCode
        ? 'vsts:${Uri.encodeComponent(ServerDefaults.accessCode)}@'
        : '';
    final wsUri = 'wss://$auth${_host!}/telemetry/ws';
    final client = MqttServerClient.withPort(wsUri, '', 443)
      ..useWebSocket = true
      ..websocketProtocols = MqttClientConstants.protocolsSingleDefault
      ..keepAlivePeriod = 60
      ..autoReconnect = false
      ..onDisconnected = _onDisconnected
      ..logging(on: false);

    final connMessage = MqttConnectMessage()
        .withClientIdentifier(
          'telemetry_mobile_${DateTime.now().millisecondsSinceEpoch}',
        )
        .startClean();

    final username = _username;
    if (username != null && username.isNotEmpty) {
      connMessage.authenticateAs(username, _password ?? '');
    }

    client.connectionMessage = connMessage;

    try {
      await client.connect();

      if (client.connectionStatus?.state == MqttConnectionState.connected) {
        _client = client;
        _reconnectAttempt = 0;
        _connectionStateController.add(AppConnected(DateTime.now()));
        _subscribeAll();
        _listenMessages();
        _startMsgRateTimer();
      } else {
        _connectionStateController.add(
          AppConnectionError(
            'Connection failed: '
            '${client.connectionStatus?.returnCode}',
          ),
        );
        _scheduleReconnect();
      }
    } on Exception catch (e) {
      _connectionStateController.add(AppConnectionError(e.toString()));
      client.disconnect();
      _scheduleReconnect();
    }
  }

  void _subscribeAll() {
    final client = _client;
    if (client == null) return;

    for (final topic in MqttTopics.allSubscriptions) {
      client.subscribe(topic, MqttQos.atLeastOnce);
    }
  }

  void _startMsgRateTimer() {
    _msgRateTimer?.cancel();
    _msgCount = 0;
    _msgRateTimer = Timer.periodic(const Duration(seconds: 1), (_) {
      _msgRateController.add(_msgCount);
      _msgCount = 0;
    });
  }

  void _listenMessages() {
    _client?.updates
        ?.listen((List<MqttReceivedMessage<MqttMessage>> messages) {
      _msgCount += messages.length;
      for (final msg in messages) {
        final payload = msg.payload as MqttPublishMessage;
        final bytes = Uint8List.fromList(payload.payload.message);
        // CAN topic: binary struct (36 bytes) — decode before JSON path
        if (msg.topic.endsWith('/can')) {
          _routeCanBinary(msg.topic, bytes);
          continue;
        }
        final jsonStr = _decompressPayload(bytes);
        _routeMessage(msg.topic, jsonStr);
      }
    });
  }

  /// Decode MQTT payload: auto-detect zlib (0x78 header) or plain UTF-8 JSON.
  String _decompressPayload(Uint8List bytes) {
    if (bytes.isNotEmpty && bytes[0] == 0x78) {
      return utf8.decode(ZLibDecoder().convert(bytes));
    }
    return utf8.decode(bytes);
  }

  /// Decode CAN binary struct (36 bytes packed) into CanData.
  void _routeCanBinary(String topic, Uint8List bytes) {
    try {
      final parts = topic.split('/');
      if (parts.length < 3 || parts[0] != 'telemetry') return;
      final msgDevice = parts[1];
      if (_deviceId == null) {
        _deviceId = msgDevice;
      } else if (_deviceId != _preferredDevice && msgDevice == _preferredDevice) {
        _deviceId = _preferredDevice;
      }
      if (msgDevice != _deviceId) return;

      final canData = _decodeCanBinary(bytes);
      if (canData != null) {
        _canController.add(canData);
      }
    } on Object catch (_) {
      // Silently skip malformed binary
    }
  }

  /// Decode 40-byte packed CAN snapshot (little-endian).
  /// Layout: u32 timestamp_ms, f32 speed_kmh, f32 rpm, f32 throttle_pct,
  ///         f32 brake_pct, f32 fuel_pct, f32 coolant_temp_c, f32 oil_temp_c,
  ///         f32 steering_angle_deg, u8 turn_signals, u8 door_status, u16 valid_mask.
  CanData? _decodeCanBinary(Uint8List buf) {
    if (buf.length < 40) return null;
    final bd = ByteData.sublistView(buf);
    return CanData(
      speedKmh: bd.getFloat32(4, Endian.little),
      rpm: bd.getFloat32(8, Endian.little),
      throttlePct: bd.getFloat32(12, Endian.little),
      brakePct: bd.getFloat32(16, Endian.little),
      fuelPct: bd.getFloat32(20, Endian.little),
      coolantTemp: bd.getFloat32(24, Endian.little),
      oilTemp: bd.getFloat32(28, Endian.little),
      steeringAngle: bd.getFloat32(32, Endian.little),
      turnSignals: bd.getUint8(36),
      doorStatus: bd.getUint8(37),
      validMask: bd.getUint16(38, Endian.little),
    );
  }

  /// Current device ID (auto-detected from MQTT traffic)
  String get deviceId => _deviceId ?? 'bus01';

  void _routeMessage(String topic, String jsonPayload) {
    try {
      // Auto-detect device ID: telemetry/<deviceId>/...
      // Filter messages to single device (prefer _preferredDevice).
      final parts = topic.split('/');
      if (parts.length < 3 || parts[0] != 'telemetry') return;

      final msgDevice = parts[1];
      // Skip empty or suspiciously long device IDs
      if (msgDevice.isEmpty || msgDevice.length > 64) return;
      if (_deviceId == null) {
        _deviceId = msgDevice;
      } else if (_deviceId != _preferredDevice &&
          msgDevice == _preferredDevice) {
        _deviceId = _preferredDevice;
      }
      if (msgDevice != _deviceId) return;

      final map = jsonDecode(jsonPayload) as Map<String, dynamic>;

      switch (topic) {
        // Specific multi-segment suffixes first (before general ones)
        case final t when t.endsWith('/counting/state'):
          _countingStateController.add(CountingState.fromJson(map));
        case final t when t.endsWith('/counting/events'):
          _countingEventController.add(CountingEvent.fromJson(map));
        case final t when t.endsWith('/drm/state'):
          _drmStateController.add(DrmState.fromJson(map));
        case final t when t.endsWith('/drm/processes'):
          _drmProcessesController.add(DrmProcesses.fromJson(map));
        case final t when t.endsWith('/drm/log'):
          _drmLogController.add(DrmLogEntry.fromJson(map));
        case final t when t.endsWith('/drm/scenario'):
          _drmScenarioController.add(DrmScenario.fromJson(map));
        case final t when t.endsWith('/export/status'):
          _exportStatusController.add(ExportStatus.fromJson(map));
        case final t when t.endsWith('/export/result'):
          _exportResultController.add(ExportResult.fromJson(map));
        // General single-segment suffixes
        case final t when t.endsWith('/status'):
          _statusController.add(TelemetryStatus.fromJson(map));
        case final t when t.endsWith('/health'):
          _healthController.add(HealthData.fromJson(map));
        case final t when t.endsWith('/storage'):
          _storageController.add(StorageInfo.fromJson(map));
        case final t when t.endsWith('/gps'):
          _gpsController.add(GpsData.fromJson(map));
        case final t when t.endsWith('/sensors'):
          _sensorController.add(SensorData.fromJson(map));
        // CAN is handled separately in _routeCanBinary (binary struct)
        case final t when t.endsWith('/counters'):
          _countersController.add(CountersData.fromJson(map));
        case final t when t.endsWith('/rssi'):
          _rssiController.add(RssiData.fromJson(map));
      }
    } on Object catch (e) {
      // Skip malformed messages (binary protobuf, truncated JSON, etc.)
      // silently skip malformed messages
    }
  }

  Future<void> publish(String topic, String payload) async {
    final client = _client;
    if (client == null) return;

    final builder = MqttClientPayloadBuilder()..addString(payload);
    client.publishMessage(topic, MqttQos.atLeastOnce, builder.payload!);
  }

  void _onDisconnected() {
    if (!_intentionalDisconnect) {
      _connectionStateController.add(
        AppReconnecting(_reconnectAttempt, _reconnectDelay),
      );
      _scheduleReconnect();
    } else {
      _connectionStateController.add(const AppDisconnected());
    }
  }

  Duration get _reconnectDelay {
    final seconds = 1 << _reconnectAttempt; // exponential: 1, 2, 4, 8, ...
    return Duration(seconds: seconds.clamp(1, 30));
  }

  void _scheduleReconnect() {
    if (_intentionalDisconnect || _host == null) return;

    _reconnectTimer?.cancel();
    _reconnectTimer = Timer(_reconnectDelay, () {
      _reconnectAttempt++;
      _doConnect();
    });
  }

  Future<void> disconnect() async {
    _intentionalDisconnect = true;
    _reconnectTimer?.cancel();
    _msgRateTimer?.cancel();
    _client?.disconnect();
    _client = null;
    _connectionStateController.add(const AppDisconnected());
  }

  Future<void> dispose() async {
    await disconnect();
    await _connectionStateController.close();
    await _statusController.close();
    await _healthController.close();
    await _storageController.close();
    await _gpsController.close();
    await _sensorController.close();
    await _canController.close();
    await _countersController.close();
    await _countingStateController.close();
    await _countingEventController.close();
    await _drmStateController.close();
    await _drmProcessesController.close();
    await _drmLogController.close();
    await _drmScenarioController.close();
    await _exportStatusController.close();
    await _rssiController.close();
    await _exportResultController.close();
    _msgRateTimer?.cancel();
    await _msgRateController.close();
  }
}
