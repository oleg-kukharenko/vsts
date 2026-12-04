import 'dart:async';

import 'package:connectivity_plus/connectivity_plus.dart';

class ConnectivityHelper {
  ConnectivityHelper() : _connectivity = Connectivity();

  final Connectivity _connectivity;

  Stream<bool> get onlineStream =>
      _connectivity.onConnectivityChanged.map(_isOnline);

  Future<bool> get isOnline async {
    final result = await _connectivity.checkConnectivity();
    return _isOnline(result);
  }

  bool _isOnline(List<ConnectivityResult> results) =>
      results.any((r) => r != ConnectivityResult.none);
}
