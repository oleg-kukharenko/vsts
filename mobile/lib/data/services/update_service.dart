import 'dart:io';

import 'package:open_filex/open_filex.dart';
import 'package:package_info_plus/package_info_plus.dart';
import 'package:path_provider/path_provider.dart';
import 'package:telemetry_mobile/data/services/api_service.dart';
import 'package:telemetry_mobile/domain/models/app_version.dart';

class UpdateService {
  UpdateService({required this.apiService});

  final ApiService apiService;

  static Future<String> get _apkPath async {
    final cacheDir = await getTemporaryDirectory();
    return '${cacheDir.path}/telemetry.apk';
  }

  Future<AppVersion?> checkForUpdate() async {
    try {
      final packageInfo = await PackageInfo.fromPlatform();
      final currentBuild = int.parse(packageInfo.buildNumber);
      final serverVersion = await apiService.getAppVersion();

      if (serverVersion.build > currentBuild) {
        return serverVersion;
      }
      return null;
    } on Exception {
      return null;
    }
  }

  Future<void> download({
    void Function(double progress)? onProgress,
  }) async {
    final savePath = await _apkPath;

    await apiService.downloadApk(
      savePath,
      onProgress: (received, total) {
        if (total > 0) {
          onProgress?.call(received / total);
        }
      },
    );
  }

  /// Opens the downloaded APK with the system installer.
  /// Returns true if the installer was launched successfully.
  static Future<bool> openInstaller() async {
    final path = await _apkPath;
    final file = File(path);
    if (!file.existsSync()) return false;

    final result = await OpenFilex.open(
      path,
      type: 'application/vnd.android.package-archive',
    );
    return result.type == ResultType.done;
  }
}
