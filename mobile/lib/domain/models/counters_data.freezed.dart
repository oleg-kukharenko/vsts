// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'counters_data.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

CountersData _$CountersDataFromJson(Map<String, dynamic> json) {
  return _CountersData.fromJson(json);
}

/// @nodoc
mixin _$CountersData {
  @JsonKey(name: 'video_bytes_per_sec')
  double get videoBytesPerSec => throw _privateConstructorUsedError;
  @JsonKey(name: 'audio_bytes_per_sec')
  double get audioBytesPerSec => throw _privateConstructorUsedError;
  @JsonKey(name: 'video_frames_written')
  double get videoFramesWritten => throw _privateConstructorUsedError;
  @JsonKey(name: 'video_frames_dropped')
  double get videoFramesDropped => throw _privateConstructorUsedError;

  /// Serializes this CountersData to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of CountersData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $CountersDataCopyWith<CountersData> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $CountersDataCopyWith<$Res> {
  factory $CountersDataCopyWith(
          CountersData value, $Res Function(CountersData) then) =
      _$CountersDataCopyWithImpl<$Res, CountersData>;
  @useResult
  $Res call(
      {@JsonKey(name: 'video_bytes_per_sec') double videoBytesPerSec,
      @JsonKey(name: 'audio_bytes_per_sec') double audioBytesPerSec,
      @JsonKey(name: 'video_frames_written') double videoFramesWritten,
      @JsonKey(name: 'video_frames_dropped') double videoFramesDropped});
}

/// @nodoc
class _$CountersDataCopyWithImpl<$Res, $Val extends CountersData>
    implements $CountersDataCopyWith<$Res> {
  _$CountersDataCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of CountersData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? videoBytesPerSec = null,
    Object? audioBytesPerSec = null,
    Object? videoFramesWritten = null,
    Object? videoFramesDropped = null,
  }) {
    return _then(_value.copyWith(
      videoBytesPerSec: null == videoBytesPerSec
          ? _value.videoBytesPerSec
          : videoBytesPerSec // ignore: cast_nullable_to_non_nullable
              as double,
      audioBytesPerSec: null == audioBytesPerSec
          ? _value.audioBytesPerSec
          : audioBytesPerSec // ignore: cast_nullable_to_non_nullable
              as double,
      videoFramesWritten: null == videoFramesWritten
          ? _value.videoFramesWritten
          : videoFramesWritten // ignore: cast_nullable_to_non_nullable
              as double,
      videoFramesDropped: null == videoFramesDropped
          ? _value.videoFramesDropped
          : videoFramesDropped // ignore: cast_nullable_to_non_nullable
              as double,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$CountersDataImplCopyWith<$Res>
    implements $CountersDataCopyWith<$Res> {
  factory _$$CountersDataImplCopyWith(
          _$CountersDataImpl value, $Res Function(_$CountersDataImpl) then) =
      __$$CountersDataImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'video_bytes_per_sec') double videoBytesPerSec,
      @JsonKey(name: 'audio_bytes_per_sec') double audioBytesPerSec,
      @JsonKey(name: 'video_frames_written') double videoFramesWritten,
      @JsonKey(name: 'video_frames_dropped') double videoFramesDropped});
}

