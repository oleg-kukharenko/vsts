// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'health_data.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

HealthData _$HealthDataFromJson(Map<String, dynamic> json) {
  return _HealthData.fromJson(json);
}

/// @nodoc
mixin _$HealthData {
  @JsonKey(name: 'storage_health')
  double get storageHealth => throw _privateConstructorUsedError;
  @JsonKey(name: 'memory_health')
  double get memoryHealth => throw _privateConstructorUsedError;
  @JsonKey(name: 'cpu_health')
  double get cpuHealth => throw _privateConstructorUsedError;
  @JsonKey(name: 'network_health')
  double get networkHealth => throw _privateConstructorUsedError;
  @JsonKey(name: 'temperature_health')
  double get temperatureHealth => throw _privateConstructorUsedError;
  @JsonKey(name: 'gpu_health')
  double get gpuHealth => throw _privateConstructorUsedError;
  @JsonKey(name: 'net_health')
  double get netHealth => throw _privateConstructorUsedError;
  @JsonKey(name: 'overall_health')
  double get overallHealth => throw _privateConstructorUsedError;
  @JsonKey(name: 'cpu_usage_pct')
  double get cpuUsagePct => throw _privateConstructorUsedError;
  @JsonKey(name: 'cpu_cores')
  int get cpuCores => throw _privateConstructorUsedError;
  @JsonKey(name: 'gpu_usage_pct')
  double get gpuUsagePct => throw _privateConstructorUsedError;
  @JsonKey(name: 'ram_total_bytes')
  int get ramTotalBytes => throw _privateConstructorUsedError;
  @JsonKey(name: 'ram_used_bytes')
  int get ramUsedBytes => throw _privateConstructorUsedError;

  /// Serializes this HealthData to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of HealthData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $HealthDataCopyWith<HealthData> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $HealthDataCopyWith<$Res> {
  factory $HealthDataCopyWith(
          HealthData value, $Res Function(HealthData) then) =
      _$HealthDataCopyWithImpl<$Res, HealthData>;
  @useResult
  $Res call(
      {@JsonKey(name: 'storage_health') double storageHealth,
      @JsonKey(name: 'memory_health') double memoryHealth,
      @JsonKey(name: 'cpu_health') double cpuHealth,
      @JsonKey(name: 'network_health') double networkHealth,
      @JsonKey(name: 'temperature_health') double temperatureHealth,
      @JsonKey(name: 'gpu_health') double gpuHealth,
      @JsonKey(name: 'net_health') double netHealth,
      @JsonKey(name: 'overall_health') double overallHealth,
      @JsonKey(name: 'cpu_usage_pct') double cpuUsagePct,
      @JsonKey(name: 'cpu_cores') int cpuCores,
      @JsonKey(name: 'gpu_usage_pct') double gpuUsagePct,
      @JsonKey(name: 'ram_total_bytes') int ramTotalBytes,
      @JsonKey(name: 'ram_used_bytes') int ramUsedBytes});
}

