/*
 * Pure helpers for the USB audio bridge: 24-bit packed sample conversion
 * and the asynchronous-feedback PI controller. FreeRTOS-free so they can
 * be unit-tested on the host.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 24-bit packed (3 bytes per sample, little-endian, two's complement)
 * <-> int32 with the sample in the TOP 24 bits (the component's native
 * left-justified word layout). Stereo fixed: 2 samples per frame,
 * 6 bytes per frame, output interleaved L/R.
 */
void usb_audio_unpack24_to_i32(const void *packed, uint32_t frame_count, int32_t *out);
void usb_audio_pack_i32_to24(const int32_t *in, uint32_t frame_count, void *packed);

/*
 * Asynchronous feedback PI controller (USB 2.0 16.16 feedback format:
 * samples per microframe). High-Speed nominal at 48 kHz: 48000/8000 = 6.0
 * => 6<<16.
 *
 * err = target - level; a growing capture buffer (level > target, host
 * slightly fast) yields a negative correction, so the reported rate drops
 * and the host converges to the node's PTP-locked media clock.
 * corr = clamp(kp*err + ki*integral); fb = nominal + corr; fb clamped to
 * nominal*(1 +- range_ppm*1e-6) and slew-limited to nominal/2000 per step.
 */
typedef struct {
    int32_t  target_frames;    /* desired capture-buffer level, frames    */
    int32_t  range_ppm;        /* clamp around nominal, per side          */
    int32_t  kp_x16;           /* proportional gain, Q16 per frame err    */
    int32_t  ki_x16;           /* integral gain, Q16 per frame err/update */
    int32_t  integral;         /* internal, accumulated frame errors      */
    uint32_t nominal_16_16;    /* nominal feedback, media-rate scaled     */
    uint32_t prev_fb;          /* internal, last returned value (slew)    */
} usb_audio_fb_ctrl_t;

void     usb_audio_fb_ctrl_init(usb_audio_fb_ctrl_t *c);
uint32_t usb_audio_fb_pi_step(usb_audio_fb_ctrl_t *c, int32_t level_frames);

/* Scale the nominal feedback by the media clock's residual rate error.
 * rate_error_ppb is parts per BILLION (as reported by
 * aes67_node_get_clock_status); at 48 kHz HS the 16.16 LSB is ~2.6 ppm,
 * so sub-LSB residuals round to the unscaled nominal. */
uint32_t usb_audio_fb_nominal_scaled(uint32_t nominal_16_16, int32_t rate_error_ppb);

/* Exponential moving average for noisy rate-error estimates: the clock's
 * raw rate_error_ppb swings thousands of ppb between updates, and feeding
 * that straight into the feedback nominal jitters the host's send clock.
 * shift 12 gives a ~0.5 s time constant at the worker's update rate. */
int32_t  usb_audio_fb_ema_ppb(int32_t ema, int32_t sample, int shift);

#ifdef __cplusplus
}
#endif
