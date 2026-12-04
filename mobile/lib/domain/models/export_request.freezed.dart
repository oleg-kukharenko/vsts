// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'export_request.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

ExportRequest _$ExportRequestFromJson(Map<String, dynamic> json) {
  return _ExportRequest.fromJson(json);
}

/// @nodoc
mixin _$ExportRequest {
  int get camera => throw _privateConstructorUsedError;
  @JsonKey(name: 'start_time')
  int get startTime => throw _privateConstructorUsedError;
  @JsonKey(name: 'end_time')
  int get endTime => throw _privateConstructorUsedError;
  String get codec => throw _privateConstructorUsedError;

  /// Serializes this ExportRequest to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of ExportRequest
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $ExportRequestCopyWith<ExportRequest> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $ExportRequestCopyWith<$Res> {
  factory $ExportRequestCopyWith(
          ExportRequest value, $Res Function(ExportRequest) then) =
      _$ExportRequestCopyWithImpl<$Res, ExportRequest>;
  @useResult
  $Res call(
      {int camera,
      @JsonKey(name: 'start_time') int startTime,
      @JsonKey(name: 'end_time') int endTime,
      String codec});
}

/// @nodoc
class _$ExportRequestCopyWithImpl<$Res, $Val extends ExportRequest>
    implements $ExportRequestCopyWith<$Res> {
  _$ExportRequestCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of ExportRequest
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? camera = null,
    Object? startTime = null,
    Object? endTime = null,
    Object? codec = null,
  }) {
    return _then(_value.copyWith(
      camera: null == camera
          ? _value.camera
          : camera // ignore: cast_nullable_to_non_nullable
              as int,
      startTime: null == startTime
          ? _value.startTime
          : startTime // ignore: cast_nullable_to_non_nullable
              as int,
      endTime: null == endTime
          ? _value.endTime
          : endTime // ignore: cast_nullable_to_non_nullable
              as int,
      codec: null == codec
          ? _value.codec
          : codec // ignore: cast_nullable_to_non_nullable
              as String,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$ExportRequestImplCopyWith<$Res>
    implements $ExportRequestCopyWith<$Res> {
  factory _$$ExportRequestImplCopyWith(
          _$ExportRequestImpl value, $Res Function(_$ExportRequestImpl) then) =
      __$$ExportRequestImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {int camera,
      @JsonKey(name: 'start_time') int startTime,
      @JsonKey(name: 'end_time') int endTime,
      String codec});
}

/// @nodoc
class __$$ExportRequestImplCopyWithImpl<$Res>
    extends _$ExportRequestCopyWithImpl<$Res, _$ExportRequestImpl>
    implements _$$ExportRequestImplCopyWith<$Res> {
  __$$ExportRequestImplCopyWithImpl(
      _$ExportRequestImpl _value, $Res Function(_$ExportRequestImpl) _then)
      : super(_value, _then);

  /// Create a copy of ExportRequest
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? camera = null,
    Object? startTime = null,
    Object? endTime = null,
    Object? codec = null,
  }) {
    return _then(_$ExportRequestImpl(
      camera: null == camera
          ? _value.camera
          : camera // ignore: cast_nullable_to_non_nullable
              as int,
      startTime: null == startTime
          ? _value.startTime
          : startTime // ignore: cast_nullable_to_non_nullable
              as int,
      endTime: null == endTime
          ? _value.endTime
          : endTime // ignore: cast_nullable_to_non_nullable
              as int,
      codec: null == codec
          ? _value.codec
          : codec // ignore: cast_nullable_to_non_nullable
              as String,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$ExportRequestImpl implements _ExportRequest {
  const _$ExportRequestImpl(
      {required this.camera,
      @JsonKey(name: 'start_time') required this.startTime,
      @JsonKey(name: 'end_time') required this.endTime,
      required this.codec});

  factory _$ExportRequestImpl.fromJson(Map<String, dynamic> json) =>
      _$$ExportRequestImplFromJson(json);

  @override
  final int camera;
  @override
  @JsonKey(name: 'start_time')
  final int startTime;
  @override
  @JsonKey(name: 'end_time')
  final int endTime;
  @override
  final String codec;

  @override
  String toString() {
    return 'ExportRequest(camera: $camera, startTime: $startTime, endTime: $endTime, codec: $codec)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$ExportRequestImpl &&
            (identical(other.camera, camera) || other.camera == camera) &&
            (identical(other.startTime, startTime) ||
                other.startTime == startTime) &&
            (identical(other.endTime, endTime) || other.endTime == endTime) &&
            (identical(other.codec, codec) || other.codec == codec));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode =>
      Object.hash(runtimeType, camera, startTime, endTime, codec);

  /// Create a copy of ExportRequest
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$ExportRequestImplCopyWith<_$ExportRequestImpl> get copyWith =>
      __$$ExportRequestImplCopyWithImpl<_$ExportRequestImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$ExportRequestImplToJson(
      this,
    );
  }
}

abstract class _ExportRequest implements ExportRequest {
  const factory _ExportRequest(
      {required final int camera,
      @JsonKey(name: 'start_time') required final int startTime,
      @JsonKey(name: 'end_time') required final int endTime,
      required final String codec}) = _$ExportRequestImpl;

  factory _ExportRequest.fromJson(Map<String, dynamic> json) =
      _$ExportRequestImpl.fromJson;

  @override
  int get camera;
  @override
  @JsonKey(name: 'start_time')
  int get startTime;
  @override
  @JsonKey(name: 'end_time')
  int get endTime;
  @override
  String get codec;

  /// Create a copy of ExportRequest
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$ExportRequestImplCopyWith<_$ExportRequestImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
