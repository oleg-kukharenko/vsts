// coverage:ignore-file
// GENERATED CODE - DO NOT MODIFY BY HAND
// ignore_for_file: type=lint
// ignore_for_file: unused_element, deprecated_member_use, deprecated_member_use_from_same_package, use_function_type_syntax_for_parameters, unnecessary_const, avoid_init_to_null, invalid_override_different_default_values_named, prefer_expression_function_bodies, annotate_overrides, invalid_annotation_target, unnecessary_question_mark

part of 'counting_state.dart';

// **************************************************************************
// FreezedGenerator
// **************************************************************************

T _$identity<T>(T value) => value;

final _privateConstructorUsedError = UnsupportedError(
    'It seems like you constructed your class using `MyClass._()`. This constructor is only meant to be used by freezed and you are not supposed to need it nor use it.\nPlease check the documentation here for more information: https://github.com/rrousselGit/freezed#adding-getters-and-methods-to-our-models');

CountingState _$CountingStateFromJson(Map<String, dynamic> json) {
  return _CountingState.fromJson(json);
}

/// @nodoc
mixin _$CountingState {
  @JsonKey(name: 'timestamp_us')
  int get timestampUs => throw _privateConstructorUsedError;
  @JsonKey(name: 'frame_number')
  int get frameNumber => throw _privateConstructorUsedError;
  @JsonKey(name: 'total_in')
  int get totalIn => throw _privateConstructorUsedError;
  @JsonKey(name: 'total_out')
  int get totalOut => throw _privateConstructorUsedError;
  @JsonKey(name: 'salon_count')
  int get salonCount => throw _privateConstructorUsedError;
  @JsonKey(name: 'gt_total_in')
  int get gtTotalIn => throw _privateConstructorUsedError;
  @JsonKey(name: 'gt_total_out')
  int get gtTotalOut => throw _privateConstructorUsedError;
  @JsonKey(name: 'gt_salon_count')
  int get gtSalonCount => throw _privateConstructorUsedError;
  @JsonKey(name: 'detection_rate')
  double get detectionRate => throw _privateConstructorUsedError;
  double get accuracy => throw _privateConstructorUsedError;
  @JsonKey(name: 'blob_count')
  int get blobCount => throw _privateConstructorUsedError;
  @JsonKey(name: 'track_count')
  int get trackCount => throw _privateConstructorUsedError;
  @JsonKey(name: 'in_error')
  int get inError => throw _privateConstructorUsedError;
  @JsonKey(name: 'out_error')
  int get outError => throw _privateConstructorUsedError;
  double get fps => throw _privateConstructorUsedError;

  /// Serializes this CountingState to a JSON map.
  Map<String, dynamic> toJson() => throw _privateConstructorUsedError;

  /// Create a copy of CountingState
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  $CountingStateCopyWith<CountingState> get copyWith =>
      throw _privateConstructorUsedError;
}

/// @nodoc
abstract class $CountingStateCopyWith<$Res> {
  factory $CountingStateCopyWith(
          CountingState value, $Res Function(CountingState) then) =
      _$CountingStateCopyWithImpl<$Res, CountingState>;
  @useResult
  $Res call(
      {@JsonKey(name: 'timestamp_us') int timestampUs,
      @JsonKey(name: 'frame_number') int frameNumber,
      @JsonKey(name: 'total_in') int totalIn,
      @JsonKey(name: 'total_out') int totalOut,
      @JsonKey(name: 'salon_count') int salonCount,
      @JsonKey(name: 'gt_total_in') int gtTotalIn,
      @JsonKey(name: 'gt_total_out') int gtTotalOut,
      @JsonKey(name: 'gt_salon_count') int gtSalonCount,
      @JsonKey(name: 'detection_rate') double detectionRate,
      double accuracy,
      @JsonKey(name: 'blob_count') int blobCount,
      @JsonKey(name: 'track_count') int trackCount,
      @JsonKey(name: 'in_error') int inError,
      @JsonKey(name: 'out_error') int outError,
      double fps});
}

