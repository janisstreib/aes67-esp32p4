/*
 * UAC2 descriptor set for the AES67 USB audio bridge.
 *
 * One audio function, three interfaces:
 *   0: AudioControl (clock source + terminals + feature unit)
 *   1: AudioStreaming OUT (speaker: USB host -> network), alt0/alt1
 *      with ISO OUT data EP + ISO IN feedback EP
 *   2: AudioStreaming IN (microphone: network -> USB host), alt0/alt1
 *
 * Single format both directions: 48 kHz, 24-bit packed (bSubslotSize 3,
 * bBitResolution 24), stereo.
 */
#include <stdint.h>

#include "sdkconfig.h"

#include "tusb.h"

#include "usb_audio_descriptors.h"
#include "usb_audio_internal.h"

//--------------------------------------------------------------------+
// Device Descriptor
//--------------------------------------------------------------------+

#define USB_PID (0x4000 | (1 << 4)) /* UAC2 audio device */

tusb_desc_device_t const desc_bridge_device = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,

    /* IAD-based audio function */
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,

    .idVendor           = 0xCafe,
    .idProduct          = USB_PID,
    .bcdDevice          = 0x0100,

    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,

    .bNumConfigurations = 0x01,
};

char const *desc_bridge_strings[] = {
    [0] = "\x04\x09", /* LANGID 0x0409: served verbatim for GET_STRING(0) */
    [1] = CONFIG_USB_AUDIO_BRIDGE_MANUFACTURER,
    [2] = CONFIG_USB_AUDIO_BRIDGE_PRODUCT,
    [3] = CONFIG_USB_AUDIO_BRIDGE_SERIAL,
    [4] = CONFIG_USB_AUDIO_BRIDGE_PRODUCT, /* audio function string */
};

//--------------------------------------------------------------------+
// Configuration Descriptor (shared layout, speed-specific EP sizes)
//--------------------------------------------------------------------+

/* Interface numbering lives in usb_audio_internal.h */

/* Endpoint numbering (dwc2 supports the same number in both directions) */
#define EPNUM_AUDIO_OUT 0x01
#define EPNUM_AUDIO_IN  0x81
#define EPNUM_AUDIO_FB  0x82

/* Entity IDs */
#define UAC2_ENTITY_CLOCK        0x04
#define UAC2_ENTITY_SPK_STREAM   0x01 /* Input Terminal: USB streaming in   */
#define UAC2_ENTITY_SPK_FEATURE  0x02 /* Feature Unit: playback volume/mute */
#define UAC2_ENTITY_SPK_TERM     0x03 /* Output Terminal: desktop speaker   */
#define UAC2_ENTITY_MIC_TERM     0x11 /* Input Terminal: generic microphone */
#define UAC2_ENTITY_MIC_STREAM   0x13 /* Output Terminal: USB streaming out */

#define AC_ENTITY_DESC_LEN (TUD_AUDIO20_DESC_CLK_SRC_LEN + \
    TUD_AUDIO20_DESC_INPUT_TERM_LEN + TUD_AUDIO20_DESC_FEATURE_UNIT_LEN(2) + \
    TUD_AUDIO20_DESC_OUTPUT_TERM_LEN + TUD_AUDIO20_DESC_INPUT_TERM_LEN + \
    TUD_AUDIO20_DESC_OUTPUT_TERM_LEN)

#define AS_OUT_DESC_LEN (TUD_AUDIO20_DESC_STD_AS_LEN + TUD_AUDIO20_DESC_STD_AS_LEN + \
    TUD_AUDIO20_DESC_CS_AS_INT_LEN + TUD_AUDIO20_DESC_TYPE_I_FORMAT_LEN + \
    TUD_AUDIO20_DESC_STD_AS_ISO_EP_LEN + TUD_AUDIO20_DESC_CS_AS_ISO_EP_LEN + \
    TUD_AUDIO20_DESC_STD_AS_ISO_FB_EP_LEN)

#define AS_IN_DESC_LEN (TUD_AUDIO20_DESC_STD_AS_LEN + TUD_AUDIO20_DESC_STD_AS_LEN + \
    TUD_AUDIO20_DESC_CS_AS_INT_LEN + TUD_AUDIO20_DESC_TYPE_I_FORMAT_LEN + \
    TUD_AUDIO20_DESC_STD_AS_ISO_EP_LEN + TUD_AUDIO20_DESC_CS_AS_ISO_EP_LEN)

