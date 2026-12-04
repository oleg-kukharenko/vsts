#ifndef TIME_MANAGEMENT_H
#define TIME_MANAGEMENT_H

#include <stdint.h>
#include "errors.h"

// System timestamp functions
uint64_t get_system_timestamp_ms(void);
// uint64_t get_system_timestamp_us(void);
uint64_t get_monotonic_ms(void);
void reset_system_time_base(void);
uint64_t convert_to_absolute_time(uint64_t relative_timestamp);
uint64_t convert_to_relative_time(uint64_t absolute_timestamp);
int validate_timestamp_range(uint64_t timestamp, uint64_t max_age_ms);

// Maximum timestamp age (1 hour)
#define MAX_TIMESTAMP_AGE_MS (3600 * 1000)

#endif // TIME_MANAGEMENT_H
