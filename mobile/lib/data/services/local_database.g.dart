// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'local_database.dart';

// ignore_for_file: type=lint
class $GpsHistoryTable extends GpsHistory
    with TableInfo<$GpsHistoryTable, GpsHistoryData> {
  @override
  final GeneratedDatabase attachedDatabase;
  final String? _alias;
  $GpsHistoryTable(this.attachedDatabase, [this._alias]);
  static const VerificationMeta _idMeta = const VerificationMeta('id');
  @override
  late final GeneratedColumn<int> id = GeneratedColumn<int>(
      'id', aliasedName, false,
      hasAutoIncrement: true,
      type: DriftSqlType.int,
      requiredDuringInsert: false,
      defaultConstraints:
          GeneratedColumn.constraintIsAlways('PRIMARY KEY AUTOINCREMENT'));
  static const VerificationMeta _latMeta = const VerificationMeta('lat');
  @override
  late final GeneratedColumn<double> lat = GeneratedColumn<double>(
      'lat', aliasedName, false,
      type: DriftSqlType.double, requiredDuringInsert: true);
  static const VerificationMeta _lonMeta = const VerificationMeta('lon');
  @override
  late final GeneratedColumn<double> lon = GeneratedColumn<double>(
      'lon', aliasedName, false,
      type: DriftSqlType.double, requiredDuringInsert: true);
  static const VerificationMeta _altMeta = const VerificationMeta('alt');
  @override
  late final GeneratedColumn<double> alt = GeneratedColumn<double>(
      'alt', aliasedName, false,
      type: DriftSqlType.double, requiredDuringInsert: true);
  static const VerificationMeta _speedMeta = const VerificationMeta('speed');
  @override
  late final GeneratedColumn<double> speed = GeneratedColumn<double>(
      'speed', aliasedName, false,
      type: DriftSqlType.double, requiredDuringInsert: true);
  static const VerificationMeta _satsMeta = const VerificationMeta('sats');
  @override
  late final GeneratedColumn<int> sats = GeneratedColumn<int>(
      'sats', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _timestampUsMeta =
      const VerificationMeta('timestampUs');
  @override
  late final GeneratedColumn<int> timestampUs = GeneratedColumn<int>(
      'timestamp_us', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _createdAtMeta =
      const VerificationMeta('createdAt');
  @override
  late final GeneratedColumn<DateTime> createdAt = GeneratedColumn<DateTime>(
      'created_at', aliasedName, false,
      type: DriftSqlType.dateTime,
      requiredDuringInsert: false,
      defaultValue: currentDateAndTime);
  @override
  List<GeneratedColumn> get $columns =>
      [id, lat, lon, alt, speed, sats, timestampUs, createdAt];
  @override
  String get aliasedName => _alias ?? actualTableName;
  @override
  String get actualTableName => $name;
  static const String $name = 'gps_history';
  @override
  VerificationContext validateIntegrity(Insertable<GpsHistoryData> instance,
      {bool isInserting = false}) {
    final context = VerificationContext();
    final data = instance.toColumns(true);
    if (data.containsKey('id')) {
      context.handle(_idMeta, id.isAcceptableOrUnknown(data['id']!, _idMeta));
    }
    if (data.containsKey('lat')) {
      context.handle(
          _latMeta, lat.isAcceptableOrUnknown(data['lat']!, _latMeta));
    } else if (isInserting) {
      context.missing(_latMeta);
    }
    if (data.containsKey('lon')) {
      context.handle(
          _lonMeta, lon.isAcceptableOrUnknown(data['lon']!, _lonMeta));
    } else if (isInserting) {
      context.missing(_lonMeta);
    }
    if (data.containsKey('alt')) {
      context.handle(
          _altMeta, alt.isAcceptableOrUnknown(data['alt']!, _altMeta));
    } else if (isInserting) {
      context.missing(_altMeta);
    }
    if (data.containsKey('speed')) {
      context.handle(
          _speedMeta, speed.isAcceptableOrUnknown(data['speed']!, _speedMeta));
    } else if (isInserting) {
      context.missing(_speedMeta);
    }
    if (data.containsKey('sats')) {
      context.handle(
          _satsMeta, sats.isAcceptableOrUnknown(data['sats']!, _satsMeta));
    } else if (isInserting) {
      context.missing(_satsMeta);
    }
    if (data.containsKey('timestamp_us')) {
      context.handle(
          _timestampUsMeta,
          timestampUs.isAcceptableOrUnknown(
              data['timestamp_us']!, _timestampUsMeta));
    } else if (isInserting) {
      context.missing(_timestampUsMeta);
    }
    if (data.containsKey('created_at')) {
      context.handle(_createdAtMeta,
          createdAt.isAcceptableOrUnknown(data['created_at']!, _createdAtMeta));
    }
    return context;
  }

  @override
  Set<GeneratedColumn> get $primaryKey => {id};
  @override
  GpsHistoryData map(Map<String, dynamic> data, {String? tablePrefix}) {
    final effectivePrefix = tablePrefix != null ? '$tablePrefix.' : '';
    return GpsHistoryData(
      id: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}id'])!,
      lat: attachedDatabase.typeMapping
          .read(DriftSqlType.double, data['${effectivePrefix}lat'])!,
      lon: attachedDatabase.typeMapping
          .read(DriftSqlType.double, data['${effectivePrefix}lon'])!,
      alt: attachedDatabase.typeMapping
          .read(DriftSqlType.double, data['${effectivePrefix}alt'])!,
      speed: attachedDatabase.typeMapping
          .read(DriftSqlType.double, data['${effectivePrefix}speed'])!,
      sats: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}sats'])!,
      timestampUs: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}timestamp_us'])!,
      createdAt: attachedDatabase.typeMapping
          .read(DriftSqlType.dateTime, data['${effectivePrefix}created_at'])!,
    );
  }

  @override
  $GpsHistoryTable createAlias(String alias) {
    return $GpsHistoryTable(attachedDatabase, alias);
  }
}

class GpsHistoryData extends DataClass implements Insertable<GpsHistoryData> {
  final int id;
  final double lat;
  final double lon;
  final double alt;
  final double speed;
  final int sats;
  final int timestampUs;
  final DateTime createdAt;
  const GpsHistoryData(
      {required this.id,
      required this.lat,
      required this.lon,
      required this.alt,
      required this.speed,
      required this.sats,
      required this.timestampUs,
      required this.createdAt});
  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    map['id'] = Variable<int>(id);
    map['lat'] = Variable<double>(lat);
    map['lon'] = Variable<double>(lon);
    map['alt'] = Variable<double>(alt);
    map['speed'] = Variable<double>(speed);
    map['sats'] = Variable<int>(sats);
    map['timestamp_us'] = Variable<int>(timestampUs);
    map['created_at'] = Variable<DateTime>(createdAt);
    return map;
  }

  GpsHistoryCompanion toCompanion(bool nullToAbsent) {
    return GpsHistoryCompanion(
      id: Value(id),
      lat: Value(lat),
      lon: Value(lon),
      alt: Value(alt),
      speed: Value(speed),
      sats: Value(sats),
      timestampUs: Value(timestampUs),
      createdAt: Value(createdAt),
    );
  }

  factory GpsHistoryData.fromJson(Map<String, dynamic> json,
      {ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return GpsHistoryData(
      id: serializer.fromJson<int>(json['id']),
      lat: serializer.fromJson<double>(json['lat']),
      lon: serializer.fromJson<double>(json['lon']),
      alt: serializer.fromJson<double>(json['alt']),
      speed: serializer.fromJson<double>(json['speed']),
      sats: serializer.fromJson<int>(json['sats']),
      timestampUs: serializer.fromJson<int>(json['timestampUs']),
      createdAt: serializer.fromJson<DateTime>(json['createdAt']),
    );
  }
  @override
  Map<String, dynamic> toJson({ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return <String, dynamic>{
      'id': serializer.toJson<int>(id),
      'lat': serializer.toJson<double>(lat),
      'lon': serializer.toJson<double>(lon),
      'alt': serializer.toJson<double>(alt),
      'speed': serializer.toJson<double>(speed),
      'sats': serializer.toJson<int>(sats),
      'timestampUs': serializer.toJson<int>(timestampUs),
      'createdAt': serializer.toJson<DateTime>(createdAt),
    };
  }

  GpsHistoryData copyWith(
          {int? id,
          double? lat,
          double? lon,
          double? alt,
          double? speed,
          int? sats,
          int? timestampUs,
          DateTime? createdAt}) =>
      GpsHistoryData(
        id: id ?? this.id,
        lat: lat ?? this.lat,
        lon: lon ?? this.lon,
        alt: alt ?? this.alt,
        speed: speed ?? this.speed,
        sats: sats ?? this.sats,
        timestampUs: timestampUs ?? this.timestampUs,
        createdAt: createdAt ?? this.createdAt,
      );
  GpsHistoryData copyWithCompanion(GpsHistoryCompanion data) {
    return GpsHistoryData(
      id: data.id.present ? data.id.value : this.id,
      lat: data.lat.present ? data.lat.value : this.lat,
      lon: data.lon.present ? data.lon.value : this.lon,
      alt: data.alt.present ? data.alt.value : this.alt,
      speed: data.speed.present ? data.speed.value : this.speed,
      sats: data.sats.present ? data.sats.value : this.sats,
      timestampUs:
          data.timestampUs.present ? data.timestampUs.value : this.timestampUs,
      createdAt: data.createdAt.present ? data.createdAt.value : this.createdAt,
    );
  }

  @override
  String toString() {
    return (StringBuffer('GpsHistoryData(')
          ..write('id: $id, ')
          ..write('lat: $lat, ')
          ..write('lon: $lon, ')
          ..write('alt: $alt, ')
          ..write('speed: $speed, ')
          ..write('sats: $sats, ')
          ..write('timestampUs: $timestampUs, ')
          ..write('createdAt: $createdAt')
          ..write(')'))
        .toString();
  }

  @override
  int get hashCode =>
      Object.hash(id, lat, lon, alt, speed, sats, timestampUs, createdAt);
  @override
  bool operator ==(Object other) =>
      identical(this, other) ||
      (other is GpsHistoryData &&
          other.id == this.id &&
          other.lat == this.lat &&
          other.lon == this.lon &&
          other.alt == this.alt &&
          other.speed == this.speed &&
          other.sats == this.sats &&
          other.timestampUs == this.timestampUs &&
          other.createdAt == this.createdAt);
}

class GpsHistoryCompanion extends UpdateCompanion<GpsHistoryData> {
  final Value<int> id;
  final Value<double> lat;
  final Value<double> lon;
  final Value<double> alt;
  final Value<double> speed;
  final Value<int> sats;
  final Value<int> timestampUs;
  final Value<DateTime> createdAt;
  const GpsHistoryCompanion({
    this.id = const Value.absent(),
    this.lat = const Value.absent(),
    this.lon = const Value.absent(),
    this.alt = const Value.absent(),
    this.speed = const Value.absent(),
    this.sats = const Value.absent(),
    this.timestampUs = const Value.absent(),
    this.createdAt = const Value.absent(),
  });
  GpsHistoryCompanion.insert({
    this.id = const Value.absent(),
    required double lat,
    required double lon,
    required double alt,
    required double speed,
    required int sats,
    required int timestampUs,
    this.createdAt = const Value.absent(),
  })  : lat = Value(lat),
        lon = Value(lon),
        alt = Value(alt),
        speed = Value(speed),
        sats = Value(sats),
        timestampUs = Value(timestampUs);
  static Insertable<GpsHistoryData> custom({
    Expression<int>? id,
    Expression<double>? lat,
    Expression<double>? lon,
    Expression<double>? alt,
    Expression<double>? speed,
    Expression<int>? sats,
    Expression<int>? timestampUs,
    Expression<DateTime>? createdAt,
  }) {
    return RawValuesInsertable({
      if (id != null) 'id': id,
      if (lat != null) 'lat': lat,
      if (lon != null) 'lon': lon,
      if (alt != null) 'alt': alt,
      if (speed != null) 'speed': speed,
      if (sats != null) 'sats': sats,
      if (timestampUs != null) 'timestamp_us': timestampUs,
      if (createdAt != null) 'created_at': createdAt,
    });
  }

  GpsHistoryCompanion copyWith(
      {Value<int>? id,
      Value<double>? lat,
      Value<double>? lon,
      Value<double>? alt,
      Value<double>? speed,
      Value<int>? sats,
      Value<int>? timestampUs,
      Value<DateTime>? createdAt}) {
    return GpsHistoryCompanion(
      id: id ?? this.id,
      lat: lat ?? this.lat,
      lon: lon ?? this.lon,
      alt: alt ?? this.alt,
      speed: speed ?? this.speed,
      sats: sats ?? this.sats,
      timestampUs: timestampUs ?? this.timestampUs,
      createdAt: createdAt ?? this.createdAt,
    );
  }

  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    if (id.present) {
      map['id'] = Variable<int>(id.value);
    }
    if (lat.present) {
      map['lat'] = Variable<double>(lat.value);
    }
    if (lon.present) {
      map['lon'] = Variable<double>(lon.value);
    }
    if (alt.present) {
      map['alt'] = Variable<double>(alt.value);
    }
    if (speed.present) {
      map['speed'] = Variable<double>(speed.value);
    }
    if (sats.present) {
      map['sats'] = Variable<int>(sats.value);
    }
    if (timestampUs.present) {
      map['timestamp_us'] = Variable<int>(timestampUs.value);
    }
    if (createdAt.present) {
      map['created_at'] = Variable<DateTime>(createdAt.value);
    }
    return map;
  }

  @override
  String toString() {
    return (StringBuffer('GpsHistoryCompanion(')
          ..write('id: $id, ')
          ..write('lat: $lat, ')
          ..write('lon: $lon, ')
          ..write('alt: $alt, ')
          ..write('speed: $speed, ')
          ..write('sats: $sats, ')
          ..write('timestampUs: $timestampUs, ')
          ..write('createdAt: $createdAt')
          ..write(')'))
        .toString();
  }
}

