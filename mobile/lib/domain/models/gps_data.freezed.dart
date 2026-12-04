// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'gps_data.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

GpsData _$GpsDataFromJson(Map<String, dynamic> json) {
  return _GpsData.fromJson(json);
}

/// @nodoc
mixin _$GpsData {
  @JsonKey(name: 'latitude')
  double get lat => throw _privateConstructorUsedError;
  @JsonKey(name: 'longitude')
  double get lon => throw _privateConstructorUsedError;
  @JsonKey(name: 'altitude')
  double get alt => throw _privateConstructorUsedError;
  double get speed => throw _privateConstructorUsedError;
  @JsonKey(name: 'satellites')
  int get sats => throw _privateConstructorUsedError;
  double get timestamp => throw _privateConstructorUsedError;
  double get course => throw _privateConstructorUsedError;
  @JsonKey(name: 'h_accuracy')
  double get hAccuracy => throw _privateConstructorUsedError;
  @JsonKey(name: 'fix_type')
  int get fixType => throw _privateConstructorUsedError;

  /// Serializes this GpsData to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of GpsData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $GpsDataCopyWith<GpsData> get copyWith => throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $GpsDataCopyWith<$Res> {
  factory $GpsDataCopyWith(GpsData value, $Res Function(GpsData) then) =
      _$GpsDataCopyWithImpl<$Res, GpsData>;
  @useResult
  $Res call(
      {@JsonKey(name: 'latitude') double lat,
      @JsonKey(name: 'longitude') double lon,
      @JsonKey(name: 'altitude') double alt,
      double speed,
      @JsonKey(name: 'satellites') int sats,
      double timestamp,
      double course,
      @JsonKey(name: 'h_accuracy') double hAccuracy,
      @JsonKey(name: 'fix_type') int fixType});
}

/// @nodoc
class _$GpsDataCopyWithImpl<$Res, $Val extends GpsData>
    implements $GpsDataCopyWith<$Res> {
  _$GpsDataCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of GpsData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? lat = null,
    Object? lon = null,
    Object? alt = null,
    Object? speed = null,
    Object? sats = null,
    Object? timestamp = null,
    Object? course = null,
    Object? hAccuracy = null,
    Object? fixType = null,
  }) {
    return _then(_value.copyWith(
      lat: null == lat
          ? _value.lat
          : lat // ignore: cast_nullable_to_non_nullable
              as double,
      lon: null == lon
          ? _value.lon
          : lon // ignore: cast_nullable_to_non_nullable
              as double,
      alt: null == alt
          ? _value.alt
          : alt // ignore: cast_nullable_to_non_nullable
              as double,
      speed: null == speed
          ? _value.speed
          : speed // ignore: cast_nullable_to_non_nullable
              as double,
      sats: null == sats
          ? _value.sats
          : sats // ignore: cast_nullable_to_non_nullable
              as int,
      timestamp: null == timestamp
          ? _value.timestamp
          : timestamp // ignore: cast_nullable_to_non_nullable
              as double,
      course: null == course
          ? _value.course
          : course // ignore: cast_nullable_to_non_nullable
              as double,
      hAccuracy: null == hAccuracy
          ? _value.hAccuracy
          : hAccuracy // ignore: cast_nullable_to_non_nullable
              as double,
      fixType: null == fixType
          ? _value.fixType
          : fixType // ignore: cast_nullable_to_non_nullable
              as int,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$GpsDataImplCopyWith<$Res> implements $GpsDataCopyWith<$Res> {
  factory _$$GpsDataImplCopyWith(
          _$GpsDataImpl value, $Res Function(_$GpsDataImpl) then) =
      __$$GpsDataImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'latitude') double lat,
      @JsonKey(name: 'longitude') double lon,
      @JsonKey(name: 'altitude') double alt,
      double speed,
      @JsonKey(name: 'satellites') int sats,
      double timestamp,
      double course,
      @JsonKey(name: 'h_accuracy') double hAccuracy,
      @JsonKey(name: 'fix_type') int fixType});
}

