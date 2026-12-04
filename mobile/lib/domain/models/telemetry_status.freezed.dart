// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'telemetry_status.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

TelemetryStatus _$TelemetryStatusFromJson(Map<String, dynamic> json) {
  return _TelemetryStatus.fromJson(json);
}

/// @nodoc
mixin _$TelemetryStatus {
  int get uptime => throw _privateConstructorUsedError;
  @JsonKey(name: 'active_cameras')
  int get activeCameras => throw _privateConstructorUsedError;
  @JsonKey(name: 'system_health')
  int get systemHealth => throw _privateConstructorUsedError;
  @JsonKey(name: 'free_space_mb')
  int get freeSpaceMb => throw _privateConstructorUsedError;
  @JsonKey(name: 'total_errors')
  int get totalErrors => throw _privateConstructorUsedError;
  @JsonKey(name: 'maintenance_mode')
  int get maintenanceMode => throw _privateConstructorUsedError;
  @JsonKey(name: 'camera_active_mask')
  int get cameraActiveMask => throw _privateConstructorUsedError;
  @JsonKey(name: 'depth_active')
  bool get depthActive => throw _privateConstructorUsedError;

  /// Serializes this TelemetryStatus to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of TelemetryStatus
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $TelemetryStatusCopyWith<TelemetryStatus> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $TelemetryStatusCopyWith<$Res> {
  factory $TelemetryStatusCopyWith(
          TelemetryStatus value, $Res Function(TelemetryStatus) then) =
      _$TelemetryStatusCopyWithImpl<$Res, TelemetryStatus>;
  @useResult
  $Res call(
      {int uptime,
      @JsonKey(name: 'active_cameras') int activeCameras,
      @JsonKey(name: 'system_health') int systemHealth,
      @JsonKey(name: 'free_space_mb') int freeSpaceMb,
      @JsonKey(name: 'total_errors') int totalErrors,
      @JsonKey(name: 'maintenance_mode') int maintenanceMode,
      @JsonKey(name: 'camera_active_mask') int cameraActiveMask,
      @JsonKey(name: 'depth_active') bool depthActive});
}

/// @nodoc
class _$TelemetryStatusCopyWithImpl<$Res, $Val extends TelemetryStatus>
    implements $TelemetryStatusCopyWith<$Res> {
  _$TelemetryStatusCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of TelemetryStatus
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? uptime = null,
    Object? activeCameras = null,
    Object? systemHealth = null,
    Object? freeSpaceMb = null,
    Object? totalErrors = null,
    Object? maintenanceMode = null,
    Object? cameraActiveMask = null,
    Object? depthActive = null,
  }) {
    return _then(_value.copyWith(
      uptime: null == uptime
          ? _value.uptime
          : uptime // ignore: cast_nullable_to_non_nullable
              as int,
      activeCameras: null == activeCameras
          ? _value.activeCameras
          : activeCameras // ignore: cast_nullable_to_non_nullable
              as int,
      systemHealth: null == systemHealth
          ? _value.systemHealth
          : systemHealth // ignore: cast_nullable_to_non_nullable
              as int,
      freeSpaceMb: null == freeSpaceMb
          ? _value.freeSpaceMb
          : freeSpaceMb // ignore: cast_nullable_to_non_nullable
              as int,
      totalErrors: null == totalErrors
          ? _value.totalErrors
          : totalErrors // ignore: cast_nullable_to_non_nullable
              as int,
      maintenanceMode: null == maintenanceMode
          ? _value.maintenanceMode
          : maintenanceMode // ignore: cast_nullable_to_non_nullable
              as int,
      cameraActiveMask: null == cameraActiveMask
          ? _value.cameraActiveMask
          : cameraActiveMask // ignore: cast_nullable_to_non_nullable
              as int,
      depthActive: null == depthActive
          ? _value.depthActive
          : depthActive // ignore: cast_nullable_to_non_nullable
              as bool,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$TelemetryStatusImplCopyWith<$Res>
    implements $TelemetryStatusCopyWith<$Res> {
  factory _$$TelemetryStatusImplCopyWith(_$TelemetryStatusImpl value,
          $Res Function(_$TelemetryStatusImpl) then) =
      __$$TelemetryStatusImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {int uptime,
      @JsonKey(name: 'active_cameras') int activeCameras,
      @JsonKey(name: 'system_health') int systemHealth,
      @JsonKey(name: 'free_space_mb') int freeSpaceMb,
      @JsonKey(name: 'total_errors') int totalErrors,
      @JsonKey(name: 'maintenance_mode') int maintenanceMode,
      @JsonKey(name: 'camera_active_mask') int cameraActiveMask,
      @JsonKey(name: 'depth_active') bool depthActive});
}

/// @nodoc
class __$$TelemetryStatusImplCopyWithImpl<$Res>
    extends _$TelemetryStatusCopyWithImpl<$Res, _$TelemetryStatusImpl>
    implements _$$TelemetryStatusImplCopyWith<$Res> {
  __$$TelemetryStatusImplCopyWithImpl(
      _$TelemetryStatusImpl _value, $Res Function(_$TelemetryStatusImpl) _then)
      : super(_value, _then);

  /// Create a copy of TelemetryStatus
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? uptime = null,
    Object? activeCameras = null,
    Object? systemHealth = null,
    Object? freeSpaceMb = null,
    Object? totalErrors = null,
    Object? maintenanceMode = null,
    Object? cameraActiveMask = null,
    Object? depthActive = null,
  }) {
    return _then(_$TelemetryStatusImpl(
      uptime: null == uptime
          ? _value.uptime
          : uptime // ignore: cast_nullable_to_non_nullable
              as int,
      activeCameras: null == activeCameras
          ? _value.activeCameras
          : activeCameras // ignore: cast_nullable_to_non_nullable
              as int,
      systemHealth: null == systemHealth
          ? _value.systemHealth
          : systemHealth // ignore: cast_nullable_to_non_nullable
              as int,
      freeSpaceMb: null == freeSpaceMb
          ? _value.freeSpaceMb
          : freeSpaceMb // ignore: cast_nullable_to_non_nullable
              as int,
      totalErrors: null == totalErrors
          ? _value.totalErrors
          : totalErrors // ignore: cast_nullable_to_non_nullable
              as int,
      maintenanceMode: null == maintenanceMode
          ? _value.maintenanceMode
          : maintenanceMode // ignore: cast_nullable_to_non_nullable
              as int,
      cameraActiveMask: null == cameraActiveMask
          ? _value.cameraActiveMask
          : cameraActiveMask // ignore: cast_nullable_to_non_nullable
              as int,
      depthActive: null == depthActive
          ? _value.depthActive
          : depthActive // ignore: cast_nullable_to_non_nullable
              as bool,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$TelemetryStatusImpl extends _TelemetryStatus {
  const _$TelemetryStatusImpl(
      {this.uptime = 0,
      @JsonKey(name: 'active_cameras') this.activeCameras = 0,
      @JsonKey(name: 'system_health') this.systemHealth = 0,
      @JsonKey(name: 'free_space_mb') this.freeSpaceMb = 0,
      @JsonKey(name: 'total_errors') this.totalErrors = 0,
      @JsonKey(name: 'maintenance_mode') this.maintenanceMode = 0,
      @JsonKey(name: 'camera_active_mask') this.cameraActiveMask = 0,
      @JsonKey(name: 'depth_active') this.depthActive = false})
      : super._();

  factory _$TelemetryStatusImpl.fromJson(Map<String, dynamic> json) =>
      _$$TelemetryStatusImplFromJson(json);

  @override
  @JsonKey()
  final int uptime;
  @override
  @JsonKey(name: 'active_cameras')
  final int activeCameras;
  @override
  @JsonKey(name: 'system_health')
  final int systemHealth;
  @override
  @JsonKey(name: 'free_space_mb')
  final int freeSpaceMb;
  @override
  @JsonKey(name: 'total_errors')
  final int totalErrors;
  @override
  @JsonKey(name: 'maintenance_mode')
  final int maintenanceMode;
  @override
  @JsonKey(name: 'camera_active_mask')
  final int cameraActiveMask;
  @override
  @JsonKey(name: 'depth_active')
  final bool depthActive;

  @override
  String toString() {
    return 'TelemetryStatus(uptime: $uptime, activeCameras: $activeCameras, systemHealth: $systemHealth, freeSpaceMb: $freeSpaceMb, totalErrors: $totalErrors, maintenanceMode: $maintenanceMode, cameraActiveMask: $cameraActiveMask, depthActive: $depthActive)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$TelemetryStatusImpl &&
            (identical(other.uptime, uptime) || other.uptime == uptime) &&
            (identical(other.activeCameras, activeCameras) ||
                other.activeCameras == activeCameras) &&
            (identical(other.systemHealth, systemHealth) ||
                other.systemHealth == systemHealth) &&
            (identical(other.freeSpaceMb, freeSpaceMb) ||
                other.freeSpaceMb == freeSpaceMb) &&
            (identical(other.totalErrors, totalErrors) ||
                other.totalErrors == totalErrors) &&
            (identical(other.maintenanceMode, maintenanceMode) ||
                other.maintenanceMode == maintenanceMode) &&
            (identical(other.cameraActiveMask, cameraActiveMask) ||
                other.cameraActiveMask == cameraActiveMask) &&
            (identical(other.depthActive, depthActive) ||
                other.depthActive == depthActive));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(
      runtimeType,
      uptime,
      activeCameras,
      systemHealth,
      freeSpaceMb,
      totalErrors,
      maintenanceMode,
      cameraActiveMask,
      depthActive);

  /// Create a copy of TelemetryStatus
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$TelemetryStatusImplCopyWith<_$TelemetryStatusImpl> get copyWith =>
      __$$TelemetryStatusImplCopyWithImpl<_$TelemetryStatusImpl>(
          this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$TelemetryStatusImplToJson(
      this,
    );
  }
}

abstract class _TelemetryStatus extends TelemetryStatus {
  const factory _TelemetryStatus(
          {final int uptime,
          @JsonKey(name: 'active_cameras') final int activeCameras,
          @JsonKey(name: 'system_health') final int systemHealth,
          @JsonKey(name: 'free_space_mb') final int freeSpaceMb,
          @JsonKey(name: 'total_errors') final int totalErrors,
          @JsonKey(name: 'maintenance_mode') final int maintenanceMode,
          @JsonKey(name: 'camera_active_mask') final int cameraActiveMask,
          @JsonKey(name: 'depth_active') final bool depthActive}) =
      _$TelemetryStatusImpl;
  const _TelemetryStatus._() : super._();

  factory _TelemetryStatus.fromJson(Map<String, dynamic> json) =
      _$TelemetryStatusImpl.fromJson;

  @override
  int get uptime;
  @override
  @JsonKey(name: 'active_cameras')
  int get activeCameras;
  @override
  @JsonKey(name: 'system_health')
  int get systemHealth;
  @override
  @JsonKey(name: 'free_space_mb')
  int get freeSpaceMb;
  @override
  @JsonKey(name: 'total_errors')
  int get totalErrors;
  @override
  @JsonKey(name: 'maintenance_mode')
  int get maintenanceMode;
  @override
  @JsonKey(name: 'camera_active_mask')
  int get cameraActiveMask;
  @override
  @JsonKey(name: 'depth_active')
  bool get depthActive;

  /// Create a copy of TelemetryStatus
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$TelemetryStatusImplCopyWith<_$TelemetryStatusImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
