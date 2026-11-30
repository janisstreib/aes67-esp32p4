/*
 * 24-bit packed <-> int32 conversion for the USB audio bridge.
 * USB wire format: 3 bytes per sample, little-endian, two's complement.
 * Native format: int32 with the 24-bit sample left-justified (top bits),
 * matching the I2S DMA layout of the aes67 component.
 */

#include "usb_audio_format.h"

void usb_audio_unpack24_to_i32(const void *packed, uint32_t frame_count, int32_t *out)
{
    const uint8_t *p = (const uint8_t *)packed;
    for (uint32_t f = 0; f < frame_count; f++) {
        for (int c = 0; c < 2; c++) {
            uint32_t s = (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | (uint32_t)p[0];
            *out++ = (int32_t)(s << 8);
            p += 3;
        }
    }
}

void usb_audio_pack_i32_to24(const int32_t *in, uint32_t frame_count, void *packed)
{
    uint8_t *p = (uint8_t *)packed;
    for (uint32_t f = 0; f < frame_count; f++) {
        for (int c = 0; c < 2; c++) {
            uint32_t s = (uint32_t)(*in++ >> 8);   /* top 24 bits, truncating */
            p[0] = (uint8_t)(s & 0xFF);
            p[1] = (uint8_t)((s >> 8) & 0xFF);
            p[2] = (uint8_t)((s >> 16) & 0xFF);
            p += 3;
        }
    }
}