class $CountingHistoryTable extends CountingHistory
    with TableInfo<$CountingHistoryTable, CountingHistoryData> {
  @override
  final GeneratedDatabase attachedDatabase;
  final String? _alias;
  $CountingHistoryTable(this.attachedDatabase, [this._alias]);
  static const VerificationMeta _idMeta = const VerificationMeta('id');
  @override
  late final GeneratedColumn<int> id = GeneratedColumn<int>(
      'id', aliasedName, false,
      hasAutoIncrement: true,
      type: DriftSqlType.int,
      requiredDuringInsert: false,
      defaultConstraints:
          GeneratedColumn.constraintIsAlways('PRIMARY KEY AUTOINCREMENT'));
  static const VerificationMeta _totalInMeta =
      const VerificationMeta('totalIn');
  @override
  late final GeneratedColumn<int> totalIn = GeneratedColumn<int>(
      'total_in', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _totalOutMeta =
      const VerificationMeta('totalOut');
  @override
  late final GeneratedColumn<int> totalOut = GeneratedColumn<int>(
      'total_out', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _salonCountMeta =
      const VerificationMeta('salonCount');
  @override
  late final GeneratedColumn<int> salonCount = GeneratedColumn<int>(
      'salon_count', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _detectionRateMeta =
      const VerificationMeta('detectionRate');
  @override
  late final GeneratedColumn<double> detectionRate = GeneratedColumn<double>(
      'detection_rate', aliasedName, false,
      type: DriftSqlType.double, requiredDuringInsert: true);
  static const VerificationMeta _accuracyMeta =
      const VerificationMeta('accuracy');
  @override
  late final GeneratedColumn<double> accuracy = GeneratedColumn<double>(
      'accuracy', aliasedName, false,
      type: DriftSqlType.double, requiredDuringInsert: true);
  static const VerificationMeta _timestampUsMeta =
      const VerificationMeta('timestampUs');
  @override
  late final GeneratedColumn<int> timestampUs = GeneratedColumn<int>(
      'timestamp_us', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _createdAtMeta =
      const VerificationMeta('createdAt');
  @override
  late final GeneratedColumn<DateTime> createdAt = GeneratedColumn<DateTime>(
      'created_at', aliasedName, false,
      type: DriftSqlType.dateTime,
      requiredDuringInsert: false,
      defaultValue: currentDateAndTime);
  @override
  List<GeneratedColumn> get $columns => [
        id,
        totalIn,
        totalOut,
        salonCount,
        detectionRate,
        accuracy,
        timestampUs,
        createdAt
      ];
  @override
  String get aliasedName => _alias ?? actualTableName;
  @override
  String get actualTableName => $name;
  static const String $name = 'counting_history';
  @override
  VerificationContext validateIntegrity(
      Insertable<CountingHistoryData> instance,
      {bool isInserting = false}) {
    final context = VerificationContext();
    final data = instance.toColumns(true);
    if (data.containsKey('id')) {
      context.handle(_idMeta, id.isAcceptableOrUnknown(data['id']!, _idMeta));
    }
    if (data.containsKey('total_in')) {
      context.handle(_totalInMeta,
          totalIn.isAcceptableOrUnknown(data['total_in']!, _totalInMeta));
    } else if (isInserting) {
      context.missing(_totalInMeta);
    }
    if (data.containsKey('total_out')) {
      context.handle(_totalOutMeta,
          totalOut.isAcceptableOrUnknown(data['total_out']!, _totalOutMeta));
    } else if (isInserting) {
      context.missing(_totalOutMeta);
    }
    if (data.containsKey('salon_count')) {
      context.handle(
          _salonCountMeta,
          salonCount.isAcceptableOrUnknown(
              data['salon_count']!, _salonCountMeta));
    } else if (isInserting) {
      context.missing(_salonCountMeta);
    }
    if (data.containsKey('detection_rate')) {
      context.handle(
          _detectionRateMeta,
          detectionRate.isAcceptableOrUnknown(
              data['detection_rate']!, _detectionRateMeta));
    } else if (isInserting) {
      context.missing(_detectionRateMeta);
    }
    if (data.containsKey('accuracy')) {
      context.handle(_accuracyMeta,
          accuracy.isAcceptableOrUnknown(data['accuracy']!, _accuracyMeta));
    } else if (isInserting) {
      context.missing(_accuracyMeta);
    }
    if (data.containsKey('timestamp_us')) {
      context.handle(
          _timestampUsMeta,
          timestampUs.isAcceptableOrUnknown(
              data['timestamp_us']!, _timestampUsMeta));
    } else if (isInserting) {
      context.missing(_timestampUsMeta);
    }
    if (data.containsKey('created_at')) {
      context.handle(_createdAtMeta,
          createdAt.isAcceptableOrUnknown(data['created_at']!, _createdAtMeta));
    }
    return context;
  }

  @override
  Set<GeneratedColumn> get $primaryKey => {id};
  @override
  CountingHistoryData map(Map<String, dynamic> data, {String? tablePrefix}) {
    final effectivePrefix = tablePrefix != null ? '$tablePrefix.' : '';
    return CountingHistoryData(
      id: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}id'])!,
      totalIn: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}total_in'])!,
      totalOut: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}total_out'])!,
      salonCount: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}salon_count'])!,
      detectionRate: attachedDatabase.typeMapping
          .read(DriftSqlType.double, data['${effectivePrefix}detection_rate'])!,
      accuracy: attachedDatabase.typeMapping
          .read(DriftSqlType.double, data['${effectivePrefix}accuracy'])!,
      timestampUs: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}timestamp_us'])!,
      createdAt: attachedDatabase.typeMapping
          .read(DriftSqlType.dateTime, data['${effectivePrefix}created_at'])!,
    );
  }

  @override
  $CountingHistoryTable createAlias(String alias) {
    return $CountingHistoryTable(attachedDatabase, alias);
  }
}

class CountingHistoryData extends DataClass
    implements Insertable<CountingHistoryData> {
  final int id;
  final int totalIn;
  final int totalOut;
  final int salonCount;
  final double detectionRate;
  final double accuracy;
  final int timestampUs;
  final DateTime createdAt;
  const CountingHistoryData(
      {required this.id,
      required this.totalIn,
      required this.totalOut,
      required this.salonCount,
      required this.detectionRate,
      required this.accuracy,
      required this.timestampUs,
      required this.createdAt});
  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    map['id'] = Variable<int>(id);
    map['total_in'] = Variable<int>(totalIn);
    map['total_out'] = Variable<int>(totalOut);
    map['salon_count'] = Variable<int>(salonCount);
    map['detection_rate'] = Variable<double>(detectionRate);
    map['accuracy'] = Variable<double>(accuracy);
    map['timestamp_us'] = Variable<int>(timestampUs);
    map['created_at'] = Variable<DateTime>(createdAt);
    return map;
  }

  CountingHistoryCompanion toCompanion(bool nullToAbsent) {
    return CountingHistoryCompanion(
      id: Value(id),
      totalIn: Value(totalIn),
      totalOut: Value(totalOut),
      salonCount: Value(salonCount),
      detectionRate: Value(detectionRate),
      accuracy: Value(accuracy),
      timestampUs: Value(timestampUs),
      createdAt: Value(createdAt),
    );
  }

  factory CountingHistoryData.fromJson(Map<String, dynamic> json,
      {ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return CountingHistoryData(
      id: serializer.fromJson<int>(json['id']),
      totalIn: serializer.fromJson<int>(json['totalIn']),
      totalOut: serializer.fromJson<int>(json['totalOut']),
      salonCount: serializer.fromJson<int>(json['salonCount']),
      detectionRate: serializer.fromJson<double>(json['detectionRate']),
      accuracy: serializer.fromJson<double>(json['accuracy']),
      timestampUs: serializer.fromJson<int>(json['timestampUs']),
      createdAt: serializer.fromJson<DateTime>(json['createdAt']),
    );
  }
  @override
  Map<String, dynamic> toJson({ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return <String, dynamic>{
      'id': serializer.toJson<int>(id),
      'totalIn': serializer.toJson<int>(totalIn),
      'totalOut': serializer.toJson<int>(totalOut),
      'salonCount': serializer.toJson<int>(salonCount),
      'detectionRate': serializer.toJson<double>(detectionRate),
      'accuracy': serializer.toJson<double>(accuracy),
      'timestampUs': serializer.toJson<int>(timestampUs),
      'createdAt': serializer.toJson<DateTime>(createdAt),
    };
  }

  CountingHistoryData copyWith(
          {int? id,
          int? totalIn,
          int? totalOut,
          int? salonCount,
          double? detectionRate,
          double? accuracy,
          int? timestampUs,
          DateTime? createdAt}) =>
      CountingHistoryData(
        id: id ?? this.id,
        totalIn: totalIn ?? this.totalIn,
        totalOut: totalOut ?? this.totalOut,
        salonCount: salonCount ?? this.salonCount,
        detectionRate: detectionRate ?? this.detectionRate,
        accuracy: accuracy ?? this.accuracy,
        timestampUs: timestampUs ?? this.timestampUs,
        createdAt: createdAt ?? this.createdAt,
      );
  CountingHistoryData copyWithCompanion(CountingHistoryCompanion data) {
    return CountingHistoryData(
      id: data.id.present ? data.id.value : this.id,
      totalIn: data.totalIn.present ? data.totalIn.value : this.totalIn,
      totalOut: data.totalOut.present ? data.totalOut.value : this.totalOut,
      salonCount:
          data.salonCount.present ? data.salonCount.value : this.salonCount,
      detectionRate: data.detectionRate.present
          ? data.detectionRate.value
          : this.detectionRate,
      accuracy: data.accuracy.present ? data.accuracy.value : this.accuracy,
      timestampUs:
          data.timestampUs.present ? data.timestampUs.value : this.timestampUs,
      createdAt: data.createdAt.present ? data.createdAt.value : this.createdAt,
    );
  }

  @override
  String toString() {
    return (StringBuffer('CountingHistoryData(')
          ..write('id: $id, ')
          ..write('totalIn: $totalIn, ')
          ..write('totalOut: $totalOut, ')
          ..write('salonCount: $salonCount, ')
          ..write('detectionRate: $detectionRate, ')
          ..write('accuracy: $accuracy, ')
          ..write('timestampUs: $timestampUs, ')
          ..write('createdAt: $createdAt')
          ..write(')'))
        .toString();
  }

  @override
  int get hashCode => Object.hash(id, totalIn, totalOut, salonCount,
      detectionRate, accuracy, timestampUs, createdAt);
  @override
  bool operator ==(Object other) =>
      identical(this, other) ||
      (other is CountingHistoryData &&
          other.id == this.id &&
          other.totalIn == this.totalIn &&
          other.totalOut == this.totalOut &&
          other.salonCount == this.salonCount &&
          other.detectionRate == this.detectionRate &&
          other.accuracy == this.accuracy &&
          other.timestampUs == this.timestampUs &&
          other.createdAt == this.createdAt);
}

class CountingHistoryCompanion extends UpdateCompanion<CountingHistoryData> {
  final Value<int> id;
  final Value<int> totalIn;
  final Value<int> totalOut;
  final Value<int> salonCount;
  final Value<double> detectionRate;
  final Value<double> accuracy;
  final Value<int> timestampUs;
  final Value<DateTime> createdAt;
  const CountingHistoryCompanion({
    this.id = const Value.absent(),
    this.totalIn = const Value.absent(),
    this.totalOut = const Value.absent(),
    this.salonCount = const Value.absent(),
    this.detectionRate = const Value.absent(),
    this.accuracy = const Value.absent(),
    this.timestampUs = const Value.absent(),
    this.createdAt = const Value.absent(),
  });
  CountingHistoryCompanion.insert({
    this.id = const Value.absent(),
    required int totalIn,
    required int totalOut,
    required int salonCount,
    required double detectionRate,
    required double accuracy,
    required int timestampUs,
    this.createdAt = const Value.absent(),
  })  : totalIn = Value(totalIn),
        totalOut = Value(totalOut),
        salonCount = Value(salonCount),
        detectionRate = Value(detectionRate),
        accuracy = Value(accuracy),
        timestampUs = Value(timestampUs);
  static Insertable<CountingHistoryData> custom({
    Expression<int>? id,
    Expression<int>? totalIn,
    Expression<int>? totalOut,
    Expression<int>? salonCount,
    Expression<double>? detectionRate,
    Expression<double>? accuracy,
    Expression<int>? timestampUs,
    Expression<DateTime>? createdAt,
  }) {
    return RawValuesInsertable({
      if (id != null) 'id': id,
      if (totalIn != null) 'total_in': totalIn,
      if (totalOut != null) 'total_out': totalOut,
      if (salonCount != null) 'salon_count': salonCount,
      if (detectionRate != null) 'detection_rate': detectionRate,
      if (accuracy != null) 'accuracy': accuracy,
      if (timestampUs != null) 'timestamp_us': timestampUs,
      if (createdAt != null) 'created_at': createdAt,
    });
  }

  CountingHistoryCompanion copyWith(
      {Value<int>? id,
      Value<int>? totalIn,
      Value<int>? totalOut,
      Value<int>? salonCount,
      Value<double>? detectionRate,
      Value<double>? accuracy,
      Value<int>? timestampUs,
      Value<DateTime>? createdAt}) {
    return CountingHistoryCompanion(
      id: id ?? this.id,
      totalIn: totalIn ?? this.totalIn,
      totalOut: totalOut ?? this.totalOut,
      salonCount: salonCount ?? this.salonCount,
      detectionRate: detectionRate ?? this.detectionRate,
      accuracy: accuracy ?? this.accuracy,
      timestampUs: timestampUs ?? this.timestampUs,
      createdAt: createdAt ?? this.createdAt,
    );
  }

  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    if (id.present) {
      map['id'] = Variable<int>(id.value);
    }
    if (totalIn.present) {
      map['total_in'] = Variable<int>(totalIn.value);
    }
    if (totalOut.present) {
      map['total_out'] = Variable<int>(totalOut.value);
    }
    if (salonCount.present) {
      map['salon_count'] = Variable<int>(salonCount.value);
    }
    if (detectionRate.present) {
      map['detection_rate'] = Variable<double>(detectionRate.value);
    }
    if (accuracy.present) {
      map['accuracy'] = Variable<double>(accuracy.value);
    }
    if (timestampUs.present) {
      map['timestamp_us'] = Variable<int>(timestampUs.value);
    }
    if (createdAt.present) {
      map['created_at'] = Variable<DateTime>(createdAt.value);
    }
    return map;
  }

  @override
  String toString() {
    return (StringBuffer('CountingHistoryCompanion(')
          ..write('id: $id, ')
          ..write('totalIn: $totalIn, ')
          ..write('totalOut: $totalOut, ')
          ..write('salonCount: $salonCount, ')
          ..write('detectionRate: $detectionRate, ')
          ..write('accuracy: $accuracy, ')
          ..write('timestampUs: $timestampUs, ')
          ..write('createdAt: $createdAt')
          ..write(')'))
        .toString();
  }
}

