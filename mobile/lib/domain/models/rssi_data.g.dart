// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'rssi_data.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$RssiDataImpl _$$RssiDataImplFromJson(Map<String, dynamic> json) =>
    _$RssiDataImpl(
      rssiDbm: (json['rssi_dbm'] as num?)?.toInt() ?? 0,
      signalBars: (json['signal_bars'] as num?)?.toInt() ?? 0,
      csq: (json['csq'] as num?)?.toInt() ?? 0,
    );

Map<String, dynamic> _$$RssiDataImplToJson(_$RssiDataImpl instance) =>
    <String, dynamic>{
      'rssi_dbm': instance.rssiDbm,
      'signal_bars': instance.signalBars,
      'csq': instance.csq,
    };