/// @nodoc
class _$HealthDataCopyWithImpl<$Res, $Val extends HealthData>
    implements $HealthDataCopyWith<$Res> {
  _$HealthDataCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of HealthData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? storageHealth = null,
    Object? memoryHealth = null,
    Object? cpuHealth = null,
    Object? networkHealth = null,
    Object? temperatureHealth = null,
    Object? gpuHealth = null,
    Object? netHealth = null,
    Object? overallHealth = null,
    Object? cpuUsagePct = null,
    Object? cpuCores = null,
    Object? gpuUsagePct = null,
    Object? ramTotalBytes = null,
    Object? ramUsedBytes = null,
  }) {
    return _then(_value.copyWith(
      storageHealth: null == storageHealth
          ? _value.storageHealth
          : storageHealth // ignore: cast_nullable_to_non_nullable
              as double,
      memoryHealth: null == memoryHealth
          ? _value.memoryHealth
          : memoryHealth // ignore: cast_nullable_to_non_nullable
              as double,
      cpuHealth: null == cpuHealth
          ? _value.cpuHealth
          : cpuHealth // ignore: cast_nullable_to_non_nullable
              as double,
      networkHealth: null == networkHealth
          ? _value.networkHealth
          : networkHealth // ignore: cast_nullable_to_non_nullable
              as double,
      temperatureHealth: null == temperatureHealth
          ? _value.temperatureHealth
          : temperatureHealth // ignore: cast_nullable_to_non_nullable
              as double,
      gpuHealth: null == gpuHealth
          ? _value.gpuHealth
          : gpuHealth // ignore: cast_nullable_to_non_nullable
              as double,
      netHealth: null == netHealth
          ? _value.netHealth
          : netHealth // ignore: cast_nullable_to_non_nullable
              as double,
      overallHealth: null == overallHealth
          ? _value.overallHealth
          : overallHealth // ignore: cast_nullable_to_non_nullable
              as double,
      cpuUsagePct: null == cpuUsagePct
          ? _value.cpuUsagePct
          : cpuUsagePct // ignore: cast_nullable_to_non_nullable
              as double,
      cpuCores: null == cpuCores
          ? _value.cpuCores
          : cpuCores // ignore: cast_nullable_to_non_nullable
              as int,
      gpuUsagePct: null == gpuUsagePct
          ? _value.gpuUsagePct
          : gpuUsagePct // ignore: cast_nullable_to_non_nullable
              as double,
      ramTotalBytes: null == ramTotalBytes
          ? _value.ramTotalBytes
          : ramTotalBytes // ignore: cast_nullable_to_non_nullable
              as int,
      ramUsedBytes: null == ramUsedBytes
          ? _value.ramUsedBytes
          : ramUsedBytes // ignore: cast_nullable_to_non_nullable
              as int,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$HealthDataImplCopyWith<$Res>
    implements $HealthDataCopyWith<$Res> {
  factory _$$HealthDataImplCopyWith(
          _$HealthDataImpl value, $Res Function(_$HealthDataImpl) then) =
      __$$HealthDataImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'storage_health') double storageHealth,
      @JsonKey(name: 'memory_health') double memoryHealth,
      @JsonKey(name: 'cpu_health') double cpuHealth,
      @JsonKey(name: 'network_health') double networkHealth,
      @JsonKey(name: 'temperature_health') double temperatureHealth,
      @JsonKey(name: 'gpu_health') double gpuHealth,
      @JsonKey(name: 'net_health') double netHealth,
      @JsonKey(name: 'overall_health') double overallHealth,
      @JsonKey(name: 'cpu_usage_pct') double cpuUsagePct,
      @JsonKey(name: 'cpu_cores') int cpuCores,
      @JsonKey(name: 'gpu_usage_pct') double gpuUsagePct,
      @JsonKey(name: 'ram_total_bytes') int ramTotalBytes,
      @JsonKey(name: 'ram_used_bytes') int ramUsedBytes});
}