class $CountingEventsTable extends CountingEvents
    with TableInfo<$CountingEventsTable, CachedCountingEvent> {
  @override
  final GeneratedDatabase attachedDatabase;
  final String? _alias;
  $CountingEventsTable(this.attachedDatabase, [this._alias]);
  static const VerificationMeta _idMeta = const VerificationMeta('id');
  @override
  late final GeneratedColumn<int> id = GeneratedColumn<int>(
      'id', aliasedName, false,
      hasAutoIncrement: true,
      type: DriftSqlType.int,
      requiredDuringInsert: false,
      defaultConstraints:
          GeneratedColumn.constraintIsAlways('PRIMARY KEY AUTOINCREMENT'));
  static const VerificationMeta _trackIdMeta =
      const VerificationMeta('trackId');
  @override
  late final GeneratedColumn<int> trackId = GeneratedColumn<int>(
      'track_id', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _directionMeta =
      const VerificationMeta('direction');
  @override
  late final GeneratedColumn<String> direction = GeneratedColumn<String>(
      'direction', aliasedName, false,
      type: DriftSqlType.string, requiredDuringInsert: true);
  static const VerificationMeta _xMmMeta = const VerificationMeta('xMm');
  @override
  late final GeneratedColumn<double> xMm = GeneratedColumn<double>(
      'x_mm', aliasedName, false,
      type: DriftSqlType.double, requiredDuringInsert: true);
  static const VerificationMeta _yMmMeta = const VerificationMeta('yMm');
  @override
  late final GeneratedColumn<double> yMm = GeneratedColumn<double>(
      'y_mm', aliasedName, false,
      type: DriftSqlType.double, requiredDuringInsert: true);
  static const VerificationMeta _timestampUsMeta =
      const VerificationMeta('timestampUs');
  @override
  late final GeneratedColumn<int> timestampUs = GeneratedColumn<int>(
      'timestamp_us', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _createdAtMeta =
      const VerificationMeta('createdAt');
  @override
  late final GeneratedColumn<DateTime> createdAt = GeneratedColumn<DateTime>(
      'created_at', aliasedName, false,
      type: DriftSqlType.dateTime,
      requiredDuringInsert: false,
      defaultValue: currentDateAndTime);
  @override
  List<GeneratedColumn> get $columns =>
      [id, trackId, direction, xMm, yMm, timestampUs, createdAt];
  @override
  String get aliasedName => _alias ?? actualTableName;
  @override
  String get actualTableName => $name;
  static const String $name = 'counting_events';
  @override
  VerificationContext validateIntegrity(
      Insertable<CachedCountingEvent> instance,
      {bool isInserting = false}) {
    final context = VerificationContext();
    final data = instance.toColumns(true);
    if (data.containsKey('id')) {
      context.handle(_idMeta, id.isAcceptableOrUnknown(data['id']!, _idMeta));
    }
    if (data.containsKey('track_id')) {
      context.handle(_trackIdMeta,
          trackId.isAcceptableOrUnknown(data['track_id']!, _trackIdMeta));
    } else if (isInserting) {
      context.missing(_trackIdMeta);
    }
    if (data.containsKey('direction')) {
      context.handle(_directionMeta,
          direction.isAcceptableOrUnknown(data['direction']!, _directionMeta));
    } else if (isInserting) {
      context.missing(_directionMeta);
    }
    if (data.containsKey('x_mm')) {
      context.handle(
          _xMmMeta, xMm.isAcceptableOrUnknown(data['x_mm']!, _xMmMeta));
    } else if (isInserting) {
      context.missing(_xMmMeta);
    }
    if (data.containsKey('y_mm')) {
      context.handle(
          _yMmMeta, yMm.isAcceptableOrUnknown(data['y_mm']!, _yMmMeta));
    } else if (isInserting) {
      context.missing(_yMmMeta);
    }
    if (data.containsKey('timestamp_us')) {
      context.handle(
          _timestampUsMeta,
          timestampUs.isAcceptableOrUnknown(
              data['timestamp_us']!, _timestampUsMeta));
    } else if (isInserting) {
      context.missing(_timestampUsMeta);
    }
    if (data.containsKey('created_at')) {
      context.handle(_createdAtMeta,
          createdAt.isAcceptableOrUnknown(data['created_at']!, _createdAtMeta));
    }
    return context;
  }

  @override
  Set<GeneratedColumn> get $primaryKey => {id};
  @override
  CachedCountingEvent map(Map<String, dynamic> data, {String? tablePrefix}) {
    final effectivePrefix = tablePrefix != null ? '$tablePrefix.' : '';
    return CachedCountingEvent(
      id: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}id'])!,
      trackId: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}track_id'])!,
      direction: attachedDatabase.typeMapping
          .read(DriftSqlType.string, data['${effectivePrefix}direction'])!,
      xMm: attachedDatabase.typeMapping
          .read(DriftSqlType.double, data['${effectivePrefix}x_mm'])!,
      yMm: attachedDatabase.typeMapping
          .read(DriftSqlType.double, data['${effectivePrefix}y_mm'])!,
      timestampUs: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}timestamp_us'])!,
      createdAt: attachedDatabase.typeMapping
          .read(DriftSqlType.dateTime, data['${effectivePrefix}created_at'])!,
    );
  }

  @override
  $CountingEventsTable createAlias(String alias) {
    return $CountingEventsTable(attachedDatabase, alias);
  }
}

class CachedCountingEvent extends DataClass
    implements Insertable<CachedCountingEvent> {
  final int id;
  final int trackId;
  final String direction;
  final double xMm;
  final double yMm;
  final int timestampUs;
  final DateTime createdAt;
  const CachedCountingEvent(
      {required this.id,
      required this.trackId,
      required this.direction,
      required this.xMm,
      required this.yMm,
      required this.timestampUs,
      required this.createdAt});
  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    map['id'] = Variable<int>(id);
    map['track_id'] = Variable<int>(trackId);
    map['direction'] = Variable<String>(direction);
    map['x_mm'] = Variable<double>(xMm);
    map['y_mm'] = Variable<double>(yMm);
    map['timestamp_us'] = Variable<int>(timestampUs);
    map['created_at'] = Variable<DateTime>(createdAt);
    return map;
  }

  CountingEventsCompanion toCompanion(bool nullToAbsent) {
    return CountingEventsCompanion(
      id: Value(id),
      trackId: Value(trackId),
      direction: Value(direction),
      xMm: Value(xMm),
      yMm: Value(yMm),
      timestampUs: Value(timestampUs),
      createdAt: Value(createdAt),
    );
  }

  factory CachedCountingEvent.fromJson(Map<String, dynamic> json,
      {ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return CachedCountingEvent(
      id: serializer.fromJson<int>(json['id']),
      trackId: serializer.fromJson<int>(json['trackId']),
      direction: serializer.fromJson<String>(json['direction']),
      xMm: serializer.fromJson<double>(json['xMm']),
      yMm: serializer.fromJson<double>(json['yMm']),
      timestampUs: serializer.fromJson<int>(json['timestampUs']),
      createdAt: serializer.fromJson<DateTime>(json['createdAt']),
    );
  }
  @override
  Map<String, dynamic> toJson({ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return <String, dynamic>{
      'id': serializer.toJson<int>(id),
      'trackId': serializer.toJson<int>(trackId),
      'direction': serializer.toJson<String>(direction),
      'xMm': serializer.toJson<double>(xMm),
      'yMm': serializer.toJson<double>(yMm),
      'timestampUs': serializer.toJson<int>(timestampUs),
      'createdAt': serializer.toJson<DateTime>(createdAt),
    };
  }

  CachedCountingEvent copyWith(
          {int? id,
          int? trackId,
          String? direction,
          double? xMm,
          double? yMm,
          int? timestampUs,
          DateTime? createdAt}) =>
      CachedCountingEvent(
        id: id ?? this.id,
        trackId: trackId ?? this.trackId,
        direction: direction ?? this.direction,
        xMm: xMm ?? this.xMm,
        yMm: yMm ?? this.yMm,
        timestampUs: timestampUs ?? this.timestampUs,
        createdAt: createdAt ?? this.createdAt,
      );
  CachedCountingEvent copyWithCompanion(CountingEventsCompanion data) {
    return CachedCountingEvent(
      id: data.id.present ? data.id.value : this.id,
      trackId: data.trackId.present ? data.trackId.value : this.trackId,
      direction: data.direction.present ? data.direction.value : this.direction,
      xMm: data.xMm.present ? data.xMm.value : this.xMm,
      yMm: data.yMm.present ? data.yMm.value : this.yMm,
      timestampUs:
          data.timestampUs.present ? data.timestampUs.value : this.timestampUs,
      createdAt: data.createdAt.present ? data.createdAt.value : this.createdAt,
    );
  }

  @override
  String toString() {
    return (StringBuffer('CachedCountingEvent(')
          ..write('id: $id, ')
          ..write('trackId: $trackId, ')
          ..write('direction: $direction, ')
          ..write('xMm: $xMm, ')
          ..write('yMm: $yMm, ')
          ..write('timestampUs: $timestampUs, ')
          ..write('createdAt: $createdAt')
          ..write(')'))
        .toString();
  }

  @override
  int get hashCode =>
      Object.hash(id, trackId, direction, xMm, yMm, timestampUs, createdAt);
  @override
  bool operator ==(Object other) =>
      identical(this, other) ||
      (other is CachedCountingEvent &&
          other.id == this.id &&
          other.trackId == this.trackId &&
          other.direction == this.direction &&
          other.xMm == this.xMm &&
          other.yMm == this.yMm &&
          other.timestampUs == this.timestampUs &&
          other.createdAt == this.createdAt);
}

class CountingEventsCompanion extends UpdateCompanion<CachedCountingEvent> {
  final Value<int> id;
  final Value<int> trackId;
  final Value<String> direction;
  final Value<double> xMm;
  final Value<double> yMm;
  final Value<int> timestampUs;
  final Value<DateTime> createdAt;
  const CountingEventsCompanion({
    this.id = const Value.absent(),
    this.trackId = const Value.absent(),
    this.direction = const Value.absent(),
    this.xMm = const Value.absent(),
    this.yMm = const Value.absent(),
    this.timestampUs = const Value.absent(),
    this.createdAt = const Value.absent(),
  });
  CountingEventsCompanion.insert({
    this.id = const Value.absent(),
    required int trackId,
    required String direction,
    required double xMm,
    required double yMm,
    required int timestampUs,
    this.createdAt = const Value.absent(),
  })  : trackId = Value(trackId),
        direction = Value(direction),
        xMm = Value(xMm),
        yMm = Value(yMm),
        timestampUs = Value(timestampUs);
  static Insertable<CachedCountingEvent> custom({
    Expression<int>? id,
    Expression<int>? trackId,
    Expression<String>? direction,
    Expression<double>? xMm,
    Expression<double>? yMm,
    Expression<int>? timestampUs,
    Expression<DateTime>? createdAt,
  }) {
    return RawValuesInsertable({
      if (id != null) 'id': id,
      if (trackId != null) 'track_id': trackId,
      if (direction != null) 'direction': direction,
      if (xMm != null) 'x_mm': xMm,
      if (yMm != null) 'y_mm': yMm,
      if (timestampUs != null) 'timestamp_us': timestampUs,
      if (createdAt != null) 'created_at': createdAt,
    });
  }

  CountingEventsCompanion copyWith(
      {Value<int>? id,
      Value<int>? trackId,
      Value<String>? direction,
      Value<double>? xMm,
      Value<double>? yMm,
      Value<int>? timestampUs,
      Value<DateTime>? createdAt}) {
    return CountingEventsCompanion(
      id: id ?? this.id,
      trackId: trackId ?? this.trackId,
      direction: direction ?? this.direction,
      xMm: xMm ?? this.xMm,
      yMm: yMm ?? this.yMm,
      timestampUs: timestampUs ?? this.timestampUs,
      createdAt: createdAt ?? this.createdAt,
    );
  }

  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    if (id.present) {
      map['id'] = Variable<int>(id.value);
    }
    if (trackId.present) {
      map['track_id'] = Variable<int>(trackId.value);
    }
    if (direction.present) {
      map['direction'] = Variable<String>(direction.value);
    }
    if (xMm.present) {
      map['x_mm'] = Variable<double>(xMm.value);
    }
    if (yMm.present) {
      map['y_mm'] = Variable<double>(yMm.value);
    }
    if (timestampUs.present) {
      map['timestamp_us'] = Variable<int>(timestampUs.value);
    }
    if (createdAt.present) {
      map['created_at'] = Variable<DateTime>(createdAt.value);
    }
    return map;
  }

  @override
  String toString() {
    return (StringBuffer('CountingEventsCompanion(')
          ..write('id: $id, ')
          ..write('trackId: $trackId, ')
          ..write('direction: $direction, ')
          ..write('xMm: $xMm, ')
          ..write('yMm: $yMm, ')
          ..write('timestampUs: $timestampUs, ')
          ..write('createdAt: $createdAt')
          ..write(')'))
        .toString();
  }
}

