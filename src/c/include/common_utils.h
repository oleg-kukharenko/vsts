#ifndef COMMON_UTILS_H
#define COMMON_UTILS_H

#include "common.h"
#include <stdint.h>
#include <time.h>
#include <sys/time.h>


// Time functions
uint64_t get_current_timestamp(void);
uint64_t get_current_timestamp_ms(void);
uint64_t get_current_timestamp_seconds(void);

// Utilities
uint32_t calculate_checksum(const uint8_t* data, size_t size);

// Camera configuration functions
const camera_config_t* get_camera_config(uint32_t camera_id);
uint32_t get_camera_width(uint32_t camera_id);
uint32_t get_camera_height(uint32_t camera_id);
uint8_t get_codec_type_from_string(const char* codec_str);
const char* get_codec_string_from_type(uint8_t codec_type);


#endif // COMMON_UTILS_H