/// @nodoc
class _$CountingStateCopyWithImpl<$Res, $Val extends CountingState>
    implements $CountingStateCopyWith<$Res> {
  _$CountingStateCopyWithImpl(this._value, this._then);

  // ignore: unused_field
  final $Val _value;
  // ignore: unused_field
  final $Res Function($Val) _then;

  /// Create a copy of CountingState
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? timestampUs = null,
    Object? frameNumber = null,
    Object? totalIn = null,
    Object? totalOut = null,
    Object? salonCount = null,
    Object? gtTotalIn = null,
    Object? gtTotalOut = null,
    Object? gtSalonCount = null,
    Object? detectionRate = null,
    Object? accuracy = null,
    Object? blobCount = null,
    Object? trackCount = null,
    Object? inError = null,
    Object? outError = null,
    Object? fps = null,
  }) {
    return _then(_value.copyWith(
      timestampUs: null == timestampUs
          ? _value.timestampUs
          : timestampUs // ignore: cast_nullable_to_non_nullable
              as int,
      frameNumber: null == frameNumber
          ? _value.frameNumber
          : frameNumber // ignore: cast_nullable_to_non_nullable
              as int,
      totalIn: null == totalIn
          ? _value.totalIn
          : totalIn // ignore: cast_nullable_to_non_nullable
              as int,
      totalOut: null == totalOut
          ? _value.totalOut
          : totalOut // ignore: cast_nullable_to_non_nullable
              as int,
      salonCount: null == salonCount
          ? _value.salonCount
          : salonCount // ignore: cast_nullable_to_non_nullable
              as int,
      gtTotalIn: null == gtTotalIn
          ? _value.gtTotalIn
          : gtTotalIn // ignore: cast_nullable_to_non_nullable
              as int,
      gtTotalOut: null == gtTotalOut
          ? _value.gtTotalOut
          : gtTotalOut // ignore: cast_nullable_to_non_nullable
              as int,
      gtSalonCount: null == gtSalonCount
          ? _value.gtSalonCount
          : gtSalonCount // ignore: cast_nullable_to_non_nullable
              as int,
      detectionRate: null == detectionRate
          ? _value.detectionRate
          : detectionRate // ignore: cast_nullable_to_non_nullable
              as double,
      accuracy: null == accuracy
          ? _value.accuracy
          : accuracy // ignore: cast_nullable_to_non_nullable
              as double,
      blobCount: null == blobCount
          ? _value.blobCount
          : blobCount // ignore: cast_nullable_to_non_nullable
              as int,
      trackCount: null == trackCount
          ? _value.trackCount
          : trackCount // ignore: cast_nullable_to_non_nullable
              as int,
      inError: null == inError
          ? _value.inError
          : inError // ignore: cast_nullable_to_non_nullable
              as int,
      outError: null == outError
          ? _value.outError
          : outError // ignore: cast_nullable_to_non_nullable
              as int,
      fps: null == fps
          ? _value.fps
          : fps // ignore: cast_nullable_to_non_nullable
              as double,
    ) as $Val);
  }
}

/// @nodoc
abstract class _$$CountingStateImplCopyWith<$Res>
    implements $CountingStateCopyWith<$Res> {
  factory _$$CountingStateImplCopyWith(
          _$CountingStateImpl value, $Res Function(_$CountingStateImpl) then) =
      __$$CountingStateImplCopyWithImpl<$Res>;
  @override
  @useResult
  $Res call(
      {@JsonKey(name: 'timestamp_us') int timestampUs,
      @JsonKey(name: 'frame_number') int frameNumber,
      @JsonKey(name: 'total_in') int totalIn,
      @JsonKey(name: 'total_out') int totalOut,
      @JsonKey(name: 'salon_count') int salonCount,
      @JsonKey(name: 'gt_total_in') int gtTotalIn,
      @JsonKey(name: 'gt_total_out') int gtTotalOut,
      @JsonKey(name: 'gt_salon_count') int gtSalonCount,
      @JsonKey(name: 'detection_rate') double detectionRate,
      double accuracy,
      @JsonKey(name: 'blob_count') int blobCount,
      @JsonKey(name: 'track_count') int trackCount,
      @JsonKey(name: 'in_error') int inError,
      @JsonKey(name: 'out_error') int outError,
      double fps});
}

