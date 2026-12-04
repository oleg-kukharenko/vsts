#include "can_signals.h"

void can_decode_frame_into_snapshot(uint32_t can_id, const uint8_t *data,
                                     uint8_t dlc, can_data_t *snapshot)
{
    if (!data || !snapshot) return;

    switch (can_id) {
    case CAN_ID_CCVS:   /* Vehicle Speed — SPN 84, bytes 1-2, LE, scale 1/256 km/h */
        if (dlc >= 3) {
            uint16_t raw = (uint16_t)data[1] | ((uint16_t)data[2] << 8);
            snapshot->speed_kmh = raw / 256.0f;
            snapshot->valid_mask |= CAN_VALID_SPEED;
        }
        break;

    case CAN_ID_EEC1:   /* Engine RPM — SPN 190, bytes 3-4, LE, scale 0.125 rpm */
        if (dlc >= 5) {
            uint16_t raw = (uint16_t)data[3] | ((uint16_t)data[4] << 8);
            snapshot->rpm = raw * 0.125f;
            snapshot->valid_mask |= CAN_VALID_RPM;
        }
        break;

    case CAN_ID_EEC2:   /* Throttle Position — SPN 91, byte 1, scale 0.4 % */
        if (dlc >= 2) {
            snapshot->throttle_pct = data[1] * 0.4f;
            snapshot->valid_mask |= CAN_VALID_THROTTLE;
        }
        break;

    case CAN_ID_EBC1:   /* Brake Pedal Position — SPN 521, byte 1, scale 0.4 % */
        if (dlc >= 2) {
            snapshot->brake_pct = data[1] * 0.4f;
            snapshot->valid_mask |= CAN_VALID_BRAKE;
        }
        break;

    case CAN_ID_DD:     /* Fuel Level — SPN 96, byte 1, scale 0.4 % */
        if (dlc >= 2) {
            snapshot->fuel_pct = data[1] * 0.4f;
            snapshot->valid_mask |= CAN_VALID_FUEL;
        }
        break;

    case CAN_ID_ET1:    /* Coolant Temp (SPN 110, byte 0, offset -40) + Oil Temp (SPN 175, bytes 2-3) */
        if (dlc >= 1) {
            snapshot->coolant_temp_c = (float)data[0] - 40.0f;
            snapshot->valid_mask |= CAN_VALID_COOLANT;
        }
        if (dlc >= 4) {
            uint16_t raw = (uint16_t)data[2] | ((uint16_t)data[3] << 8);
            snapshot->oil_temp_c = raw * 0.03125f - 273.0f;
            snapshot->valid_mask |= CAN_VALID_OIL_TEMP;
        }
        break;

    case CAN_ID_VDC2:   /* Steering Angle — SPN 1807, bytes 0-1, LE, scale 0.0078125, offset -31.374 */
        if (dlc >= 2) {
            uint16_t raw = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
            if (raw != 0xFFFF) {  /* 0xFFFF = SPN not available */
                float angle = raw * 0.0078125f - 31.374f;
                if (angle > -90.0f && angle < 90.0f) {  /* sanity clamp */
                    snapshot->steering_angle_deg = angle;
                    snapshot->valid_mask |= CAN_VALID_STEERING;
                }
            }
        }
        break;

    case CAN_ID_LIGHTING:  /* Turn Signals — SPN 2375 (left), SPN 2376 (right) */
        if (dlc >= 1) {
            /* bits: 0=left, 1=right; hazard = both set */
            snapshot->turn_signals = data[0] & 0x03;
            snapshot->valid_mask |= CAN_VALID_TURN;
        }
        break;

    case CAN_ID_DOOR:   /* Door Status — SPN 3411 */
        if (dlc >= 1) {
            snapshot->door_status = data[0];
            snapshot->valid_mask |= CAN_VALID_DOOR;
        }
        break;

    default:
        break;
    }
}
