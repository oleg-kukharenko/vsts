// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'sensor_data.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

SensorData _$SensorDataFromJson(Map<String, dynamic> json) {
  return _SensorData.fromJson(json);
}

/// @nodoc
mixin _$SensorData {
  @JsonKey(name: 'acceleration_x')
  double get accelX => throw _privateConstructorUsedError;
  @JsonKey(name: 'acceleration_y')
  double get accelY => throw _privateConstructorUsedError;
  @JsonKey(name: 'acceleration_z')
  double get accelZ => throw _privateConstructorUsedError;
  @JsonKey(name: 'temperature')
  double get temp => throw _privateConstructorUsedError;
  double get humidity => throw _privateConstructorUsedError;
  double get pressure => throw _privateConstructorUsedError;
  double get timestamp => throw _privateConstructorUsedError;

  /// Serializes this SensorData to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of SensorData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $SensorDataCopyWith<SensorData> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $SensorDataCopyWith<$Res> {
  factory $SensorDataCopyWith(
          SensorData value, $Res Function(SensorData) then) =
      _$SensorDataCopyWithImpl<$Res, SensorData>;
  @useResult
  $Res call(
      {@JsonKey(name: 'acceleration_x') double accelX,
      @JsonKey(name: 'acceleration_y') double accelY,
      @JsonKey(name: 'acceleration_z') double accelZ,
      @JsonKey(name: 'temperature') double temp,
      double humidity,
      double pressure,
      double timestamp});
}

/// @nodoc
class _$SensorDataCopyWithImpl<$Res, $Val extends SensorData>
    implements $SensorDataCopyWith<$Res> {
  _$SensorDataCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of SensorData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? accelX = null,
    Object? accelY = null,
    Object? accelZ = null,
    Object? temp = null,
    Object? humidity = null,
    Object? pressure = null,
    Object? timestamp = null,
  }) {
    return _then(_value.copyWith(
      accelX: null == accelX
          ? _value.accelX
          : accelX // ignore: cast_nullable_to_non_nullable
              as double,
      accelY: null == accelY
          ? _value.accelY
          : accelY // ignore: cast_nullable_to_non_nullable
              as double,
      accelZ: null == accelZ
          ? _value.accelZ
          : accelZ // ignore: cast_nullable_to_non_nullable
              as double,
      temp: null == temp
          ? _value.temp
          : temp // ignore: cast_nullable_to_non_nullable
              as double,
      humidity: null == humidity
          ? _value.humidity
          : humidity // ignore: cast_nullable_to_non_nullable
              as double,
      pressure: null == pressure
          ? _value.pressure
          : pressure // ignore: cast_nullable_to_non_nullable
              as double,
      timestamp: null == timestamp
          ? _value.timestamp
          : timestamp // ignore: cast_nullable_to_non_nullable
              as double,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$SensorDataImplCopyWith<$Res>
    implements $SensorDataCopyWith<$Res> {
  factory _$$SensorDataImplCopyWith(
          _$SensorDataImpl value, $Res Function(_$SensorDataImpl) then) =
      __$$SensorDataImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'acceleration_x') double accelX,
      @JsonKey(name: 'acceleration_y') double accelY,
      @JsonKey(name: 'acceleration_z') double accelZ,
      @JsonKey(name: 'temperature') double temp,
      double humidity,
      double pressure,
      double timestamp});
}

