/*
 * Overrides for the UAC2 class driver hooks this vendored TinyUSB provides.
 * The feedback EP is armed but the driver must not compute feedback itself:
 * the bridge writes explicit 16.16 values via tud_audio_n_fb_set() from the
 * capture-buffer PI loop (Task 4). Data-path hooks are filled in Tasks 4/5.
 */
#include "tusb.h"


#include "usb_audio_internal.h"


void tud_audio_feedback_params_cb(uint8_t func_id, uint8_t alt_itf,
                                  audio_feedback_params_t *feedback_param)
{
    (void)func_id;
    (void)alt_itf;
    feedback_param->method = AUDIO_FEEDBACK_METHOD_DISABLED;
}

/* Speaker data path (Task 4): USB host -> capture stream buffer. The
 * driver has already copied the packet into the endpoint FIFO; wake the
 * bridge worker, which drains it in task context. */
bool tud_audio_rx_done_isr(uint8_t rhport, uint16_t n_bytes_received, uint8_t func_id,
                           uint8_t ep_out, uint8_t cur_alt_setting)
{
    (void)func_id;
    (void)ep_out;
    (void)cur_alt_setting;
    return bridge_rx_done_isr(n_bytes_received);
}

/* Microphone data path (Task 5): network -> USB host. */
bool tud_audio_tx_done_isr(uint8_t rhport, uint16_t n_bytes_sent, uint8_t func_id,
                           uint8_t ep_in, uint8_t cur_alt_setting)
{
    (void)rhport;
    (void)n_bytes_sent;
    (void)func_id;
    (void)ep_in;
    (void)cur_alt_setting;
    return true;
}

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
    (void)rhport;
    return bridge_set_itf_cb(TU_U16_LOW(p_request->wIndex), TU_U16_LOW(p_request->wValue));
}

/*
 * UAC2 entity control requests. macOS (usbaudiod) aborts the whole audio
 * function when these stall: the clock source must answer sampling-frequency
 * GET CUR / GET RANGE, and the feature unit must answer mute/volume. All
 * controls are accepted but not applied (host owns volume/mute; the sample
 * rate is fixed by the descriptor).
 */
static uint8_t s_ctrl_buf[16];
static bool s_muted; /* host mute request, tracked but not applied */

static bool xfer_le32(uint8_t rhport, tusb_control_request_t const *p_request, uint32_t v)
{
    tu_unaligned_write32(s_ctrl_buf, v);
    return tud_control_xfer(rhport, p_request, s_ctrl_buf, 4);
}

/* UAC2 5.2.5.3 RANGE: wNumSubRanges (u16), then MIN/MAX/RES (u32) per range. */
static bool xfer_range1(uint8_t rhport, tusb_control_request_t const *p_request,
                        uint32_t min, uint32_t max, uint32_t res)
{
    tu_unaligned_write16(s_ctrl_buf, 1);
    tu_unaligned_write32(s_ctrl_buf + 2, min);
    tu_unaligned_write32(s_ctrl_buf + 6, max);
    tu_unaligned_write32(s_ctrl_buf + 10, res);
    return tud_control_xfer(rhport, p_request, s_ctrl_buf, 14);
}

bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
    uint8_t const entity = TU_U16_HIGH(p_request->wIndex);
    uint8_t const ctrl_sel = TU_U16_HIGH(p_request->wValue);
    uint8_t const req = p_request->bRequest;

    if (entity == UAC2_ENTITY_CLOCK) {
        if (ctrl_sel == AUDIO20_CS_CTRL_SAM_FREQ) {
            if (req == AUDIO20_CS_REQ_CUR) {
                return xfer_le32(rhport, p_request, 48000);
            }
            if (req == AUDIO20_CS_REQ_RANGE) {
                /* one subrange: fixed 48 kHz, resolution 0 */
                return xfer_range1(rhport, p_request, 48000, 48000, 0);
            }
        } else if (ctrl_sel == AUDIO20_CS_CTRL_CLK_VALID && req == AUDIO20_CS_REQ_CUR) {
            s_ctrl_buf[0] = 1; /* clock is always valid */
            return tud_control_xfer(rhport, p_request, s_ctrl_buf, 1);
        }
        return false;
    }

    if (entity == UAC2_ENTITY_SPK_FEATURE) {
        if (ctrl_sel == AUDIO20_FU_CTRL_MUTE && req == AUDIO20_CS_REQ_CUR) {
            s_ctrl_buf[0] = s_muted ? 1 : 0;
            return tud_control_xfer(rhport, p_request, s_ctrl_buf, 1);
        }
        if (ctrl_sel == AUDIO20_FU_CTRL_VOLUME) {
            if (req == AUDIO20_CS_REQ_CUR) {
                tu_unaligned_write16(s_ctrl_buf, 0x0000); /* 0 dB */
                return tud_control_xfer(rhport, p_request, s_ctrl_buf, 2);
            }
            if (req == AUDIO20_CS_REQ_RANGE) {
                /* 1 subrange: -128 dB .. 0 dB, 1 dB steps (1/256 dB units) */
                return xfer_range1(rhport, p_request, 0x8000, 0x0000, 0x0100);
            }
        }
        return false;
    }

    return false;
}

bool tud_audio_set_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request, uint8_t *buf)
{
    (void)rhport;
    uint8_t const entity = TU_U16_HIGH(p_request->wIndex);
    uint8_t const ctrl_sel = TU_U16_HIGH(p_request->wValue);


    /* Accepted, not applied: host-owned volume/mute, fixed sample rate. */
    if (entity == UAC2_ENTITY_SPK_FEATURE && ctrl_sel == AUDIO20_FU_CTRL_MUTE) {
        s_muted = buf[0] != 0;
    }
    return true;
}
