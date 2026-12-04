import 'package:freezed_annotation/freezed_annotation.dart';

part 'drm_process.freezed.dart';
part 'drm_process.g.dart';

@freezed
class DrmProcess with _$DrmProcess {
  const factory DrmProcess({
    @Default(0) int pid,
    @Default('') String name,
    @JsonKey(name: 'priority_num') @Default(0) int priority,
    @JsonKey(name: 'cpu_pct') @Default(0) double cpuPercent,
    @JsonKey(name: 'gpu_pct') @Default(0) double gpuPercent,
    @JsonKey(name: 'io_mbps') @Default(0) double ioPercent,
    @JsonKey(name: 'mem_mb') @Default(0) double ramMb,
  }) = _DrmProcess;

  factory DrmProcess.fromJson(Map<String, dynamic> json) =>
      _$DrmProcessFromJson(json);
}

@freezed
class DrmProcesses with _$DrmProcesses {
  const factory DrmProcesses({
    required List<DrmProcess> processes,
    @JsonKey(name: 'system_cpu') @Default(0) double systemCpu,
    @JsonKey(name: 'system_gpu') @Default(0) double systemGpu,
  }) = _DrmProcesses;

  factory DrmProcesses.fromJson(Map<String, dynamic> json) =>
      _$DrmProcessesFromJson(json);
}
