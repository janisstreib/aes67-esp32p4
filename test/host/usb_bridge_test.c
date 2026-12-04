/*
 */
/*
 * Host tests for the USB audio bridge pure helpers: 24-bit packed
 * <-> int32 conversion and the asynchronous feedback PI controller.
 */

#include "usb_audio_format.h"
#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(cond) do { if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static void test_unpack_sign_extension(void)
{
    static const uint8_t in[3][3] = {
        { 0x00, 0x00, 0x80 },   /* LE 24-bit min = -2^23 */
        { 0x00, 0x00, 0x01 },   /* 1 -> top-justified 0x01000000 */
        { 0xFF, 0x7F, 0x00 },   /* 0x7FFF */
    };
    int32_t out[3];
    usb_audio_unpack24_to_i32(in, 3, out);
    CHECK(out[0] == (int32_t)0x80000000);
    CHECK(out[1] == (int32_t)0x01000000);
    CHECK(out[2] == (int32_t)0x007FFF00);
}

static void test_pack_truncates_low_byte(void)
{
    uint8_t packed[3];
    const int32_t in = (int32_t)0x01000000;   /* top 24 bits = 0x010000 */
    usb_audio_pack_i32_to24(&in, 1, packed);
    CHECK(packed[0] == 0x00);
    CHECK(packed[1] == 0x00);
    CHECK(packed[2] == 0x01);
}

static void test_round_trip(void)
{
    /* Sweep: 0, +/-1 LSB of 24-bit, +/- full scale, a mid value */
    static const int32_t vals[] = {
        0, 0x00800000, -0x00800000, 0x7FFF00, -0x7FFF00, 0x12345600, -0x12345600,
    };
    uint8_t packed[3];
    int32_t back;
    for (size_t i = 0; i < sizeof(vals) / sizeof(vals[0]); i++) {
        usb_audio_pack_i32_to24(&vals[i], 1, packed);
        usb_audio_unpack24_to_i32(packed, 1, &back);
        CHECK(back == vals[i]);
    }
}

static void test_pi_nominal_and_direction(void)
{
    usb_audio_fb_ctrl_t c;
    usb_audio_fb_ctrl_init(&c);
    CHECK(usb_audio_fb_pi_step(&c, c.target_frames) == c.nominal_16_16);

    /* host slightly fast: buffer grows above target -> lower feedback */
    uint32_t low = usb_audio_fb_pi_step(&c, c.target_frames + 12);
    CHECK(low < c.nominal_16_16);

    /* host slightly slow: buffer drains below target -> higher feedback */
    usb_audio_fb_ctrl_init(&c);
    uint32_t high = usb_audio_fb_pi_step(&c, c.target_frames - 12);
    CHECK(high > c.nominal_16_16);
}

static void test_pi_clamps(void)
{
    usb_audio_fb_ctrl_t c;
    usb_audio_fb_ctrl_init(&c);
    int64_t range = ((int64_t)c.nominal_16_16 * c.range_ppm) / 1000000;
    uint32_t min_fb = (uint32_t)(c.nominal_16_16 - range);
    uint32_t max_fb = (uint32_t)(c.nominal_16_16 + range);

    uint32_t fb = usb_audio_fb_pi_step(&c, c.target_frames - 1000000);
    CHECK(fb >= min_fb && fb <= max_fb);
    for (int i = 0; i < 100; i++) {
        fb = usb_audio_fb_pi_step(&c, c.target_frames - 1000000);
    }
    CHECK(fb >= min_fb && fb <= max_fb);
}

static void test_pi_converges(void)
{
    /* Simulated host with a fractional-rate plant: the host consumes the
     * 16.16 feedback directly, so the buffer level drifts by
     * corr * 48 / nominal per millisecond step (corr = fb - 6<<16). The
     * drift is fractional (< 1 frame per step at any sane gain), so the
     * level must be tracked in floating point. */
    usb_audio_fb_ctrl_t c;
    usb_audio_fb_ctrl_init(&c);
    double level = c.target_frames + 500;
    int32_t err0 = 500;
    for (int i = 0; i < 2000; i++) {
        uint32_t fb = usb_audio_fb_pi_step(&c, (int32_t)level);
        int64_t corr = (int64_t)fb - (int64_t)(6u << 16);
        level += (double)corr * 48.0 / (double)(6u << 16);
    }
    int32_t err1 = (int32_t)(level - c.target_frames);
    if (err1 < 0) err1 = -err1;
    if (err0 < 0) err0 = -err0;
    CHECK(err1 < err0 / 10);
}

static void test_ema_smoothing(void)
{
    /* A single noisy sample must barely move the average; a constant
     * input must be tracked without overshoot. */
    int32_t ema = 0;
    ema = usb_audio_fb_ema_ppb(ema, 10000, 12);
    if (ema > 10000 / 100) {
        CHECK(0);
    }
    for (int i = 0; i < 50000; i++) {
        ema = usb_audio_fb_ema_ppb(ema, 10000, 12);
    }
    int32_t d = ema - 10000;
    if (d < 0) d = -d;
    /* Rounding-to-nearest quantizes to +/-2^(shift-1) of the sample. */
    CHECK(d < (1 << 12));
}

static void test_pi_slew_limited(void)
{
    usb_audio_fb_ctrl_t c;
    usb_audio_fb_ctrl_init(&c);
    uint32_t slew = c.nominal_16_16 / 2000;
    uint32_t prev = usb_audio_fb_pi_step(&c, c.target_frames);
    for (int i = 0; i < 20; i++) {
        uint32_t fb = usb_audio_fb_pi_step(&c, c.target_frames - 4000);
        int64_t d = (int64_t)fb - (int64_t)prev;
        if (d < 0) d = -d;
        CHECK(d <= (int64_t)slew);
        prev = fb;
    }
}

static void test_nominal_ppb_scaling(void)
{
    /* rate_error_ppb is parts per BILLION: +1000000 ppb (+1000 ppm) must
     * scale nominal by ~+1000 ppm (delta ~393 in 16.16 at 6<<16), not by
     * 1000x that (the ppb-as-ppm bug that drove the host clock wild). */
    uint32_t nom = 6u << 16;
    CHECK(usb_audio_fb_nominal_scaled(nom, 0) == nom);
    CHECK(usb_audio_fb_nominal_scaled(nom, 1000) == nom); /* sub-LSB, rounds to nominal */

    uint32_t up = usb_audio_fb_nominal_scaled(nom, 1000000);
    int64_t d_up = (int64_t)up - (int64_t)nom;
    CHECK(up > nom && d_up > 300 && d_up < 500);

    uint32_t down = usb_audio_fb_nominal_scaled(nom, -1000000);
    int64_t d_down = (int64_t)nom - (int64_t)down;
    CHECK(down < nom && d_down > 300 && d_down < 500);
}

int main(void)
{
    test_unpack_sign_extension();
    test_pack_truncates_low_byte();
    test_round_trip();
    test_pi_nominal_and_direction();
    test_pi_clamps();
    test_pi_converges();
    test_ema_smoothing();
    test_pi_slew_limited();
    test_nominal_ppb_scaling();

    if (failures) {
        fprintf(stderr, "usb_bridge_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("usb_bridge_test: all checks passed\n");
    return 0;
}
