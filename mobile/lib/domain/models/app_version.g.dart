// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'app_version.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$AppVersionImpl _$$AppVersionImplFromJson(Map<String, dynamic> json) =>
    _$AppVersionImpl(
      version: json['version'] as String,
      build: (json['build'] as num).toInt(),
      minBuild: (json['min_build'] as num?)?.toInt() ?? 1,
      sizeMb: (json['size_mb'] as num?)?.toDouble() ?? 0,
      releaseNotes: json['release_notes'] as String? ?? '',
      apkUrl: json['apk_url'] as String? ?? '',
    );

Map<String, dynamic> _$$AppVersionImplToJson(_$AppVersionImpl instance) =>
    <String, dynamic>{
      'version': instance.version,
      'build': instance.build,
      'min_build': instance.minBuild,
      'size_mb': instance.sizeMb,
      'release_notes': instance.releaseNotes,
      'apk_url': instance.apkUrl,
    };
