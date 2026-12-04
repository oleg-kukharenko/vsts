sealed class AppConnectionState {
  const AppConnectionState();
}

class AppDisconnected extends AppConnectionState {
  const AppDisconnected();
}

class AppConnecting extends AppConnectionState {
  const AppConnecting();
}

class AppConnected extends AppConnectionState {
  const AppConnected(this.connectedAt);
  final DateTime connectedAt;
}

class AppReconnecting extends AppConnectionState {
  const AppReconnecting(this.attempt, this.nextRetry);
  final int attempt;
  final Duration nextRetry;
}

class AppConnectionError extends AppConnectionState {
  const AppConnectionError(this.message);
  final String message;
}