/// @nodoc
class __$$GpsDataImplCopyWithImpl<$Res>
    extends _$GpsDataCopyWithImpl<$Res, _$GpsDataImpl>
    implements _$$GpsDataImplCopyWith<$Res> {
  __$$GpsDataImplCopyWithImpl(
      _$GpsDataImpl _value, $Res Function(_$GpsDataImpl) _then)
      : super(_value, _then);

  /// Create a copy of GpsData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? lat = null,
    Object? lon = null,
    Object? alt = null,
    Object? speed = null,
    Object? sats = null,
    Object? timestamp = null,
    Object? course = null,
    Object? hAccuracy = null,
    Object? fixType = null,
  }) {
    return _then(_$GpsDataImpl(
      lat: null == lat
          ? _value.lat
          : lat // ignore: cast_nullable_to_non_nullable
              as double,
      lon: null == lon
          ? _value.lon
          : lon // ignore: cast_nullable_to_non_nullable
              as double,
      alt: null == alt
          ? _value.alt
          : alt // ignore: cast_nullable_to_non_nullable
              as double,
      speed: null == speed
          ? _value.speed
          : speed // ignore: cast_nullable_to_non_nullable
              as double,
      sats: null == sats
          ? _value.sats
          : sats // ignore: cast_nullable_to_non_nullable
              as int,
      timestamp: null == timestamp
          ? _value.timestamp
          : timestamp // ignore: cast_nullable_to_non_nullable
              as double,
      course: null == course
          ? _value.course
          : course // ignore: cast_nullable_to_non_nullable
              as double,
      hAccuracy: null == hAccuracy
          ? _value.hAccuracy
          : hAccuracy // ignore: cast_nullable_to_non_nullable
              as double,
      fixType: null == fixType
          ? _value.fixType
          : fixType // ignore: cast_nullable_to_non_nullable
              as int,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$GpsDataImpl implements _GpsData {
  const _$GpsDataImpl(
      {@JsonKey(name: 'latitude') this.lat = 0,
      @JsonKey(name: 'longitude') this.lon = 0,
      @JsonKey(name: 'altitude') this.alt = 0,
      this.speed = 0,
      @JsonKey(name: 'satellites') this.sats = 0,
      this.timestamp = 0,
      this.course = 0,
      @JsonKey(name: 'h_accuracy') this.hAccuracy = 0,
      @JsonKey(name: 'fix_type') this.fixType = 0});

  factory _$GpsDataImpl.fromJson(Map<String, dynamic> json) =>
      _$$GpsDataImplFromJson(json);

  @override
  @JsonKey(name: 'latitude')
  final double lat;
  @override
  @JsonKey(name: 'longitude')
  final double lon;
  @override
  @JsonKey(name: 'altitude')
  final double alt;
  @override
  @JsonKey()
  final double speed;
  @override
  @JsonKey(name: 'satellites')
  final int sats;
  @override
  @JsonKey()
  final double timestamp;
  @override
  @JsonKey()
  final double course;
  @override
  @JsonKey(name: 'h_accuracy')
  final double hAccuracy;
  @override
  @JsonKey(name: 'fix_type')
  final int fixType;

  @override
  String toString() {
    return 'GpsData(lat: $lat, lon: $lon, alt: $alt, speed: $speed, sats: $sats, timestamp: $timestamp, course: $course, hAccuracy: $hAccuracy, fixType: $fixType)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$GpsDataImpl &&
            (identical(other.lat, lat) || other.lat == lat) &&
            (identical(other.lon, lon) || other.lon == lon) &&
            (identical(other.alt, alt) || other.alt == alt) &&
            (identical(other.speed, speed) || other.speed == speed) &&
            (identical(other.sats, sats) || other.sats == sats) &&
            (identical(other.timestamp, timestamp) ||
                other.timestamp == timestamp) &&
            (identical(other.course, course) || other.course == course) &&
            (identical(other.hAccuracy, hAccuracy) ||
                other.hAccuracy == hAccuracy) &&
            (identical(other.fixType, fixType) || other.fixType == fixType));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(runtimeType, lat, lon, alt, speed, sats,
      timestamp, course, hAccuracy, fixType);

  /// Create a copy of GpsData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$GpsDataImplCopyWith<_$GpsDataImpl> get copyWith =>
      __$$GpsDataImplCopyWithImpl<_$GpsDataImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$GpsDataImplToJson(
      this,
    );
  }
}

abstract class _GpsData implements GpsData {
  const factory _GpsData(
      {@JsonKey(name: 'latitude') final double lat,
      @JsonKey(name: 'longitude') final double lon,
      @JsonKey(name: 'altitude') final double alt,
      final double speed,
      @JsonKey(name: 'satellites') final int sats,
      final double timestamp,
      final double course,
      @JsonKey(name: 'h_accuracy') final double hAccuracy,
      @JsonKey(name: 'fix_type') final int fixType}) = _$GpsDataImpl;

  factory _GpsData.fromJson(Map<String, dynamic> json) = _$GpsDataImpl.fromJson;

  @override
  @JsonKey(name: 'latitude')
  double get lat;
  @override
  @JsonKey(name: 'longitude')
  double get lon;
  @override
  @JsonKey(name: 'altitude')
  double get alt;
  @override
  double get speed;
  @override
  @JsonKey(name: 'satellites')
  int get sats;
  @override
  double get timestamp;
  @override
  double get course;
  @override
  @JsonKey(name: 'h_accuracy')
  double get hAccuracy;
  @override
  @JsonKey(name: 'fix_type')
  int get fixType;

  /// Create a copy of GpsData
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$GpsDataImplCopyWith<_$GpsDataImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