class $DrmLogEntriesTable extends DrmLogEntries
    with TableInfo<$DrmLogEntriesTable, CachedDrmLogEntry> {
  @override
  final GeneratedDatabase attachedDatabase;
  final String? _alias;
  $DrmLogEntriesTable(this.attachedDatabase, [this._alias]);
  static const VerificationMeta _idMeta = const VerificationMeta('id');
  @override
  late final GeneratedColumn<int> id = GeneratedColumn<int>(
      'id', aliasedName, false,
      hasAutoIncrement: true,
      type: DriftSqlType.int,
      requiredDuringInsert: false,
      defaultConstraints:
          GeneratedColumn.constraintIsAlways('PRIMARY KEY AUTOINCREMENT'));
  static const VerificationMeta _timestampUsMeta =
      const VerificationMeta('timestampUs');
  @override
  late final GeneratedColumn<int> timestampUs = GeneratedColumn<int>(
      'timestamp_us', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _eventMeta = const VerificationMeta('event');
  @override
  late final GeneratedColumn<String> event = GeneratedColumn<String>(
      'event', aliasedName, false,
      type: DriftSqlType.string, requiredDuringInsert: true);
  static const VerificationMeta _processMeta =
      const VerificationMeta('process');
  @override
  late final GeneratedColumn<String> process = GeneratedColumn<String>(
      'process', aliasedName, false,
      type: DriftSqlType.string, requiredDuringInsert: true);
  static const VerificationMeta _oldPriorityMeta =
      const VerificationMeta('oldPriority');
  @override
  late final GeneratedColumn<int> oldPriority = GeneratedColumn<int>(
      'old_priority', aliasedName, true,
      type: DriftSqlType.int, requiredDuringInsert: false);
  static const VerificationMeta _newPriorityMeta =
      const VerificationMeta('newPriority');
  @override
  late final GeneratedColumn<int> newPriority = GeneratedColumn<int>(
      'new_priority', aliasedName, true,
      type: DriftSqlType.int, requiredDuringInsert: false);
  static const VerificationMeta _detailsMeta =
      const VerificationMeta('details');
  @override
  late final GeneratedColumn<String> details = GeneratedColumn<String>(
      'details', aliasedName, true,
      type: DriftSqlType.string, requiredDuringInsert: false);
  static const VerificationMeta _createdAtMeta =
      const VerificationMeta('createdAt');
  @override
  late final GeneratedColumn<DateTime> createdAt = GeneratedColumn<DateTime>(
      'created_at', aliasedName, false,
      type: DriftSqlType.dateTime,
      requiredDuringInsert: false,
      defaultValue: currentDateAndTime);
  @override
  List<GeneratedColumn> get $columns => [
        id,
        timestampUs,
        event,
        process,
        oldPriority,
        newPriority,
        details,
        createdAt
      ];
  @override
  String get aliasedName => _alias ?? actualTableName;
  @override
  String get actualTableName => $name;
  static const String $name = 'drm_log_entries';
  @override
  VerificationContext validateIntegrity(Insertable<CachedDrmLogEntry> instance,
      {bool isInserting = false}) {
    final context = VerificationContext();
    final data = instance.toColumns(true);
    if (data.containsKey('id')) {
      context.handle(_idMeta, id.isAcceptableOrUnknown(data['id']!, _idMeta));
    }
    if (data.containsKey('timestamp_us')) {
      context.handle(
          _timestampUsMeta,
          timestampUs.isAcceptableOrUnknown(
              data['timestamp_us']!, _timestampUsMeta));
    } else if (isInserting) {
      context.missing(_timestampUsMeta);
    }
    if (data.containsKey('event')) {
      context.handle(
          _eventMeta, event.isAcceptableOrUnknown(data['event']!, _eventMeta));
    } else if (isInserting) {
      context.missing(_eventMeta);
    }
    if (data.containsKey('process')) {
      context.handle(_processMeta,
          process.isAcceptableOrUnknown(data['process']!, _processMeta));
    } else if (isInserting) {
      context.missing(_processMeta);
    }
    if (data.containsKey('old_priority')) {
      context.handle(
          _oldPriorityMeta,
          oldPriority.isAcceptableOrUnknown(
              data['old_priority']!, _oldPriorityMeta));
    }
    if (data.containsKey('new_priority')) {
      context.handle(
          _newPriorityMeta,
          newPriority.isAcceptableOrUnknown(
              data['new_priority']!, _newPriorityMeta));
    }
    if (data.containsKey('details')) {
      context.handle(_detailsMeta,
          details.isAcceptableOrUnknown(data['details']!, _detailsMeta));
    }
    if (data.containsKey('created_at')) {
      context.handle(_createdAtMeta,
          createdAt.isAcceptableOrUnknown(data['created_at']!, _createdAtMeta));
    }
    return context;
  }

  @override
  Set<GeneratedColumn> get $primaryKey => {id};
  @override
  CachedDrmLogEntry map(Map<String, dynamic> data, {String? tablePrefix}) {
    final effectivePrefix = tablePrefix != null ? '$tablePrefix.' : '';
    return CachedDrmLogEntry(
      id: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}id'])!,
      timestampUs: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}timestamp_us'])!,
      event: attachedDatabase.typeMapping
          .read(DriftSqlType.string, data['${effectivePrefix}event'])!,
      process: attachedDatabase.typeMapping
          .read(DriftSqlType.string, data['${effectivePrefix}process'])!,
      oldPriority: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}old_priority']),
      newPriority: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}new_priority']),
      details: attachedDatabase.typeMapping
          .read(DriftSqlType.string, data['${effectivePrefix}details']),
      createdAt: attachedDatabase.typeMapping
          .read(DriftSqlType.dateTime, data['${effectivePrefix}created_at'])!,
    );
  }

  @override
  $DrmLogEntriesTable createAlias(String alias) {
    return $DrmLogEntriesTable(attachedDatabase, alias);
  }
}

class CachedDrmLogEntry extends DataClass
    implements Insertable<CachedDrmLogEntry> {
  final int id;
  final int timestampUs;
  final String event;
  final String process;
  final int? oldPriority;
  final int? newPriority;
  final String? details;
  final DateTime createdAt;
  const CachedDrmLogEntry(
      {required this.id,
      required this.timestampUs,
      required this.event,
      required this.process,
      this.oldPriority,
      this.newPriority,
      this.details,
      required this.createdAt});
  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    map['id'] = Variable<int>(id);
    map['timestamp_us'] = Variable<int>(timestampUs);
    map['event'] = Variable<String>(event);
    map['process'] = Variable<String>(process);
    if (!nullToAbsent || oldPriority != null) {
      map['old_priority'] = Variable<int>(oldPriority);
    }
    if (!nullToAbsent || newPriority != null) {
      map['new_priority'] = Variable<int>(newPriority);
    }
    if (!nullToAbsent || details != null) {
      map['details'] = Variable<String>(details);
    }
    map['created_at'] = Variable<DateTime>(createdAt);
    return map;
  }

  DrmLogEntriesCompanion toCompanion(bool nullToAbsent) {
    return DrmLogEntriesCompanion(
      id: Value(id),
      timestampUs: Value(timestampUs),
      event: Value(event),
      process: Value(process),
      oldPriority: oldPriority == null && nullToAbsent
          ? const Value.absent()
          : Value(oldPriority),
      newPriority: newPriority == null && nullToAbsent
          ? const Value.absent()
          : Value(newPriority),
      details: details == null && nullToAbsent
          ? const Value.absent()
          : Value(details),
      createdAt: Value(createdAt),
    );
  }

  factory CachedDrmLogEntry.fromJson(Map<String, dynamic> json,
      {ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return CachedDrmLogEntry(
      id: serializer.fromJson<int>(json['id']),
      timestampUs: serializer.fromJson<int>(json['timestampUs']),
      event: serializer.fromJson<String>(json['event']),
      process: serializer.fromJson<String>(json['process']),
      oldPriority: serializer.fromJson<int?>(json['oldPriority']),
      newPriority: serializer.fromJson<int?>(json['newPriority']),
      details: serializer.fromJson<String?>(json['details']),
      createdAt: serializer.fromJson<DateTime>(json['createdAt']),
    );
  }
  @override
  Map<String, dynamic> toJson({ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return <String, dynamic>{
      'id': serializer.toJson<int>(id),
      'timestampUs': serializer.toJson<int>(timestampUs),
      'event': serializer.toJson<String>(event),
      'process': serializer.toJson<String>(process),
      'oldPriority': serializer.toJson<int?>(oldPriority),
      'newPriority': serializer.toJson<int?>(newPriority),
      'details': serializer.toJson<String?>(details),
      'createdAt': serializer.toJson<DateTime>(createdAt),
    };
  }

  CachedDrmLogEntry copyWith(
          {int? id,
          int? timestampUs,
          String? event,
          String? process,
          Value<int?> oldPriority = const Value.absent(),
          Value<int?> newPriority = const Value.absent(),
          Value<String?> details = const Value.absent(),
          DateTime? createdAt}) =>
      CachedDrmLogEntry(
        id: id ?? this.id,
        timestampUs: timestampUs ?? this.timestampUs,
        event: event ?? this.event,
        process: process ?? this.process,
        oldPriority: oldPriority.present ? oldPriority.value : this.oldPriority,
        newPriority: newPriority.present ? newPriority.value : this.newPriority,
        details: details.present ? details.value : this.details,
        createdAt: createdAt ?? this.createdAt,
      );
  CachedDrmLogEntry copyWithCompanion(DrmLogEntriesCompanion data) {
    return CachedDrmLogEntry(
      id: data.id.present ? data.id.value : this.id,
      timestampUs:
          data.timestampUs.present ? data.timestampUs.value : this.timestampUs,
      event: data.event.present ? data.event.value : this.event,
      process: data.process.present ? data.process.value : this.process,
      oldPriority:
          data.oldPriority.present ? data.oldPriority.value : this.oldPriority,
      newPriority:
          data.newPriority.present ? data.newPriority.value : this.newPriority,
      details: data.details.present ? data.details.value : this.details,
      createdAt: data.createdAt.present ? data.createdAt.value : this.createdAt,
    );
  }

  @override
  String toString() {
    return (StringBuffer('CachedDrmLogEntry(')
          ..write('id: $id, ')
          ..write('timestampUs: $timestampUs, ')
          ..write('event: $event, ')
          ..write('process: $process, ')
          ..write('oldPriority: $oldPriority, ')
          ..write('newPriority: $newPriority, ')
          ..write('details: $details, ')
          ..write('createdAt: $createdAt')
          ..write(')'))
        .toString();
  }

  @override
  int get hashCode => Object.hash(id, timestampUs, event, process, oldPriority,
      newPriority, details, createdAt);
  @override
  bool operator ==(Object other) =>
      identical(this, other) ||
      (other is CachedDrmLogEntry &&
          other.id == this.id &&
          other.timestampUs == this.timestampUs &&
          other.event == this.event &&
          other.process == this.process &&
          other.oldPriority == this.oldPriority &&
          other.newPriority == this.newPriority &&
          other.details == this.details &&
          other.createdAt == this.createdAt);
}

class DrmLogEntriesCompanion extends UpdateCompanion<CachedDrmLogEntry> {
  final Value<int> id;
  final Value<int> timestampUs;
  final Value<String> event;
  final Value<String> process;
  final Value<int?> oldPriority;
  final Value<int?> newPriority;
  final Value<String?> details;
  final Value<DateTime> createdAt;
  const DrmLogEntriesCompanion({
    this.id = const Value.absent(),
    this.timestampUs = const Value.absent(),
    this.event = const Value.absent(),
    this.process = const Value.absent(),
    this.oldPriority = const Value.absent(),
    this.newPriority = const Value.absent(),
    this.details = const Value.absent(),
    this.createdAt = const Value.absent(),
  });
  DrmLogEntriesCompanion.insert({
    this.id = const Value.absent(),
    required int timestampUs,
    required String event,
    required String process,
    this.oldPriority = const Value.absent(),
    this.newPriority = const Value.absent(),
    this.details = const Value.absent(),
    this.createdAt = const Value.absent(),
  })  : timestampUs = Value(timestampUs),
        event = Value(event),
        process = Value(process);
  static Insertable<CachedDrmLogEntry> custom({
    Expression<int>? id,
    Expression<int>? timestampUs,
    Expression<String>? event,
    Expression<String>? process,
    Expression<int>? oldPriority,
    Expression<int>? newPriority,
    Expression<String>? details,
    Expression<DateTime>? createdAt,
  }) {
    return RawValuesInsertable({
      if (id != null) 'id': id,
      if (timestampUs != null) 'timestamp_us': timestampUs,
      if (event != null) 'event': event,
      if (process != null) 'process': process,
      if (oldPriority != null) 'old_priority': oldPriority,
      if (newPriority != null) 'new_priority': newPriority,
      if (details != null) 'details': details,
      if (createdAt != null) 'created_at': createdAt,
    });
  }

  DrmLogEntriesCompanion copyWith(
      {Value<int>? id,
      Value<int>? timestampUs,
      Value<String>? event,
      Value<String>? process,
      Value<int?>? oldPriority,
      Value<int?>? newPriority,
      Value<String?>? details,
      Value<DateTime>? createdAt}) {
    return DrmLogEntriesCompanion(
      id: id ?? this.id,
      timestampUs: timestampUs ?? this.timestampUs,
      event: event ?? this.event,
      process: process ?? this.process,
      oldPriority: oldPriority ?? this.oldPriority,
      newPriority: newPriority ?? this.newPriority,
      details: details ?? this.details,
      createdAt: createdAt ?? this.createdAt,
    );
  }

  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    if (id.present) {
      map['id'] = Variable<int>(id.value);
    }
    if (timestampUs.present) {
      map['timestamp_us'] = Variable<int>(timestampUs.value);
    }
    if (event.present) {
      map['event'] = Variable<String>(event.value);
    }
    if (process.present) {
      map['process'] = Variable<String>(process.value);
    }
    if (oldPriority.present) {
      map['old_priority'] = Variable<int>(oldPriority.value);
    }
    if (newPriority.present) {
      map['new_priority'] = Variable<int>(newPriority.value);
    }
    if (details.present) {
      map['details'] = Variable<String>(details.value);
    }
    if (createdAt.present) {
      map['created_at'] = Variable<DateTime>(createdAt.value);
    }
    return map;
  }

  @override
  String toString() {
    return (StringBuffer('DrmLogEntriesCompanion(')
          ..write('id: $id, ')
          ..write('timestampUs: $timestampUs, ')
          ..write('event: $event, ')
          ..write('process: $process, ')
          ..write('oldPriority: $oldPriority, ')
          ..write('newPriority: $newPriority, ')
          ..write('details: $details, ')
          ..write('createdAt: $createdAt')
          ..write(')'))
        .toString();
  }
}

