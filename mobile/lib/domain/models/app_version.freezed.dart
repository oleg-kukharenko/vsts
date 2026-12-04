// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'app_version.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

AppVersion _$AppVersionFromJson(Map<String, dynamic> json) {
  return _AppVersion.fromJson(json);
}

/// @nodoc
mixin _$AppVersion {
  String get version => throw _privateConstructorUsedError;
  int get build => throw _privateConstructorUsedError;
  @JsonKey(name: 'min_build')
  int get minBuild => throw _privateConstructorUsedError;
  @JsonKey(name: 'size_mb')
  double get sizeMb => throw _privateConstructorUsedError;
  @JsonKey(name: 'release_notes')
  String get releaseNotes => throw _privateConstructorUsedError;
  @JsonKey(name: 'apk_url')
  String get apkUrl => throw _privateConstructorUsedError;

  /// Serializes this AppVersion to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of AppVersion
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $AppVersionCopyWith<AppVersion> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $AppVersionCopyWith<$Res> {
  factory $AppVersionCopyWith(
          AppVersion value, $Res Function(AppVersion) then) =
      _$AppVersionCopyWithImpl<$Res, AppVersion>;
  @useResult
  $Res call(
      {String version,
      int build,
      @JsonKey(name: 'min_build') int minBuild,
      @JsonKey(name: 'size_mb') double sizeMb,
      @JsonKey(name: 'release_notes') String releaseNotes,
      @JsonKey(name: 'apk_url') String apkUrl});
}

/// @nodoc
class _$AppVersionCopyWithImpl<$Res, $Val extends AppVersion>
    implements $AppVersionCopyWith<$Res> {
  _$AppVersionCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of AppVersion
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? version = null,
    Object? build = null,
    Object? minBuild = null,
    Object? sizeMb = null,
    Object? releaseNotes = null,
    Object? apkUrl = null,
  }) {
    return _then(_value.copyWith(
      version: null == version
          ? _value.version
          : version // ignore: cast_nullable_to_non_nullable
              as String,
      build: null == build
          ? _value.build
          : build // ignore: cast_nullable_to_non_nullable
              as int,
      minBuild: null == minBuild
          ? _value.minBuild
          : minBuild // ignore: cast_nullable_to_non_nullable
              as int,
      sizeMb: null == sizeMb
          ? _value.sizeMb
          : sizeMb // ignore: cast_nullable_to_non_nullable
              as double,
      releaseNotes: null == releaseNotes
          ? _value.releaseNotes
          : releaseNotes // ignore: cast_nullable_to_non_nullable
              as String,
      apkUrl: null == apkUrl
          ? _value.apkUrl
          : apkUrl // ignore: cast_nullable_to_non_nullable
              as String,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$AppVersionImplCopyWith<$Res>
    implements $AppVersionCopyWith<$Res> {
  factory _$$AppVersionImplCopyWith(
          _$AppVersionImpl value, $Res Function(_$AppVersionImpl) then) =
      __$$AppVersionImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {String version,
      int build,
      @JsonKey(name: 'min_build') int minBuild,
      @JsonKey(name: 'size_mb') double sizeMb,
      @JsonKey(name: 'release_notes') String releaseNotes,
      @JsonKey(name: 'apk_url') String apkUrl});
}

/// @nodoc
class __$$AppVersionImplCopyWithImpl<$Res>
    extends _$AppVersionCopyWithImpl<$Res, _$AppVersionImpl>
    implements _$$AppVersionImplCopyWith<$Res> {
  __$$AppVersionImplCopyWithImpl(
      _$AppVersionImpl _value, $Res Function(_$AppVersionImpl) _then)
      : super(_value, _then);

  /// Create a copy of AppVersion
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? version = null,
    Object? build = null,
    Object? minBuild = null,
    Object? sizeMb = null,
    Object? releaseNotes = null,
    Object? apkUrl = null,
  }) {
    return _then(_$AppVersionImpl(
      version: null == version
          ? _value.version
          : version // ignore: cast_nullable_to_non_nullable
              as String,
      build: null == build
          ? _value.build
          : build // ignore: cast_nullable_to_non_nullable
              as int,
      minBuild: null == minBuild
          ? _value.minBuild
          : minBuild // ignore: cast_nullable_to_non_nullable
              as int,
      sizeMb: null == sizeMb
          ? _value.sizeMb
          : sizeMb // ignore: cast_nullable_to_non_nullable
              as double,
      releaseNotes: null == releaseNotes
          ? _value.releaseNotes
          : releaseNotes // ignore: cast_nullable_to_non_nullable
              as String,
      apkUrl: null == apkUrl
          ? _value.apkUrl
          : apkUrl // ignore: cast_nullable_to_non_nullable
              as String,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$AppVersionImpl implements _AppVersion {
  const _$AppVersionImpl(
      {required this.version,
      required this.build,
      @JsonKey(name: 'min_build') this.minBuild = 1,
      @JsonKey(name: 'size_mb') this.sizeMb = 0,
      @JsonKey(name: 'release_notes') this.releaseNotes = '',
      @JsonKey(name: 'apk_url') this.apkUrl = ''});

  factory _$AppVersionImpl.fromJson(Map<String, dynamic> json) =>
      _$$AppVersionImplFromJson(json);

  @override
  final String version;
  @override
  final int build;
  @override
  @JsonKey(name: 'min_build')
  final int minBuild;
  @override
  @JsonKey(name: 'size_mb')
  final double sizeMb;
  @override
  @JsonKey(name: 'release_notes')
  final String releaseNotes;
  @override
  @JsonKey(name: 'apk_url')
  final String apkUrl;

  @override
  String toString() {
    return 'AppVersion(version: $version, build: $build, minBuild: $minBuild, sizeMb: $sizeMb, releaseNotes: $releaseNotes, apkUrl: $apkUrl)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$AppVersionImpl &&
            (identical(other.version, version) || other.version == version) &&
            (identical(other.build, build) || other.build == build) &&
            (identical(other.minBuild, minBuild) ||
                other.minBuild == minBuild) &&
            (identical(other.sizeMb, sizeMb) || other.sizeMb == sizeMb) &&
            (identical(other.releaseNotes, releaseNotes) ||
                other.releaseNotes == releaseNotes) &&
            (identical(other.apkUrl, apkUrl) || other.apkUrl == apkUrl));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(
      runtimeType, version, build, minBuild, sizeMb, releaseNotes, apkUrl);

  /// Create a copy of AppVersion
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$AppVersionImplCopyWith<_$AppVersionImpl> get copyWith =>
      __$$AppVersionImplCopyWithImpl<_$AppVersionImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$AppVersionImplToJson(
      this,
    );
  }
}

abstract class _AppVersion implements AppVersion {
  const factory _AppVersion(
      {required final String version,
      required final int build,
      @JsonKey(name: 'min_build') final int minBuild,
      @JsonKey(name: 'size_mb') final double sizeMb,
      @JsonKey(name: 'release_notes') final String releaseNotes,
      @JsonKey(name: 'apk_url') final String apkUrl}) = _$AppVersionImpl;

  factory _AppVersion.fromJson(Map<String, dynamic> json) =
      _$AppVersionImpl.fromJson;

  @override
  String get version;
  @override
  int get build;
  @override
  @JsonKey(name: 'min_build')
  int get minBuild;
  @override
  @JsonKey(name: 'size_mb')
  double get sizeMb;
  @override
  @JsonKey(name: 'release_notes')
  String get releaseNotes;
  @override
  @JsonKey(name: 'apk_url')
  String get apkUrl;

  /// Create a copy of AppVersion
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$AppVersionImplCopyWith<_$AppVersionImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
