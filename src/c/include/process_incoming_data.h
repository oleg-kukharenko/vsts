#ifndef PROCESS_INCOMING_DATA_H
#define PROCESS_INCOMING_DATA_H

#include "common.h"
#include "errors.h"
#include <stdint.h>

// Main data processing function (for emulation)
int process_incoming_data(void);

/*
 * Functions for processing real device data.
 * Used when integrating with real hardware
 * (not with the emitter_telemetry.py emulator).
 */
//int process_real_camera_data(uint8_t camera_id, const uint8_t* data, uint32_t size);
//int process_real_audio_data(const uint8_t* data, uint32_t size);
//int process_real_gps_data(const gps_data_t* gps_data);
//int process_real_sensors_data(const sensors_data_t* sensors_data);
//int process_real_can_data(const can_data_t* can_data);

#endif // PROCESS_INCOMING_DATA_H
