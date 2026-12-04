import 'package:freezed_annotation/freezed_annotation.dart';

part 'telemetry_status.freezed.dart';
part 'telemetry_status.g.dart';

@freezed
class TelemetryStatus with _$TelemetryStatus {
  const factory TelemetryStatus({
    @Default(0) int uptime,
    @JsonKey(name: 'active_cameras') @Default(0) int activeCameras,
    @JsonKey(name: 'system_health') @Default(0) int systemHealth,
    @JsonKey(name: 'free_space_mb') @Default(0) int freeSpaceMb,
    @JsonKey(name: 'total_errors') @Default(0) int totalErrors,
    @JsonKey(name: 'maintenance_mode') @Default(0) int maintenanceMode,
    @JsonKey(name: 'camera_active_mask') @Default(0) int cameraActiveMask,
    @JsonKey(name: 'depth_active') @Default(false) bool depthActive,
  }) = _TelemetryStatus;

  const TelemetryStatus._();

  factory TelemetryStatus.fromJson(Map<String, dynamic> json) =>
      _$TelemetryStatusFromJson(json);

  String get overallStatus => systemHealth == 0 ? 'OK' : 'WARN';

  int get cameraCount => activeCameras;
}
