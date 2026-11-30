/*
 * Asynchronous-feedback PI controller for the USB audio bridge.
 * Called once per feedback interval from the TinyUSB SOF context: reads
 * the capture-buffer level, produces a 16.16 feedback value that steers
 * the host's send rate onto the node's PTP-locked media clock. No dynamic
 * allocation, no locks, ISR-safe.
 */

#include "usb_audio_format.h"

/* The integral only trims a small residual offset near the target; the
 * proportional term does the heavy lifting. Keeping the integral small
 * bounds overshoot after large transients (anti-windup). */
#define FB_ERR_GATE_FRAMES   64
#define FB_INTEGRAL_MAX      4096

void usb_audio_fb_ctrl_init(usb_audio_fb_ctrl_t *c)
{
    c->target_frames  = 24;         /* half a 1 ms packet of 48 frames */
    c->range_ppm      = 1000;
    c->kp_x16         = 65536;      /* 1.0 feedback unit per frame of error */
    c->ki_x16         = 16;
    c->integral       = 0;
    c->nominal_16_16  = 6u << 16;
    c->prev_fb        = c->nominal_16_16;
}

uint32_t usb_audio_fb_pi_step(usb_audio_fb_ctrl_t *c, int32_t level_frames)
{
    int32_t err = c->target_frames - level_frames;

    int32_t ie = err;
    if (ie > FB_ERR_GATE_FRAMES) {
        ie = FB_ERR_GATE_FRAMES;
    } else if (ie < -FB_ERR_GATE_FRAMES) {
        ie = -FB_ERR_GATE_FRAMES;
    }
    c->integral += ie;
    if (c->integral > FB_INTEGRAL_MAX) {
        c->integral = FB_INTEGRAL_MAX;
    } else if (c->integral < -FB_INTEGRAL_MAX) {
        c->integral = -FB_INTEGRAL_MAX;
    }

    int64_t corr_max = ((int64_t)c->nominal_16_16 * c->range_ppm) / 1000000;
    int64_t corr = ((int64_t)c->kp_x16 * err + (int64_t)c->ki_x16 * c->integral) >> 16;
    if (corr > corr_max) {
        corr = corr_max;
    } else if (corr < -corr_max) {
        corr = -corr_max;
    }

    int64_t fb = (int64_t)c->nominal_16_16 + corr;

    /* Slew limit: at most nominal/2000 per step. */
    int64_t slew = (int64_t)c->nominal_16_16 / 2000;
    if (slew < 1) {
        slew = 1;
    }
    int64_t d = fb - (int64_t)c->prev_fb;
    if (d > slew) {
        fb = (int64_t)c->prev_fb + slew;
    } else if (d < -slew) {
        fb = (int64_t)c->prev_fb - slew;
    }

    /* Final clamp around nominal. */
    if (fb > (int64_t)c->nominal_16_16 + corr_max) {
        fb = (int64_t)c->nominal_16_16 + corr_max;
    } else if (fb < (int64_t)c->nominal_16_16 - corr_max) {
        fb = (int64_t)c->nominal_16_16 - corr_max;
    }

    c->prev_fb = (uint32_t)fb;
    return (uint32_t)fb;
}
