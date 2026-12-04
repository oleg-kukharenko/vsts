import 'package:drift/drift.dart';

part 'local_database.g.dart';

// ─── Tables ──────────────────────────────────────────────

class GpsHistory extends Table {
  IntColumn get id => integer().autoIncrement()();
  RealColumn get lat => real()();
  RealColumn get lon => real()();
  RealColumn get alt => real()();
  RealColumn get speed => real()();
  IntColumn get sats => integer()();
  IntColumn get timestampUs => integer()();
  DateTimeColumn get createdAt => dateTime().withDefault(currentDateAndTime)();
}

class CountingHistory extends Table {
  IntColumn get id => integer().autoIncrement()();
  IntColumn get totalIn => integer()();
  IntColumn get totalOut => integer()();
  IntColumn get salonCount => integer()();
  RealColumn get detectionRate => real()();
  RealColumn get accuracy => real()();
  IntColumn get timestampUs => integer()();
  DateTimeColumn get createdAt => dateTime().withDefault(currentDateAndTime)();
}

@DataClassName('CachedCountingEvent')
class CountingEvents extends Table {
  IntColumn get id => integer().autoIncrement()();
  IntColumn get trackId => integer()();
  TextColumn get direction => text()();
  RealColumn get xMm => real()();
  RealColumn get yMm => real()();
  IntColumn get timestampUs => integer()();
  DateTimeColumn get createdAt => dateTime().withDefault(currentDateAndTime)();
}

@DataClassName('CachedDrmLogEntry')
class DrmLogEntries extends Table {
  IntColumn get id => integer().autoIncrement()();
  IntColumn get timestampUs => integer()();
  TextColumn get event => text()();
  TextColumn get process => text()();
  IntColumn get oldPriority => integer().nullable()();
  IntColumn get newPriority => integer().nullable()();
  TextColumn get details => text().nullable()();
  DateTimeColumn get createdAt => dateTime().withDefault(currentDateAndTime)();
}

class LatestStates extends Table {
  TextColumn get topic => text()();
  TextColumn get jsonPayload => text()();
  DateTimeColumn get updatedAt => dateTime().withDefault(currentDateAndTime)();

  @override
  Set<Column<Object>> get primaryKey => {topic};
}

class ExportQueue extends Table {
  IntColumn get id => integer().autoIncrement()();
  IntColumn get camera => integer()();
  IntColumn get startTime => integer()();
  IntColumn get endTime => integer()();
  TextColumn get codec => text()();
  BoolColumn get sent => boolean().withDefault(const Constant(false))();
  DateTimeColumn get createdAt => dateTime().withDefault(currentDateAndTime)();
}

// ─── Database ────────────────────────────────────────────

@DriftDatabase(
  tables: [
    GpsHistory,
    CountingHistory,
    CountingEvents,
    DrmLogEntries,
    LatestStates,
    ExportQueue,
  ],
)
class LocalDatabase extends _$LocalDatabase {
  LocalDatabase(super.e);

  @override
  int get schemaVersion => 1;

  // ─── GPS ─────────────────────────────────────────

  Future<void> insertGpsPoint(GpsHistoryCompanion entry) =>
      into(gpsHistory).insert(entry);

  Future<List<GpsHistoryData>> getGpsPoints({required Duration maxAge}) {
    final cutoff = DateTime.now().subtract(maxAge);
    return (select(gpsHistory)
          ..where((t) => t.createdAt.isBiggerOrEqualValue(cutoff))
          ..orderBy([(t) => OrderingTerm.asc(t.timestampUs)]))
        .get();
  }

  // ─── Counting ────────────────────────────────────

  Future<void> insertCountingState(CountingHistoryCompanion entry) =>
      into(countingHistory).insert(entry);

  Future<void> insertCountingEvent(CountingEventsCompanion entry) =>
      into(countingEvents).insert(entry);

  Future<List<CachedCountingEvent>> getCountingEventsList({
    required Duration maxAge,
  }) {
    final cutoff = DateTime.now().subtract(maxAge);
    return (select(countingEvents)
          ..where((t) => t.createdAt.isBiggerOrEqualValue(cutoff))
          ..orderBy([(t) => OrderingTerm.desc(t.timestampUs)]))
        .get();
  }

  // ─── DRM Log ─────────────────────────────────────

  Future<void> insertDrmLog(DrmLogEntriesCompanion entry) =>
      into(drmLogEntries).insert(entry);

  Future<List<CachedDrmLogEntry>> getDrmLogList({int limit = 1000}) {
    return (select(drmLogEntries)
          ..orderBy([(t) => OrderingTerm.desc(t.timestampUs)])
          ..limit(limit))
        .get();
  }

  // ─── Latest State ────────────────────────────────

  Future<void> upsertLatestState(String topic, String payload) =>
      into(latestStates).insertOnConflictUpdate(
        LatestStatesCompanion(
          topic: Value(topic),
          jsonPayload: Value(payload),
          updatedAt: Value(DateTime.now()),
        ),
      );

  Future<String?> getLatestStatePayload(String topic) async {
    final row = await (select(latestStates)
          ..where((t) => t.topic.equals(topic)))
        .getSingleOrNull();
    return row?.jsonPayload;
  }

  // ─── Export Queue ────────────────────────────────

  Future<void> enqueueExport(ExportQueueCompanion entry) =>
      into(exportQueue).insert(entry);

  Future<List<ExportQueueData>> getPendingExports() {
    return (select(exportQueue)..where((t) => t.sent.equals(false))).get();
  }

  Future<void> markExportSent(int id) {
    return (update(exportQueue)..where((t) => t.id.equals(id)))
        .write(const ExportQueueCompanion(sent: Value(true)));
  }

  // ─── Cleanup ─────────────────────────────────────

  Future<void> pruneOldData() async {
    final cutoff24h = DateTime.now().subtract(const Duration(hours: 24));

    await (delete(gpsHistory)
          ..where((t) => t.createdAt.isSmallerThanValue(cutoff24h)))
        .go();
    await (delete(countingHistory)
          ..where((t) => t.createdAt.isSmallerThanValue(cutoff24h)))
        .go();
    await (delete(countingEvents)
          ..where((t) => t.createdAt.isSmallerThanValue(cutoff24h)))
        .go();

    // Keep last 1000 DRM log entries
    final drmCount = await drmLogEntries.count().getSingle();
    if (drmCount > 1000) {
      final oldest = await (select(drmLogEntries)
            ..orderBy([(t) => OrderingTerm.asc(t.id)])
            ..limit(drmCount - 1000))
          .get();
      if (oldest.isNotEmpty) {
        await (delete(drmLogEntries)
              ..where((t) => t.id.isSmallerOrEqualValue(oldest.last.id)))
            .go();
      }
    }

    // Clean sent exports
    await (delete(exportQueue)..where((t) => t.sent.equals(true))).go();
  }

  Future<void> clearAll() async {
    await delete(gpsHistory).go();
    await delete(countingHistory).go();
    await delete(countingEvents).go();
    await delete(drmLogEntries).go();
    await delete(latestStates).go();
    await delete(exportQueue).go();
  }
}
