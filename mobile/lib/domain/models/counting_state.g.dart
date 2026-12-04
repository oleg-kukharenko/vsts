// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'counting_state.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$CountingStateImpl _$$CountingStateImplFromJson(Map<String, dynamic> json) =>
    _$CountingStateImpl(
      timestampUs: (json['timestamp_us'] as num).toInt(),
      frameNumber: (json['frame_number'] as num).toInt(),
      totalIn: (json['total_in'] as num).toInt(),
      totalOut: (json['total_out'] as num).toInt(),
      salonCount: (json['salon_count'] as num).toInt(),
      gtTotalIn: (json['gt_total_in'] as num).toInt(),
      gtTotalOut: (json['gt_total_out'] as num).toInt(),
      gtSalonCount: (json['gt_salon_count'] as num).toInt(),
      detectionRate: (json['detection_rate'] as num).toDouble(),
      accuracy: (json['accuracy'] as num).toDouble(),
      blobCount: (json['blob_count'] as num).toInt(),
      trackCount: (json['track_count'] as num).toInt(),
      inError: (json['in_error'] as num).toInt(),
      outError: (json['out_error'] as num).toInt(),
      fps: (json['fps'] as num).toDouble(),
    );

Map<String, dynamic> _$$CountingStateImplToJson(_$CountingStateImpl instance) =>
    <String, dynamic>{
      'timestamp_us': instance.timestampUs,
      'frame_number': instance.frameNumber,
      'total_in': instance.totalIn,
      'total_out': instance.totalOut,
      'salon_count': instance.salonCount,
      'gt_total_in': instance.gtTotalIn,
      'gt_total_out': instance.gtTotalOut,
      'gt_salon_count': instance.gtSalonCount,
      'detection_rate': instance.detectionRate,
      'accuracy': instance.accuracy,
      'blob_count': instance.blobCount,
      'track_count': instance.trackCount,
      'in_error': instance.inError,
      'out_error': instance.outError,
      'fps': instance.fps,
    };
