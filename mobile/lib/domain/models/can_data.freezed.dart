// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'can_data.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

CanData _$CanDataFromJson(Map<String, dynamic> json) {
  return _CanData.fromJson(json);
}

/// @nodoc
mixin _$CanData {
  @JsonKey(name: 'speed_kmh')
  double get speedKmh => throw _privateConstructorUsedError;
  double get rpm => throw _privateConstructorUsedError;
  @JsonKey(name: 'throttle_pct')
  double get throttlePct => throw _privateConstructorUsedError;
  @JsonKey(name: 'brake_pct')
  double get brakePct => throw _privateConstructorUsedError;
  @JsonKey(name: 'fuel_pct')
  double get fuelPct => throw _privateConstructorUsedError;
  @JsonKey(name: 'coolant_temp')
  double get coolantTemp => throw _privateConstructorUsedError;
  @JsonKey(name: 'oil_temp')
  double get oilTemp => throw _privateConstructorUsedError;
  @JsonKey(name: 'steering_angle')
  double get steeringAngle => throw _privateConstructorUsedError;
  @JsonKey(name: 'turn_signals')
  int get turnSignals => throw _privateConstructorUsedError;
  @JsonKey(name: 'door_status')
  int get doorStatus => throw _privateConstructorUsedError;
  @JsonKey(name: 'valid_mask')
  int get validMask => throw _privateConstructorUsedError;
  double get timestamp => throw _privateConstructorUsedError;

  /// Serializes this CanData to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of CanData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $CanDataCopyWith<CanData> get copyWith => throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $CanDataCopyWith<$Res> {
  factory $CanDataCopyWith(CanData value, $Res Function(CanData) then) =
      _$CanDataCopyWithImpl<$Res, CanData>;
  @useResult
  $Res call(
      {@JsonKey(name: 'speed_kmh') double speedKmh,
      double rpm,
      @JsonKey(name: 'throttle_pct') double throttlePct,
      @JsonKey(name: 'brake_pct') double brakePct,
      @JsonKey(name: 'fuel_pct') double fuelPct,
      @JsonKey(name: 'coolant_temp') double coolantTemp,
      @JsonKey(name: 'oil_temp') double oilTemp,
      @JsonKey(name: 'steering_angle') double steeringAngle,
      @JsonKey(name: 'turn_signals') int turnSignals,
      @JsonKey(name: 'door_status') int doorStatus,
      @JsonKey(name: 'valid_mask') int validMask,
      double timestamp});
}

/// @nodoc
class _$CanDataCopyWithImpl<$Res, $Val extends CanData>
    implements $CanDataCopyWith<$Res> {
  _$CanDataCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of CanData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? speedKmh = null,
    Object? rpm = null,
    Object? throttlePct = null,
    Object? brakePct = null,
    Object? fuelPct = null,
    Object? coolantTemp = null,
    Object? oilTemp = null,
    Object? steeringAngle = null,
    Object? turnSignals = null,
    Object? doorStatus = null,
    Object? validMask = null,
    Object? timestamp = null,
  }) {
    return _then(_value.copyWith(
      speedKmh: null == speedKmh
          ? _value.speedKmh
          : speedKmh // ignore: cast_nullable_to_non_nullable
              as double,
      rpm: null == rpm
          ? _value.rpm
          : rpm // ignore: cast_nullable_to_non_nullable
              as double,
      throttlePct: null == throttlePct
          ? _value.throttlePct
          : throttlePct // ignore: cast_nullable_to_non_nullable
              as double,
      brakePct: null == brakePct
          ? _value.brakePct
          : brakePct // ignore: cast_nullable_to_non_nullable
              as double,
      fuelPct: null == fuelPct
          ? _value.fuelPct
          : fuelPct // ignore: cast_nullable_to_non_nullable
              as double,
      coolantTemp: null == coolantTemp
          ? _value.coolantTemp
          : coolantTemp // ignore: cast_nullable_to_non_nullable
              as double,
      oilTemp: null == oilTemp
          ? _value.oilTemp
          : oilTemp // ignore: cast_nullable_to_non_nullable
              as double,
      steeringAngle: null == steeringAngle
          ? _value.steeringAngle
          : steeringAngle // ignore: cast_nullable_to_non_nullable
              as double,
      turnSignals: null == turnSignals
          ? _value.turnSignals
          : turnSignals // ignore: cast_nullable_to_non_nullable
              as int,
      doorStatus: null == doorStatus
          ? _value.doorStatus
          : doorStatus // ignore: cast_nullable_to_non_nullable
              as int,
      validMask: null == validMask
          ? _value.validMask
          : validMask // ignore: cast_nullable_to_non_nullable
              as int,
      timestamp: null == timestamp
          ? _value.timestamp
          : timestamp // ignore: cast_nullable_to_non_nullable
              as double,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$CanDataImplCopyWith<$Res> implements $CanDataCopyWith<$Res> {
  factory _$$CanDataImplCopyWith(
          _$CanDataImpl value, $Res Function(_$CanDataImpl) then) =
      __$$CanDataImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'speed_kmh') double speedKmh,
      double rpm,
      @JsonKey(name: 'throttle_pct') double throttlePct,
      @JsonKey(name: 'brake_pct') double brakePct,
      @JsonKey(name: 'fuel_pct') double fuelPct,
      @JsonKey(name: 'coolant_temp') double coolantTemp,
      @JsonKey(name: 'oil_temp') double oilTemp,
      @JsonKey(name: 'steering_angle') double steeringAngle,
      @JsonKey(name: 'turn_signals') int turnSignals,
      @JsonKey(name: 'door_status') int doorStatus,
      @JsonKey(name: 'valid_mask') int validMask,
      double timestamp});
}

