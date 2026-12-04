#ifndef ERRORS_H
#define ERRORS_H

// System error codes
typedef enum {
    // Success
    ERROR_SUCCESS = 0,
    SUCCESS = 0,  // Alias for ERROR_SUCCESS

    // General errors (1-99)
    ERROR_INVALID_PARAMETER = -1,
    ERROR_OUT_OF_MEMORY = -2,
    ERROR_MEMORY_ALLOC = -3,
    ERROR_NOT_IMPLEMENTED = -4,
    ERROR_TIMEOUT = -5,
    ERROR_BUFFER_TOO_SMALL = -6,
    ERROR_INVALID_TIMESTAMP = -7,
    ERROR_FILE_NOT_FOUND = -8,
    ERROR_INVALID_DATA = -9,
    ERROR_NOT_AVAILABLE = -10,
    ERROR_NETWORK = -11,
    ERROR_SYSTEM = -12,
    
    // Configuration errors (100-199)
    ERROR_CONFIG_READ = -100,
    ERROR_CONFIG_INVALID = -101,
    
    // Device errors (200-299)
    ERROR_DEVICE_OPEN = -200,
    ERROR_DEVICE_SIZE = -201,
    ERROR_DEVICE_IO = -202,
    ERROR_AUDIO = -203,
    ERROR_AUDIO_2 = -204,
    ERROR_INIT_AUDIO = -205,
    ERROR_AUDIO_READ = -206,
    ERROR_TRY_AGAIN = -207,
    ERROR_AUDIO_NOT_SUPPORTED = -208,
    
    
    // Storage errors (300-399)
    ERROR_STORAGE_INIT = -300,
    ERROR_STORAGE_NOT_READY = -301,
    ERROR_STORAGE_IO = -302,
    ERROR_STORAGE_FULL = -303,
    ERROR_STORAGE_CORRUPT = -304,
    ERROR_SEEK_FAILED = -305,
    ERROR_READ_FAILED = -306,
    ERROR_WRITE_FAILED = -307,
    ERROR_SYNC_FAILED = -308,
    ERROR_INVALID_FORMAT = -309,
    ERROR_CHUNKS_NOT_FOUND = -310,
    ERROR_THREAD_CREATE = -320,
    ERROR_TIMELINE_NOT_INITIALIZED = -321,  /* was positive (321) — fixed to negative for consistency */
    
    // Camera errors (400-499)
    ERROR_CAMERA_INIT = -400,
    ERROR_CAMERA_NOT_FOUND = -401,
    ERROR_CAMERA_INVALID_STATE = -402,
    ERROR_INVALID_CAMERA = -403,
    ERROR_MAX_CAMERAS = -404,
    
    // Aliases for compatibility
    ERROR_INVALID_PARAM = ERROR_INVALID_PARAMETER,
    ERROR = ERROR_INVALID_PARAMETER
    
} error_code_t;

const char* error_to_string(int error_code);

#endif // ERRORS_H