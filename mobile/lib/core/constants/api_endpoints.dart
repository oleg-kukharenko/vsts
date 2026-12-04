abstract final class ApiEndpoints {
  static const exports = 'api/exports';
  static String exportFile(String filename) => 'exports/video_export/$filename';
  static String deleteExport(String filename) => 'api/exports/$filename';
  static const appVersion = 'api/app/version';
  static const appApk = 'app/telemetry.apk';
  static const authToken = 'api/auth/token';
  static const systemStatus = 'api/system/status';
  static const systemStart = 'api/system/start';
  static const systemStop = 'api/system/stop';
  static String cameraToggle(int id) => 'api/camera/$id/toggle';
  static String cameraAll(String action) => 'api/camera/all/$action';
  static const depthToggle = 'api/depth/toggle';

  // Event recorder / black box
  static const eventList = 'api/events';
  static String eventBlock(int index) => 'api/events/$index';
  static String eventExcel(int index) => 'api/events/$index/excel';
  static const eventReports = 'api/event-reports';
  static String deleteEventReport(String filename) =>
      'api/event-reports/$filename';

  // Incident videos
  static const incidentVideos = 'api/incident-videos';
  static String deleteIncidentVideo(String filename) =>
      'api/incident-videos/$filename';

}
