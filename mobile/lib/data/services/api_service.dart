import 'dart:convert';
import 'package:dio/dio.dart';
import 'package:telemetry_mobile/core/constants/server_defaults.dart';
import 'package:telemetry_mobile/core/constants/api_endpoints.dart';
import 'package:telemetry_mobile/domain/models/app_version.dart';
import 'package:telemetry_mobile/domain/models/export_file.dart';

class ApiService {
  ApiService({required String baseUrl, String? token})
      : _dio = Dio(
          BaseOptions(
            baseUrl: baseUrl,
            connectTimeout: const Duration(seconds: 10),
            receiveTimeout: const Duration(seconds: 30),
            headers: {
              'Content-Type': 'application/json',
              // HTTP Basic Auth with the access code as password, if one is set
              if (ServerDefaults.hasAccessCode)
                'Authorization':
                    'Basic ${base64Encode(utf8.encode('vsts:${ServerDefaults.accessCode}'))}',
            },
          ),
        ) {
    _dio.interceptors.add(_RetryInterceptor(_dio));
  }

  final Dio _dio;

  /// Expose Dio instance for direct use (e.g. event report screen)
  Dio get dio => _dio;

  void updateToken(String token) {
    _dio.options.headers['Authorization'] = 'Bearer $token';
  }

  Future<List<ExportFile>> getExports() async {
    final response = await _dio.get<List<dynamic>>(ApiEndpoints.exports);
    final data = response.data ?? [];
    try {
      return data
          .cast<Map<String, dynamic>>()
          .map(ExportFile.fromJson)
          .toList();
    } on TypeError {
      return [];
    }
  }

  Future<void> deleteExport(String filename) async {
    await _dio.delete<void>(
      ApiEndpoints.deleteExport(filename),
      options: Options(
        headers: {'X-Requested-With': 'XMLHttpRequest'},
      ),
    );
  }

  String getExportUrl(String filename) =>
      '${_dio.options.baseUrl}${ApiEndpoints.exportFile(filename)}';

  Future<void> downloadFile(
    String urlPath,
    String savePath, {
    void Function(int received, int total)? onProgress,
  }) async {
    await _dio.download(
      urlPath,
      savePath,
      onReceiveProgress: onProgress,
    );
  }

  Future<AppVersion> getAppVersion() async {
    final response =
        await _dio.get<Map<String, dynamic>>(ApiEndpoints.appVersion);
    return AppVersion.fromJson(response.data!);
  }

  Future<void> downloadApk(
    String savePath, {
    void Function(int received, int total)? onProgress,
  }) async {
    await downloadFile(ApiEndpoints.appApk, savePath, onProgress: onProgress);
  }

  /// Get system process status from server
  Future<Map<String, dynamic>> getSystemStatus() async {
    final response = await _dio.get<Map<String, dynamic>>(
      ApiEndpoints.systemStatus,
      options: Options(receiveTimeout: const Duration(seconds: 15)),
    );
    return response.data!;
  }

  /// Start system processes via server
  Future<Map<String, dynamic>> startSystem() async {
    final response = await _dio.post<Map<String, dynamic>>(
      ApiEndpoints.systemStart,
      options: Options(
        headers: {'X-Requested-With': 'XMLHttpRequest'},
        receiveTimeout: const Duration(seconds: 30),
      ),
    );
    return response.data!;
  }

  /// Stop system processes via server
  Future<Map<String, dynamic>> stopSystem() async {
    final response = await _dio.post<Map<String, dynamic>>(
      ApiEndpoints.systemStop,
      options: Options(
        headers: {'X-Requested-With': 'XMLHttpRequest'},
        receiveTimeout: const Duration(seconds: 15),
      ),
    );
    return response.data!;
  }

  /// Turn all cameras on or off
  Future<void> cameraBulk(String action) async {
    await _dio.post<Map<String, dynamic>>(
      ApiEndpoints.cameraAll(action),
      options: Options(
        headers: {'X-Requested-With': 'XMLHttpRequest'},
      ),
    );
  }

  /// Toggle camera on/off via SSH to stand
  Future<void> toggleCamera(int cameraId) async {
    await _dio.post<Map<String, dynamic>>(
      ApiEndpoints.cameraToggle(cameraId),
      options: Options(
        headers: {'X-Requested-With': 'XMLHttpRequest'},
      ),
    );
  }

  /// Toggle depth camera (emitter_depth process) on/off
  Future<void> toggleDepth() async {
    await _dio.post<Map<String, dynamic>>(
      ApiEndpoints.depthToggle,
      options: Options(
        headers: {'X-Requested-With': 'XMLHttpRequest'},
      ),
    );
  }


  /// Check if current client is recognized as owner.
  Future<bool> checkOwner() async {
    try {
      final response = await _dio.get<Map<String, dynamic>>('api/auth/check');
      return response.data?['owner'] == true;
    } on DioException {
      return false;
    }
  }

  /// Test connectivity by fetching exports list
  Future<bool> testConnection() async {
    try {
      await _dio.get<dynamic>(ApiEndpoints.exports);
      return true;
    } on DioException {
      return false;
    }
  }
}

class _RetryInterceptor extends Interceptor {
  _RetryInterceptor(this._dio);

  final Dio _dio;
  static const _maxRetries = 3;

  @override
  Future<void> onError(
    DioException err,
    ErrorInterceptorHandler handler,
  ) async {
    final shouldRetry = _isRetryable(err);
    final attempt = (err.requestOptions.extra['_retryAttempt'] as int?) ?? 0;

    if (shouldRetry && attempt < _maxRetries) {
      final delay = Duration(seconds: 1 << attempt); // 1, 2, 4
      await Future<void>.delayed(delay);

      final options = err.requestOptions;
      options.extra['_retryAttempt'] = attempt + 1;

      try {
        final response = await _dio.fetch<dynamic>(options);
        handler.resolve(response);
        return;
      } on DioException catch (e) {
        return handler.reject(e);
      }
    }

    handler.next(err);
  }

  bool _isRetryable(DioException err) {
    if (err.type == DioExceptionType.connectionTimeout ||
        err.type == DioExceptionType.sendTimeout ||
        err.type == DioExceptionType.receiveTimeout ||
        err.type == DioExceptionType.connectionError) {
      return true;
    }
    final statusCode = err.response?.statusCode;
    return statusCode != null && statusCode >= 500;
  }
}