/// @nodoc
class __$$HealthDataImplCopyWithImpl<$Res>
    extends _$HealthDataCopyWithImpl<$Res, _$HealthDataImpl>
    implements _$$HealthDataImplCopyWith<$Res> {
  __$$HealthDataImplCopyWithImpl(
      _$HealthDataImpl _value, $Res Function(_$HealthDataImpl) _then)
      : super(_value, _then);

  /// Create a copy of HealthData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? storageHealth = null,
    Object? memoryHealth = null,
    Object? cpuHealth = null,
    Object? networkHealth = null,
    Object? temperatureHealth = null,
    Object? gpuHealth = null,
    Object? netHealth = null,
    Object? overallHealth = null,
    Object? cpuUsagePct = null,
    Object? cpuCores = null,
    Object? gpuUsagePct = null,
    Object? ramTotalBytes = null,
    Object? ramUsedBytes = null,
  }) {
    return _then(_$HealthDataImpl(
      storageHealth: null == storageHealth
          ? _value.storageHealth
          : storageHealth // ignore: cast_nullable_to_non_nullable
              as double,
      memoryHealth: null == memoryHealth
          ? _value.memoryHealth
          : memoryHealth // ignore: cast_nullable_to_non_nullable
              as double,
      cpuHealth: null == cpuHealth
          ? _value.cpuHealth
          : cpuHealth // ignore: cast_nullable_to_non_nullable
              as double,
      networkHealth: null == networkHealth
          ? _value.networkHealth
          : networkHealth // ignore: cast_nullable_to_non_nullable
              as double,
      temperatureHealth: null == temperatureHealth
          ? _value.temperatureHealth
          : temperatureHealth // ignore: cast_nullable_to_non_nullable
              as double,
      gpuHealth: null == gpuHealth
          ? _value.gpuHealth
          : gpuHealth // ignore: cast_nullable_to_non_nullable
              as double,
      netHealth: null == netHealth
          ? _value.netHealth
          : netHealth // ignore: cast_nullable_to_non_nullable
              as double,
      overallHealth: null == overallHealth
          ? _value.overallHealth
          : overallHealth // ignore: cast_nullable_to_non_nullable
              as double,
      cpuUsagePct: null == cpuUsagePct
          ? _value.cpuUsagePct
          : cpuUsagePct // ignore: cast_nullable_to_non_nullable
              as double,
      cpuCores: null == cpuCores
          ? _value.cpuCores
          : cpuCores // ignore: cast_nullable_to_non_nullable
              as int,
      gpuUsagePct: null == gpuUsagePct
          ? _value.gpuUsagePct
          : gpuUsagePct // ignore: cast_nullable_to_non_nullable
              as double,
      ramTotalBytes: null == ramTotalBytes
          ? _value.ramTotalBytes
          : ramTotalBytes // ignore: cast_nullable_to_non_nullable
              as int,
      ramUsedBytes: null == ramUsedBytes
          ? _value.ramUsedBytes
          : ramUsedBytes // ignore: cast_nullable_to_non_nullable
              as int,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$HealthDataImpl implements _HealthData {
  const _$HealthDataImpl(
      {@JsonKey(name: 'storage_health') this.storageHealth = 0,
      @JsonKey(name: 'memory_health') this.memoryHealth = 0,
      @JsonKey(name: 'cpu_health') this.cpuHealth = 0,
      @JsonKey(name: 'network_health') this.networkHealth = 0,
      @JsonKey(name: 'temperature_health') this.temperatureHealth = 0,
      @JsonKey(name: 'gpu_health') this.gpuHealth = 0,
      @JsonKey(name: 'net_health') this.netHealth = 0,
      @JsonKey(name: 'overall_health') this.overallHealth = 0,
      @JsonKey(name: 'cpu_usage_pct') this.cpuUsagePct = 0,
      @JsonKey(name: 'cpu_cores') this.cpuCores = 8,
      @JsonKey(name: 'gpu_usage_pct') this.gpuUsagePct = 0,
      @JsonKey(name: 'ram_total_bytes') this.ramTotalBytes = 0,
      @JsonKey(name: 'ram_used_bytes') this.ramUsedBytes = 0});

  factory _$HealthDataImpl.fromJson(Map<String, dynamic> json) =>
      _$$HealthDataImplFromJson(json);

  @override
  @JsonKey(name: 'storage_health')
  final double storageHealth;
  @override
  @JsonKey(name: 'memory_health')
  final double memoryHealth;
  @override
  @JsonKey(name: 'cpu_health')
  final double cpuHealth;
  @override
  @JsonKey(name: 'network_health')
  final double networkHealth;
  @override
  @JsonKey(name: 'temperature_health')
  final double temperatureHealth;
  @override
  @JsonKey(name: 'gpu_health')
  final double gpuHealth;
  @override
  @JsonKey(name: 'net_health')
  final double netHealth;
  @override
  @JsonKey(name: 'overall_health')
  final double overallHealth;
  @override
  @JsonKey(name: 'cpu_usage_pct')
  final double cpuUsagePct;
  @override
  @JsonKey(name: 'cpu_cores')
  final int cpuCores;
  @override
  @JsonKey(name: 'gpu_usage_pct')
  final double gpuUsagePct;
  @override
  @JsonKey(name: 'ram_total_bytes')
  final int ramTotalBytes;
  @override
  @JsonKey(name: 'ram_used_bytes')
  final int ramUsedBytes;

  @override
  String toString() {
    return 'HealthData(storageHealth: $storageHealth, memoryHealth: $memoryHealth, cpuHealth: $cpuHealth, networkHealth: $networkHealth, temperatureHealth: $temperatureHealth, gpuHealth: $gpuHealth, netHealth: $netHealth, overallHealth: $overallHealth, cpuUsagePct: $cpuUsagePct, cpuCores: $cpuCores, gpuUsagePct: $gpuUsagePct, ramTotalBytes: $ramTotalBytes, ramUsedBytes: $ramUsedBytes)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$HealthDataImpl &&
            (identical(other.storageHealth, storageHealth) ||
                other.storageHealth == storageHealth) &&
            (identical(other.memoryHealth, memoryHealth) ||
                other.memoryHealth == memoryHealth) &&
            (identical(other.cpuHealth, cpuHealth) ||
                other.cpuHealth == cpuHealth) &&
            (identical(other.networkHealth, networkHealth) ||
                other.networkHealth == networkHealth) &&
            (identical(other.temperatureHealth, temperatureHealth) ||
                other.temperatureHealth == temperatureHealth) &&
            (identical(other.gpuHealth, gpuHealth) ||
                other.gpuHealth == gpuHealth) &&
            (identical(other.netHealth, netHealth) ||
                other.netHealth == netHealth) &&
            (identical(other.overallHealth, overallHealth) ||
                other.overallHealth == overallHealth) &&
            (identical(other.cpuUsagePct, cpuUsagePct) ||
                other.cpuUsagePct == cpuUsagePct) &&
            (identical(other.cpuCores, cpuCores) ||
                other.cpuCores == cpuCores) &&
            (identical(other.gpuUsagePct, gpuUsagePct) ||
                other.gpuUsagePct == gpuUsagePct) &&
            (identical(other.ramTotalBytes, ramTotalBytes) ||
                other.ramTotalBytes == ramTotalBytes) &&
            (identical(other.ramUsedBytes, ramUsedBytes) ||
                other.ramUsedBytes == ramUsedBytes));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(
      runtimeType,
      storageHealth,
      memoryHealth,
      cpuHealth,
      networkHealth,
      temperatureHealth,
      gpuHealth,
      netHealth,
      overallHealth,
      cpuUsagePct,
      cpuCores,
      gpuUsagePct,
      ramTotalBytes,
      ramUsedBytes);

  /// Create a copy of HealthData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$HealthDataImplCopyWith<_$HealthDataImpl> get copyWith =>
      __$$HealthDataImplCopyWithImpl<_$HealthDataImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$HealthDataImplToJson(
      this,
    );
  }
}

abstract class _HealthData implements HealthData {
  const factory _HealthData(
          {@JsonKey(name: 'storage_health') final double storageHealth,
          @JsonKey(name: 'memory_health') final double memoryHealth,
          @JsonKey(name: 'cpu_health') final double cpuHealth,
          @JsonKey(name: 'network_health') final double networkHealth,
          @JsonKey(name: 'temperature_health') final double temperatureHealth,
          @JsonKey(name: 'gpu_health') final double gpuHealth,
          @JsonKey(name: 'net_health') final double netHealth,
          @JsonKey(name: 'overall_health') final double overallHealth,
          @JsonKey(name: 'cpu_usage_pct') final double cpuUsagePct,
          @JsonKey(name: 'cpu_cores') final int cpuCores,
          @JsonKey(name: 'gpu_usage_pct') final double gpuUsagePct,
          @JsonKey(name: 'ram_total_bytes') final int ramTotalBytes,
          @JsonKey(name: 'ram_used_bytes') final int ramUsedBytes}) =
      _$HealthDataImpl;

  factory _HealthData.fromJson(Map<String, dynamic> json) =
      _$HealthDataImpl.fromJson;

  @override
  @JsonKey(name: 'storage_health')
  double get storageHealth;
  @override
  @JsonKey(name: 'memory_health')
  double get memoryHealth;
  @override
  @JsonKey(name: 'cpu_health')
  double get cpuHealth;
  @override
  @JsonKey(name: 'network_health')
  double get networkHealth;
  @override
  @JsonKey(name: 'temperature_health')
  double get temperatureHealth;
  @override
  @JsonKey(name: 'gpu_health')
  double get gpuHealth;
  @override
  @JsonKey(name: 'net_health')
  double get netHealth;
  @override
  @JsonKey(name: 'overall_health')
  double get overallHealth;
  @override
  @JsonKey(name: 'cpu_usage_pct')
  double get cpuUsagePct;
  @override
  @JsonKey(name: 'cpu_cores')
  int get cpuCores;
  @override
  @JsonKey(name: 'gpu_usage_pct')
  double get gpuUsagePct;
  @override
  @JsonKey(name: 'ram_total_bytes')
  int get ramTotalBytes;
  @override
  @JsonKey(name: 'ram_used_bytes')
  int get ramUsedBytes;

  /// Create a copy of HealthData
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$HealthDataImplCopyWith<_$HealthDataImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
