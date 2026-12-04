// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'export_result.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

ExportResult _$ExportResultFromJson(Map<String, dynamic> json) {
  return _ExportResult.fromJson(json);
}

/// @nodoc
mixin _$ExportResult {
  @JsonKey(name: 'request_id')
  String get requestId => throw _privateConstructorUsedError;
  String get status => throw _privateConstructorUsedError;
  @JsonKey(name: 'file_name')
  String get filename => throw _privateConstructorUsedError;
  @JsonKey(name: 'file_size_bytes')
  int get sizeBytes => throw _privateConstructorUsedError;
  @JsonKey(name: 'duration_sec')
  double get durationSec => throw _privateConstructorUsedError;
  @JsonKey(name: 'export_time_sec')
  double get exportTimeSec => throw _privateConstructorUsedError;
  @JsonKey(name: 'remote_path')
  String get remotePath => throw _privateConstructorUsedError;
  String? get error => throw _privateConstructorUsedError;

  /// Serializes this ExportResult to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of ExportResult
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $ExportResultCopyWith<ExportResult> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $ExportResultCopyWith<$Res> {
  factory $ExportResultCopyWith(
          ExportResult value, $Res Function(ExportResult) then) =
      _$ExportResultCopyWithImpl<$Res, ExportResult>;
  @useResult
  $Res call(
      {@JsonKey(name: 'request_id') String requestId,
      String status,
      @JsonKey(name: 'file_name') String filename,
      @JsonKey(name: 'file_size_bytes') int sizeBytes,
      @JsonKey(name: 'duration_sec') double durationSec,
      @JsonKey(name: 'export_time_sec') double exportTimeSec,
      @JsonKey(name: 'remote_path') String remotePath,
      String? error});
}

/// @nodoc
class _$ExportResultCopyWithImpl<$Res, $Val extends ExportResult>
    implements $ExportResultCopyWith<$Res> {
  _$ExportResultCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of ExportResult
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? requestId = null,
    Object? status = null,
    Object? filename = null,
    Object? sizeBytes = null,
    Object? durationSec = null,
    Object? exportTimeSec = null,
    Object? remotePath = null,
    Object? error = freezed,
  }) {
    return _then(_value.copyWith(
      requestId: null == requestId
          ? _value.requestId
          : requestId // ignore: cast_nullable_to_non_nullable
              as String,
      status: null == status
          ? _value.status
          : status // ignore: cast_nullable_to_non_nullable
              as String,
      filename: null == filename
          ? _value.filename
          : filename // ignore: cast_nullable_to_non_nullable
              as String,
      sizeBytes: null == sizeBytes
          ? _value.sizeBytes
          : sizeBytes // ignore: cast_nullable_to_non_nullable
              as int,
      durationSec: null == durationSec
          ? _value.durationSec
          : durationSec // ignore: cast_nullable_to_non_nullable
              as double,
      exportTimeSec: null == exportTimeSec
          ? _value.exportTimeSec
          : exportTimeSec // ignore: cast_nullable_to_non_nullable
              as double,
      remotePath: null == remotePath
          ? _value.remotePath
          : remotePath // ignore: cast_nullable_to_non_nullable
              as String,
      error: freezed == error
          ? _value.error
          : error // ignore: cast_nullable_to_non_nullable
              as String?,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$ExportResultImplCopyWith<$Res>
    implements $ExportResultCopyWith<$Res> {
  factory _$$ExportResultImplCopyWith(
          _$ExportResultImpl value, $Res Function(_$ExportResultImpl) then) =
      __$$ExportResultImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'request_id') String requestId,
      String status,
      @JsonKey(name: 'file_name') String filename,
      @JsonKey(name: 'file_size_bytes') int sizeBytes,
      @JsonKey(name: 'duration_sec') double durationSec,
      @JsonKey(name: 'export_time_sec') double exportTimeSec,
      @JsonKey(name: 'remote_path') String remotePath,
      String? error});
}

