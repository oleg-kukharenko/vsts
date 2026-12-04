// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'drm_state.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

/// @nodoc
mixin _$DrmState {
  int get uptime => throw _privateConstructorUsedError;
  bool get doorsOpen => throw _privateConstructorUsedError;
  String get motionState => throw _privateConstructorUsedError;
  double get speed => throw _privateConstructorUsedError;
  int get incidents => throw _privateConstructorUsedError;

  /// Create a copy of DrmState
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $DrmStateCopyWith<DrmState> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $DrmStateCopyWith<$Res> {
  factory $DrmStateCopyWith(DrmState value, $Res Function(DrmState) then) =
      _$DrmStateCopyWithImpl<$Res, DrmState>;
  @useResult
  $Res call(
      {int uptime,
      bool doorsOpen,
      String motionState,
      double speed,
      int incidents});
}

/// @nodoc
class _$DrmStateCopyWithImpl<$Res, $Val extends DrmState>
    implements $DrmStateCopyWith<$Res> {
  _$DrmStateCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of DrmState
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? uptime = null,
    Object? doorsOpen = null,
    Object? motionState = null,
    Object? speed = null,
    Object? incidents = null,
  }) {
    return _then(_value.copyWith(
      uptime: null == uptime
          ? _value.uptime
          : uptime // ignore: cast_nullable_to_non_nullable
              as int,
      doorsOpen: null == doorsOpen
          ? _value.doorsOpen
          : doorsOpen // ignore: cast_nullable_to_non_nullable
              as bool,
      motionState: null == motionState
          ? _value.motionState
          : motionState // ignore: cast_nullable_to_non_nullable
              as String,
      speed: null == speed
          ? _value.speed
          : speed // ignore: cast_nullable_to_non_nullable
              as double,
      incidents: null == incidents
          ? _value.incidents
          : incidents // ignore: cast_nullable_to_non_nullable
              as int,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$DrmStateImplCopyWith<$Res>
    implements $DrmStateCopyWith<$Res> {
  factory _$$DrmStateImplCopyWith(
          _$DrmStateImpl value, $Res Function(_$DrmStateImpl) then) =
      __$$DrmStateImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {int uptime,
      bool doorsOpen,
      String motionState,
      double speed,
      int incidents});
}

/// @nodoc
class __$$DrmStateImplCopyWithImpl<$Res>
    extends _$DrmStateCopyWithImpl<$Res, _$DrmStateImpl>
    implements _$$DrmStateImplCopyWith<$Res> {
  __$$DrmStateImplCopyWithImpl(
      _$DrmStateImpl _value, $Res Function(_$DrmStateImpl) _then)
      : super(_value, _then);

  /// Create a copy of DrmState
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? uptime = null,
    Object? doorsOpen = null,
    Object? motionState = null,
    Object? speed = null,
    Object? incidents = null,
  }) {
    return _then(_$DrmStateImpl(
      uptime: null == uptime
          ? _value.uptime
          : uptime // ignore: cast_nullable_to_non_nullable
              as int,
      doorsOpen: null == doorsOpen
          ? _value.doorsOpen
          : doorsOpen // ignore: cast_nullable_to_non_nullable
              as bool,
      motionState: null == motionState
          ? _value.motionState
          : motionState // ignore: cast_nullable_to_non_nullable
              as String,
      speed: null == speed
          ? _value.speed
          : speed // ignore: cast_nullable_to_non_nullable
              as double,
      incidents: null == incidents
          ? _value.incidents
          : incidents // ignore: cast_nullable_to_non_nullable
              as int,
    ));
  }
}

/// @nodoc

class _$DrmStateImpl implements _DrmState {
  const _$DrmStateImpl(
      {this.uptime = 0,
      this.doorsOpen = false,
      this.motionState = 'STOPPED',
      this.speed = 0,
      this.incidents = 0});

  @override
  @JsonKey()
  final int uptime;
  @override
  @JsonKey()
  final bool doorsOpen;
  @override
  @JsonKey()
  final String motionState;
  @override
  @JsonKey()
  final double speed;
  @override
  @JsonKey()
  final int incidents;

  @override
  String toString() {
    return 'DrmState(uptime: $uptime, doorsOpen: $doorsOpen, motionState: $motionState, speed: $speed, incidents: $incidents)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$DrmStateImpl &&
            (identical(other.uptime, uptime) || other.uptime == uptime) &&
            (identical(other.doorsOpen, doorsOpen) ||
                other.doorsOpen == doorsOpen) &&
            (identical(other.motionState, motionState) ||
                other.motionState == motionState) &&
            (identical(other.speed, speed) || other.speed == speed) &&
            (identical(other.incidents, incidents) ||
                other.incidents == incidents));
  }

  @override
  int get hashCode => Object.hash(
      runtimeType, uptime, doorsOpen, motionState, speed, incidents);

  /// Create a copy of DrmState
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$DrmStateImplCopyWith<_$DrmStateImpl> get copyWith =>
      __$$DrmStateImplCopyWithImpl<_$DrmStateImpl>(this, _$identity);
}

abstract class _DrmState implements DrmState {
  const factory _DrmState(
      {final int uptime,
      final bool doorsOpen,
      final String motionState,
      final double speed,
      final int incidents}) = _$DrmStateImpl;

  @override
  int get uptime;
  @override
  bool get doorsOpen;
  @override
  String get motionState;
  @override
  double get speed;
  @override
  int get incidents;

  /// Create a copy of DrmState
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$DrmStateImplCopyWith<_$DrmStateImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
