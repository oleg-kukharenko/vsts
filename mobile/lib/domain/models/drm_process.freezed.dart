// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'drm_process.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

DrmProcess _$DrmProcessFromJson(Map<String, dynamic> json) {
  return _DrmProcess.fromJson(json);
}

/// @nodoc
mixin _$DrmProcess {
  int get pid => throw _privateConstructorUsedError;
  String get name => throw _privateConstructorUsedError;
  @JsonKey(name: 'priority_num')
  int get priority => throw _privateConstructorUsedError;
  @JsonKey(name: 'cpu_pct')
  double get cpuPercent => throw _privateConstructorUsedError;
  @JsonKey(name: 'gpu_pct')
  double get gpuPercent => throw _privateConstructorUsedError;
  @JsonKey(name: 'io_mbps')
  double get ioPercent => throw _privateConstructorUsedError;
  @JsonKey(name: 'mem_mb')
  double get ramMb => throw _privateConstructorUsedError;

  /// Serializes this DrmProcess to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of DrmProcess
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $DrmProcessCopyWith<DrmProcess> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $DrmProcessCopyWith<$Res> {
  factory $DrmProcessCopyWith(
          DrmProcess value, $Res Function(DrmProcess) then) =
      _$DrmProcessCopyWithImpl<$Res, DrmProcess>;
  @useResult
  $Res call(
      {int pid,
      String name,
      @JsonKey(name: 'priority_num') int priority,
      @JsonKey(name: 'cpu_pct') double cpuPercent,
      @JsonKey(name: 'gpu_pct') double gpuPercent,
      @JsonKey(name: 'io_mbps') double ioPercent,
      @JsonKey(name: 'mem_mb') double ramMb});
}

/// @nodoc
class _$DrmProcessCopyWithImpl<$Res, $Val extends DrmProcess>
    implements $DrmProcessCopyWith<$Res> {
  _$DrmProcessCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of DrmProcess
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? pid = null,
    Object? name = null,
    Object? priority = null,
    Object? cpuPercent = null,
    Object? gpuPercent = null,
    Object? ioPercent = null,
    Object? ramMb = null,
  }) {
    return _then(_value.copyWith(
      pid: null == pid
          ? _value.pid
          : pid // ignore: cast_nullable_to_non_nullable
              as int,
      name: null == name
          ? _value.name
          : name // ignore: cast_nullable_to_non_nullable
              as String,
      priority: null == priority
          ? _value.priority
          : priority // ignore: cast_nullable_to_non_nullable
              as int,
      cpuPercent: null == cpuPercent
          ? _value.cpuPercent
          : cpuPercent // ignore: cast_nullable_to_non_nullable
              as double,
      gpuPercent: null == gpuPercent
          ? _value.gpuPercent
          : gpuPercent // ignore: cast_nullable_to_non_nullable
              as double,
      ioPercent: null == ioPercent
          ? _value.ioPercent
          : ioPercent // ignore: cast_nullable_to_non_nullable
              as double,
      ramMb: null == ramMb
          ? _value.ramMb
          : ramMb // ignore: cast_nullable_to_non_nullable
              as double,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$DrmProcessImplCopyWith<$Res>
    implements $DrmProcessCopyWith<$Res> {
  factory _$$DrmProcessImplCopyWith(
          _$DrmProcessImpl value, $Res Function(_$DrmProcessImpl) then) =
      __$$DrmProcessImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {int pid,
      String name,
      @JsonKey(name: 'priority_num') int priority,
      @JsonKey(name: 'cpu_pct') double cpuPercent,
      @JsonKey(name: 'gpu_pct') double gpuPercent,
      @JsonKey(name: 'io_mbps') double ioPercent,
      @JsonKey(name: 'mem_mb') double ramMb});
}

/// @nodoc
class __$$DrmProcessImplCopyWithImpl<$Res>
    extends _$DrmProcessCopyWithImpl<$Res, _$DrmProcessImpl>
    implements _$$DrmProcessImplCopyWith<$Res> {
  __$$DrmProcessImplCopyWithImpl(
      _$DrmProcessImpl _value, $Res Function(_$DrmProcessImpl) _then)
      : super(_value, _then);

  /// Create a copy of DrmProcess
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? pid = null,
    Object? name = null,
    Object? priority = null,
    Object? cpuPercent = null,
    Object? gpuPercent = null,
    Object? ioPercent = null,
    Object? ramMb = null,
  }) {
    return _then(_$DrmProcessImpl(
      pid: null == pid
          ? _value.pid
          : pid // ignore: cast_nullable_to_non_nullable
              as int,
      name: null == name
          ? _value.name
          : name // ignore: cast_nullable_to_non_nullable
              as String,
      priority: null == priority
          ? _value.priority
          : priority // ignore: cast_nullable_to_non_nullable
              as int,
      cpuPercent: null == cpuPercent
          ? _value.cpuPercent
          : cpuPercent // ignore: cast_nullable_to_non_nullable
              as double,
      gpuPercent: null == gpuPercent
          ? _value.gpuPercent
          : gpuPercent // ignore: cast_nullable_to_non_nullable
              as double,
      ioPercent: null == ioPercent
          ? _value.ioPercent
          : ioPercent // ignore: cast_nullable_to_non_nullable
              as double,
      ramMb: null == ramMb
          ? _value.ramMb
          : ramMb // ignore: cast_nullable_to_non_nullable
              as double,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$DrmProcessImpl implements _DrmProcess {
  const _$DrmProcessImpl(
      {this.pid = 0,
      this.name = '',
      @JsonKey(name: 'priority_num') this.priority = 0,
      @JsonKey(name: 'cpu_pct') this.cpuPercent = 0,
      @JsonKey(name: 'gpu_pct') this.gpuPercent = 0,
      @JsonKey(name: 'io_mbps') this.ioPercent = 0,
      @JsonKey(name: 'mem_mb') this.ramMb = 0});

  factory _$DrmProcessImpl.fromJson(Map<String, dynamic> json) =>
      _$$DrmProcessImplFromJson(json);

  @override
  @JsonKey()
  final int pid;
  @override
  @JsonKey()
  final String name;
  @override
  @JsonKey(name: 'priority_num')
  final int priority;
  @override
  @JsonKey(name: 'cpu_pct')
  final double cpuPercent;
  @override
  @JsonKey(name: 'gpu_pct')
  final double gpuPercent;
  @override
  @JsonKey(name: 'io_mbps')
  final double ioPercent;
  @override
  @JsonKey(name: 'mem_mb')
  final double ramMb;

  @override
  String toString() {
    return 'DrmProcess(pid: $pid, name: $name, priority: $priority, cpuPercent: $cpuPercent, gpuPercent: $gpuPercent, ioPercent: $ioPercent, ramMb: $ramMb)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$DrmProcessImpl &&
            (identical(other.pid, pid) || other.pid == pid) &&
            (identical(other.name, name) || other.name == name) &&
            (identical(other.priority, priority) ||
                other.priority == priority) &&
            (identical(other.cpuPercent, cpuPercent) ||
                other.cpuPercent == cpuPercent) &&
            (identical(other.gpuPercent, gpuPercent) ||
                other.gpuPercent == gpuPercent) &&
            (identical(other.ioPercent, ioPercent) ||
                other.ioPercent == ioPercent) &&
            (identical(other.ramMb, ramMb) || other.ramMb == ramMb));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(runtimeType, pid, name, priority, cpuPercent,
      gpuPercent, ioPercent, ramMb);

  /// Create a copy of DrmProcess
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$DrmProcessImplCopyWith<_$DrmProcessImpl> get copyWith =>
      __$$DrmProcessImplCopyWithImpl<_$DrmProcessImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$DrmProcessImplToJson(
      this,
    );
  }
}

abstract class _DrmProcess implements DrmProcess {
  const factory _DrmProcess(
      {final int pid,
      final String name,
      @JsonKey(name: 'priority_num') final int priority,
      @JsonKey(name: 'cpu_pct') final double cpuPercent,
      @JsonKey(name: 'gpu_pct') final double gpuPercent,
      @JsonKey(name: 'io_mbps') final double ioPercent,
      @JsonKey(name: 'mem_mb') final double ramMb}) = _$DrmProcessImpl;

  factory _DrmProcess.fromJson(Map<String, dynamic> json) =
      _$DrmProcessImpl.fromJson;

  @override
  int get pid;
  @override
  String get name;
  @override
  @JsonKey(name: 'priority_num')
  int get priority;
  @override
  @JsonKey(name: 'cpu_pct')
  double get cpuPercent;
  @override
  @JsonKey(name: 'gpu_pct')
  double get gpuPercent;
  @override
  @JsonKey(name: 'io_mbps')
  double get ioPercent;
  @override
  @JsonKey(name: 'mem_mb')
  double get ramMb;

  /// Create a copy of DrmProcess
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$DrmProcessImplCopyWith<_$DrmProcessImpl> get copyWith =>
      throw _privateConstructorUsedError;
}

DrmProcesses _$DrmProcessesFromJson(Map<String, dynamic> json) {
  return _DrmProcesses.fromJson(json);
}

/// @nodoc
mixin _$DrmProcesses {
  List<DrmProcess> get processes => throw _privateConstructorUsedError;
  @JsonKey(name: 'system_cpu')
  double get systemCpu => throw _privateConstructorUsedError;
  @JsonKey(name: 'system_gpu')
  double get systemGpu => throw _privateConstructorUsedError;

  /// Serializes this DrmProcesses to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of DrmProcesses
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $DrmProcessesCopyWith<DrmProcesses> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $DrmProcessesCopyWith<$Res> {
  factory $DrmProcessesCopyWith(
          DrmProcesses value, $Res Function(DrmProcesses) then) =
      _$DrmProcessesCopyWithImpl<$Res, DrmProcesses>;
  @useResult
  $Res call(
      {List<DrmProcess> processes,
      @JsonKey(name: 'system_cpu') double systemCpu,
      @JsonKey(name: 'system_gpu') double systemGpu});
}

/// @nodoc
class _$DrmProcessesCopyWithImpl<$Res, $Val extends DrmProcesses>
    implements $DrmProcessesCopyWith<$Res> {
  _$DrmProcessesCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of DrmProcesses
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? processes = null,
    Object? systemCpu = null,
    Object? systemGpu = null,
  }) {
    return _then(_value.copyWith(
      processes: null == processes
          ? _value.processes
          : processes // ignore: cast_nullable_to_non_nullable
              as List<DrmProcess>,
      systemCpu: null == systemCpu
          ? _value.systemCpu
          : systemCpu // ignore: cast_nullable_to_non_nullable
              as double,
      systemGpu: null == systemGpu
          ? _value.systemGpu
          : systemGpu // ignore: cast_nullable_to_non_nullable
              as double,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$DrmProcessesImplCopyWith<$Res>
    implements $DrmProcessesCopyWith<$Res> {
  factory _$$DrmProcessesImplCopyWith(
          _$DrmProcessesImpl value, $Res Function(_$DrmProcessesImpl) then) =
      __$$DrmProcessesImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {List<DrmProcess> processes,
      @JsonKey(name: 'system_cpu') double systemCpu,
      @JsonKey(name: 'system_gpu') double systemGpu});
}

/// @nodoc
class __$$DrmProcessesImplCopyWithImpl<$Res>
    extends _$DrmProcessesCopyWithImpl<$Res, _$DrmProcessesImpl>
    implements _$$DrmProcessesImplCopyWith<$Res> {
  __$$DrmProcessesImplCopyWithImpl(
      _$DrmProcessesImpl _value, $Res Function(_$DrmProcessesImpl) _then)
      : super(_value, _then);

  /// Create a copy of DrmProcesses
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? processes = null,
    Object? systemCpu = null,
    Object? systemGpu = null,
  }) {
    return _then(_$DrmProcessesImpl(
      processes: null == processes
          ? _value._processes
          : processes // ignore: cast_nullable_to_non_nullable
              as List<DrmProcess>,
      systemCpu: null == systemCpu
          ? _value.systemCpu
          : systemCpu // ignore: cast_nullable_to_non_nullable
              as double,
      systemGpu: null == systemGpu
          ? _value.systemGpu
          : systemGpu // ignore: cast_nullable_to_non_nullable
              as double,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$DrmProcessesImpl implements _DrmProcesses {
  const _$DrmProcessesImpl(
      {required final List<DrmProcess> processes,
      @JsonKey(name: 'system_cpu') this.systemCpu = 0,
      @JsonKey(name: 'system_gpu') this.systemGpu = 0})
      : _processes = processes;

  factory _$DrmProcessesImpl.fromJson(Map<String, dynamic> json) =>
      _$$DrmProcessesImplFromJson(json);

  final List<DrmProcess> _processes;
  @override
  List<DrmProcess> get processes {
    if (_processes is EqualUnmodifiableListView) return _processes;
    // ignore: implicit_dynamic_type
    return EqualUnmodifiableListView(_processes);
  }

  @override
  @JsonKey(name: 'system_cpu')
  final double systemCpu;
  @override
  @JsonKey(name: 'system_gpu')
  final double systemGpu;

  @override
  String toString() {
    return 'DrmProcesses(processes: $processes, systemCpu: $systemCpu, systemGpu: $systemGpu)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$DrmProcessesImpl &&
            const DeepCollectionEquality()
                .equals(other._processes, _processes) &&
            (identical(other.systemCpu, systemCpu) ||
                other.systemCpu == systemCpu) &&
            (identical(other.systemGpu, systemGpu) ||
                other.systemGpu == systemGpu));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(runtimeType,
      const DeepCollectionEquality().hash(_processes), systemCpu, systemGpu);

  /// Create a copy of DrmProcesses
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$DrmProcessesImplCopyWith<_$DrmProcessesImpl> get copyWith =>
      __$$DrmProcessesImplCopyWithImpl<_$DrmProcessesImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$DrmProcessesImplToJson(
      this,
    );
  }
}

abstract class _DrmProcesses implements DrmProcesses {
  const factory _DrmProcesses(
          {required final List<DrmProcess> processes,
          @JsonKey(name: 'system_cpu') final double systemCpu,
          @JsonKey(name: 'system_gpu') final double systemGpu}) =
      _$DrmProcessesImpl;

  factory _DrmProcesses.fromJson(Map<String, dynamic> json) =
      _$DrmProcessesImpl.fromJson;

  @override
  List<DrmProcess> get processes;
  @override
  @JsonKey(name: 'system_cpu')
  double get systemCpu;
  @override
  @JsonKey(name: 'system_gpu')
  double get systemGpu;

  /// Create a copy of DrmProcesses
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$DrmProcessesImplCopyWith<_$DrmProcessesImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
