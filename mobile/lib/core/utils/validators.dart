abstract final class Validators {
  static final _ipRegex = RegExp(
    r'^(\d{1,3}\.){3}\d{1,3}$',
  );
  static final _domainRegex = RegExp(
    r'^[a-zA-Z0-9]([a-zA-Z0-9-]*[a-zA-Z0-9])?(\.[a-zA-Z0-9]([a-zA-Z0-9-]*[a-zA-Z0-9])?)*$',
  );

  static String? host(String? value) {
    if (value == null || value.isEmpty) return 'Required';
    if (_ipRegex.hasMatch(value) || _domainRegex.hasMatch(value)) return null;
    return 'Enter valid IP or domain';
  }

  static String? port(String? value) {
    if (value == null || value.isEmpty) return 'Required';
    final p = int.tryParse(value);
    if (p == null || p < 1 || p > 65535) return 'Port must be 1-65535';
    return null;
  }
}
