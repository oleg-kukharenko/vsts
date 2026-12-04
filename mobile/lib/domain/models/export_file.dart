import 'package:freezed_annotation/freezed_annotation.dart';

part 'export_file.freezed.dart';
part 'export_file.g.dart';

@freezed
class ExportFile with _$ExportFile {
  const factory ExportFile({
    @JsonKey(name: 'name') required String filename,
    @JsonKey(name: 'size_bytes') @Default(0) int sizeBytes,
    @JsonKey(name: 'size_mb') @Default(0) double sizeMb,
    @Default(0) int mtime,
  }) = _ExportFile;

  const ExportFile._();

  factory ExportFile.fromJson(Map<String, dynamic> json) =>
      _$ExportFileFromJson(json);

  String get mtimeFormatted {
    if (mtime == 0) return '';
    final dt = DateTime.fromMillisecondsSinceEpoch(mtime * 1000);
    return '${dt.day.toString().padLeft(2, '0')}.'
        '${dt.month.toString().padLeft(2, '0')} '
        '${dt.hour.toString().padLeft(2, '0')}:'
        '${dt.minute.toString().padLeft(2, '0')}';
  }
}
