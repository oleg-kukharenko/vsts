// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'drm_scenario.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

DrmScenario _$DrmScenarioFromJson(Map<String, dynamic> json) {
  return _DrmScenario.fromJson(json);
}

/// @nodoc
mixin _$DrmScenario {
  @JsonKey(name: 'running')
  bool get active => throw _privateConstructorUsedError;
  @JsonKey(name: 'scenario_id')
  int get scenarioId => throw _privateConstructorUsedError;
  @JsonKey(name: 'name')
  String get scenarioName => throw _privateConstructorUsedError;
  @JsonKey(name: 'elapsed_sec')
  int get elapsedS => throw _privateConstructorUsedError;
  @JsonKey(name: 'total_sec')
  int get totalSec => throw _privateConstructorUsedError;
  @JsonKey(name: 'accident_triggered')
  bool get accidentTriggered => throw _privateConstructorUsedError;

  /// Serializes this DrmScenario to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of DrmScenario
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $DrmScenarioCopyWith<DrmScenario> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $DrmScenarioCopyWith<$Res> {
  factory $DrmScenarioCopyWith(
          DrmScenario value, $Res Function(DrmScenario) then) =
      _$DrmScenarioCopyWithImpl<$Res, DrmScenario>;
  @useResult
  $Res call(
      {@JsonKey(name: 'running') bool active,
      @JsonKey(name: 'scenario_id') int scenarioId,
      @JsonKey(name: 'name') String scenarioName,
      @JsonKey(name: 'elapsed_sec') int elapsedS,
      @JsonKey(name: 'total_sec') int totalSec,
      @JsonKey(name: 'accident_triggered') bool accidentTriggered});
}

/// @nodoc
class _$DrmScenarioCopyWithImpl<$Res, $Val extends DrmScenario>
    implements $DrmScenarioCopyWith<$Res> {
  _$DrmScenarioCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of DrmScenario
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? active = null,
    Object? scenarioId = null,
    Object? scenarioName = null,
    Object? elapsedS = null,
    Object? totalSec = null,
    Object? accidentTriggered = null,
  }) {
    return _then(_value.copyWith(
      active: null == active
          ? _value.active
          : active // ignore: cast_nullable_to_non_nullable
              as bool,
      scenarioId: null == scenarioId
          ? _value.scenarioId
          : scenarioId // ignore: cast_nullable_to_non_nullable
              as int,
      scenarioName: null == scenarioName
          ? _value.scenarioName
          : scenarioName // ignore: cast_nullable_to_non_nullable
              as String,
      elapsedS: null == elapsedS
          ? _value.elapsedS
          : elapsedS // ignore: cast_nullable_to_non_nullable
              as int,
      totalSec: null == totalSec
          ? _value.totalSec
          : totalSec // ignore: cast_nullable_to_non_nullable
              as int,
      accidentTriggered: null == accidentTriggered
          ? _value.accidentTriggered
          : accidentTriggered // ignore: cast_nullable_to_non_nullable
              as bool,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$DrmScenarioImplCopyWith<$Res>
    implements $DrmScenarioCopyWith<$Res> {
  factory _$$DrmScenarioImplCopyWith(
          _$DrmScenarioImpl value, $Res Function(_$DrmScenarioImpl) then) =
      __$$DrmScenarioImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'running') bool active,
      @JsonKey(name: 'scenario_id') int scenarioId,
      @JsonKey(name: 'name') String scenarioName,
      @JsonKey(name: 'elapsed_sec') int elapsedS,
      @JsonKey(name: 'total_sec') int totalSec,
      @JsonKey(name: 'accident_triggered') bool accidentTriggered});
}