/// @nodoc
class __$$SensorDataImplCopyWithImpl<$Res>
    extends _$SensorDataCopyWithImpl<$Res, _$SensorDataImpl>
    implements _$$SensorDataImplCopyWith<$Res> {
  __$$SensorDataImplCopyWithImpl(
      _$SensorDataImpl _value, $Res Function(_$SensorDataImpl) _then)
      : super(_value, _then);

  /// Create a copy of SensorData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? accelX = null,
    Object? accelY = null,
    Object? accelZ = null,
    Object? temp = null,
    Object? humidity = null,
    Object? pressure = null,
    Object? timestamp = null,
  }) {
    return _then(_$SensorDataImpl(
      accelX: null == accelX
          ? _value.accelX
          : accelX // ignore: cast_nullable_to_non_nullable
              as double,
      accelY: null == accelY
          ? _value.accelY
          : accelY // ignore: cast_nullable_to_non_nullable
              as double,
      accelZ: null == accelZ
          ? _value.accelZ
          : accelZ // ignore: cast_nullable_to_non_nullable
              as double,
      temp: null == temp
          ? _value.temp
          : temp // ignore: cast_nullable_to_non_nullable
              as double,
      humidity: null == humidity
          ? _value.humidity
          : humidity // ignore: cast_nullable_to_non_nullable
              as double,
      pressure: null == pressure
          ? _value.pressure
          : pressure // ignore: cast_nullable_to_non_nullable
              as double,
      timestamp: null == timestamp
          ? _value.timestamp
          : timestamp // ignore: cast_nullable_to_non_nullable
              as double,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$SensorDataImpl implements _SensorData {
  const _$SensorDataImpl(
      {@JsonKey(name: 'acceleration_x') this.accelX = 0,
      @JsonKey(name: 'acceleration_y') this.accelY = 0,
      @JsonKey(name: 'acceleration_z') this.accelZ = 0,
      @JsonKey(name: 'temperature') this.temp = 0,
      this.humidity = 0,
      this.pressure = 0,
      this.timestamp = 0});

  factory _$SensorDataImpl.fromJson(Map<String, dynamic> json) =>
      _$$SensorDataImplFromJson(json);

  @override
  @JsonKey(name: 'acceleration_x')
  final double accelX;
  @override
  @JsonKey(name: 'acceleration_y')
  final double accelY;
  @override
  @JsonKey(name: 'acceleration_z')
  final double accelZ;
  @override
  @JsonKey(name: 'temperature')
  final double temp;
  @override
  @JsonKey()
  final double humidity;
  @override
  @JsonKey()
  final double pressure;
  @override
  @JsonKey()
  final double timestamp;

  @override
  String toString() {
    return 'SensorData(accelX: $accelX, accelY: $accelY, accelZ: $accelZ, temp: $temp, humidity: $humidity, pressure: $pressure, timestamp: $timestamp)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$SensorDataImpl &&
            (identical(other.accelX, accelX) || other.accelX == accelX) &&
            (identical(other.accelY, accelY) || other.accelY == accelY) &&
            (identical(other.accelZ, accelZ) || other.accelZ == accelZ) &&
            (identical(other.temp, temp) || other.temp == temp) &&
            (identical(other.humidity, humidity) ||
                other.humidity == humidity) &&
            (identical(other.pressure, pressure) ||
                other.pressure == pressure) &&
            (identical(other.timestamp, timestamp) ||
                other.timestamp == timestamp));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(
      runtimeType, accelX, accelY, accelZ, temp, humidity, pressure, timestamp);

  /// Create a copy of SensorData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$SensorDataImplCopyWith<_$SensorDataImpl> get copyWith =>
      __$$SensorDataImplCopyWithImpl<_$SensorDataImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$SensorDataImplToJson(
      this,
    );
  }
}

abstract class _SensorData implements SensorData {
  const factory _SensorData(
      {@JsonKey(name: 'acceleration_x') final double accelX,
      @JsonKey(name: 'acceleration_y') final double accelY,
      @JsonKey(name: 'acceleration_z') final double accelZ,
      @JsonKey(name: 'temperature') final double temp,
      final double humidity,
      final double pressure,
      final double timestamp}) = _$SensorDataImpl;

  factory _SensorData.fromJson(Map<String, dynamic> json) =
      _$SensorDataImpl.fromJson;

  @override
  @JsonKey(name: 'acceleration_x')
  double get accelX;
  @override
  @JsonKey(name: 'acceleration_y')
  double get accelY;
  @override
  @JsonKey(name: 'acceleration_z')
  double get accelZ;
  @override
  @JsonKey(name: 'temperature')
  double get temp;
  @override
  double get humidity;
  @override
  double get pressure;
  @override
  double get timestamp;

  /// Create a copy of SensorData
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$SensorDataImplCopyWith<_$SensorDataImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
