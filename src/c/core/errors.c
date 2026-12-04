#include "errors.h"
#include <stdio.h>

const char* error_to_string(int error_code) {
    switch (error_code) {
        case ERROR_SUCCESS:
            return "Success";
        
        // General errors
        case ERROR_INVALID_PARAMETER:
            return "Invalid parameter";
        case ERROR_OUT_OF_MEMORY:
            return "Out of memory";
        case ERROR_MEMORY_ALLOC:
            return "Memory allocation failed";
        case ERROR_NOT_IMPLEMENTED:
            return "Function not implemented";
        case ERROR_TIMEOUT:
            return "Operation timeout";
        case ERROR_BUFFER_TOO_SMALL:
            return "Buffer too small";
        case ERROR_FILE_NOT_FOUND:
            return "File not found";
        case ERROR_INVALID_DATA:
            return "Invalid data";
        case ERROR_NOT_AVAILABLE :
            return "Not available";
        case ERROR_NETWORK :
            return "Network error";
        case ERROR_THREAD_CREATE :
            return "Error Thread creation";
        case ERROR_SYSTEM :
            return "System Error";
            
        // Configuration errors
        case ERROR_CONFIG_READ:
            return "Configuration read failed";
        case ERROR_CONFIG_INVALID:
            return "Invalid configuration";
            
        // Device errors
        case ERROR_DEVICE_OPEN:
            return "Device open failed";
        case ERROR_DEVICE_SIZE:
            return "Device size detection failed";
        case ERROR_DEVICE_IO:
            return "Device I/O error";
        case ERROR_AUDIO:
            return "AUDIO: overrun (EPIPE)";
        case ERROR_AUDIO_2:
            return "AUDIO: snd_pcm_readi() returned 0 frames";
        case ERROR_INIT_AUDIO :
            return "AUDIO: Init failed";
        case ERROR_AUDIO_READ:
            return "AUDIO: Read failed";
        case ERROR_TRY_AGAIN:
            return "AUDIO: Try again";
        case ERROR_AUDIO_NOT_SUPPORTED:
            return "AUDIO: Not supported";
        
            // Storage errors
        case ERROR_STORAGE_INIT:
            return "Storage initialization failed";
        case ERROR_STORAGE_NOT_READY:
            return "Storage not ready";
        case ERROR_STORAGE_IO:
            return "Storage I/O error";
        case ERROR_STORAGE_FULL:
            return "Storage full";
        case ERROR_STORAGE_CORRUPT:
            return "Storage data corrupted";
        case ERROR_SEEK_FAILED:
            return "Storage seek failed";
        case ERROR_READ_FAILED:
            return "Storage read failed";
        case ERROR_WRITE_FAILED:
            return "Storage write failed";
        case ERROR_SYNC_FAILED:
            return "Storage sync failed";
        case ERROR_INVALID_FORMAT:
            return "Invalid storage format";
        case ERROR_TIMELINE_NOT_INITIALIZED:
            return "Timeline layer not initialized";
        // Camera errors
        case ERROR_CAMERA_INIT:
            return "Camera initialization failed";
        case ERROR_CAMERA_NOT_FOUND:
            return "Camera not found";
        case ERROR_CAMERA_INVALID_STATE:
            return "Camera in invalid state";
        case ERROR_INVALID_CAMERA:
            return "Invalid camera ID";
        case ERROR_MAX_CAMERAS:
            return "Maximum cameras exceeded";
            
        default:
            return "Unknown error";
    }
}