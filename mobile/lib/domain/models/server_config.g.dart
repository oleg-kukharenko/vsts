// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'server_config.dart';

// **************************************************************************
// JsonSerializableGenerator
// **************************************************************************

_$ServerConfigImpl _$$ServerConfigImplFromJson(Map<String, dynamic> json) =>
    _$ServerConfigImpl(
      host: json['host'] as String,
      mqttPort: (json['mqttPort'] as num?)?.toInt() ?? 9001,
      username: json['username'] as String?,
      password: json['password'] as String?,
      apiToken: json['apiToken'] as String?,
    );

Map<String, dynamic> _$$ServerConfigImplToJson(_$ServerConfigImpl instance) =>
    <String, dynamic>{
      'host': instance.host,
      'mqttPort': instance.mqttPort,
      'username': instance.username,
      'password': instance.password,
      'apiToken': instance.apiToken,
    };
