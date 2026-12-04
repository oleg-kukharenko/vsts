import 'package:flutter_secure_storage/flutter_secure_storage.dart';

class SecureStorageService {
  SecureStorageService() : _storage = const FlutterSecureStorage();

  final FlutterSecureStorage _storage;

  static const _keyHost = 'server_host';
  static const _keyMqttPort = 'mqtt_port';
  static const _keyUsername = 'username';
  static const _keyPassword = 'password';
  static const _keyApiToken = 'api_token';

  // SSH
  static const _keySshHost = 'ssh_host';
  static const _keySshPort = 'ssh_port';
  static const _keySshUsername = 'ssh_username';
  static const _keySshPrivateKey = 'ssh_private_key';

  // Host
  Future<void> saveHost(String host) =>
      _storage.write(key: _keyHost, value: host);
  Future<String?> getHost() => _storage.read(key: _keyHost);

  // MQTT port
  Future<void> saveMqttPort(int port) =>
      _storage.write(key: _keyMqttPort, value: port.toString());
  Future<int?> getMqttPort() async {
    final val = await _storage.read(key: _keyMqttPort);
    return val != null ? int.tryParse(val) : null;
  }

  // Username
  Future<void> saveUsername(String username) =>
      _storage.write(key: _keyUsername, value: username);
  Future<String?> getUsername() => _storage.read(key: _keyUsername);

  // Password
  Future<void> savePassword(String password) =>
      _storage.write(key: _keyPassword, value: password);
  Future<String?> getPassword() => _storage.read(key: _keyPassword);

  // API token
  Future<void> saveApiToken(String token) =>
      _storage.write(key: _keyApiToken, value: token);
  Future<String?> getApiToken() => _storage.read(key: _keyApiToken);

  // SSH host
  Future<void> saveSshHost(String host) =>
      _storage.write(key: _keySshHost, value: host);
  Future<String?> getSshHost() => _storage.read(key: _keySshHost);

  // SSH port
  Future<void> saveSshPort(int port) =>
      _storage.write(key: _keySshPort, value: port.toString());
  Future<int?> getSshPort() async {
    final val = await _storage.read(key: _keySshPort);
    return val != null ? int.tryParse(val) : null;
  }

  // SSH username
  Future<void> saveSshUsername(String username) =>
      _storage.write(key: _keySshUsername, value: username);
  Future<String?> getSshUsername() => _storage.read(key: _keySshUsername);

  // SSH private key
  Future<void> saveSshPrivateKey(String key) =>
      _storage.write(key: _keySshPrivateKey, value: key);
  Future<String?> getSshPrivateKey() => _storage.read(key: _keySshPrivateKey);

  /// Check if SSH is configured
  Future<bool> hasSshConfig() async {
    final key = await getSshPrivateKey();
    return key != null && key.isNotEmpty;
  }

  /// Check if server configuration exists
  Future<bool> hasConfig() async {
    final host = await getHost();
    return host != null && host.isNotEmpty;
  }

  /// Clear all stored credentials
  Future<void> clearAll() => _storage.deleteAll();
}
