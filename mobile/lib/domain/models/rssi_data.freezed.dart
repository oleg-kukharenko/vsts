// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'rssi_data.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

RssiData _$RssiDataFromJson(Map<String, dynamic> json) {
  return _RssiData.fromJson(json);
}

/// @nodoc
mixin _$RssiData {
  @JsonKey(name: 'rssi_dbm')
  int get rssiDbm => throw _privateConstructorUsedError;
  @JsonKey(name: 'signal_bars')
  int get signalBars => throw _privateConstructorUsedError;
  int get csq => throw _privateConstructorUsedError;

  /// Serializes this RssiData to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of RssiData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $RssiDataCopyWith<RssiData> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $RssiDataCopyWith<$Res> {
  factory $RssiDataCopyWith(RssiData value, $Res Function(RssiData) then) =
      _$RssiDataCopyWithImpl<$Res, RssiData>;
  @useResult
  $Res call(
      {@JsonKey(name: 'rssi_dbm') int rssiDbm,
      @JsonKey(name: 'signal_bars') int signalBars,
      int csq});
}

/// @nodoc
class _$RssiDataCopyWithImpl<$Res, $Val extends RssiData>
    implements $RssiDataCopyWith<$Res> {
  _$RssiDataCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of RssiData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? rssiDbm = null,
    Object? signalBars = null,
    Object? csq = null,
  }) {
    return _then(_value.copyWith(
      rssiDbm: null == rssiDbm
          ? _value.rssiDbm
          : rssiDbm // ignore: cast_nullable_to_non_nullable
              as int,
      signalBars: null == signalBars
          ? _value.signalBars
          : signalBars // ignore: cast_nullable_to_non_nullable
              as int,
      csq: null == csq
          ? _value.csq
          : csq // ignore: cast_nullable_to_non_nullable
              as int,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$RssiDataImplCopyWith<$Res>
    implements $RssiDataCopyWith<$Res> {
  factory _$$RssiDataImplCopyWith(
          _$RssiDataImpl value, $Res Function(_$RssiDataImpl) then) =
      __$$RssiDataImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'rssi_dbm') int rssiDbm,
      @JsonKey(name: 'signal_bars') int signalBars,
      int csq});
}

/// @nodoc
class __$$RssiDataImplCopyWithImpl<$Res>
    extends _$RssiDataCopyWithImpl<$Res, _$RssiDataImpl>
    implements _$$RssiDataImplCopyWith<$Res> {
  __$$RssiDataImplCopyWithImpl(
      _$RssiDataImpl _value, $Res Function(_$RssiDataImpl) _then)
      : super(_value, _then);

  /// Create a copy of RssiData
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? rssiDbm = null,
    Object? signalBars = null,
    Object? csq = null,
  }) {
    return _then(_$RssiDataImpl(
      rssiDbm: null == rssiDbm
          ? _value.rssiDbm
          : rssiDbm // ignore: cast_nullable_to_non_nullable
              as int,
      signalBars: null == signalBars
          ? _value.signalBars
          : signalBars // ignore: cast_nullable_to_non_nullable
              as int,
      csq: null == csq
          ? _value.csq
          : csq // ignore: cast_nullable_to_non_nullable
              as int,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$RssiDataImpl implements _RssiData {
  const _$RssiDataImpl(
      {@JsonKey(name: 'rssi_dbm') this.rssiDbm = 0,
      @JsonKey(name: 'signal_bars') this.signalBars = 0,
      this.csq = 0});

  factory _$RssiDataImpl.fromJson(Map<String, dynamic> json) =>
      _$$RssiDataImplFromJson(json);

  @override
  @JsonKey(name: 'rssi_dbm')
  final int rssiDbm;
  @override
  @JsonKey(name: 'signal_bars')
  final int signalBars;
  @override
  @JsonKey()
  final int csq;

  @override
  String toString() {
    return 'RssiData(rssiDbm: $rssiDbm, signalBars: $signalBars, csq: $csq)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$RssiDataImpl &&
            (identical(other.rssiDbm, rssiDbm) || other.rssiDbm == rssiDbm) &&
            (identical(other.signalBars, signalBars) ||
                other.signalBars == signalBars) &&
            (identical(other.csq, csq) || other.csq == csq));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(runtimeType, rssiDbm, signalBars, csq);

  /// Create a copy of RssiData
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$RssiDataImplCopyWith<_$RssiDataImpl> get copyWith =>
      __$$RssiDataImplCopyWithImpl<_$RssiDataImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$RssiDataImplToJson(
      this,
    );
  }
}

abstract class _RssiData implements RssiData {
  const factory _RssiData(
      {@JsonKey(name: 'rssi_dbm') final int rssiDbm,
      @JsonKey(name: 'signal_bars') final int signalBars,
      final int csq}) = _$RssiDataImpl;

  factory _RssiData.fromJson(Map<String, dynamic> json) =
      _$RssiDataImpl.fromJson;

  @override
  @JsonKey(name: 'rssi_dbm')
  int get rssiDbm;
  @override
  @JsonKey(name: 'signal_bars')
  int get signalBars;
  @override
  int get csq;

  /// Create a copy of RssiData
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$RssiDataImplCopyWith<_$RssiDataImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