class $LatestStatesTable extends LatestStates
    with TableInfo<$LatestStatesTable, LatestState> {
  @override
  final GeneratedDatabase attachedDatabase;
  final String? _alias;
  $LatestStatesTable(this.attachedDatabase, [this._alias]);
  static const VerificationMeta _topicMeta = const VerificationMeta('topic');
  @override
  late final GeneratedColumn<String> topic = GeneratedColumn<String>(
      'topic', aliasedName, false,
      type: DriftSqlType.string, requiredDuringInsert: true);
  static const VerificationMeta _jsonPayloadMeta =
      const VerificationMeta('jsonPayload');
  @override
  late final GeneratedColumn<String> jsonPayload = GeneratedColumn<String>(
      'json_payload', aliasedName, false,
      type: DriftSqlType.string, requiredDuringInsert: true);
  static const VerificationMeta _updatedAtMeta =
      const VerificationMeta('updatedAt');
  @override
  late final GeneratedColumn<DateTime> updatedAt = GeneratedColumn<DateTime>(
      'updated_at', aliasedName, false,
      type: DriftSqlType.dateTime,
      requiredDuringInsert: false,
      defaultValue: currentDateAndTime);
  @override
  List<GeneratedColumn> get $columns => [topic, jsonPayload, updatedAt];
  @override
  String get aliasedName => _alias ?? actualTableName;
  @override
  String get actualTableName => $name;
  static const String $name = 'latest_states';
  @override
  VerificationContext validateIntegrity(Insertable<LatestState> instance,
      {bool isInserting = false}) {
    final context = VerificationContext();
    final data = instance.toColumns(true);
    if (data.containsKey('topic')) {
      context.handle(
          _topicMeta, topic.isAcceptableOrUnknown(data['topic']!, _topicMeta));
    } else if (isInserting) {
      context.missing(_topicMeta);
    }
    if (data.containsKey('json_payload')) {
      context.handle(
          _jsonPayloadMeta,
          jsonPayload.isAcceptableOrUnknown(
              data['json_payload']!, _jsonPayloadMeta));
    } else if (isInserting) {
      context.missing(_jsonPayloadMeta);
    }
    if (data.containsKey('updated_at')) {
      context.handle(_updatedAtMeta,
          updatedAt.isAcceptableOrUnknown(data['updated_at']!, _updatedAtMeta));
    }
    return context;
  }

  @override
  Set<GeneratedColumn> get $primaryKey => {topic};
  @override
  LatestState map(Map<String, dynamic> data, {String? tablePrefix}) {
    final effectivePrefix = tablePrefix != null ? '$tablePrefix.' : '';
    return LatestState(
      topic: attachedDatabase.typeMapping
          .read(DriftSqlType.string, data['${effectivePrefix}topic'])!,
      jsonPayload: attachedDatabase.typeMapping
          .read(DriftSqlType.string, data['${effectivePrefix}json_payload'])!,
      updatedAt: attachedDatabase.typeMapping
          .read(DriftSqlType.dateTime, data['${effectivePrefix}updated_at'])!,
    );
  }

  @override
  $LatestStatesTable createAlias(String alias) {
    return $LatestStatesTable(attachedDatabase, alias);
  }
}

class LatestState extends DataClass implements Insertable<LatestState> {
  final String topic;
  final String jsonPayload;
  final DateTime updatedAt;
  const LatestState(
      {required this.topic,
      required this.jsonPayload,
      required this.updatedAt});
  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    map['topic'] = Variable<String>(topic);
    map['json_payload'] = Variable<String>(jsonPayload);
    map['updated_at'] = Variable<DateTime>(updatedAt);
    return map;
  }

  LatestStatesCompanion toCompanion(bool nullToAbsent) {
    return LatestStatesCompanion(
      topic: Value(topic),
      jsonPayload: Value(jsonPayload),
      updatedAt: Value(updatedAt),
    );
  }

  factory LatestState.fromJson(Map<String, dynamic> json,
      {ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return LatestState(
      topic: serializer.fromJson<String>(json['topic']),
      jsonPayload: serializer.fromJson<String>(json['jsonPayload']),
      updatedAt: serializer.fromJson<DateTime>(json['updatedAt']),
    );
  }
  @override
  Map<String, dynamic> toJson({ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return <String, dynamic>{
      'topic': serializer.toJson<String>(topic),
      'jsonPayload': serializer.toJson<String>(jsonPayload),
      'updatedAt': serializer.toJson<DateTime>(updatedAt),
    };
  }

  LatestState copyWith(
          {String? topic, String? jsonPayload, DateTime? updatedAt}) =>
      LatestState(
        topic: topic ?? this.topic,
        jsonPayload: jsonPayload ?? this.jsonPayload,
        updatedAt: updatedAt ?? this.updatedAt,
      );
  LatestState copyWithCompanion(LatestStatesCompanion data) {
    return LatestState(
      topic: data.topic.present ? data.topic.value : this.topic,
      jsonPayload:
          data.jsonPayload.present ? data.jsonPayload.value : this.jsonPayload,
      updatedAt: data.updatedAt.present ? data.updatedAt.value : this.updatedAt,
    );
  }

  @override
  String toString() {
    return (StringBuffer('LatestState(')
          ..write('topic: $topic, ')
          ..write('jsonPayload: $jsonPayload, ')
          ..write('updatedAt: $updatedAt')
          ..write(')'))
        .toString();
  }

  @override
  int get hashCode => Object.hash(topic, jsonPayload, updatedAt);
  @override
  bool operator ==(Object other) =>
      identical(this, other) ||
      (other is LatestState &&
          other.topic == this.topic &&
          other.jsonPayload == this.jsonPayload &&
          other.updatedAt == this.updatedAt);
}

class LatestStatesCompanion extends UpdateCompanion<LatestState> {
  final Value<String> topic;
  final Value<String> jsonPayload;
  final Value<DateTime> updatedAt;
  final Value<int> rowid;
  const LatestStatesCompanion({
    this.topic = const Value.absent(),
    this.jsonPayload = const Value.absent(),
    this.updatedAt = const Value.absent(),
    this.rowid = const Value.absent(),
  });
  LatestStatesCompanion.insert({
    required String topic,
    required String jsonPayload,
    this.updatedAt = const Value.absent(),
    this.rowid = const Value.absent(),
  })  : topic = Value(topic),
        jsonPayload = Value(jsonPayload);
  static Insertable<LatestState> custom({
    Expression<String>? topic,
    Expression<String>? jsonPayload,
    Expression<DateTime>? updatedAt,
    Expression<int>? rowid,
  }) {
    return RawValuesInsertable({
      if (topic != null) 'topic': topic,
      if (jsonPayload != null) 'json_payload': jsonPayload,
      if (updatedAt != null) 'updated_at': updatedAt,
      if (rowid != null) 'rowid': rowid,
    });
  }

  LatestStatesCompanion copyWith(
      {Value<String>? topic,
      Value<String>? jsonPayload,
      Value<DateTime>? updatedAt,
      Value<int>? rowid}) {
    return LatestStatesCompanion(
      topic: topic ?? this.topic,
      jsonPayload: jsonPayload ?? this.jsonPayload,
      updatedAt: updatedAt ?? this.updatedAt,
      rowid: rowid ?? this.rowid,
    );
  }

  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    if (topic.present) {
      map['topic'] = Variable<String>(topic.value);
    }
    if (jsonPayload.present) {
      map['json_payload'] = Variable<String>(jsonPayload.value);
    }
    if (updatedAt.present) {
      map['updated_at'] = Variable<DateTime>(updatedAt.value);
    }
    if (rowid.present) {
      map['rowid'] = Variable<int>(rowid.value);
    }
    return map;
  }

  @override
  String toString() {
    return (StringBuffer('LatestStatesCompanion(')
          ..write('topic: $topic, ')
          ..write('jsonPayload: $jsonPayload, ')
          ..write('updatedAt: $updatedAt, ')
          ..write('rowid: $rowid')
          ..write(')'))
        .toString();
  }
}

class $ExportQueueTable extends ExportQueue
    with TableInfo<$ExportQueueTable, ExportQueueData> {
  @override
  final GeneratedDatabase attachedDatabase;
  final String? _alias;
  $ExportQueueTable(this.attachedDatabase, [this._alias]);
  static const VerificationMeta _idMeta = const VerificationMeta('id');
  @override
  late final GeneratedColumn<int> id = GeneratedColumn<int>(
      'id', aliasedName, false,
      hasAutoIncrement: true,
      type: DriftSqlType.int,
      requiredDuringInsert: false,
      defaultConstraints:
          GeneratedColumn.constraintIsAlways('PRIMARY KEY AUTOINCREMENT'));
  static const VerificationMeta _cameraMeta = const VerificationMeta('camera');
  @override
  late final GeneratedColumn<int> camera = GeneratedColumn<int>(
      'camera', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _startTimeMeta =
      const VerificationMeta('startTime');
  @override
  late final GeneratedColumn<int> startTime = GeneratedColumn<int>(
      'start_time', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _endTimeMeta =
      const VerificationMeta('endTime');
  @override
  late final GeneratedColumn<int> endTime = GeneratedColumn<int>(
      'end_time', aliasedName, false,
      type: DriftSqlType.int, requiredDuringInsert: true);
  static const VerificationMeta _codecMeta = const VerificationMeta('codec');
  @override
  late final GeneratedColumn<String> codec = GeneratedColumn<String>(
      'codec', aliasedName, false,
      type: DriftSqlType.string, requiredDuringInsert: true);
  static const VerificationMeta _sentMeta = const VerificationMeta('sent');
  @override
  late final GeneratedColumn<bool> sent = GeneratedColumn<bool>(
      'sent', aliasedName, false,
      type: DriftSqlType.bool,
      requiredDuringInsert: false,
      defaultConstraints:
          GeneratedColumn.constraintIsAlways('CHECK ("sent" IN (0, 1))'),
      defaultValue: const Constant(false));
  static const VerificationMeta _createdAtMeta =
      const VerificationMeta('createdAt');
  @override
  late final GeneratedColumn<DateTime> createdAt = GeneratedColumn<DateTime>(
      'created_at', aliasedName, false,
      type: DriftSqlType.dateTime,
      requiredDuringInsert: false,
      defaultValue: currentDateAndTime);
  @override
  List<GeneratedColumn> get $columns =>
      [id, camera, startTime, endTime, codec, sent, createdAt];
  @override
  String get aliasedName => _alias ?? actualTableName;
  @override
  String get actualTableName => $name;
  static const String $name = 'export_queue';
  @override
  VerificationContext validateIntegrity(Insertable<ExportQueueData> instance,
      {bool isInserting = false}) {
    final context = VerificationContext();
    final data = instance.toColumns(true);
    if (data.containsKey('id')) {
      context.handle(_idMeta, id.isAcceptableOrUnknown(data['id']!, _idMeta));
    }
    if (data.containsKey('camera')) {
      context.handle(_cameraMeta,
          camera.isAcceptableOrUnknown(data['camera']!, _cameraMeta));
    } else if (isInserting) {
      context.missing(_cameraMeta);
    }
    if (data.containsKey('start_time')) {
      context.handle(_startTimeMeta,
          startTime.isAcceptableOrUnknown(data['start_time']!, _startTimeMeta));
    } else if (isInserting) {
      context.missing(_startTimeMeta);
    }
    if (data.containsKey('end_time')) {
      context.handle(_endTimeMeta,
          endTime.isAcceptableOrUnknown(data['end_time']!, _endTimeMeta));
    } else if (isInserting) {
      context.missing(_endTimeMeta);
    }
    if (data.containsKey('codec')) {
      context.handle(
          _codecMeta, codec.isAcceptableOrUnknown(data['codec']!, _codecMeta));
    } else if (isInserting) {
      context.missing(_codecMeta);
    }
    if (data.containsKey('sent')) {
      context.handle(
          _sentMeta, sent.isAcceptableOrUnknown(data['sent']!, _sentMeta));
    }
    if (data.containsKey('created_at')) {
      context.handle(_createdAtMeta,
          createdAt.isAcceptableOrUnknown(data['created_at']!, _createdAtMeta));
    }
    return context;
  }

  @override
  Set<GeneratedColumn> get $primaryKey => {id};
  @override
  ExportQueueData map(Map<String, dynamic> data, {String? tablePrefix}) {
    final effectivePrefix = tablePrefix != null ? '$tablePrefix.' : '';
    return ExportQueueData(
      id: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}id'])!,
      camera: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}camera'])!,
      startTime: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}start_time'])!,
      endTime: attachedDatabase.typeMapping
          .read(DriftSqlType.int, data['${effectivePrefix}end_time'])!,
      codec: attachedDatabase.typeMapping
          .read(DriftSqlType.string, data['${effectivePrefix}codec'])!,
      sent: attachedDatabase.typeMapping
          .read(DriftSqlType.bool, data['${effectivePrefix}sent'])!,
      createdAt: attachedDatabase.typeMapping
          .read(DriftSqlType.dateTime, data['${effectivePrefix}created_at'])!,
    );
  }

  @override
  $ExportQueueTable createAlias(String alias) {
    return $ExportQueueTable(attachedDatabase, alias);
  }
}

class ExportQueueData extends DataClass implements Insertable<ExportQueueData> {
  final int id;
  final int camera;
  final int startTime;
  final int endTime;
  final String codec;
  final bool sent;
  final DateTime createdAt;
  const ExportQueueData(
      {required this.id,
      required this.camera,
      required this.startTime,
      required this.endTime,
      required this.codec,
      required this.sent,
      required this.createdAt});
  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    map['id'] = Variable<int>(id);
    map['camera'] = Variable<int>(camera);
    map['start_time'] = Variable<int>(startTime);
    map['end_time'] = Variable<int>(endTime);
    map['codec'] = Variable<String>(codec);
    map['sent'] = Variable<bool>(sent);
    map['created_at'] = Variable<DateTime>(createdAt);
    return map;
  }

  ExportQueueCompanion toCompanion(bool nullToAbsent) {
    return ExportQueueCompanion(
      id: Value(id),
      camera: Value(camera),
      startTime: Value(startTime),
      endTime: Value(endTime),
      codec: Value(codec),
      sent: Value(sent),
      createdAt: Value(createdAt),
    );
  }

  factory ExportQueueData.fromJson(Map<String, dynamic> json,
      {ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return ExportQueueData(
      id: serializer.fromJson<int>(json['id']),
      camera: serializer.fromJson<int>(json['camera']),
      startTime: serializer.fromJson<int>(json['startTime']),
      endTime: serializer.fromJson<int>(json['endTime']),
      codec: serializer.fromJson<String>(json['codec']),
      sent: serializer.fromJson<bool>(json['sent']),
      createdAt: serializer.fromJson<DateTime>(json['createdAt']),
    );
  }
  @override
  Map<String, dynamic> toJson({ValueSerializer? serializer}) {
    serializer ??= driftRuntimeOptions.defaultSerializer;
    return <String, dynamic>{
      'id': serializer.toJson<int>(id),
      'camera': serializer.toJson<int>(camera),
      'startTime': serializer.toJson<int>(startTime),
      'endTime': serializer.toJson<int>(endTime),
      'codec': serializer.toJson<String>(codec),
      'sent': serializer.toJson<bool>(sent),
      'createdAt': serializer.toJson<DateTime>(createdAt),
    };
  }

  ExportQueueData copyWith(
          {int? id,
          int? camera,
          int? startTime,
          int? endTime,
          String? codec,
          bool? sent,
          DateTime? createdAt}) =>
      ExportQueueData(
        id: id ?? this.id,
        camera: camera ?? this.camera,
        startTime: startTime ?? this.startTime,
        endTime: endTime ?? this.endTime,
        codec: codec ?? this.codec,
        sent: sent ?? this.sent,
        createdAt: createdAt ?? this.createdAt,
      );
  ExportQueueData copyWithCompanion(ExportQueueCompanion data) {
    return ExportQueueData(
      id: data.id.present ? data.id.value : this.id,
      camera: data.camera.present ? data.camera.value : this.camera,
      startTime: data.startTime.present ? data.startTime.value : this.startTime,
      endTime: data.endTime.present ? data.endTime.value : this.endTime,
      codec: data.codec.present ? data.codec.value : this.codec,
      sent: data.sent.present ? data.sent.value : this.sent,
      createdAt: data.createdAt.present ? data.createdAt.value : this.createdAt,
    );
  }

  @override
  String toString() {
    return (StringBuffer('ExportQueueData(')
          ..write('id: $id, ')
          ..write('camera: $camera, ')
          ..write('startTime: $startTime, ')
          ..write('endTime: $endTime, ')
          ..write('codec: $codec, ')
          ..write('sent: $sent, ')
          ..write('createdAt: $createdAt')
          ..write(')'))
        .toString();
  }

  @override
  int get hashCode =>
      Object.hash(id, camera, startTime, endTime, codec, sent, createdAt);
  @override
  bool operator ==(Object other) =>
      identical(this, other) ||
      (other is ExportQueueData &&
          other.id == this.id &&
          other.camera == this.camera &&
          other.startTime == this.startTime &&
          other.endTime == this.endTime &&
          other.codec == this.codec &&
          other.sent == this.sent &&
          other.createdAt == this.createdAt);
}

