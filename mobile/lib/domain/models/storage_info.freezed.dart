// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'storage_info.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

StorageInfo _$StorageInfoFromJson(Map<String, dynamic> json) {
  return _StorageInfo.fromJson(json);
}

/// @nodoc
mixin _$StorageInfo {
  @JsonKey(name: 'total_size')
  int get totalBytes => throw _privateConstructorUsedError;
  @JsonKey(name: 'used_size')
  int get usedBytes => throw _privateConstructorUsedError;
  @JsonKey(name: 'free_size')
  int get freeBytes => throw _privateConstructorUsedError;
  @JsonKey(name: 'video_bytes')
  int get videoBytes => throw _privateConstructorUsedError;
  @JsonKey(name: 'audio_bytes')
  int get audioBytes => throw _privateConstructorUsedError;
  @JsonKey(name: 'telemetry_bytes')
  int get telemetryBytes => throw _privateConstructorUsedError;
  @JsonKey(name: 'syslog_bytes')
  int get syslogBytes => throw _privateConstructorUsedError;

  /// Serializes this StorageInfo to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of StorageInfo
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $StorageInfoCopyWith<StorageInfo> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $StorageInfoCopyWith<$Res> {
  factory $StorageInfoCopyWith(
          StorageInfo value, $Res Function(StorageInfo) then) =
      _$StorageInfoCopyWithImpl<$Res, StorageInfo>;
  @useResult
  $Res call(
      {@JsonKey(name: 'total_size') int totalBytes,
      @JsonKey(name: 'used_size') int usedBytes,
      @JsonKey(name: 'free_size') int freeBytes,
      @JsonKey(name: 'video_bytes') int videoBytes,
      @JsonKey(name: 'audio_bytes') int audioBytes,
      @JsonKey(name: 'telemetry_bytes') int telemetryBytes,
      @JsonKey(name: 'syslog_bytes') int syslogBytes});
}

/// @nodoc
class _$StorageInfoCopyWithImpl<$Res, $Val extends StorageInfo>
    implements $StorageInfoCopyWith<$Res> {
  _$StorageInfoCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of StorageInfo
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? totalBytes = null,
    Object? usedBytes = null,
    Object? freeBytes = null,
    Object? videoBytes = null,
    Object? audioBytes = null,
    Object? telemetryBytes = null,
    Object? syslogBytes = null,
  }) {
    return _then(_value.copyWith(
      totalBytes: null == totalBytes
          ? _value.totalBytes
          : totalBytes // ignore: cast_nullable_to_non_nullable
              as int,
      usedBytes: null == usedBytes
          ? _value.usedBytes
          : usedBytes // ignore: cast_nullable_to_non_nullable
              as int,
      freeBytes: null == freeBytes
          ? _value.freeBytes
          : freeBytes // ignore: cast_nullable_to_non_nullable
              as int,
      videoBytes: null == videoBytes
          ? _value.videoBytes
          : videoBytes // ignore: cast_nullable_to_non_nullable
              as int,
      audioBytes: null == audioBytes
          ? _value.audioBytes
          : audioBytes // ignore: cast_nullable_to_non_nullable
              as int,
      telemetryBytes: null == telemetryBytes
          ? _value.telemetryBytes
          : telemetryBytes // ignore: cast_nullable_to_non_nullable
              as int,
      syslogBytes: null == syslogBytes
          ? _value.syslogBytes
          : syslogBytes // ignore: cast_nullable_to_non_nullable
              as int,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$StorageInfoImplCopyWith<$Res>
    implements $StorageInfoCopyWith<$Res> {
  factory _$$StorageInfoImplCopyWith(
          _$StorageInfoImpl value, $Res Function(_$StorageInfoImpl) then) =
      __$$StorageInfoImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'total_size') int totalBytes,
      @JsonKey(name: 'used_size') int usedBytes,
      @JsonKey(name: 'free_size') int freeBytes,
      @JsonKey(name: 'video_bytes') int videoBytes,
      @JsonKey(name: 'audio_bytes') int audioBytes,
      @JsonKey(name: 'telemetry_bytes') int telemetryBytes,
      @JsonKey(name: 'syslog_bytes') int syslogBytes});
}