/// @nodoc
class __$$DrmScenarioImplCopyWithImpl<$Res>
    extends _$DrmScenarioCopyWithImpl<$Res, _$DrmScenarioImpl>
    implements _$$DrmScenarioImplCopyWith<$Res> {
  __$$DrmScenarioImplCopyWithImpl(
      _$DrmScenarioImpl _value, $Res Function(_$DrmScenarioImpl) _then)
      : super(_value, _then);

  /// Create a copy of DrmScenario
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? active = null,
    Object? scenarioId = null,
    Object? scenarioName = null,
    Object? elapsedS = null,
    Object? totalSec = null,
    Object? accidentTriggered = null,
  }) {
    return _then(_$DrmScenarioImpl(
      active: null == active
          ? _value.active
          : active // ignore: cast_nullable_to_non_nullable
              as bool,
      scenarioId: null == scenarioId
          ? _value.scenarioId
          : scenarioId // ignore: cast_nullable_to_non_nullable
              as int,
      scenarioName: null == scenarioName
          ? _value.scenarioName
          : scenarioName // ignore: cast_nullable_to_non_nullable
              as String,
      elapsedS: null == elapsedS
          ? _value.elapsedS
          : elapsedS // ignore: cast_nullable_to_non_nullable
              as int,
      totalSec: null == totalSec
          ? _value.totalSec
          : totalSec // ignore: cast_nullable_to_non_nullable
              as int,
      accidentTriggered: null == accidentTriggered
          ? _value.accidentTriggered
          : accidentTriggered // ignore: cast_nullable_to_non_nullable
              as bool,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$DrmScenarioImpl implements _DrmScenario {
  const _$DrmScenarioImpl(
      {@JsonKey(name: 'running') this.active = false,
      @JsonKey(name: 'scenario_id') this.scenarioId = 0,
      @JsonKey(name: 'name') this.scenarioName = '',
      @JsonKey(name: 'elapsed_sec') this.elapsedS = 0,
      @JsonKey(name: 'total_sec') this.totalSec = 0,
      @JsonKey(name: 'accident_triggered') this.accidentTriggered = false});

  factory _$DrmScenarioImpl.fromJson(Map<String, dynamic> json) =>
      _$$DrmScenarioImplFromJson(json);

  @override
  @JsonKey(name: 'running')
  final bool active;
  @override
  @JsonKey(name: 'scenario_id')
  final int scenarioId;
  @override
  @JsonKey(name: 'name')
  final String scenarioName;
  @override
  @JsonKey(name: 'elapsed_sec')
  final int elapsedS;
  @override
  @JsonKey(name: 'total_sec')
  final int totalSec;
  @override
  @JsonKey(name: 'accident_triggered')
  final bool accidentTriggered;

  @override
  String toString() {
    return 'DrmScenario(active: $active, scenarioId: $scenarioId, scenarioName: $scenarioName, elapsedS: $elapsedS, totalSec: $totalSec, accidentTriggered: $accidentTriggered)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$DrmScenarioImpl &&
            (identical(other.active, active) || other.active == active) &&
            (identical(other.scenarioId, scenarioId) ||
                other.scenarioId == scenarioId) &&
            (identical(other.scenarioName, scenarioName) ||
                other.scenarioName == scenarioName) &&
            (identical(other.elapsedS, elapsedS) ||
                other.elapsedS == elapsedS) &&
            (identical(other.totalSec, totalSec) ||
                other.totalSec == totalSec) &&
            (identical(other.accidentTriggered, accidentTriggered) ||
                other.accidentTriggered == accidentTriggered));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(runtimeType, active, scenarioId, scenarioName,
      elapsedS, totalSec, accidentTriggered);

  /// Create a copy of DrmScenario
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$DrmScenarioImplCopyWith<_$DrmScenarioImpl> get copyWith =>
      __$$DrmScenarioImplCopyWithImpl<_$DrmScenarioImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$DrmScenarioImplToJson(
      this,
    );
  }
}

abstract class _DrmScenario implements DrmScenario {
  const factory _DrmScenario(
          {@JsonKey(name: 'running') final bool active,
          @JsonKey(name: 'scenario_id') final int scenarioId,
          @JsonKey(name: 'name') final String scenarioName,
          @JsonKey(name: 'elapsed_sec') final int elapsedS,
          @JsonKey(name: 'total_sec') final int totalSec,
          @JsonKey(name: 'accident_triggered') final bool accidentTriggered}) =
      _$DrmScenarioImpl;

  factory _DrmScenario.fromJson(Map<String, dynamic> json) =
      _$DrmScenarioImpl.fromJson;

  @override
  @JsonKey(name: 'running')
  bool get active;
  @override
  @JsonKey(name: 'scenario_id')
  int get scenarioId;
  @override
  @JsonKey(name: 'name')
  String get scenarioName;
  @override
  @JsonKey(name: 'elapsed_sec')
  int get elapsedS;
  @override
  @JsonKey(name: 'total_sec')
  int get totalSec;
  @override
  @JsonKey(name: 'accident_triggered')
  bool get accidentTriggered;

  /// Create a copy of DrmScenario
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$DrmScenarioImplCopyWith<_$DrmScenarioImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
