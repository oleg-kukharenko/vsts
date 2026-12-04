abstract final class MqttTopics {
  static const status = 'telemetry/+/status';
  static const health = 'telemetry/+/health';
  static const storage = 'telemetry/+/storage';
  static const gps = 'telemetry/+/gps';
  static const sensors = 'telemetry/+/sensors';
  static const can = 'telemetry/+/can';
  static const counters = 'telemetry/+/counters';
  static const rssi = 'telemetry/+/rssi';
  static const countingState = 'telemetry/+/counting/state';
  static const countingEvents = 'telemetry/+/counting/events';
  static const drmState = 'telemetry/+/drm/state';
  static const drmProcesses = 'telemetry/+/drm/processes';
  static const drmLog = 'telemetry/+/drm/log';
  static const drmScenario = 'telemetry/+/drm/scenario';
  static const exportStatus = 'telemetry/+/export/status';
  static const exportResult = 'telemetry/+/export/result';

  static const allSubscriptions = [
    status,
    health,
    storage,
    gps,
    sensors,
    can,
    counters,
    rssi,
    countingState,
    countingEvents,
    drmState,
    drmProcesses,
    drmLog,
    drmScenario,
    exportStatus,
    exportResult,
  ];

  // Publish topics (use device id instead of +)
  static String exportRequest(String deviceId) =>
      'telemetry/$deviceId/export/request';
  static String scenarioStart(String deviceId) =>
      'telemetry/$deviceId/drm/scenario/start';
  static String scenarioStop(String deviceId) =>
      'telemetry/$deviceId/drm/scenario/stop';
  static String cameraToggle(String deviceId) =>
      'telemetry/$deviceId/camera/toggle';
}