class ExportQueueCompanion extends UpdateCompanion<ExportQueueData> {
  final Value<int> id;
  final Value<int> camera;
  final Value<int> startTime;
  final Value<int> endTime;
  final Value<String> codec;
  final Value<bool> sent;
  final Value<DateTime> createdAt;
  const ExportQueueCompanion({
    this.id = const Value.absent(),
    this.camera = const Value.absent(),
    this.startTime = const Value.absent(),
    this.endTime = const Value.absent(),
    this.codec = const Value.absent(),
    this.sent = const Value.absent(),
    this.createdAt = const Value.absent(),
  });
  ExportQueueCompanion.insert({
    this.id = const Value.absent(),
    required int camera,
    required int startTime,
    required int endTime,
    required String codec,
    this.sent = const Value.absent(),
    this.createdAt = const Value.absent(),
  })  : camera = Value(camera),
        startTime = Value(startTime),
        endTime = Value(endTime),
        codec = Value(codec);
  static Insertable<ExportQueueData> custom({
    Expression<int>? id,
    Expression<int>? camera,
    Expression<int>? startTime,
    Expression<int>? endTime,
    Expression<String>? codec,
    Expression<bool>? sent,
    Expression<DateTime>? createdAt,
  }) {
    return RawValuesInsertable({
      if (id != null) 'id': id,
      if (camera != null) 'camera': camera,
      if (startTime != null) 'start_time': startTime,
      if (endTime != null) 'end_time': endTime,
      if (codec != null) 'codec': codec,
      if (sent != null) 'sent': sent,
      if (createdAt != null) 'created_at': createdAt,
    });
  }

  ExportQueueCompanion copyWith(
      {Value<int>? id,
      Value<int>? camera,
      Value<int>? startTime,
      Value<int>? endTime,
      Value<String>? codec,
      Value<bool>? sent,
      Value<DateTime>? createdAt}) {
    return ExportQueueCompanion(
      id: id ?? this.id,
      camera: camera ?? this.camera,
      startTime: startTime ?? this.startTime,
      endTime: endTime ?? this.endTime,
      codec: codec ?? this.codec,
      sent: sent ?? this.sent,
      createdAt: createdAt ?? this.createdAt,
    );
  }

  @override
  Map<String, Expression> toColumns(bool nullToAbsent) {
    final map = <String, Expression>{};
    if (id.present) {
      map['id'] = Variable<int>(id.value);
    }
    if (camera.present) {
      map['camera'] = Variable<int>(camera.value);
    }
    if (startTime.present) {
      map['start_time'] = Variable<int>(startTime.value);
    }
    if (endTime.present) {
      map['end_time'] = Variable<int>(endTime.value);
    }
    if (codec.present) {
      map['codec'] = Variable<String>(codec.value);
    }
    if (sent.present) {
      map['sent'] = Variable<bool>(sent.value);
    }
    if (createdAt.present) {
      map['created_at'] = Variable<DateTime>(createdAt.value);
    }
    return map;
  }

  @override
  String toString() {
    return (StringBuffer('ExportQueueCompanion(')
          ..write('id: $id, ')
          ..write('camera: $camera, ')
          ..write('startTime: $startTime, ')
          ..write('endTime: $endTime, ')
          ..write('codec: $codec, ')
          ..write('sent: $sent, ')
          ..write('createdAt: $createdAt')
          ..write(')'))
        .toString();
  }
}

abstract class _$LocalDatabase extends GeneratedDatabase {
  _$LocalDatabase(QueryExecutor e) : super(e);
  $LocalDatabaseManager get managers => $LocalDatabaseManager(this);
  late final $GpsHistoryTable gpsHistory = $GpsHistoryTable(this);
  late final $CountingHistoryTable countingHistory =
      $CountingHistoryTable(this);
  late final $CountingEventsTable countingEvents = $CountingEventsTable(this);
  late final $DrmLogEntriesTable drmLogEntries = $DrmLogEntriesTable(this);
  late final $LatestStatesTable latestStates = $LatestStatesTable(this);
  late final $ExportQueueTable exportQueue = $ExportQueueTable(this);
  @override
  Iterable<TableInfo<Table, Object?>> get allTables =>
      allSchemaEntities.whereType<TableInfo<Table, Object?>>();
  @override
  List<DatabaseSchemaEntity> get allSchemaEntities => [
        gpsHistory,
        countingHistory,
        countingEvents,
        drmLogEntries,
        latestStates,
        exportQueue
      ];
}

typedef $$GpsHistoryTableCreateCompanionBuilder = GpsHistoryCompanion Function({
  Value<int> id,
  required double lat,
  required double lon,
  required double alt,
  required double speed,
  required int sats,
  required int timestampUs,
  Value<DateTime> createdAt,
});
typedef $$GpsHistoryTableUpdateCompanionBuilder = GpsHistoryCompanion Function({
  Value<int> id,
  Value<double> lat,
  Value<double> lon,
  Value<double> alt,
  Value<double> speed,
  Value<int> sats,
  Value<int> timestampUs,
  Value<DateTime> createdAt,
});

