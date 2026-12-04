#ifndef CAN_READER_H
#define CAN_READER_H

#include <stdint.h>
#include "common.h"

// Start the CAN reader thread.
// Continuously reads from SocketCAN interface, decodes frames into snapshot.
// filter_ids: array of CAN IDs to accept (kernel-level filter).
// filter_count: number of IDs in the array.
// Returns 0 on success, -1 on error.
int can_reader_start(const char *interface_name,
                     const uint32_t *filter_ids, int filter_count);

// Stop the CAN reader thread and close the socket.
void can_reader_stop(void);

// Copy the latest decoded snapshot into *out.
// Resets the updated flag. Thread-safe.
// Returns 1 if new data was available, 0 if no update since last consume.
int can_reader_consume_snapshot(can_data_t *out);

#endif // CAN_READER_H
