/*
 * Private declarations shared between the bridge translation units.
 */
#pragma once

#include <stdint.h>

#include "aes67_config.h"

/* Interface numbering — must match the descriptor layout in
 * uac_descriptors.c (BRIDGE_AUDIO_FUNCTION). */
#define ITF_NUM_AUDIO_CONTROL      0
#define ITF_NUM_AUDIO_STREAMING    1 /* OUT (speaker) */
#define ITF_NUM_AUDIO_STREAMING_IN 2
#define ITF_NUM_TOTAL              3

/* UAC2 entity IDs — must match the descriptor layout in uac_descriptors.c. */
#define UAC2_ENTITY_CLOCK        0x04
#define UAC2_ENTITY_SPK_STREAM   0x01 /* Input Terminal: USB streaming in   */
#define UAC2_ENTITY_SPK_FEATURE  0x02 /* Feature Unit: playback volume/mute */
#define UAC2_ENTITY_SPK_TERM     0x03 /* Output Terminal: desktop speaker   */
#define UAC2_ENTITY_MIC_TERM     0x11 /* Input Terminal: generic microphone */
#define UAC2_ENTITY_MIC_STREAM   0x13 /* Output Terminal: USB streaming out */

#ifdef __cplusplus
extern "C" {
#endif

/* AES67_OUTPUT_CALLBACK handler: network playback delivered by the audio
 * playback task; fans out to the USB host (24-bit packed) and the local DAC
 * monitor (Task 5). */
void bridge_audio_cb(const int32_t *samples, uint32_t frame_count, uint8_t channels,
                     uint8_t word_length, uint32_t sample_rate, void *user_data);

/* Speaker data path (Task 4), implemented in usb_audio_bridge.c: */

/* ISR: a packet arrived on the ISO OUT endpoint; wake the bridge worker. */
bool bridge_rx_done_isr(uint16_t n_bytes_received);

/* Task context: streaming interface alt setting changed. */
bool bridge_set_itf_cb(uint8_t itf, uint8_t alt);

/* ISR: feedback interval elapsed; run the capture-level PI step. */

#ifdef __cplusplus
}
#endif