#define CONFIG_BRIDGE_DESC_LEN (TUD_CONFIG_DESC_LEN + TUD_AUDIO20_DESC_IAD_LEN + \
    TUD_AUDIO20_DESC_STD_AC_LEN + TUD_AUDIO20_DESC_CS_AC_LEN + AC_ENTITY_DESC_LEN + \
    AS_OUT_DESC_LEN + AS_IN_DESC_LEN)

/* Feature unit: mute + volume on master and both channels (accepted, not
 * applied to the network-bound audio). */
#define FEATURE_UNIT_STEREO \
    TUD_AUDIO20_DESC_FEATURE_UNIT(UAC2_ENTITY_SPK_FEATURE, UAC2_ENTITY_SPK_STREAM, 0x00, \
        AUDIO_CTRL_RW << AUDIO_FEATURE_UNIT_CTRL_MUTE_POS | AUDIO_CTRL_RW << AUDIO_FEATURE_UNIT_CTRL_VOLUME_POS, \
        AUDIO_CTRL_RW << AUDIO_FEATURE_UNIT_CTRL_MUTE_POS | AUDIO_CTRL_RW << AUDIO_FEATURE_UNIT_CTRL_VOLUME_POS, \
        AUDIO_CTRL_RW << AUDIO_FEATURE_UNIT_CTRL_MUTE_POS | AUDIO_CTRL_RW << AUDIO_FEATURE_UNIT_CTRL_VOLUME_POS)

/* Body of the audio function descriptor; _epsz is TUD_AUDIO_EP_SIZE for the
 * link speed the descriptor targets. */
