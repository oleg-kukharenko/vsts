// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'export_file.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$ExportFileImpl _$$ExportFileImplFromJson(Map<String, dynamic> json) =>
    _$ExportFileImpl(
      filename: json['name'] as String,
      sizeBytes: (json['size_bytes'] as num?)?.toInt() ?? 0,
      sizeMb: (json['size_mb'] as num?)?.toDouble() ?? 0,
      mtime: (json['mtime'] as num?)?.toInt() ?? 0,
    );

Map<String, dynamic> _$$ExportFileImplToJson(_$ExportFileImpl instance) =>
    <String, dynamic>{
      'name': instance.filename,
      'size_bytes': instance.sizeBytes,
      'size_mb': instance.sizeMb,
      'mtime': instance.mtime,
    };
