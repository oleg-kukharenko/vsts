abstract final class AppStrings {
  static const appName = 'VSTS';

  // Navigation
  static const dashboard = 'Dashboard';
  static const map = 'Map';
  static const counting = 'Counting';
  static const drm = 'DRM';
  static const export_ = 'Export';
  static const settings = 'Settings';

  // Login
  static const serverHost = 'Server host';
  static const mqttPort = 'MQTT port';
  static const apiBaseUrl = 'API base URL';
  static const username = 'Username';
  static const password = 'Password';
  static const testConnection = 'Test Connection';
  static const saveAndConnect = 'Save & Connect';
  static const testing = 'Testing...';
  static const connectionSuccess = 'Connection successful';
  static const connectionFailed = 'Connection failed';

  // Connection status
  static const connected = 'Connected';
  static const disconnected = 'Disconnected';
  static const reconnecting = 'Reconnecting...';
  static const offline = 'Offline';

  // Counting
  static const passengersIn = 'IN';
  static const passengersOut = 'OUT';
  static const salon = 'SALON';
  static const groundTruth = 'GT';
  static const detectionRate = 'Detection';
  static const accuracy = 'Accuracy';
  static const doorsClosed = 'Counting paused — doors closed';

  // DRM
  static const processes = 'Processes';
  static const scenarioCity = 'City';
  static const scenarioIncident = 'Incident';
  static const scenarioRush = 'Rush Hour';
  static const scenarioAccident = 'Road Accident';
  static const stopScenario = 'Stop';

  // Export
  static const requestExport = 'Request Export';
  static const exportList = 'Exports';
  static const camera = 'Camera';
  static const startTime = 'Start time';
  static const endTime = 'End time';
  static const codec = 'Codec';
  static const startExport = 'Start Export';
  static const downloading = 'Downloading...';
  static const preview = 'Preview';

  // Settings
  static const theme = 'Theme';
  static const lightTheme = 'Light';
  static const darkTheme = 'Dark';
  static const systemTheme = 'System';
  static const mapCache = 'Map cache';
  static const clearCache = 'Clear cache';
  static const about = 'About';
  static const checkUpdates = 'Check for updates';
  static const logout = 'Logout';
  static const version = 'Version';

  // Errors
  static const invalidHost = 'Enter valid IP or domain';
  static const invalidPort = 'Port must be 1-65535';
  static const networkError = 'Network error';
  static const serverError = 'Server error';
}
