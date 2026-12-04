// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'drm_log_entry.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

DrmLogEntry _$DrmLogEntryFromJson(Map<String, dynamic> json) {
  return _DrmLogEntry.fromJson(json);
}

/// @nodoc
mixin _$DrmLogEntry {
  double get timestamp => throw _privateConstructorUsedError;
  String get message => throw _privateConstructorUsedError;

  /// Serializes this DrmLogEntry to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of DrmLogEntry
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $DrmLogEntryCopyWith<DrmLogEntry> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $DrmLogEntryCopyWith<$Res> {
  factory $DrmLogEntryCopyWith(
          DrmLogEntry value, $Res Function(DrmLogEntry) then) =
      _$DrmLogEntryCopyWithImpl<$Res, DrmLogEntry>;
  @useResult
  $Res call({double timestamp, String message});
}

/// @nodoc
class _$DrmLogEntryCopyWithImpl<$Res, $Val extends DrmLogEntry>
    implements $DrmLogEntryCopyWith<$Res> {
  _$DrmLogEntryCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of DrmLogEntry
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? timestamp = null,
    Object? message = null,
  }) {
    return _then(_value.copyWith(
      timestamp: null == timestamp
          ? _value.timestamp
          : timestamp // ignore: cast_nullable_to_non_nullable
              as double,
      message: null == message
          ? _value.message
          : message // ignore: cast_nullable_to_non_nullable
              as String,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$DrmLogEntryImplCopyWith<$Res>
    implements $DrmLogEntryCopyWith<$Res> {
  factory _$$DrmLogEntryImplCopyWith(
          _$DrmLogEntryImpl value, $Res Function(_$DrmLogEntryImpl) then) =
      __$$DrmLogEntryImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call({double timestamp, String message});
}

/// @nodoc
class __$$DrmLogEntryImplCopyWithImpl<$Res>
    extends _$DrmLogEntryCopyWithImpl<$Res, _$DrmLogEntryImpl>
    implements _$$DrmLogEntryImplCopyWith<$Res> {
  __$$DrmLogEntryImplCopyWithImpl(
      _$DrmLogEntryImpl _value, $Res Function(_$DrmLogEntryImpl) _then)
      : super(_value, _then);

  /// Create a copy of DrmLogEntry
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? timestamp = null,
    Object? message = null,
  }) {
    return _then(_$DrmLogEntryImpl(
      timestamp: null == timestamp
          ? _value.timestamp
          : timestamp // ignore: cast_nullable_to_non_nullable
              as double,
      message: null == message
          ? _value.message
          : message // ignore: cast_nullable_to_non_nullable
              as String,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$DrmLogEntryImpl implements _DrmLogEntry {
  const _$DrmLogEntryImpl({this.timestamp = 0, this.message = ''});

  factory _$DrmLogEntryImpl.fromJson(Map<String, dynamic> json) =>
      _$$DrmLogEntryImplFromJson(json);

  @override
  @JsonKey()
  final double timestamp;
  @override
  @JsonKey()
  final String message;

  @override
  String toString() {
    return 'DrmLogEntry(timestamp: $timestamp, message: $message)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$DrmLogEntryImpl &&
            (identical(other.timestamp, timestamp) ||
                other.timestamp == timestamp) &&
            (identical(other.message, message) || other.message == message));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(runtimeType, timestamp, message);

  /// Create a copy of DrmLogEntry
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$DrmLogEntryImplCopyWith<_$DrmLogEntryImpl> get copyWith =>
      __$$DrmLogEntryImplCopyWithImpl<_$DrmLogEntryImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$DrmLogEntryImplToJson(
      this,
    );
  }
}

abstract class _DrmLogEntry implements DrmLogEntry {
  const factory _DrmLogEntry({final double timestamp, final String message}) =
      _$DrmLogEntryImpl;

  factory _DrmLogEntry.fromJson(Map<String, dynamic> json) =
      _$DrmLogEntryImpl.fromJson;

  @override
  double get timestamp;
  @override
  String get message;

  /// Create a copy of DrmLogEntry
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$DrmLogEntryImplCopyWith<_$DrmLogEntryImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
