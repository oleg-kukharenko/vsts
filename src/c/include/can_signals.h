#ifndef CAN_SIGNALS_H
#define CAN_SIGNALS_H

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "common.h"

/* J1939 CAN IDs (29-bit extended, SA=0x00) */
#define CAN_ID_CCVS      0x18FEF100   /* PGN 65265: Vehicle Speed (SPN 84) */
#define CAN_ID_EEC1      0x0CF00400   /* PGN 61444: Engine RPM (SPN 190) */
#define CAN_ID_EEC2      0x0CF00300   /* PGN 61443: Throttle Position (SPN 91) */
#define CAN_ID_EBC1      0x18F00100   /* PGN 61441: Brake Pedal Pos (SPN 521) */
#define CAN_ID_DD        0x18FEFC00   /* PGN 65276: Fuel Level (SPN 96) */
#define CAN_ID_ET1       0x18FEEE00   /* PGN 65262: Coolant Temp (SPN 110) + Oil Temp (SPN 175) */
#define CAN_ID_VDC2      0x18F00900   /* PGN 61449: Steering Angle (SPN 1807) */
#define CAN_ID_LIGHTING  0x18FDCC00   /* PGN 64972: Turn Signals (SPN 2375/2376) + Hazard */
#define CAN_ID_DOOR      0x18FE5800   /* PGN 65112: Door Status (SPN 3411) */

/* Default filter list (9 unique CAN IDs) */
static const uint32_t CAN_DEFAULT_FILTER_IDS[] = {
    CAN_ID_CCVS, CAN_ID_EEC1, CAN_ID_EEC2, CAN_ID_EBC1,
    CAN_ID_DD,   CAN_ID_ET1,  CAN_ID_VDC2, CAN_ID_LIGHTING,
    CAN_ID_DOOR
};
#define CAN_DEFAULT_FILTER_COUNT 9

/* Valid mask bits — one per signal (uint16_t in can_data_t) */
#define CAN_VALID_SPEED       (1 << 0)   /* CCVS: speed_kmh */
#define CAN_VALID_RPM         (1 << 1)   /* EEC1: rpm */
#define CAN_VALID_THROTTLE    (1 << 2)   /* EEC2: throttle_pct */
#define CAN_VALID_BRAKE       (1 << 3)   /* EBC1: brake_pct */
#define CAN_VALID_FUEL        (1 << 4)   /* DD:   fuel_pct */
#define CAN_VALID_COOLANT     (1 << 5)   /* ET1:  coolant_temp_c */
#define CAN_VALID_OIL_TEMP    (1 << 6)   /* ET1:  oil_temp_c */
#define CAN_VALID_STEERING    (1 << 7)   /* VDC2: steering_angle_deg */
#define CAN_VALID_TURN        (1 << 8)   /* Lighting: turn signals + hazard */
#define CAN_VALID_DOOR        (1 << 9)   /* Door: door_status */

/* Check if CAN ID is in a filter list */
static inline bool can_id_in_filter(uint32_t id, const uint32_t *filter_ids, int filter_count)
{
    for (int i = 0; i < filter_count; i++)
        if (filter_ids[i] == id) return true;
    return false;
}

/* Decode a single raw CAN frame directly into the decoded snapshot.
 * Updates the corresponding field(s) and sets valid_mask bits. */
void can_decode_frame_into_snapshot(uint32_t can_id, const uint8_t *data,
                                     uint8_t dlc, can_data_t *snapshot);

#endif /* CAN_SIGNALS_H */
