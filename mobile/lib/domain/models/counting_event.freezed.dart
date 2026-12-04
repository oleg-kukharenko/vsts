// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'counting_event.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

CountingEvent _$CountingEventFromJson(Map<String, dynamic> json) {
  return _CountingEvent.fromJson(json);
}

/// @nodoc
mixin _$CountingEvent {
  @JsonKey(name: 'track_id')
  int get trackId => throw _privateConstructorUsedError;
  String get direction => throw _privateConstructorUsedError;
  @JsonKey(name: 'x_mm')
  double get xMm => throw _privateConstructorUsedError;
  @JsonKey(name: 'y_mm')
  double get yMm => throw _privateConstructorUsedError;
  @JsonKey(name: 'timestamp_us')
  int get timestampUs => throw _privateConstructorUsedError;

  /// Serializes this CountingEvent to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of CountingEvent
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $CountingEventCopyWith<CountingEvent> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $CountingEventCopyWith<$Res> {
  factory $CountingEventCopyWith(
          CountingEvent value, $Res Function(CountingEvent) then) =
      _$CountingEventCopyWithImpl<$Res, CountingEvent>;
  @useResult
  $Res call(
      {@JsonKey(name: 'track_id') int trackId,
      String direction,
      @JsonKey(name: 'x_mm') double xMm,
      @JsonKey(name: 'y_mm') double yMm,
      @JsonKey(name: 'timestamp_us') int timestampUs});
}

/// @nodoc
class _$CountingEventCopyWithImpl<$Res, $Val extends CountingEvent>
    implements $CountingEventCopyWith<$Res> {
  _$CountingEventCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of CountingEvent
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? trackId = null,
    Object? direction = null,
    Object? xMm = null,
    Object? yMm = null,
    Object? timestampUs = null,
  }) {
    return _then(_value.copyWith(
      trackId: null == trackId
          ? _value.trackId
          : trackId // ignore: cast_nullable_to_non_nullable
              as int,
      direction: null == direction
          ? _value.direction
          : direction // ignore: cast_nullable_to_non_nullable
              as String,
      xMm: null == xMm
          ? _value.xMm
          : xMm // ignore: cast_nullable_to_non_nullable
              as double,
      yMm: null == yMm
          ? _value.yMm
          : yMm // ignore: cast_nullable_to_non_nullable
              as double,
      timestampUs: null == timestampUs
          ? _value.timestampUs
          : timestampUs // ignore: cast_nullable_to_non_nullable
              as int,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$CountingEventImplCopyWith<$Res>
    implements $CountingEventCopyWith<$Res> {
  factory _$$CountingEventImplCopyWith(
          _$CountingEventImpl value, $Res Function(_$CountingEventImpl) then) =
      __$$CountingEventImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'track_id') int trackId,
      String direction,
      @JsonKey(name: 'x_mm') double xMm,
      @JsonKey(name: 'y_mm') double yMm,
      @JsonKey(name: 'timestamp_us') int timestampUs});
}

/// @nodoc
class __$$CountingEventImplCopyWithImpl<$Res>
    extends _$CountingEventCopyWithImpl<$Res, _$CountingEventImpl>
    implements _$$CountingEventImplCopyWith<$Res> {
  __$$CountingEventImplCopyWithImpl(
      _$CountingEventImpl _value, $Res Function(_$CountingEventImpl) _then)
      : super(_value, _then);

  /// Create a copy of CountingEvent
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? trackId = null,
    Object? direction = null,
    Object? xMm = null,
    Object? yMm = null,
    Object? timestampUs = null,
  }) {
    return _then(_$CountingEventImpl(
      trackId: null == trackId
          ? _value.trackId
          : trackId // ignore: cast_nullable_to_non_nullable
              as int,
      direction: null == direction
          ? _value.direction
          : direction // ignore: cast_nullable_to_non_nullable
              as String,
      xMm: null == xMm
          ? _value.xMm
          : xMm // ignore: cast_nullable_to_non_nullable
              as double,
      yMm: null == yMm
          ? _value.yMm
          : yMm // ignore: cast_nullable_to_non_nullable
              as double,
      timestampUs: null == timestampUs
          ? _value.timestampUs
          : timestampUs // ignore: cast_nullable_to_non_nullable
              as int,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$CountingEventImpl implements _CountingEvent {
  const _$CountingEventImpl(
      {@JsonKey(name: 'track_id') required this.trackId,
      required this.direction,
      @JsonKey(name: 'x_mm') required this.xMm,
      @JsonKey(name: 'y_mm') required this.yMm,
      @JsonKey(name: 'timestamp_us') required this.timestampUs});

  factory _$CountingEventImpl.fromJson(Map<String, dynamic> json) =>
      _$$CountingEventImplFromJson(json);

  @override
  @JsonKey(name: 'track_id')
  final int trackId;
  @override
  final String direction;
  @override
  @JsonKey(name: 'x_mm')
  final double xMm;
  @override
  @JsonKey(name: 'y_mm')
  final double yMm;
  @override
  @JsonKey(name: 'timestamp_us')
  final int timestampUs;

  @override
  String toString() {
    return 'CountingEvent(trackId: $trackId, direction: $direction, xMm: $xMm, yMm: $yMm, timestampUs: $timestampUs)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$CountingEventImpl &&
            (identical(other.trackId, trackId) || other.trackId == trackId) &&
            (identical(other.direction, direction) ||
                other.direction == direction) &&
            (identical(other.xMm, xMm) || other.xMm == xMm) &&
            (identical(other.yMm, yMm) || other.yMm == yMm) &&
            (identical(other.timestampUs, timestampUs) ||
                other.timestampUs == timestampUs));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode =>
      Object.hash(runtimeType, trackId, direction, xMm, yMm, timestampUs);

  /// Create a copy of CountingEvent
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$CountingEventImplCopyWith<_$CountingEventImpl> get copyWith =>
      __$$CountingEventImplCopyWithImpl<_$CountingEventImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$CountingEventImplToJson(
      this,
    );
  }
}

abstract class _CountingEvent implements CountingEvent {
  const factory _CountingEvent(
          {@JsonKey(name: 'track_id') required final int trackId,
          required final String direction,
          @JsonKey(name: 'x_mm') required final double xMm,
          @JsonKey(name: 'y_mm') required final double yMm,
          @JsonKey(name: 'timestamp_us') required final int timestampUs}) =
      _$CountingEventImpl;

  factory _CountingEvent.fromJson(Map<String, dynamic> json) =
      _$CountingEventImpl.fromJson;

  @override
  @JsonKey(name: 'track_id')
  int get trackId;
  @override
  String get direction;
  @override
  @JsonKey(name: 'x_mm')
  double get xMm;
  @override
  @JsonKey(name: 'y_mm')
  double get yMm;
  @override
  @JsonKey(name: 'timestamp_us')
  int get timestampUs;

  /// Create a copy of CountingEvent
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$CountingEventImplCopyWith<_$CountingEventImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
