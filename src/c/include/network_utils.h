#ifndef NETWORK_UTILS_H
#define NETWORK_UTILS_H

#include "common.h"
#include <stdint.h>
#include <stdbool.h>

// Device availability structure
typedef struct {
    int audio_available;
    int gps_available;
    int can_available;
    int sensors_available;
    int active_cameras;
} device_availability_t;

// Check RTSP stream availability
int network_check_rtsp_availability(const char* rtsp_url, int timeout_ms);

// Detect codec via RTSP DESCRIBE + SDP parsing.
// Returns: 0=h264, 1=h265, -1=detection failed (use configured fallback).
int network_rtsp_detect_codec(const char* rtsp_url, int timeout_ms);

// Check network port availability
int network_check_port_availability(const char* host, int port, int timeout_ms);

// Check availability of various devices
int network_check_audio_availability(int timeout_ms);
int network_check_gps_availability(int timeout_ms);
int network_check_can_availability(int timeout_ms);
int network_check_sensors_availability(int timeout_ms);
int process_network_data(void);

// Get overall availability status
device_availability_t network_get_device_availability(void);

#endif // NETWORK_UTILS_H