/// @nodoc
class __$$CountingStateImplCopyWithImpl<$Res>
    extends _$CountingStateCopyWithImpl<$Res, _$CountingStateImpl>
    implements _$$CountingStateImplCopyWith<$Res> {
  __$$CountingStateImplCopyWithImpl(
      _$CountingStateImpl _value, $Res Function(_$CountingStateImpl) _then)
      : super(_value, _then);

  /// Create a copy of CountingState
  /// with the given fields replaced by the non-null parameter values.
  @pragma('vm:prefer-inline')
  @override
  $Res call({
    Object? timestampUs = null,
    Object? frameNumber = null,
    Object? totalIn = null,
    Object? totalOut = null,
    Object? salonCount = null,
    Object? gtTotalIn = null,
    Object? gtTotalOut = null,
    Object? gtSalonCount = null,
    Object? detectionRate = null,
    Object? accuracy = null,
    Object? blobCount = null,
    Object? trackCount = null,
    Object? inError = null,
    Object? outError = null,
    Object? fps = null,
  }) {
    return _then(_$CountingStateImpl(
      timestampUs: null == timestampUs
          ? _value.timestampUs
          : timestampUs // ignore: cast_nullable_to_non_nullable
              as int,
      frameNumber: null == frameNumber
          ? _value.frameNumber
          : frameNumber // ignore: cast_nullable_to_non_nullable
              as int,
      totalIn: null == totalIn
          ? _value.totalIn
          : totalIn // ignore: cast_nullable_to_non_nullable
              as int,
      totalOut: null == totalOut
          ? _value.totalOut
          : totalOut // ignore: cast_nullable_to_non_nullable
              as int,
      salonCount: null == salonCount
          ? _value.salonCount
          : salonCount // ignore: cast_nullable_to_non_nullable
              as int,
      gtTotalIn: null == gtTotalIn
          ? _value.gtTotalIn
          : gtTotalIn // ignore: cast_nullable_to_non_nullable
              as int,
      gtTotalOut: null == gtTotalOut
          ? _value.gtTotalOut
          : gtTotalOut // ignore: cast_nullable_to_non_nullable
              as int,
      gtSalonCount: null == gtSalonCount
          ? _value.gtSalonCount
          : gtSalonCount // ignore: cast_nullable_to_non_nullable
              as int,
      detectionRate: null == detectionRate
          ? _value.detectionRate
          : detectionRate // ignore: cast_nullable_to_non_nullable
              as double,
      accuracy: null == accuracy
          ? _value.accuracy
          : accuracy // ignore: cast_nullable_to_non_nullable
              as double,
      blobCount: null == blobCount
          ? _value.blobCount
          : blobCount // ignore: cast_nullable_to_non_nullable
              as int,
      trackCount: null == trackCount
          ? _value.trackCount
          : trackCount // ignore: cast_nullable_to_non_nullable
              as int,
      inError: null == inError
          ? _value.inError
          : inError // ignore: cast_nullable_to_non_nullable
              as int,
      outError: null == outError
          ? _value.outError
          : outError // ignore: cast_nullable_to_non_nullable
              as int,
      fps: null == fps
          ? _value.fps
          : fps // ignore: cast_nullable_to_non_nullable
              as double,
    ));
  }
}

