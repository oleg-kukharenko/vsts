import 'package:flutter/material.dart';

abstract final class AppColors {
  // Primary
  static const primary = Color(0xFF1565C0);
  static const primaryLight = Color(0xFF42A5F5);
  static const primaryDark = Color(0xFF0D47A1);

  // Status
  static const success = Color(0xFF4CAF50);
  static const warning = Color(0xFFFFC107);
  static const error = Color(0xFFF44336);
  static const info = Color(0xFF2196F3);

  // Counting
  static const countIn = Color(0xFF4CAF50);
  static const countOut = Color(0xFFF44336);
  static const countSalon = Color(0xFF2196F3);

  // DRM priority colors (8 levels)
  static const priorityColors = [
    Color(0xFF9E9E9E), // 0 - idle
    Color(0xFF4CAF50), // 1 - low
    Color(0xFF8BC34A), // 2
    Color(0xFFCDDC39), // 3
    Color(0xFFFFEB3B), // 4 - medium
    Color(0xFFFFC107), // 5
    Color(0xFFFF9800), // 6
    Color(0xFFF44336), // 7 - critical
  ];

  // Speed colors for map
  static const speedLow = Color(0xFF4CAF50); // < 30 km/h
  static const speedMedium = Color(0xFFFFC107); // 30-60 km/h
  static const speedHigh = Color(0xFFF44336); // > 60 km/h

  // Health
  static const healthGood = Color(0xFF4CAF50);
  static const healthWarn = Color(0xFFFFC107);
  static const healthBad = Color(0xFFF44336);

  // Connection
  static const connected = Color(0xFF4CAF50);
  static const reconnecting = Color(0xFFFFC107);
  static const disconnected = Color(0xFFF44336);
}
