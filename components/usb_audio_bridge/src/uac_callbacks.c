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

/* Explicit feedback (Task 4): the driver asks for a fresh 16.16 value every
 * feedback interval (1 ms, FB EP bInterval 4 at HS); the bridge computes it
 * from the capture-buffer level. tud_audio_feedback_params_cb returns
 * DISABLED, so the value sent is exactly the one set here. */
void tud_audio_feedback_interval_isr(uint8_t func_id, uint32_t frame_number, uint8_t interval_shift)
{
    (void)frame_number;
    (void)interval_shift;
    bridge_feedback_interval_isr(func_id, interval_shift);
}