/// @nodoc
class __$$ExportResultImplCopyWithImpl<$Res>
    extends _$ExportResultCopyWithImpl<$Res, _$ExportResultImpl>
    implements _$$ExportResultImplCopyWith<$Res> {
  __$$ExportResultImplCopyWithImpl(
      _$ExportResultImpl _value, $Res Function(_$ExportResultImpl) _then)
      : super(_value, _then);

  /// Create a copy of ExportResult
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? requestId = null,
    Object? status = null,
    Object? filename = null,
    Object? sizeBytes = null,
    Object? durationSec = null,
    Object? exportTimeSec = null,
    Object? remotePath = null,
    Object? error = freezed,
  }) {
    return _then(_$ExportResultImpl(
      requestId: null == requestId
          ? _value.requestId
          : requestId // ignore: cast_nullable_to_non_nullable
              as String,
      status: null == status
          ? _value.status
          : status // ignore: cast_nullable_to_non_nullable
              as String,
      filename: null == filename
          ? _value.filename
          : filename // ignore: cast_nullable_to_non_nullable
              as String,
      sizeBytes: null == sizeBytes
          ? _value.sizeBytes
          : sizeBytes // ignore: cast_nullable_to_non_nullable
              as int,
      durationSec: null == durationSec
          ? _value.durationSec
          : durationSec // ignore: cast_nullable_to_non_nullable
              as double,
      exportTimeSec: null == exportTimeSec
          ? _value.exportTimeSec
          : exportTimeSec // ignore: cast_nullable_to_non_nullable
              as double,
      remotePath: null == remotePath
          ? _value.remotePath
          : remotePath // ignore: cast_nullable_to_non_nullable
              as String,
      error: freezed == error
          ? _value.error
          : error // ignore: cast_nullable_to_non_nullable
              as String?,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$ExportResultImpl implements _ExportResult {
  const _$ExportResultImpl(
      {@JsonKey(name: 'request_id') this.requestId = '',
      this.status = '',
      @JsonKey(name: 'file_name') this.filename = '',
      @JsonKey(name: 'file_size_bytes') this.sizeBytes = 0,
      @JsonKey(name: 'duration_sec') this.durationSec = 0,
      @JsonKey(name: 'export_time_sec') this.exportTimeSec = 0,
      @JsonKey(name: 'remote_path') this.remotePath = '',
      this.error});

  factory _$ExportResultImpl.fromJson(Map<String, dynamic> json) =>
      _$$ExportResultImplFromJson(json);

  @override
  @JsonKey(name: 'request_id')
  final String requestId;
  @override
  @JsonKey()
  final String status;
  @override
  @JsonKey(name: 'file_name')
  final String filename;
  @override
  @JsonKey(name: 'file_size_bytes')
  final int sizeBytes;
  @override
  @JsonKey(name: 'duration_sec')
  final double durationSec;
  @override
  @JsonKey(name: 'export_time_sec')
  final double exportTimeSec;
  @override
  @JsonKey(name: 'remote_path')
  final String remotePath;
  @override
  final String? error;

  @override
  String toString() {
    return 'ExportResult(requestId: $requestId, status: $status, filename: $filename, sizeBytes: $sizeBytes, durationSec: $durationSec, exportTimeSec: $exportTimeSec, remotePath: $remotePath, error: $error)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$ExportResultImpl &&
            (identical(other.requestId, requestId) ||
                other.requestId == requestId) &&
            (identical(other.status, status) || other.status == status) &&
            (identical(other.filename, filename) ||
                other.filename == filename) &&
            (identical(other.sizeBytes, sizeBytes) ||
                other.sizeBytes == sizeBytes) &&
            (identical(other.durationSec, durationSec) ||
                other.durationSec == durationSec) &&
            (identical(other.exportTimeSec, exportTimeSec) ||
                other.exportTimeSec == exportTimeSec) &&
            (identical(other.remotePath, remotePath) ||
                other.remotePath == remotePath) &&
            (identical(other.error, error) || other.error == error));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(runtimeType, requestId, status, filename,
      sizeBytes, durationSec, exportTimeSec, remotePath, error);

  /// Create a copy of ExportResult
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$ExportResultImplCopyWith<_$ExportResultImpl> get copyWith =>
      __$$ExportResultImplCopyWithImpl<_$ExportResultImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$ExportResultImplToJson(
      this,
    );
  }
}

abstract class _ExportResult implements ExportResult {
  const factory _ExportResult(
      {@JsonKey(name: 'request_id') final String requestId,
      final String status,
      @JsonKey(name: 'file_name') final String filename,
      @JsonKey(name: 'file_size_bytes') final int sizeBytes,
      @JsonKey(name: 'duration_sec') final double durationSec,
      @JsonKey(name: 'export_time_sec') final double exportTimeSec,
      @JsonKey(name: 'remote_path') final String remotePath,
      final String? error}) = _$ExportResultImpl;

  factory _ExportResult.fromJson(Map<String, dynamic> json) =
      _$ExportResultImpl.fromJson;

  @override
  @JsonKey(name: 'request_id')
  String get requestId;
  @override
  String get status;
  @override
  @JsonKey(name: 'file_name')
  String get filename;
  @override
  @JsonKey(name: 'file_size_bytes')
  int get sizeBytes;
  @override
  @JsonKey(name: 'duration_sec')
  double get durationSec;
  @override
  @JsonKey(name: 'export_time_sec')
  double get exportTimeSec;
  @override
  @JsonKey(name: 'remote_path')
  String get remotePath;
  @override
  String? get error;

  /// Create a copy of ExportResult
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$ExportResultImplCopyWith<_$ExportResultImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
