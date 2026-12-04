import 'package:freezed_annotation/freezed_annotation.dart';

part 'app_version.freezed.dart';
part 'app_version.g.dart';

@freezed
class AppVersion with _$AppVersion {
  const factory AppVersion({
    required String version,
    required int build,
    @JsonKey(name: 'min_build') @Default(1) int minBuild,
    @JsonKey(name: 'size_mb') @Default(0) double sizeMb,
    @JsonKey(name: 'release_notes') @Default('') String releaseNotes,
    @JsonKey(name: 'apk_url') @Default('') String apkUrl,
  }) = _AppVersion;

  factory AppVersion.fromJson(Map<String, dynamic> json) =>
      _$AppVersionFromJson(json);
}