/// @nodoc
@JsonSerializable()
class _$CountingStateImpl implements _CountingState {
  const _$CountingStateImpl(
      {@JsonKey(name: 'timestamp_us') required this.timestampUs,
      @JsonKey(name: 'frame_number') required this.frameNumber,
      @JsonKey(name: 'total_in') required this.totalIn,
      @JsonKey(name: 'total_out') required this.totalOut,
      @JsonKey(name: 'salon_count') required this.salonCount,
      @JsonKey(name: 'gt_total_in') required this.gtTotalIn,
      @JsonKey(name: 'gt_total_out') required this.gtTotalOut,
      @JsonKey(name: 'gt_salon_count') required this.gtSalonCount,
      @JsonKey(name: 'detection_rate') required this.detectionRate,
      required this.accuracy,
      @JsonKey(name: 'blob_count') required this.blobCount,
      @JsonKey(name: 'track_count') required this.trackCount,
      @JsonKey(name: 'in_error') required this.inError,
      @JsonKey(name: 'out_error') required this.outError,
      required this.fps});

  factory _$CountingStateImpl.fromJson(Map<String, dynamic> json) =>
      _$$CountingStateImplFromJson(json);

  @override
  @JsonKey(name: 'timestamp_us')
  final int timestampUs;
  @override
  @JsonKey(name: 'frame_number')
  final int frameNumber;
  @override
  @JsonKey(name: 'total_in')
  final int totalIn;
  @override
  @JsonKey(name: 'total_out')
  final int totalOut;
  @override
  @JsonKey(name: 'salon_count')
  final int salonCount;
  @override
  @JsonKey(name: 'gt_total_in')
  final int gtTotalIn;
  @override
  @JsonKey(name: 'gt_total_out')
  final int gtTotalOut;
  @override
  @JsonKey(name: 'gt_salon_count')
  final int gtSalonCount;
  @override
  @JsonKey(name: 'detection_rate')
  final double detectionRate;
  @override
  final double accuracy;
  @override
  @JsonKey(name: 'blob_count')
  final int blobCount;
  @override
  @JsonKey(name: 'track_count')
  final int trackCount;
  @override
  @JsonKey(name: 'in_error')
  final int inError;
  @override
  @JsonKey(name: 'out_error')
  final int outError;
  @override
  final double fps;

  @override
  String toString() {
    return 'CountingState(timestampUs: $timestampUs, frameNumber: $frameNumber, totalIn: $totalIn, totalOut: $totalOut, salonCount: $salonCount, gtTotalIn: $gtTotalIn, gtTotalOut: $gtTotalOut, gtSalonCount: $gtSalonCount, detectionRate: $detectionRate, accuracy: $accuracy, blobCount: $blobCount, trackCount: $trackCount, inError: $inError, outError: $outError, fps: $fps)';
  }

  @override
  bool operator ==(Object other) {
    return identical(this, other) ||
        (other.runtimeType == runtimeType &&
            other is _$CountingStateImpl &&
            (identical(other.timestampUs, timestampUs) ||
                other.timestampUs == timestampUs) &&
            (identical(other.frameNumber, frameNumber) ||
                other.frameNumber == frameNumber) &&
            (identical(other.totalIn, totalIn) || other.totalIn == totalIn) &&
            (identical(other.totalOut, totalOut) ||
                other.totalOut == totalOut) &&
            (identical(other.salonCount, salonCount) ||
                other.salonCount == salonCount) &&
            (identical(other.gtTotalIn, gtTotalIn) ||
                other.gtTotalIn == gtTotalIn) &&
            (identical(other.gtTotalOut, gtTotalOut) ||
                other.gtTotalOut == gtTotalOut) &&
            (identical(other.gtSalonCount, gtSalonCount) ||
                other.gtSalonCount == gtSalonCount) &&
            (identical(other.detectionRate, detectionRate) ||
                other.detectionRate == detectionRate) &&
            (identical(other.accuracy, accuracy) ||
                other.accuracy == accuracy) &&
            (identical(other.blobCount, blobCount) ||
                other.blobCount == blobCount) &&
            (identical(other.trackCount, trackCount) ||
                other.trackCount == trackCount) &&
            (identical(other.inError, inError) || other.inError == inError) &&
            (identical(other.outError, outError) ||
                other.outError == outError) &&
            (identical(other.fps, fps) || other.fps == fps));
  }

  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  int get hashCode => Object.hash(
      runtimeType,
      timestampUs,
      frameNumber,
      totalIn,
      totalOut,
      salonCount,
      gtTotalIn,
      gtTotalOut,
      gtSalonCount,
      detectionRate,
      accuracy,
      blobCount,
      trackCount,
      inError,
      outError,
      fps);