/// @nodoc
class __$$CountersDataImplCopyWithImpl<$Res>
    extends _$CountersDataCopyWithImpl<$Res, _$CountersDataImpl>
    implements _$$CountersDataImplCopyWith<$Res> {
  __$$CountersDataImplCopyWithImpl(
      _$CountersDataImpl _value, $Res Function(_$CountersDataImpl) _then)
      : super(_value, _then);

  /// Create a copy of CountersData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? videoBytesPerSec = null,
    Object? audioBytesPerSec = null,
    Object? videoFramesWritten = null,
    Object? videoFramesDropped = null,
  }) {
    return _then(_$CountersDataImpl(
      videoBytesPerSec: null == videoBytesPerSec
          ? _value.videoBytesPerSec
          : videoBytesPerSec // ignore: cast_nullable_to_non_nullable
              as double,
      audioBytesPerSec: null == audioBytesPerSec
          ? _value.audioBytesPerSec
          : audioBytesPerSec // ignore: cast_nullable_to_non_nullable
              as double,
      videoFramesWritten: null == videoFramesWritten
          ? _value.videoFramesWritten
          : videoFramesWritten // ignore: cast_nullable_to_non_nullable
              as double,
      videoFramesDropped: null == videoFramesDropped
          ? _value.videoFramesDropped
          : videoFramesDropped // ignore: cast_nullable_to_non_nullable
              as double,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$CountersDataImpl implements _CountersData {
  const _$CountersDataImpl(
      {@JsonKey(name: 'video_bytes_per_sec') this.videoBytesPerSec = 0,
      @JsonKey(name: 'audio_bytes_per_sec') this.audioBytesPerSec = 0,
      @JsonKey(name: 'video_frames_written') this.videoFramesWritten = 0,
      @JsonKey(name: 'video_frames_dropped') this.videoFramesDropped = 0});

  factory _$CountersDataImpl.fromJson(Map<String, dynamic> json) =>
      _$$CountersDataImplFromJson(json);

  @override
  @JsonKey(name: 'video_bytes_per_sec')
  final double videoBytesPerSec;
  @override
  @JsonKey(name: 'audio_bytes_per_sec')
  final double audioBytesPerSec;
  @override
  @JsonKey(name: 'video_frames_written')
  final double videoFramesWritten;
  @override
  @JsonKey(name: 'video_frames_dropped')
  final double videoFramesDropped;

  @override
  String toString() {
    return 'CountersData(videoBytesPerSec: $videoBytesPerSec, audioBytesPerSec: $audioBytesPerSec, videoFramesWritten: $videoFramesWritten, videoFramesDropped: $videoFramesDropped)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$CountersDataImpl &&
            (identical(other.videoBytesPerSec, videoBytesPerSec) ||
                other.videoBytesPerSec == videoBytesPerSec) &&
            (identical(other.audioBytesPerSec, audioBytesPerSec) ||
                other.audioBytesPerSec == audioBytesPerSec) &&
            (identical(other.videoFramesWritten, videoFramesWritten) ||
                other.videoFramesWritten == videoFramesWritten) &&
            (identical(other.videoFramesDropped, videoFramesDropped) ||
                other.videoFramesDropped == videoFramesDropped));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(runtimeType, videoBytesPerSec,
      audioBytesPerSec, videoFramesWritten, videoFramesDropped);

  /// Create a copy of CountersData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$CountersDataImplCopyWith<_$CountersDataImpl> get copyWith =>
      __$$CountersDataImplCopyWithImpl<_$CountersDataImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$CountersDataImplToJson(
      this,
    );
  }
}

abstract class _CountersData implements CountersData {
  const factory _CountersData(
      {@JsonKey(name: 'video_bytes_per_sec') final double videoBytesPerSec,
      @JsonKey(name: 'audio_bytes_per_sec') final double audioBytesPerSec,
      @JsonKey(name: 'video_frames_written') final double videoFramesWritten,
      @JsonKey(name: 'video_frames_dropped')
      final double videoFramesDropped}) = _$CountersDataImpl;

  factory _CountersData.fromJson(Map<String, dynamic> json) =
      _$CountersDataImpl.fromJson;

  @override
  @JsonKey(name: 'video_bytes_per_sec')
  double get videoBytesPerSec;
  @override
  @JsonKey(name: 'audio_bytes_per_sec')
  double get audioBytesPerSec;
  @override
  @JsonKey(name: 'video_frames_written')
  double get videoFramesWritten;
  @override
  @JsonKey(name: 'video_frames_dropped')
  double get videoFramesDropped;

  /// Create a copy of CountersData
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$CountersDataImplCopyWith<_$CountersDataImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