/// @nodoc
class __$$CanDataImplCopyWithImpl<$Res>
    extends _$CanDataCopyWithImpl<$Res, _$CanDataImpl>
    implements _$$CanDataImplCopyWith<$Res> {
  __$$CanDataImplCopyWithImpl(
      _$CanDataImpl _value, $Res Function(_$CanDataImpl) _then)
      : super(_value, _then);

  /// Create a copy of CanData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? speedKmh = null,
    Object? rpm = null,
    Object? throttlePct = null,
    Object? brakePct = null,
    Object? fuelPct = null,
    Object? coolantTemp = null,
    Object? oilTemp = null,
    Object? steeringAngle = null,
    Object? turnSignals = null,
    Object? doorStatus = null,
    Object? validMask = null,
    Object? timestamp = null,
  }) {
    return _then(_$CanDataImpl(
      speedKmh: null == speedKmh
          ? _value.speedKmh
          : speedKmh // ignore: cast_nullable_to_non_nullable
              as double,
      rpm: null == rpm
          ? _value.rpm
          : rpm // ignore: cast_nullable_to_non_nullable
              as double,
      throttlePct: null == throttlePct
          ? _value.throttlePct
          : throttlePct // ignore: cast_nullable_to_non_nullable
              as double,
      brakePct: null == brakePct
          ? _value.brakePct
          : brakePct // ignore: cast_nullable_to_non_nullable
              as double,
      fuelPct: null == fuelPct
          ? _value.fuelPct
          : fuelPct // ignore: cast_nullable_to_non_nullable
              as double,
      coolantTemp: null == coolantTemp
          ? _value.coolantTemp
          : coolantTemp // ignore: cast_nullable_to_non_nullable
              as double,
      oilTemp: null == oilTemp
          ? _value.oilTemp
          : oilTemp // ignore: cast_nullable_to_non_nullable
              as double,
      steeringAngle: null == steeringAngle
          ? _value.steeringAngle
          : steeringAngle // ignore: cast_nullable_to_non_nullable
              as double,
      turnSignals: null == turnSignals
          ? _value.turnSignals
          : turnSignals // ignore: cast_nullable_to_non_nullable
              as int,
      doorStatus: null == doorStatus
          ? _value.doorStatus
          : doorStatus // ignore: cast_nullable_to_non_nullable
              as int,
      validMask: null == validMask
          ? _value.validMask
          : validMask // ignore: cast_nullable_to_non_nullable
              as int,
      timestamp: null == timestamp
          ? _value.timestamp
          : timestamp // ignore: cast_nullable_to_non_nullable
              as double,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$CanDataImpl implements _CanData {
  const _$CanDataImpl(
      {@JsonKey(name: 'speed_kmh') this.speedKmh = 0,
      this.rpm = 0,
      @JsonKey(name: 'throttle_pct') this.throttlePct = 0,
      @JsonKey(name: 'brake_pct') this.brakePct = 0,
      @JsonKey(name: 'fuel_pct') this.fuelPct = 0,
      @JsonKey(name: 'coolant_temp') this.coolantTemp = 0,
      @JsonKey(name: 'oil_temp') this.oilTemp = 0,
      @JsonKey(name: 'steering_angle') this.steeringAngle = 0,
      @JsonKey(name: 'turn_signals') this.turnSignals = 0,
      @JsonKey(name: 'door_status') this.doorStatus = 0,
      @JsonKey(name: 'valid_mask') this.validMask = 0,
      this.timestamp = 0});

  factory _$CanDataImpl.fromJson(Map<String, dynamic> json) =>
      _$$CanDataImplFromJson(json);

  @override
  @JsonKey(name: 'speed_kmh')
  final double speedKmh;
  @override
  @JsonKey()
  final double rpm;
  @override
  @JsonKey(name: 'throttle_pct')
  final double throttlePct;
  @override
  @JsonKey(name: 'brake_pct')
  final double brakePct;
  @override
  @JsonKey(name: 'fuel_pct')
  final double fuelPct;
  @override
  @JsonKey(name: 'coolant_temp')
  final double coolantTemp;
  @override
  @JsonKey(name: 'oil_temp')
  final double oilTemp;
  @override
  @JsonKey(name: 'steering_angle')
  final double steeringAngle;
  @override
  @JsonKey(name: 'turn_signals')
  final int turnSignals;
  @override
  @JsonKey(name: 'door_status')
  final int doorStatus;
  @override
  @JsonKey(name: 'valid_mask')
  final int validMask;
  @override
  @JsonKey()
  final double timestamp;

  @override
  String toString() {
    return 'CanData(speedKmh: $speedKmh, rpm: $rpm, throttlePct: $throttlePct, brakePct: $brakePct, fuelPct: $fuelPct, coolantTemp: $coolantTemp, oilTemp: $oilTemp, steeringAngle: $steeringAngle, turnSignals: $turnSignals, doorStatus: $doorStatus, validMask: $validMask, timestamp: $timestamp)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$CanDataImpl &&
            (identical(other.speedKmh, speedKmh) ||
                other.speedKmh == speedKmh) &&
            (identical(other.rpm, rpm) || other.rpm == rpm) &&
            (identical(other.throttlePct, throttlePct) ||
                other.throttlePct == throttlePct) &&
            (identical(other.brakePct, brakePct) ||
                other.brakePct == brakePct) &&
            (identical(other.fuelPct, fuelPct) || other.fuelPct == fuelPct) &&
            (identical(other.coolantTemp, coolantTemp) ||
                other.coolantTemp == coolantTemp) &&
            (identical(other.oilTemp, oilTemp) || other.oilTemp == oilTemp) &&
            (identical(other.steeringAngle, steeringAngle) ||
                other.steeringAngle == steeringAngle) &&
            (identical(other.turnSignals, turnSignals) ||
                other.turnSignals == turnSignals) &&
            (identical(other.doorStatus, doorStatus) ||
                other.doorStatus == doorStatus) &&
            (identical(other.validMask, validMask) ||
                other.validMask == validMask) &&
            (identical(other.timestamp, timestamp) ||
                other.timestamp == timestamp));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(
      runtimeType,
      speedKmh,
      rpm,
      throttlePct,
      brakePct,
      fuelPct,
      coolantTemp,
      oilTemp,
      steeringAngle,
      turnSignals,
      doorStatus,
      validMask,
      timestamp);

  /// Create a copy of CanData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$CanDataImplCopyWith<_$CanDataImpl> get copyWith =>
      __$$CanDataImplCopyWithImpl<_$CanDataImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$CanDataImplToJson(
      this,
    );
  }
}

abstract class _CanData implements CanData {
  const factory _CanData(
      {@JsonKey(name: 'speed_kmh') final double speedKmh,
      final double rpm,
      @JsonKey(name: 'throttle_pct') final double throttlePct,
      @JsonKey(name: 'brake_pct') final double brakePct,
      @JsonKey(name: 'fuel_pct') final double fuelPct,
      @JsonKey(name: 'coolant_temp') final double coolantTemp,
      @JsonKey(name: 'oil_temp') final double oilTemp,
      @JsonKey(name: 'steering_angle') final double steeringAngle,
      @JsonKey(name: 'turn_signals') final int turnSignals,
      @JsonKey(name: 'door_status') final int doorStatus,
      @JsonKey(name: 'valid_mask') final int validMask,
      final double timestamp}) = _$CanDataImpl;

  factory _CanData.fromJson(Map<String, dynamic> json) = _$CanDataImpl.fromJson;

  @override
  @JsonKey(name: 'speed_kmh')
  double get speedKmh;
  @override
  double get rpm;
  @override
  @JsonKey(name: 'throttle_pct')
  double get throttlePct;
  @override
  @JsonKey(name: 'brake_pct')
  double get brakePct;
  @override
  @JsonKey(name: 'fuel_pct')
  double get fuelPct;
  @override
  @JsonKey(name: 'coolant_temp')
  double get coolantTemp;
  @override
  @JsonKey(name: 'oil_temp')
  double get oilTemp;
  @override
  @JsonKey(name: 'steering_angle')
  double get steeringAngle;
  @override
  @JsonKey(name: 'turn_signals')
  int get turnSignals;
  @override
  @JsonKey(name: 'door_status')
  int get doorStatus;
  @override
  @JsonKey(name: 'valid_mask')
  int get validMask;
  @override
  double get timestamp;

  /// Create a copy of CanData
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$CanDataImplCopyWith<_$CanDataImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