class $$GpsHistoryTableFilterComposer
    extends Composer<_$LocalDatabase, $GpsHistoryTable> {
  $$GpsHistoryTableFilterComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnFilters<int> get id => $composableBuilder(
      column: $table.id, builder: (column) => ColumnFilters(column));

  ColumnFilters<double> get lat => $composableBuilder(
      column: $table.lat, builder: (column) => ColumnFilters(column));

  ColumnFilters<double> get lon => $composableBuilder(
      column: $table.lon, builder: (column) => ColumnFilters(column));

  ColumnFilters<double> get alt => $composableBuilder(
      column: $table.alt, builder: (column) => ColumnFilters(column));

  ColumnFilters<double> get speed => $composableBuilder(
      column: $table.speed, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get sats => $composableBuilder(
      column: $table.sats, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => ColumnFilters(column));

  ColumnFilters<DateTime> get createdAt => $composableBuilder(
      column: $table.createdAt, builder: (column) => ColumnFilters(column));
}

class $$GpsHistoryTableOrderingComposer
    extends Composer<_$LocalDatabase, $GpsHistoryTable> {
  $$GpsHistoryTableOrderingComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnOrderings<int> get id => $composableBuilder(
      column: $table.id, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<double> get lat => $composableBuilder(
      column: $table.lat, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<double> get lon => $composableBuilder(
      column: $table.lon, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<double> get alt => $composableBuilder(
      column: $table.alt, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<double> get speed => $composableBuilder(
      column: $table.speed, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get sats => $composableBuilder(
      column: $table.sats, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<DateTime> get createdAt => $composableBuilder(
      column: $table.createdAt, builder: (column) => ColumnOrderings(column));
}

class $$GpsHistoryTableAnnotationComposer
    extends Composer<_$LocalDatabase, $GpsHistoryTable> {
  $$GpsHistoryTableAnnotationComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  GeneratedColumn<int> get id =>
      $composableBuilder(column: $table.id, builder: (column) => column);

  GeneratedColumn<double> get lat =>
      $composableBuilder(column: $table.lat, builder: (column) => column);

  GeneratedColumn<double> get lon =>
      $composableBuilder(column: $table.lon, builder: (column) => column);

  GeneratedColumn<double> get alt =>
      $composableBuilder(column: $table.alt, builder: (column) => column);

  GeneratedColumn<double> get speed =>
      $composableBuilder(column: $table.speed, builder: (column) => column);

  GeneratedColumn<int> get sats =>
      $composableBuilder(column: $table.sats, builder: (column) => column);

  GeneratedColumn<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => column);

  GeneratedColumn<DateTime> get createdAt =>
      $composableBuilder(column: $table.createdAt, builder: (column) => column);
}

class $$GpsHistoryTableTableManager extends RootTableManager<
    _$LocalDatabase,
    $GpsHistoryTable,
    GpsHistoryData,
    $$GpsHistoryTableFilterComposer,
    $$GpsHistoryTableOrderingComposer,
    $$GpsHistoryTableAnnotationComposer,
    $$GpsHistoryTableCreateCompanionBuilder,
    $$GpsHistoryTableUpdateCompanionBuilder,
    (
      GpsHistoryData,
      BaseReferences<_$LocalDatabase, $GpsHistoryTable, GpsHistoryData>
    ),
    GpsHistoryData,
    PrefetchHooks Function()> {
  $$GpsHistoryTableTableManager(_$LocalDatabase db, $GpsHistoryTable table)
      : super(TableManagerState(
          db: db,
          table: table,
          createFilteringComposer: () =>
              $$GpsHistoryTableFilterComposer($db: db, $table: table),
          createOrderingComposer: () =>
              $$GpsHistoryTableOrderingComposer($db: db, $table: table),
          createComputedFieldComposer: () =>
              $$GpsHistoryTableAnnotationComposer($db: db, $table: table),
          updateCompanionCallback: ({
            Value<int> id = const Value.absent(),
            Value<double> lat = const Value.absent(),
            Value<double> lon = const Value.absent(),
            Value<double> alt = const Value.absent(),
            Value<double> speed = const Value.absent(),
            Value<int> sats = const Value.absent(),
            Value<int> timestampUs = const Value.absent(),
            Value<DateTime> createdAt = const Value.absent(),
          }) =>
              GpsHistoryCompanion(
            id: id,
            lat: lat,
            lon: lon,
            alt: alt,
            speed: speed,
            sats: sats,
            timestampUs: timestampUs,
            createdAt: createdAt,
          ),
          createCompanionCallback: ({
            Value<int> id = const Value.absent(),
            required double lat,
            required double lon,
            required double alt,
            required double speed,
            required int sats,
            required int timestampUs,
            Value<DateTime> createdAt = const Value.absent(),
          }) =>
              GpsHistoryCompanion.insert(
            id: id,
            lat: lat,
            lon: lon,
            alt: alt,
            speed: speed,
            sats: sats,
            timestampUs: timestampUs,
            createdAt: createdAt,
          ),
          withReferenceMapper: (p0) => p0
              .map((e) => (e.readTable(table), BaseReferences(db, table, e)))
              .toList(),
          prefetchHooksCallback: null,
        ));
}

typedef $$GpsHistoryTableProcessedTableManager = ProcessedTableManager<
    _$LocalDatabase,
    $GpsHistoryTable,
    GpsHistoryData,
    $$GpsHistoryTableFilterComposer,
    $$GpsHistoryTableOrderingComposer,
    $$GpsHistoryTableAnnotationComposer,
    $$GpsHistoryTableCreateCompanionBuilder,
    $$GpsHistoryTableUpdateCompanionBuilder,
    (
      GpsHistoryData,
      BaseReferences<_$LocalDatabase, $GpsHistoryTable, GpsHistoryData>
    ),
    GpsHistoryData,
    PrefetchHooks Function()>;
typedef $$CountingHistoryTableCreateCompanionBuilder = CountingHistoryCompanion
    Function({
  Value<int> id,
  required int totalIn,
  required int totalOut,
  required int salonCount,
  required double detectionRate,
  required double accuracy,
  required int timestampUs,
  Value<DateTime> createdAt,
});
typedef $$CountingHistoryTableUpdateCompanionBuilder = CountingHistoryCompanion
    Function({
  Value<int> id,
  Value<int> totalIn,
  Value<int> totalOut,
  Value<int> salonCount,
  Value<double> detectionRate,
  Value<double> accuracy,
  Value<int> timestampUs,
  Value<DateTime> createdAt,
});

class $$CountingHistoryTableFilterComposer
    extends Composer<_$LocalDatabase, $CountingHistoryTable> {
  $$CountingHistoryTableFilterComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnFilters<int> get id => $composableBuilder(
      column: $table.id, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get totalIn => $composableBuilder(
      column: $table.totalIn, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get totalOut => $composableBuilder(
      column: $table.totalOut, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get salonCount => $composableBuilder(
      column: $table.salonCount, builder: (column) => ColumnFilters(column));

  ColumnFilters<double> get detectionRate => $composableBuilder(
      column: $table.detectionRate, builder: (column) => ColumnFilters(column));

  ColumnFilters<double> get accuracy => $composableBuilder(
      column: $table.accuracy, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => ColumnFilters(column));

  ColumnFilters<DateTime> get createdAt => $composableBuilder(
      column: $table.createdAt, builder: (column) => ColumnFilters(column));
}

class $$CountingHistoryTableOrderingComposer
    extends Composer<_$LocalDatabase, $CountingHistoryTable> {
  $$CountingHistoryTableOrderingComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnOrderings<int> get id => $composableBuilder(
      column: $table.id, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get totalIn => $composableBuilder(
      column: $table.totalIn, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get totalOut => $composableBuilder(
      column: $table.totalOut, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get salonCount => $composableBuilder(
      column: $table.salonCount, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<double> get detectionRate => $composableBuilder(
      column: $table.detectionRate,
      builder: (column) => ColumnOrderings(column));

  ColumnOrderings<double> get accuracy => $composableBuilder(
      column: $table.accuracy, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<DateTime> get createdAt => $composableBuilder(
      column: $table.createdAt, builder: (column) => ColumnOrderings(column));
}

class $$CountingHistoryTableAnnotationComposer
    extends Composer<_$LocalDatabase, $CountingHistoryTable> {
  $$CountingHistoryTableAnnotationComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  GeneratedColumn<int> get id =>
      $composableBuilder(column: $table.id, builder: (column) => column);

  GeneratedColumn<int> get totalIn =>
      $composableBuilder(column: $table.totalIn, builder: (column) => column);

  GeneratedColumn<int> get totalOut =>
      $composableBuilder(column: $table.totalOut, builder: (column) => column);

  GeneratedColumn<int> get salonCount => $composableBuilder(
      column: $table.salonCount, builder: (column) => column);

  GeneratedColumn<double> get detectionRate => $composableBuilder(
      column: $table.detectionRate, builder: (column) => column);

  GeneratedColumn<double> get accuracy =>
      $composableBuilder(column: $table.accuracy, builder: (column) => column);

  GeneratedColumn<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => column);

  GeneratedColumn<DateTime> get createdAt =>
      $composableBuilder(column: $table.createdAt, builder: (column) => column);
}

class $$CountingHistoryTableTableManager extends RootTableManager<
    _$LocalDatabase,
    $CountingHistoryTable,
    CountingHistoryData,
    $$CountingHistoryTableFilterComposer,
    $$CountingHistoryTableOrderingComposer,
    $$CountingHistoryTableAnnotationComposer,
    $$CountingHistoryTableCreateCompanionBuilder,
    $$CountingHistoryTableUpdateCompanionBuilder,
    (
      CountingHistoryData,
      BaseReferences<_$LocalDatabase, $CountingHistoryTable,
          CountingHistoryData>
    ),
    CountingHistoryData,
    PrefetchHooks Function()> {
  $$CountingHistoryTableTableManager(
      _$LocalDatabase db, $CountingHistoryTable table)
      : super(TableManagerState(
          db: db,
          table: table,
          createFilteringComposer: () =>
              $$CountingHistoryTableFilterComposer($db: db, $table: table),
          createOrderingComposer: () =>
              $$CountingHistoryTableOrderingComposer($db: db, $table: table),
          createComputedFieldComposer: () =>
              $$CountingHistoryTableAnnotationComposer($db: db, $table: table),
          updateCompanionCallback: ({
            Value<int> id = const Value.absent(),
            Value<int> totalIn = const Value.absent(),
            Value<int> totalOut = const Value.absent(),
            Value<int> salonCount = const Value.absent(),
            Value<double> detectionRate = const Value.absent(),
            Value<double> accuracy = const Value.absent(),
            Value<int> timestampUs = const Value.absent(),
            Value<DateTime> createdAt = const Value.absent(),
          }) =>
              CountingHistoryCompanion(
            id: id,
            totalIn: totalIn,
            totalOut: totalOut,
            salonCount: salonCount,
            detectionRate: detectionRate,
            accuracy: accuracy,
            timestampUs: timestampUs,
            createdAt: createdAt,
          ),
          createCompanionCallback: ({
            Value<int> id = const Value.absent(),
            required int totalIn,
            required int totalOut,
            required int salonCount,
            required double detectionRate,
            required double accuracy,
            required int timestampUs,
            Value<DateTime> createdAt = const Value.absent(),
          }) =>
              CountingHistoryCompanion.insert(
            id: id,
            totalIn: totalIn,
            totalOut: totalOut,
            salonCount: salonCount,
            detectionRate: detectionRate,
            accuracy: accuracy,
            timestampUs: timestampUs,
            createdAt: createdAt,
          ),
          withReferenceMapper: (p0) => p0
              .map((e) => (e.readTable(table), BaseReferences(db, table, e)))
              .toList(),
          prefetchHooksCallback: null,
        ));
}

typedef $$CountingHistoryTableProcessedTableManager = ProcessedTableManager<
    _$LocalDatabase,
    $CountingHistoryTable,
    CountingHistoryData,
    $$CountingHistoryTableFilterComposer,
    $$CountingHistoryTableOrderingComposer,
    $$CountingHistoryTableAnnotationComposer,
    $$CountingHistoryTableCreateCompanionBuilder,
    $$CountingHistoryTableUpdateCompanionBuilder,
    (
      CountingHistoryData,
      BaseReferences<_$LocalDatabase, $CountingHistoryTable,
          CountingHistoryData>
    ),
    CountingHistoryData,
    PrefetchHooks Function()>;
typedef $$CountingEventsTableCreateCompanionBuilder = CountingEventsCompanion
    Function({
  Value<int> id,
  required int trackId,
  required String direction,
  required double xMm,
  required double yMm,
  required int timestampUs,
  Value<DateTime> createdAt,
});
typedef $$CountingEventsTableUpdateCompanionBuilder = CountingEventsCompanion
    Function({
  Value<int> id,
  Value<int> trackId,
  Value<String> direction,
  Value<double> xMm,
  Value<double> yMm,
  Value<int> timestampUs,
  Value<DateTime> createdAt,
});

class $$CountingEventsTableFilterComposer
    extends Composer<_$LocalDatabase, $CountingEventsTable> {
  $$CountingEventsTableFilterComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnFilters<int> get id => $composableBuilder(
      column: $table.id, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get trackId => $composableBuilder(
      column: $table.trackId, builder: (column) => ColumnFilters(column));

  ColumnFilters<String> get direction => $composableBuilder(
      column: $table.direction, builder: (column) => ColumnFilters(column));

  ColumnFilters<double> get xMm => $composableBuilder(
      column: $table.xMm, builder: (column) => ColumnFilters(column));

  ColumnFilters<double> get yMm => $composableBuilder(
      column: $table.yMm, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => ColumnFilters(column));

  ColumnFilters<DateTime> get createdAt => $composableBuilder(
      column: $table.createdAt, builder: (column) => ColumnFilters(column));
}

class $$CountingEventsTableOrderingComposer
    extends Composer<_$LocalDatabase, $CountingEventsTable> {
  $$CountingEventsTableOrderingComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnOrderings<int> get id => $composableBuilder(
      column: $table.id, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get trackId => $composableBuilder(
      column: $table.trackId, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<String> get direction => $composableBuilder(
      column: $table.direction, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<double> get xMm => $composableBuilder(
      column: $table.xMm, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<double> get yMm => $composableBuilder(
      column: $table.yMm, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<DateTime> get createdAt => $composableBuilder(
      column: $table.createdAt, builder: (column) => ColumnOrderings(column));
}

class $$CountingEventsTableAnnotationComposer
    extends Composer<_$LocalDatabase, $CountingEventsTable> {
  $$CountingEventsTableAnnotationComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  GeneratedColumn<int> get id =>
      $composableBuilder(column: $table.id, builder: (column) => column);

  GeneratedColumn<int> get trackId =>
      $composableBuilder(column: $table.trackId, builder: (column) => column);

  GeneratedColumn<String> get direction =>
      $composableBuilder(column: $table.direction, builder: (column) => column);

  GeneratedColumn<double> get xMm =>
      $composableBuilder(column: $table.xMm, builder: (column) => column);

  GeneratedColumn<double> get yMm =>
      $composableBuilder(column: $table.yMm, builder: (column) => column);

  GeneratedColumn<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => column);

  GeneratedColumn<DateTime> get createdAt =>
      $composableBuilder(column: $table.createdAt, builder: (column) => column);
}

class $$CountingEventsTableTableManager extends RootTableManager<
    _$LocalDatabase,
    $CountingEventsTable,
    CachedCountingEvent,
    $$CountingEventsTableFilterComposer,
    $$CountingEventsTableOrderingComposer,
    $$CountingEventsTableAnnotationComposer,
    $$CountingEventsTableCreateCompanionBuilder,
    $$CountingEventsTableUpdateCompanionBuilder,
    (
      CachedCountingEvent,
      BaseReferences<_$LocalDatabase, $CountingEventsTable, CachedCountingEvent>
    ),
    CachedCountingEvent,
    PrefetchHooks Function()> {
  $$CountingEventsTableTableManager(
      _$LocalDatabase db, $CountingEventsTable table)
      : super(TableManagerState(
          db: db,
          table: table,
          createFilteringComposer: () =>
              $$CountingEventsTableFilterComposer($db: db, $table: table),
          createOrderingComposer: () =>
              $$CountingEventsTableOrderingComposer($db: db, $table: table),
          createComputedFieldComposer: () =>
              $$CountingEventsTableAnnotationComposer($db: db, $table: table),
          updateCompanionCallback: ({
            Value<int> id = const Value.absent(),
            Value<int> trackId = const Value.absent(),
            Value<String> direction = const Value.absent(),
            Value<double> xMm = const Value.absent(),
            Value<double> yMm = const Value.absent(),
            Value<int> timestampUs = const Value.absent(),
            Value<DateTime> createdAt = const Value.absent(),
          }) =>
              CountingEventsCompanion(
            id: id,
            trackId: trackId,
            direction: direction,
            xMm: xMm,
            yMm: yMm,
            timestampUs: timestampUs,
            createdAt: createdAt,
          ),
          createCompanionCallback: ({
            Value<int> id = const Value.absent(),
            required int trackId,
            required String direction,
            required double xMm,
            required double yMm,
            required int timestampUs,
            Value<DateTime> createdAt = const Value.absent(),
          }) =>
              CountingEventsCompanion.insert(
            id: id,
            trackId: trackId,
            direction: direction,
            xMm: xMm,
            yMm: yMm,
            timestampUs: timestampUs,
            createdAt: createdAt,
          ),
          withReferenceMapper: (p0) => p0
              .map((e) => (e.readTable(table), BaseReferences(db, table, e)))
              .toList(),
          prefetchHooksCallback: null,
        ));
}

typedef $$CountingEventsTableProcessedTableManager = ProcessedTableManager<
    _$LocalDatabase,
    $CountingEventsTable,
    CachedCountingEvent,
    $$CountingEventsTableFilterComposer,
    $$CountingEventsTableOrderingComposer,
    $$CountingEventsTableAnnotationComposer,
    $$CountingEventsTableCreateCompanionBuilder,
    $$CountingEventsTableUpdateCompanionBuilder,
    (
      CachedCountingEvent,
      BaseReferences<_$LocalDatabase, $CountingEventsTable, CachedCountingEvent>
    ),
    CachedCountingEvent,
    PrefetchHooks Function()>;
typedef $$DrmLogEntriesTableCreateCompanionBuilder = DrmLogEntriesCompanion
    Function({
  Value<int> id,
  required int timestampUs,
  required String event,
  required String process,
  Value<int?> oldPriority,
  Value<int?> newPriority,
  Value<String?> details,
  Value<DateTime> createdAt,
});
typedef $$DrmLogEntriesTableUpdateCompanionBuilder = DrmLogEntriesCompanion
    Function({
  Value<int> id,
  Value<int> timestampUs,
  Value<String> event,
  Value<String> process,
  Value<int?> oldPriority,
  Value<int?> newPriority,
  Value<String?> details,
  Value<DateTime> createdAt,
});

class $$DrmLogEntriesTableFilterComposer
    extends Composer<_$LocalDatabase, $DrmLogEntriesTable> {
  $$DrmLogEntriesTableFilterComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnFilters<int> get id => $composableBuilder(
      column: $table.id, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => ColumnFilters(column));

  ColumnFilters<String> get event => $composableBuilder(
      column: $table.event, builder: (column) => ColumnFilters(column));

  ColumnFilters<String> get process => $composableBuilder(
      column: $table.process, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get oldPriority => $composableBuilder(
      column: $table.oldPriority, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get newPriority => $composableBuilder(
      column: $table.newPriority, builder: (column) => ColumnFilters(column));

  ColumnFilters<String> get details => $composableBuilder(
      column: $table.details, builder: (column) => ColumnFilters(column));

  ColumnFilters<DateTime> get createdAt => $composableBuilder(
      column: $table.createdAt, builder: (column) => ColumnFilters(column));
}

class $$DrmLogEntriesTableOrderingComposer
    extends Composer<_$LocalDatabase, $DrmLogEntriesTable> {
  $$DrmLogEntriesTableOrderingComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnOrderings<int> get id => $composableBuilder(
      column: $table.id, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<String> get event => $composableBuilder(
      column: $table.event, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<String> get process => $composableBuilder(
      column: $table.process, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get oldPriority => $composableBuilder(
      column: $table.oldPriority, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get newPriority => $composableBuilder(
      column: $table.newPriority, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<String> get details => $composableBuilder(
      column: $table.details, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<DateTime> get createdAt => $composableBuilder(
      column: $table.createdAt, builder: (column) => ColumnOrderings(column));
}

class $$DrmLogEntriesTableAnnotationComposer
    extends Composer<_$LocalDatabase, $DrmLogEntriesTable> {
  $$DrmLogEntriesTableAnnotationComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  GeneratedColumn<int> get id =>
      $composableBuilder(column: $table.id, builder: (column) => column);

  GeneratedColumn<int> get timestampUs => $composableBuilder(
      column: $table.timestampUs, builder: (column) => column);

  GeneratedColumn<String> get event =>
      $composableBuilder(column: $table.event, builder: (column) => column);

  GeneratedColumn<String> get process =>
      $composableBuilder(column: $table.process, builder: (column) => column);

  GeneratedColumn<int> get oldPriority => $composableBuilder(
      column: $table.oldPriority, builder: (column) => column);

  GeneratedColumn<int> get newPriority => $composableBuilder(
      column: $table.newPriority, builder: (column) => column);

  GeneratedColumn<String> get details =>
      $composableBuilder(column: $table.details, builder: (column) => column);

  GeneratedColumn<DateTime> get createdAt =>
      $composableBuilder(column: $table.createdAt, builder: (column) => column);
}

class $$DrmLogEntriesTableTableManager extends RootTableManager<
    _$LocalDatabase,
    $DrmLogEntriesTable,
    CachedDrmLogEntry,
    $$DrmLogEntriesTableFilterComposer,
    $$DrmLogEntriesTableOrderingComposer,
    $$DrmLogEntriesTableAnnotationComposer,
    $$DrmLogEntriesTableCreateCompanionBuilder,
    $$DrmLogEntriesTableUpdateCompanionBuilder,
    (
      CachedDrmLogEntry,
      BaseReferences<_$LocalDatabase, $DrmLogEntriesTable, CachedDrmLogEntry>
    ),
    CachedDrmLogEntry,
    PrefetchHooks Function()> {
  $$DrmLogEntriesTableTableManager(
      _$LocalDatabase db, $DrmLogEntriesTable table)
      : super(TableManagerState(
          db: db,
          table: table,
          createFilteringComposer: () =>
              $$DrmLogEntriesTableFilterComposer($db: db, $table: table),
          createOrderingComposer: () =>
              $$DrmLogEntriesTableOrderingComposer($db: db, $table: table),
          createComputedFieldComposer: () =>
              $$DrmLogEntriesTableAnnotationComposer($db: db, $table: table),
          updateCompanionCallback: ({
            Value<int> id = const Value.absent(),
            Value<int> timestampUs = const Value.absent(),
            Value<String> event = const Value.absent(),
            Value<String> process = const Value.absent(),
            Value<int?> oldPriority = const Value.absent(),
            Value<int?> newPriority = const Value.absent(),
            Value<String?> details = const Value.absent(),
            Value<DateTime> createdAt = const Value.absent(),
          }) =>
              DrmLogEntriesCompanion(
            id: id,
            timestampUs: timestampUs,
            event: event,
            process: process,
            oldPriority: oldPriority,
            newPriority: newPriority,
            details: details,
            createdAt: createdAt,
          ),
          createCompanionCallback: ({
            Value<int> id = const Value.absent(),
            required int timestampUs,
            required String event,
            required String process,
            Value<int?> oldPriority = const Value.absent(),
            Value<int?> newPriority = const Value.absent(),
            Value<String?> details = const Value.absent(),
            Value<DateTime> createdAt = const Value.absent(),
          }) =>
              DrmLogEntriesCompanion.insert(
            id: id,
            timestampUs: timestampUs,
            event: event,
            process: process,
            oldPriority: oldPriority,
            newPriority: newPriority,
            details: details,
            createdAt: createdAt,
          ),
          withReferenceMapper: (p0) => p0
              .map((e) => (e.readTable(table), BaseReferences(db, table, e)))
              .toList(),
          prefetchHooksCallback: null,
        ));
}

typedef $$DrmLogEntriesTableProcessedTableManager = ProcessedTableManager<
    _$LocalDatabase,
    $DrmLogEntriesTable,
    CachedDrmLogEntry,
    $$DrmLogEntriesTableFilterComposer,
    $$DrmLogEntriesTableOrderingComposer,
    $$DrmLogEntriesTableAnnotationComposer,
    $$DrmLogEntriesTableCreateCompanionBuilder,
    $$DrmLogEntriesTableUpdateCompanionBuilder,
    (
      CachedDrmLogEntry,
      BaseReferences<_$LocalDatabase, $DrmLogEntriesTable, CachedDrmLogEntry>
    ),
    CachedDrmLogEntry,
    PrefetchHooks Function()>;
typedef $$LatestStatesTableCreateCompanionBuilder = LatestStatesCompanion
    Function({
  required String topic,
  required String jsonPayload,
  Value<DateTime> updatedAt,
  Value<int> rowid,
});
typedef $$LatestStatesTableUpdateCompanionBuilder = LatestStatesCompanion
    Function({
  Value<String> topic,
  Value<String> jsonPayload,
  Value<DateTime> updatedAt,
  Value<int> rowid,
});

class $$LatestStatesTableFilterComposer
    extends Composer<_$LocalDatabase, $LatestStatesTable> {
  $$LatestStatesTableFilterComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnFilters<String> get topic => $composableBuilder(
      column: $table.topic, builder: (column) => ColumnFilters(column));

  ColumnFilters<String> get jsonPayload => $composableBuilder(
      column: $table.jsonPayload, builder: (column) => ColumnFilters(column));

  ColumnFilters<DateTime> get updatedAt => $composableBuilder(
      column: $table.updatedAt, builder: (column) => ColumnFilters(column));
}

class $$LatestStatesTableOrderingComposer
    extends Composer<_$LocalDatabase, $LatestStatesTable> {
  $$LatestStatesTableOrderingComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnOrderings<String> get topic => $composableBuilder(
      column: $table.topic, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<String> get jsonPayload => $composableBuilder(
      column: $table.jsonPayload, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<DateTime> get updatedAt => $composableBuilder(
      column: $table.updatedAt, builder: (column) => ColumnOrderings(column));
}

class $$LatestStatesTableAnnotationComposer
    extends Composer<_$LocalDatabase, $LatestStatesTable> {
  $$LatestStatesTableAnnotationComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  GeneratedColumn<String> get topic =>
      $composableBuilder(column: $table.topic, builder: (column) => column);

  GeneratedColumn<String> get jsonPayload => $composableBuilder(
      column: $table.jsonPayload, builder: (column) => column);

  GeneratedColumn<DateTime> get updatedAt =>
      $composableBuilder(column: $table.updatedAt, builder: (column) => column);
}

class $$LatestStatesTableTableManager extends RootTableManager<
    _$LocalDatabase,
    $LatestStatesTable,
    LatestState,
    $$LatestStatesTableFilterComposer,
    $$LatestStatesTableOrderingComposer,
    $$LatestStatesTableAnnotationComposer,
    $$LatestStatesTableCreateCompanionBuilder,
    $$LatestStatesTableUpdateCompanionBuilder,
    (
      LatestState,
      BaseReferences<_$LocalDatabase, $LatestStatesTable, LatestState>
    ),
    LatestState,
    PrefetchHooks Function()> {
  $$LatestStatesTableTableManager(_$LocalDatabase db, $LatestStatesTable table)
      : super(TableManagerState(
          db: db,
          table: table,
          createFilteringComposer: () =>
              $$LatestStatesTableFilterComposer($db: db, $table: table),
          createOrderingComposer: () =>
              $$LatestStatesTableOrderingComposer($db: db, $table: table),
          createComputedFieldComposer: () =>
              $$LatestStatesTableAnnotationComposer($db: db, $table: table),
          updateCompanionCallback: ({
            Value<String> topic = const Value.absent(),
            Value<String> jsonPayload = const Value.absent(),
            Value<DateTime> updatedAt = const Value.absent(),
            Value<int> rowid = const Value.absent(),
          }) =>
              LatestStatesCompanion(
            topic: topic,
            jsonPayload: jsonPayload,
            updatedAt: updatedAt,
            rowid: rowid,
          ),
          createCompanionCallback: ({
            required String topic,
            required String jsonPayload,
            Value<DateTime> updatedAt = const Value.absent(),
            Value<int> rowid = const Value.absent(),
          }) =>
              LatestStatesCompanion.insert(
            topic: topic,
            jsonPayload: jsonPayload,
            updatedAt: updatedAt,
            rowid: rowid,
          ),
          withReferenceMapper: (p0) => p0
              .map((e) => (e.readTable(table), BaseReferences(db, table, e)))
              .toList(),
          prefetchHooksCallback: null,
        ));
}

typedef $$LatestStatesTableProcessedTableManager = ProcessedTableManager<
    _$LocalDatabase,
    $LatestStatesTable,
    LatestState,
    $$LatestStatesTableFilterComposer,
    $$LatestStatesTableOrderingComposer,
    $$LatestStatesTableAnnotationComposer,
    $$LatestStatesTableCreateCompanionBuilder,
    $$LatestStatesTableUpdateCompanionBuilder,
    (
      LatestState,
      BaseReferences<_$LocalDatabase, $LatestStatesTable, LatestState>
    ),
    LatestState,
    PrefetchHooks Function()>;
typedef $$ExportQueueTableCreateCompanionBuilder = ExportQueueCompanion
    Function({
  Value<int> id,
  required int camera,
  required int startTime,
  required int endTime,
  required String codec,
  Value<bool> sent,
  Value<DateTime> createdAt,
});
typedef $$ExportQueueTableUpdateCompanionBuilder = ExportQueueCompanion
    Function({
  Value<int> id,
  Value<int> camera,
  Value<int> startTime,
  Value<int> endTime,
  Value<String> codec,
  Value<bool> sent,
  Value<DateTime> createdAt,
});

class $$ExportQueueTableFilterComposer
    extends Composer<_$LocalDatabase, $ExportQueueTable> {
  $$ExportQueueTableFilterComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnFilters<int> get id => $composableBuilder(
      column: $table.id, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get camera => $composableBuilder(
      column: $table.camera, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get startTime => $composableBuilder(
      column: $table.startTime, builder: (column) => ColumnFilters(column));

  ColumnFilters<int> get endTime => $composableBuilder(
      column: $table.endTime, builder: (column) => ColumnFilters(column));

  ColumnFilters<String> get codec => $composableBuilder(
      column: $table.codec, builder: (column) => ColumnFilters(column));

  ColumnFilters<bool> get sent => $composableBuilder(
      column: $table.sent, builder: (column) => ColumnFilters(column));

  ColumnFilters<DateTime> get createdAt => $composableBuilder(
      column: $table.createdAt, builder: (column) => ColumnFilters(column));
}

class $$ExportQueueTableOrderingComposer
    extends Composer<_$LocalDatabase, $ExportQueueTable> {
  $$ExportQueueTableOrderingComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  ColumnOrderings<int> get id => $composableBuilder(
      column: $table.id, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get camera => $composableBuilder(
      column: $table.camera, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get startTime => $composableBuilder(
      column: $table.startTime, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<int> get endTime => $composableBuilder(
      column: $table.endTime, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<String> get codec => $composableBuilder(
      column: $table.codec, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<bool> get sent => $composableBuilder(
      column: $table.sent, builder: (column) => ColumnOrderings(column));

  ColumnOrderings<DateTime> get createdAt => $composableBuilder(
      column: $table.createdAt, builder: (column) => ColumnOrderings(column));
}

class $$ExportQueueTableAnnotationComposer
    extends Composer<_$LocalDatabase, $ExportQueueTable> {
  $$ExportQueueTableAnnotationComposer({
    required super.$db,
    required super.$table,
    super.joinBuilder,
    super.$addJoinBuilderToRootComposer,
    super.$removeJoinBuilderFromRootComposer,
  });
  GeneratedColumn<int> get id =>
      $composableBuilder(column: $table.id, builder: (column) => column);

  GeneratedColumn<int> get camera =>
      $composableBuilder(column: $table.camera, builder: (column) => column);

  GeneratedColumn<int> get startTime =>
      $composableBuilder(column: $table.startTime, builder: (column) => column);

  GeneratedColumn<int> get endTime =>
      $composableBuilder(column: $table.endTime, builder: (column) => column);

  GeneratedColumn<String> get codec =>
      $composableBuilder(column: $table.codec, builder: (column) => column);

  GeneratedColumn<bool> get sent =>
      $composableBuilder(column: $table.sent, builder: (column) => column);

  GeneratedColumn<DateTime> get createdAt =>
      $composableBuilder(column: $table.createdAt, builder: (column) => column);
}

class $$ExportQueueTableTableManager extends RootTableManager<
    _$LocalDatabase,
    $ExportQueueTable,
    ExportQueueData,
    $$ExportQueueTableFilterComposer,
    $$ExportQueueTableOrderingComposer,
    $$ExportQueueTableAnnotationComposer,
    $$ExportQueueTableCreateCompanionBuilder,
    $$ExportQueueTableUpdateCompanionBuilder,
    (
      ExportQueueData,
      BaseReferences<_$LocalDatabase, $ExportQueueTable, ExportQueueData>
    ),
    ExportQueueData,
    PrefetchHooks Function()> {
  $$ExportQueueTableTableManager(_$LocalDatabase db, $ExportQueueTable table)
      : super(TableManagerState(
          db: db,
          table: table,
          createFilteringComposer: () =>
              $$ExportQueueTableFilterComposer($db: db, $table: table),
          createOrderingComposer: () =>
              $$ExportQueueTableOrderingComposer($db: db, $table: table),
          createComputedFieldComposer: () =>
              $$ExportQueueTableAnnotationComposer($db: db, $table: table),
          updateCompanionCallback: ({
            Value<int> id = const Value.absent(),
            Value<int> camera = const Value.absent(),
            Value<int> startTime = const Value.absent(),
            Value<int> endTime = const Value.absent(),
            Value<String> codec = const Value.absent(),
            Value<bool> sent = const Value.absent(),
            Value<DateTime> createdAt = const Value.absent(),
          }) =>
              ExportQueueCompanion(
            id: id,
            camera: camera,
            startTime: startTime,
            endTime: endTime,
            codec: codec,
            sent: sent,
            createdAt: createdAt,
          ),
          createCompanionCallback: ({
            Value<int> id = const Value.absent(),
            required int camera,
            required int startTime,
            required int endTime,
            required String codec,
            Value<bool> sent = const Value.absent(),
            Value<DateTime> createdAt = const Value.absent(),
          }) =>
              ExportQueueCompanion.insert(
            id: id,
            camera: camera,
            startTime: startTime,
            endTime: endTime,
            codec: codec,
            sent: sent,
            createdAt: createdAt,
          ),
          withReferenceMapper: (p0) => p0
              .map((e) => (e.readTable(table), BaseReferences(db, table, e)))
              .toList(),
          prefetchHooksCallback: null,
        ));
}

typedef $$ExportQueueTableProcessedTableManager = ProcessedTableManager<
    _$LocalDatabase,
    $ExportQueueTable,
    ExportQueueData,
    $$ExportQueueTableFilterComposer,
    $$ExportQueueTableOrderingComposer,
    $$ExportQueueTableAnnotationComposer,
    $$ExportQueueTableCreateCompanionBuilder,
    $$ExportQueueTableUpdateCompanionBuilder,
    (
      ExportQueueData,
      BaseReferences<_$LocalDatabase, $ExportQueueTable, ExportQueueData>
    ),
    ExportQueueData,
    PrefetchHooks Function()>;

class $LocalDatabaseManager {
  final _$LocalDatabase _db;
  $LocalDatabaseManager(this._db);
  $$GpsHistoryTableTableManager get gpsHistory =>
      $$GpsHistoryTableTableManager(_db, _db.gpsHistory);
  $$CountingHistoryTableTableManager get countingHistory =>
      $$CountingHistoryTableTableManager(_db, _db.countingHistory);
  $$CountingEventsTableTableManager get countingEvents =>
      $$CountingEventsTableTableManager(_db, _db.countingEvents);
  $$DrmLogEntriesTableTableManager get drmLogEntries =>
      $$DrmLogEntriesTableTableManager(_db, _db.drmLogEntries);
  $$LatestStatesTableTableManager get latestStates =>
      $$LatestStatesTableTableManager(_db, _db.latestStates);
  $$ExportQueueTableTableManager get exportQueue =>
      $$ExportQueueTableTableManager(_db, _db.exportQueue);
}
