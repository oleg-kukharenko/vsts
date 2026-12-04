/// Dashboard server and access code, fixed at build time:
///
///   flutter build apk --release \
///     --dart-define=VSTS_HOST=dashboard.example.org \
///     --dart-define=VSTS_ACCESS_CODE=<VSTS_GATE_CODE of the server>
///
/// An empty access code means the server runs without the access gate.
/// A code built into an APK can be extracted from it: treat it as a shared
/// password for a test fleet, not as a per-user credential.
class ServerDefaults {
  ServerDefaults._();

  static const host =
      String.fromEnvironment('VSTS_HOST', defaultValue: 'dashboard.example.org');
  static const accessCode = String.fromEnvironment('VSTS_ACCESS_CODE');

  static bool get hasAccessCode => accessCode.isNotEmpty;
}