  /// Create a copy of CountingState
  /// with the given fields replaced by the non-null parameter values.
  @JsonKey(includeFromJson: false, includeToJson: false)
  @override
  @pragma('vm:prefer-inline')
  _$$CountingStateImplCopyWith<_$CountingStateImpl> get copyWith =>
      __$$CountingStateImplCopyWithImpl<_$CountingStateImpl>(this, _$identity);

  @override
  Map<String, dynamic> toJson() {
    return _$$CountingStateImplToJson(
      this,
    );
  }
}

abstract class _CountingState implements CountingState {
  const factory _CountingState(
      {@JsonKey(name: 'timestamp_us') required final int timestampUs,
      @JsonKey(name: 'frame_number') required final int frameNumber,
      @JsonKey(name: 'total_in') required final int totalIn,
      @JsonKey(name: 'total_out') required final int totalOut,
      @JsonKey(name: 'salon_count') required final int salonCount,
      @JsonKey(name: 'gt_total_in') required final int gtTotalIn,
      @JsonKey(name: 'gt_total_out') required final int gtTotalOut,
      @JsonKey(name: 'gt_salon_count') required final int gtSalonCount,
      @JsonKey(name: 'detection_rate') required final double detectionRate,
      required final double accuracy,
      @JsonKey(name: 'blob_count') required final int blobCount,
      @JsonKey(name: 'track_count') required final int trackCount,
      @JsonKey(name: 'in_error') required final int inError,
      @JsonKey(name: 'out_error') required final int outError,
      required final double fps}) = _$CountingStateImpl;

  factory _CountingState.fromJson(Map<String, dynamic> json) =
      _$CountingStateImpl.fromJson;

  @override
  @JsonKey(name: 'timestamp_us')
  int get timestampUs;
  @override
  @JsonKey(name: 'frame_number')
  int get frameNumber;
  @override
  @JsonKey(name: 'total_in')
  int get totalIn;
  @override
  @JsonKey(name: 'total_out')
  int get totalOut;
  @override
  @JsonKey(name: 'salon_count')
  int get salonCount;
  @override
  @JsonKey(name: 'gt_total_in')
  int get gtTotalIn;
  @override
  @JsonKey(name: 'gt_total_out')
  int get gtTotalOut;
  @override
  @JsonKey(name: 'gt_salon_count')
  int get gtSalonCount;
  @override
  @JsonKey(name: 'detection_rate')
  double get detectionRate;
  @override
  double get accuracy;
  @override
  @JsonKey(name: 'blob_count')
  int get blobCount;
  @override
  @JsonKey(name: 'track_count')
  int get trackCount;
  @override
  @JsonKey(name: 'in_error')
  int get inError;
  @override
  @JsonKey(name: 'out_error')
  int get outError;
  @override
  double get fps;

  /// Create a copy of CountingState
  /// with the given fields replaced by the non-null parameter values.
  @override
  @JsonKey(includeFromJson: false, includeToJson: false)
  _$$CountingStateImplCopyWith<_$CountingStateImpl> get copyWith =>
      throw _privateConstructorUsedError;
}
