/* rtp_receiver.h */

#ifndef RTP_RECEIVER_H
#define RTP_RECEIVER_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h> 

#ifdef __cplusplus
extern "C" {
#endif

/* RTP payload type */
typedef enum {
    RTP_CODEC_H264 = 1,
    RTP_CODEC_H265 = 2
} rtp_codec_t;

/*
 * Starts the RTP receiver thread for one camera.
 * camera_id   : 1..MAX_CAMERAS
 * listen_ip   : "0.0.0.0" / "127.0.0.1" / onboard IP
 * listen_port : port the camera sends RTP to (8554 + (id-1))
 * codec       : RTP_CODEC_H264 or RTP_CODEC_H265
 *
 * Returns:
 *  0 (SUCCESS)               -- ok
 *  ERROR_INVALID_PARAMETER   -- if id or address is invalid
 *  ERROR_OUT_OF_MEMORY       -- if buffer allocation failed
 *  ERROR_CAMERA_INIT         -- if socket could not be opened
 */
int rtp_receiver_start(uint32_t camera_id,
                       const char *listen_ip,
                       uint16_t listen_port,
                       rtp_codec_t codec);

/*
 * Stops the RTP receiver thread.
 * Safe to call if the receiver is not running.
 */
void rtp_receiver_stop(uint32_t camera_id);

/*
 * Returns true if the receiver thread for the camera is currently alive.
 */
bool rtp_receiver_is_running(uint32_t camera_id);


#endif /* RTP_RECEIVER_H */
