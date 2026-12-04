import 'package:intl/intl.dart';

abstract final class Formatters {
  static String bytes(int bytes) {
    if (bytes < 1024) return '$bytes B';
    if (bytes < 1024 * 1024) return '${(bytes / 1024).toStringAsFixed(1)} KB';
    if (bytes < 1024 * 1024 * 1024) {
      return '${(bytes / (1024 * 1024)).toStringAsFixed(1)} MB';
    }
    return '${(bytes / (1024 * 1024 * 1024)).toStringAsFixed(2)} GB';
  }

  static String duration(int seconds) {
    final d = Duration(seconds: seconds);
    final h = d.inHours;
    final m = d.inMinutes.remainder(60);
    final s = d.inSeconds.remainder(60);
    if (h > 0) return '${h}h ${m}m';
    if (m > 0) return '${m}m ${s}s';
    return '${s}s';
  }

  static String dateTime(DateTime dt) => DateFormat('dd.MM.yyyy HH:mm').format(dt);

  static String time(DateTime dt) => DateFormat('HH:mm:ss').format(dt);

  static String percent(double value) => '${value.toStringAsFixed(1)}%';

  static String speed(double kmh) => '${kmh.toStringAsFixed(0)} km/h';

  static String timestampUs(int us) {
    final dt = DateTime.fromMicrosecondsSinceEpoch(us);
    return DateFormat('HH:mm:ss.SSS').format(dt);
  }

  static String timestampMs(double ms) {
    final dt = DateTime.fromMillisecondsSinceEpoch(ms.toInt());
    return DateFormat('HH:mm:ss').format(dt);
  }
}
