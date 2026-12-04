import 'package:telemetry_mobile/domain/models/app_version.dart';
import 'package:telemetry_mobile/domain/models/export_file.dart';

abstract interface class ApiRepository {
  Future<List<ExportFile>> getExports();
  Future<void> deleteExport(String filename);
  String getExportUrl(String filename);
  String getStreamUrl(String filename);
  Future<void> downloadExport(
    String filename,
    String savePath, {
    void Function(int received, int total)? onProgress,
  });
  Future<AppVersion> getAppVersion();
  Future<void> downloadApk(
    String savePath, {
    void Function(int received, int total)? onProgress,
  });
}