#define BRIDGE_AUDIO_FUNCTION(_epsz) \
    /* Standard Interface Association Descriptor (IAD) */ \
    TUD_AUDIO20_DESC_IAD(ITF_NUM_AUDIO_CONTROL, 0x03, 0x04), \
    /* Standard AC Interface Descriptor */ \
    TUD_AUDIO20_DESC_STD_AC(ITF_NUM_AUDIO_CONTROL, 0x00, 0x04), \
    /* Class-Specific AC Interface Header Descriptor */ \
    TUD_AUDIO20_DESC_CS_AC(0x0200, AUDIO_FUNC_HEADSET, \
        AC_ENTITY_DESC_LEN, AUDIO_CS_AS_INTERFACE_CTRL_LATENCY_POS), \
    /* Clock Source Descriptor: internal fixed clock, async sample-rate
     * conversion is done by the feedback PI loop. */ \
    TUD_AUDIO20_DESC_CLK_SRC(UAC2_ENTITY_CLOCK, AUDIO_CLOCK_SOURCE_ATT_INT_FIX_CLK, \
        AUDIO_CTRL_R << AUDIO20_CLOCK_SOURCE_CTRL_CLK_FRQ_POS, 0x00, 0x00), \
    /* Input Terminal: USB streaming (playback direction) */ \
    TUD_AUDIO20_DESC_INPUT_TERM(UAC2_ENTITY_SPK_STREAM, AUDIO_TERM_TYPE_USB_STREAMING, \
        0x00, UAC2_ENTITY_CLOCK, 0x02, AUDIO_CHANNEL_CONFIG_NON_PREDEFINED, 0x00, \
        AUDIO_CTRL_NONE << AUDIO_IN_TERM_CTRL_CONNECTOR_POS, 0x00), \
    /* Feature Unit: master + L + R mute/volume */ \
    FEATURE_UNIT_STEREO, \
    /* Output Terminal: desktop speaker */ \
    TUD_AUDIO20_DESC_OUTPUT_TERM(UAC2_ENTITY_SPK_TERM, AUDIO_TERM_TYPE_OUT_DESKTOP_SPEAKER, \
        UAC2_ENTITY_SPK_STREAM, UAC2_ENTITY_SPK_FEATURE, UAC2_ENTITY_CLOCK, 0x0000, 0x00), \
    /* Input Terminal: generic microphone */ \
    TUD_AUDIO20_DESC_INPUT_TERM(UAC2_ENTITY_MIC_TERM, AUDIO_TERM_TYPE_IN_GENERIC_MIC, \
        0x00, UAC2_ENTITY_CLOCK, 0x02, AUDIO_CHANNEL_CONFIG_NON_PREDEFINED, 0x00, \
        AUDIO_CTRL_NONE << AUDIO_IN_TERM_CTRL_CONNECTOR_POS, 0x00), \
    /* Output Terminal: USB streaming (capture direction) */ \
    TUD_AUDIO20_DESC_OUTPUT_TERM(UAC2_ENTITY_MIC_STREAM, AUDIO_TERM_TYPE_USB_STREAMING, \
        UAC2_ENTITY_MIC_TERM, UAC2_ENTITY_MIC_TERM, UAC2_ENTITY_CLOCK, 0x0000, 0x00), \
    /* Streaming interface OUT (speaker): alternate 0 = zero bandwidth */ \
    TUD_AUDIO20_DESC_STD_AS_INT(ITF_NUM_AUDIO_STREAMING, 0x00, 0x00, 0x00), \
    /* Alternate 1: ISO OUT data EP + ISO IN feedback EP */ \
    TUD_AUDIO20_DESC_STD_AS_INT(ITF_NUM_AUDIO_STREAMING, 0x01, 0x02, 0x00), \
    TUD_AUDIO20_DESC_CS_AS_INT(UAC2_ENTITY_SPK_STREAM, AUDIO_CTRL_NONE, \
        AUDIO_FORMAT_TYPE_I, AUDIO_DATA_FORMAT_TYPE_I_PCM, 0x02, \
        AUDIO_CHANNEL_CONFIG_NON_PREDEFINED, 0x00), \
    TUD_AUDIO20_DESC_TYPE_I_FORMAT(3, 24), \
    TUD_AUDIO20_DESC_STD_AS_ISO_EP(EPNUM_AUDIO_OUT, \
        TUSB_XFER_ISOCHRONOUS | TUSB_ISO_EP_ATT_ASYNCHRONOUS | TUSB_ISO_EP_ATT_DATA, \
        _epsz, 0x01), \
    TUD_AUDIO20_DESC_CS_AS_ISO_EP(AUDIO_CS_AS_ISO_DATA_EP_ATT_NON_MAX_PACKETS_OK, \
        AUDIO_CTRL_NONE, AUDIO_CS_AS_ISO_DATA_EP_LOCK_DELAY_UNIT_UNDEFINED, 0x0000), \
    TUD_AUDIO20_DESC_STD_AS_ISO_FB_EP(EPNUM_AUDIO_FB, 4, 0x04), \
    /* Streaming interface IN (microphone): alternate 0 = zero bandwidth */ \
    TUD_AUDIO20_DESC_STD_AS_INT(ITF_NUM_AUDIO_STREAMING_IN, 0x00, 0x00, 0x00), \
    /* Alternate 1: ISO IN data EP */ \
    TUD_AUDIO20_DESC_STD_AS_INT(ITF_NUM_AUDIO_STREAMING_IN, 0x01, 0x01, 0x00), \
    TUD_AUDIO20_DESC_CS_AS_INT(UAC2_ENTITY_MIC_STREAM, AUDIO_CTRL_NONE, \
        AUDIO_FORMAT_TYPE_I, AUDIO_DATA_FORMAT_TYPE_I_PCM, 0x02, \
        AUDIO_CHANNEL_CONFIG_NON_PREDEFINED, 0x00), \
    TUD_AUDIO20_DESC_TYPE_I_FORMAT(3, 24), \
    TUD_AUDIO20_DESC_STD_AS_ISO_EP(EPNUM_AUDIO_IN, \
        TUSB_XFER_ISOCHRONOUS | TUSB_ISO_EP_ATT_ASYNCHRONOUS | TUSB_ISO_EP_ATT_DATA, \
        _epsz, 0x01), \
    TUD_AUDIO20_DESC_CS_AS_ISO_EP(AUDIO_CS_AS_ISO_DATA_EP_ATT_NON_MAX_PACKETS_OK, \
        AUDIO_CTRL_NONE, AUDIO_CS_AS_ISO_DATA_EP_LOCK_DELAY_UNIT_UNDEFINED, 0x0000)

uint8_t const desc_bridge_hs_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_BRIDGE_DESC_LEN, 0x00, 100),
    BRIDGE_AUDIO_FUNCTION(TUD_AUDIO_EP_SIZE(true, 48000, 3, 2)),
};

uint8_t const desc_bridge_fs_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_BRIDGE_DESC_LEN, 0x00, 100),
    BRIDGE_AUDIO_FUNCTION(TUD_AUDIO_EP_SIZE(false, 48000, 3, 2)),
};

TU_VERIFY_STATIC(sizeof(desc_bridge_hs_configuration) == CONFIG_BRIDGE_DESC_LEN, "HS configuration descriptor size mismatch");
TU_VERIFY_STATIC(sizeof(desc_bridge_fs_configuration) == CONFIG_BRIDGE_DESC_LEN, "FS configuration descriptor size mismatch");
