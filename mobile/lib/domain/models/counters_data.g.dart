// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'counters_data.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$CountersDataImpl _$$CountersDataImplFromJson(Map<String, dynamic> json) =>
    _$CountersDataImpl(
      videoBytesPerSec: (json['video_bytes_per_sec'] as num?)?.toDouble() ?? 0,
      audioBytesPerSec: (json['audio_bytes_per_sec'] as num?)?.toDouble() ?? 0,
      videoFramesWritten:
          (json['video_frames_written'] as num?)?.toDouble() ?? 0,
      videoFramesDropped:
          (json['video_frames_dropped'] as num?)?.toDouble() ?? 0,
    );

Map<String, dynamic> _$$CountersDataImplToJson(_$CountersDataImpl instance) =>
    <String, dynamic>{
      'video_bytes_per_sec': instance.videoBytesPerSec,
      'audio_bytes_per_sec': instance.audioBytesPerSec,
      'video_frames_written': instance.videoFramesWritten,
      'video_frames_dropped': instance.videoFramesDropped,
    };