/// @nodoc
class __$$StorageInfoImplCopyWithImpl<$Res>
    extends _$StorageInfoCopyWithImpl<$Res, _$StorageInfoImpl>
    implements _$$StorageInfoImplCopyWith<$Res> {
  __$$StorageInfoImplCopyWithImpl(
      _$StorageInfoImpl _value, $Res Function(_$StorageInfoImpl) _then)
      : super(_value, _then);

  /// Create a copy of StorageInfo
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? totalBytes = null,
    Object? usedBytes = null,
    Object? freeBytes = null,
    Object? videoBytes = null,
    Object? audioBytes = null,
    Object? telemetryBytes = null,
    Object? syslogBytes = null,
  }) {
    return _then(_$StorageInfoImpl(
      totalBytes: null == totalBytes
          ? _value.totalBytes
          : totalBytes // ignore: cast_nullable_to_non_nullable
              as int,
      usedBytes: null == usedBytes
          ? _value.usedBytes
          : usedBytes // ignore: cast_nullable_to_non_nullable
              as int,
      freeBytes: null == freeBytes
          ? _value.freeBytes
          : freeBytes // ignore: cast_nullable_to_non_nullable
              as int,
      videoBytes: null == videoBytes
          ? _value.videoBytes
          : videoBytes // ignore: cast_nullable_to_non_nullable
              as int,
      audioBytes: null == audioBytes
          ? _value.audioBytes
          : audioBytes // ignore: cast_nullable_to_non_nullable
              as int,
      telemetryBytes: null == telemetryBytes
          ? _value.telemetryBytes
          : telemetryBytes // ignore: cast_nullable_to_non_nullable
              as int,
      syslogBytes: null == syslogBytes
          ? _value.syslogBytes
          : syslogBytes // ignore: cast_nullable_to_non_nullable
              as int,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$StorageInfoImpl implements _StorageInfo {
  const _$StorageInfoImpl(
      {@JsonKey(name: 'total_size') required this.totalBytes,
      @JsonKey(name: 'used_size') required this.usedBytes,
      @JsonKey(name: 'free_size') required this.freeBytes,
      @JsonKey(name: 'video_bytes') this.videoBytes = 0,
      @JsonKey(name: 'audio_bytes') this.audioBytes = 0,
      @JsonKey(name: 'telemetry_bytes') this.telemetryBytes = 0,
      @JsonKey(name: 'syslog_bytes') this.syslogBytes = 0});

  factory _$StorageInfoImpl.fromJson(Map<String, dynamic> json) =>
      _$$StorageInfoImplFromJson(json);

  @override
  @JsonKey(name: 'total_size')
  final int totalBytes;
  @override
  @JsonKey(name: 'used_size')
  final int usedBytes;
  @override
  @JsonKey(name: 'free_size')
  final int freeBytes;
  @override
  @JsonKey(name: 'video_bytes')
  final int videoBytes;
  @override
  @JsonKey(name: 'audio_bytes')
  final int audioBytes;
  @override
  @JsonKey(name: 'telemetry_bytes')
  final int telemetryBytes;
  @override
  @JsonKey(name: 'syslog_bytes')
  final int syslogBytes;

  @override
  String toString() {
    return 'StorageInfo(totalBytes: $totalBytes, usedBytes: $usedBytes, freeBytes: $freeBytes, videoBytes: $videoBytes, audioBytes: $audioBytes, telemetryBytes: $telemetryBytes, syslogBytes: $syslogBytes)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$StorageInfoImpl &&
            (identical(other.totalBytes, totalBytes) ||
                other.totalBytes == totalBytes) &&
            (identical(other.usedBytes, usedBytes) ||
                other.usedBytes == usedBytes) &&
            (identical(other.freeBytes, freeBytes) ||
                other.freeBytes == freeBytes) &&
            (identical(other.videoBytes, videoBytes) ||
                other.videoBytes == videoBytes) &&
            (identical(other.audioBytes, audioBytes) ||
                other.audioBytes == audioBytes) &&
            (identical(other.telemetryBytes, telemetryBytes) ||
                other.telemetryBytes == telemetryBytes) &&
            (identical(other.syslogBytes, syslogBytes) ||
                other.syslogBytes == syslogBytes));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(runtimeType, totalBytes, usedBytes, freeBytes,
      videoBytes, audioBytes, telemetryBytes, syslogBytes);

  /// Create a copy of StorageInfo
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$StorageInfoImplCopyWith<_$StorageInfoImpl> get copyWith =>
      __$$StorageInfoImplCopyWithImpl<_$StorageInfoImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$StorageInfoImplToJson(
      this,
    );
  }
}

abstract class _StorageInfo implements StorageInfo {
  const factory _StorageInfo(
          {@JsonKey(name: 'total_size') required final int totalBytes,
          @JsonKey(name: 'used_size') required final int usedBytes,
          @JsonKey(name: 'free_size') required final int freeBytes,
          @JsonKey(name: 'video_bytes') final int videoBytes,
          @JsonKey(name: 'audio_bytes') final int audioBytes,
          @JsonKey(name: 'telemetry_bytes') final int telemetryBytes,
          @JsonKey(name: 'syslog_bytes') final int syslogBytes}) =
      _$StorageInfoImpl;

  factory _StorageInfo.fromJson(Map<String, dynamic> json) =
      _$StorageInfoImpl.fromJson;

  @override
  @JsonKey(name: 'total_size')
  int get totalBytes;
  @override
  @JsonKey(name: 'used_size')
  int get usedBytes;
  @override
  @JsonKey(name: 'free_size')
  int get freeBytes;
  @override
  @JsonKey(name: 'video_bytes')
  int get videoBytes;
  @override
  @JsonKey(name: 'audio_bytes')
  int get audioBytes;
  @override
  @JsonKey(name: 'telemetry_bytes')
  int get telemetryBytes;
  @override
  @JsonKey(name: 'syslog_bytes')
  int get syslogBytes;

  /// Create a copy of StorageInfo
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$StorageInfoImplCopyWith<_$StorageInfoImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
