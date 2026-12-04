// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'export_file.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

ExportFile _$ExportFileFromJson(Map<String, dynamic> json) {
  return _ExportFile.fromJson(json);
}

/// @nodoc
mixin _$ExportFile {
  @JsonKey(name: 'name')
  String get filename => throw _privateConstructorUsedError;
  @JsonKey(name: 'size_bytes')
  int get sizeBytes => throw _privateConstructorUsedError;
  @JsonKey(name: 'size_mb')
  double get sizeMb => throw _privateConstructorUsedError;
  int get mtime => throw _privateConstructorUsedError;

  /// Serializes this ExportFile to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of ExportFile
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $ExportFileCopyWith<ExportFile> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $ExportFileCopyWith<$Res> {
  factory $ExportFileCopyWith(
          ExportFile value, $Res Function(ExportFile) then) =
      _$ExportFileCopyWithImpl<$Res, ExportFile>;
  @useResult
  $Res call(
      {@JsonKey(name: 'name') String filename,
      @JsonKey(name: 'size_bytes') int sizeBytes,
      @JsonKey(name: 'size_mb') double sizeMb,
      int mtime});
}

/// @nodoc
class _$ExportFileCopyWithImpl<$Res, $Val extends ExportFile>
    implements $ExportFileCopyWith<$Res> {
  _$ExportFileCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of ExportFile
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? filename = null,
    Object? sizeBytes = null,
    Object? sizeMb = null,
    Object? mtime = null,
  }) {
    return _then(_value.copyWith(
      filename: null == filename
          ? _value.filename
          : filename // ignore: cast_nullable_to_non_nullable
              as String,
      sizeBytes: null == sizeBytes
          ? _value.sizeBytes
          : sizeBytes // ignore: cast_nullable_to_non_nullable
              as int,
      sizeMb: null == sizeMb
          ? _value.sizeMb
          : sizeMb // ignore: cast_nullable_to_non_nullable
              as double,
      mtime: null == mtime
          ? _value.mtime
          : mtime // ignore: cast_nullable_to_non_nullable
              as int,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$ExportFileImplCopyWith<$Res>
    implements $ExportFileCopyWith<$Res> {
  factory _$$ExportFileImplCopyWith(
          _$ExportFileImpl value, $Res Function(_$ExportFileImpl) then) =
      __$$ExportFileImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'name') String filename,
      @JsonKey(name: 'size_bytes') int sizeBytes,
      @JsonKey(name: 'size_mb') double sizeMb,
      int mtime});
}

/// @nodoc
class __$$ExportFileImplCopyWithImpl<$Res>
    extends _$ExportFileCopyWithImpl<$Res, _$ExportFileImpl>
    implements _$$ExportFileImplCopyWith<$Res> {
  __$$ExportFileImplCopyWithImpl(
      _$ExportFileImpl _value, $Res Function(_$ExportFileImpl) _then)
      : super(_value, _then);

  /// Create a copy of ExportFile
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? filename = null,
    Object? sizeBytes = null,
    Object? sizeMb = null,
    Object? mtime = null,
  }) {
    return _then(_$ExportFileImpl(
      filename: null == filename
          ? _value.filename
          : filename // ignore: cast_nullable_to_non_nullable
              as String,
      sizeBytes: null == sizeBytes
          ? _value.sizeBytes
          : sizeBytes // ignore: cast_nullable_to_non_nullable
              as int,
      sizeMb: null == sizeMb
          ? _value.sizeMb
          : sizeMb // ignore: cast_nullable_to_non_nullable
              as double,
      mtime: null == mtime
          ? _value.mtime
          : mtime // ignore: cast_nullable_to_non_nullable
              as int,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$ExportFileImpl extends _ExportFile {
  const _$ExportFileImpl(
      {@JsonKey(name: 'name') required this.filename,
      @JsonKey(name: 'size_bytes') this.sizeBytes = 0,
      @JsonKey(name: 'size_mb') this.sizeMb = 0,
      this.mtime = 0})
      : super._();

  factory _$ExportFileImpl.fromJson(Map<String, dynamic> json) =>
      _$$ExportFileImplFromJson(json);

  @override
  @JsonKey(name: 'name')
  final String filename;
  @override
  @JsonKey(name: 'size_bytes')
  final int sizeBytes;
  @override
  @JsonKey(name: 'size_mb')
  final double sizeMb;
  @override
  @JsonKey()
  final int mtime;

  @override
  String toString() {
    return 'ExportFile(filename: $filename, sizeBytes: $sizeBytes, sizeMb: $sizeMb, mtime: $mtime)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$ExportFileImpl &&
            (identical(other.filename, filename) ||
                other.filename == filename) &&
            (identical(other.sizeBytes, sizeBytes) ||
                other.sizeBytes == sizeBytes) &&
            (identical(other.sizeMb, sizeMb) || other.sizeMb == sizeMb) &&
            (identical(other.mtime, mtime) || other.mtime == mtime));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode =>
      Object.hash(runtimeType, filename, sizeBytes, sizeMb, mtime);

  /// Create a copy of ExportFile
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$ExportFileImplCopyWith<_$ExportFileImpl> get copyWith =>
      __$$ExportFileImplCopyWithImpl<_$ExportFileImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$ExportFileImplToJson(
      this,
    );
  }
}

abstract class _ExportFile extends ExportFile {
  const factory _ExportFile(
      {@JsonKey(name: 'name') required final String filename,
      @JsonKey(name: 'size_bytes') final int sizeBytes,
      @JsonKey(name: 'size_mb') final double sizeMb,
      final int mtime}) = _$ExportFileImpl;
  const _ExportFile._() : super._();

  factory _ExportFile.fromJson(Map<String, dynamic> json) =
      _$ExportFileImpl.fromJson;

  @override
  @JsonKey(name: 'name')
  String get filename;
  @override
  @JsonKey(name: 'size_bytes')
  int get sizeBytes;
  @override
  @JsonKey(name: 'size_mb')
  double get sizeMb;
  @override
  int get mtime;

  /// Create a copy of ExportFile
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$ExportFileImplCopyWith<_$ExportFileImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
