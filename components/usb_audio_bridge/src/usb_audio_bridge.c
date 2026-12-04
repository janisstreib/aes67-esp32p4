#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "usb_audio_bridge.h"
#include "usb_audio_descriptors.h"
#include "usb_audio_internal.h"

#if CONFIG_USB_AUDIO_BRIDGE
#include "tusb.h"
#include "tinyusb.h"
#include "class/audio/audio_device.h"

#include "aes67_audio.h"
#include "aes67_session.h"

#include "usb_audio_format.h"

static const char *TAG = "usb_audio_bridge";

static aes67_node_handle_t s_node;
static aes67_session_handle_t s_session;
static aes67_audio_handle_t s_audio;
static StreamBufferHandle_t s_playout; /* DAC monitor path */
static TaskHandle_t s_worker;
static volatile uint8_t s_src_id; /* AES67 source id; BRIDGE_SRC_NONE when idle */
static volatile bool s_mic_streaming; /* AS IN interface alt1 active */

static portMUX_TYPE s_status_mux = portMUX_INITIALIZER_UNLOCKED;
static usb_audio_bridge_status_t s_status;

/* Feedback PI state, written from the worker task (1 ms cadence). */
static portMUX_TYPE s_fb_mux = portMUX_INITIALIZER_UNLOCKED;
static usb_audio_fb_ctrl_t s_fb_ctrl;
static uint32_t s_capture_level_frames; /* capture buffer level, frames */
static int64_t s_last_fb_us;            /* last PI step, microseconds */
static int32_t s_rate_ema;              /* EMA of media-clock rate error, ppb */

#define BRIDGE_SRC_NONE   0xFF
#define FB_NOMINAL_16_16  (6UL << 16) /* 48000 samples / 8000 microframes per s */
#define RX_READ_BYTES     96u         /* multiple of 6: drains microframe bursts */

static void bridge_streaming_stop(void);
static void usb_event_cb(tinyusb_event_t *event, void *arg)
{
    (void)arg;
    switch (event->id) {
    case TINYUSB_EVENT_ATTACHED:
        portENTER_CRITICAL(&s_status_mux);
        s_status.enumerated = true;
        portEXIT_CRITICAL(&s_status_mux);
        ESP_LOGI(TAG, "USB host attached");
        break;
    case TINYUSB_EVENT_DETACHED:
        portENTER_CRITICAL(&s_status_mux);
        s_status.enumerated = false;
        s_status.streaming = false;
        portEXIT_CRITICAL(&s_status_mux);
        bridge_streaming_stop();
        ESP_LOGI(TAG, "USB host detached");
        break;
    default:
        break;
    }
}

/* Worker: drains the UAC2 ISO OUT FIFO into the capture stream buffer and
 * keeps the feedback nominal aligned with the PTP-steered media clock. */
static void bridge_worker(void *arg)
{
    (void)arg;
    StreamBufferHandle_t cap = aes67_audio_get_capture_buf(s_audio);
    uint8_t usb_buf[RX_READ_BYTES];
    int32_t pcm[RX_READ_BYTES / 6 * 2];

    for (;;) {
        /* Data packets wake us immediately; the 100 ms timeout drives the
         * media-rate scaling when the host is silent. */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        if (s_node == NULL) {
            break;
        }

        aes67_clock_status_t st;
        if (aes67_node_get_clock_status(s_node, &st) == ESP_OK) {
            /* EMA-smooth the clock's residual rate before feeding the PI:
             * the raw ppb estimate is noisy at ±1000s and would jitter the
             * host clock. shift 12 at up to 8 iterations/ms gives a ~0.5 s
             * time constant. */
            s_rate_ema = usb_audio_fb_ema_ppb(s_rate_ema, st.rate_error_ppb, 12);
            uint32_t nominal = usb_audio_fb_nominal_scaled(FB_NOMINAL_16_16,
                                                           s_rate_ema);
            portENTER_CRITICAL(&s_fb_mux);
            s_fb_ctrl.nominal_16_16 = nominal;
            portEXIT_CRITICAL(&s_fb_mux);
        }

        bool sent_any = false;
        for (;;) {
            if (tud_audio_available() < 6) {
                break;
            }
            uint16_t n = tud_audio_read(usb_buf, sizeof(usb_buf));
            if (n < 6) {
                break;
            }
            uint32_t frames = n / 6;
            usb_audio_unpack24_to_i32(usb_buf, frames, pcm);
            size_t want = frames * 2 * sizeof(int32_t);
            if (xStreamBufferSpacesAvailable(cap) < want) {
                /* Drop the whole chunk: a partial send would shift every
                 * later frame in the buffer (L/R swap) until the next
                 * alt-setting reset. */
                portENTER_CRITICAL(&s_status_mux);
                s_status.rx_drops += (uint32_t)want;
                portEXIT_CRITICAL(&s_status_mux);
                continue;
            }
            (void)xStreamBufferSend(cap, pcm, want, 0);
            sent_any = true;
        }

        if (sent_any) {
            uint32_t level = (uint32_t)xStreamBufferBytesAvailable(cap) / 8;
            portENTER_CRITICAL(&s_fb_mux);
            s_capture_level_frames = level;
            portEXIT_CRITICAL(&s_fb_mux);
            /* Hand the fresh data to the TIC frame task (APP capture has no
             * DMA ISR to wake it). */
            aes67_audio_capture_notify_from_app();
        }

        /* Explicit feedback: step the PI controller from task context at a
         * ~1 ms cadence. The driver's feedback endpoint is re-armed on
         * transfer completion and sends whatever value tud_audio_n_fb_set()
         * last stored, so no SOF events are needed -- queuing them at high
         * speed overflowed the usbd task queue. */
        int64_t now = esp_timer_get_time();
        portENTER_CRITICAL(&s_status_mux);
        bool streaming = s_status.streaming;
        portEXIT_CRITICAL(&s_status_mux);
        if (streaming && s_fb_ctrl.nominal_16_16 != 0 &&
            now - s_last_fb_us >= 1000) {
            portENTER_CRITICAL(&s_fb_mux);
            uint32_t fb = usb_audio_fb_pi_step(&s_fb_ctrl, (int32_t)s_capture_level_frames);
            portEXIT_CRITICAL(&s_fb_mux);
            if (tud_audio_n_fb_set(0, fb)) {
                portENTER_CRITICAL(&s_status_mux);
                s_status.feedback_16_16 = fb;
                portEXIT_CRITICAL(&s_status_mux);
            }
            s_last_fb_us = now;
        }
    }
    s_worker = NULL;
    vTaskDelete(NULL);
}

/* AES67_OUTPUT_CALLBACK handler, runs in the node's playback task: packs
 * network playback into 24-bit for the USB host (ISO IN) and fans it out to
 * the local DAC. In CALLBACK mode the RTP engine never writes the playout
 * buffer (it is wired only in I2S mode), so this send is the DAC's source. */
void bridge_audio_cb(const int32_t *samples, uint32_t frame_count, uint8_t channels,
                     uint8_t word_length, uint32_t sample_rate, void *user_data)
{
    (void)user_data;
    if (samples == NULL || frame_count == 0 || s_playout == NULL) {
        return;
    }

    /* Local DAC monitor, always (independent of USB host state). Send only
     * whole frames -- a partial send would shift the DMA frame alignment;
     * dropped frames surface as DMA underruns in the core stats. */
    size_t want = frame_count * 2 * sizeof(int32_t);
    if (xStreamBufferSpacesAvailable(s_playout) >= want) {
        (void)xStreamBufferSend(s_playout, samples, want, 0);
    }

    /* USB microphone path: only while the host runs the IN interface. */
    if (!s_mic_streaming || channels != 2 || word_length != 3 || sample_rate != 48000) {
        return;
    }
    uint8_t packed[frame_count * 6];
    usb_audio_pack_i32_to24(samples, frame_count, packed);
    uint16_t written = tud_audio_write(packed, (uint16_t)(frame_count * 6));
    if (written < frame_count * 6) {
        portENTER_CRITICAL(&s_status_mux);
        s_status.tx_underflows++;
        portEXIT_CRITICAL(&s_status_mux);
    }
}

bool bridge_rx_done_isr(uint16_t n_bytes_received)
{
    (void)n_bytes_received;
    if (s_worker == NULL) {
        return true;
    }
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_worker, &woken);
    portYIELD_FROM_ISR(woken);
    return true;
}

/* Alt-setting lifecycle: alt 1 starts streaming (source + PI reset), alt 0
 * stops it. Runs in the TinyUSB device task. */

/* Stop path shared by alt0 (explicit SET_INTERFACE) and host detach (cable
 * pull: no SET_INTERFACE fires, the driver just forgets its state). Without
 * the DETACHED cleanup the AES67 source stays announced and a re-plug would
 * create a second one. */
static void bridge_streaming_stop(void)
{
    if (s_session != NULL && s_src_id != BRIDGE_SRC_NONE) {
        aes67_session_remove_source(s_session, s_src_id);
        ESP_LOGI(TAG, "USB playback stopped: source removed");
    }
    s_src_id = BRIDGE_SRC_NONE;
    s_mic_streaming = false;
    portENTER_CRITICAL(&s_status_mux);
    s_status.streaming = false;
    s_status.feedback_16_16 = 0;
    portEXIT_CRITICAL(&s_status_mux);
}

bool bridge_set_itf_cb(uint8_t itf, uint8_t alt)
{
    if (itf == ITF_NUM_AUDIO_STREAMING_IN) {
        s_mic_streaming = (alt == 1);
        if (s_mic_streaming) {
            tud_audio_n_clear_ep_in_ff(0); /* stale data from before activation */
        }
        return true;
    }
    if (itf != ITF_NUM_AUDIO_STREAMING) {
        return true;
    }
    if (s_session == NULL) {
        return true;
    }

    if (alt == 1) {
        StreamBufferHandle_t cap = aes67_audio_get_capture_buf(s_audio);
        if (cap) {
            xStreamBufferReset(cap);
        }
        usb_audio_fb_ctrl_t ctrl;
        usb_audio_fb_ctrl_init(&ctrl);
        ctrl.target_frames = CONFIG_USB_AUDIO_BRIDGE_FB_TARGET_FRAMES;
        ctrl.range_ppm = CONFIG_USB_AUDIO_BRIDGE_FB_RANGE_PPM;
        ctrl.nominal_16_16 = FB_NOMINAL_16_16;
        portENTER_CRITICAL(&s_fb_mux);
        s_fb_ctrl = ctrl;
        s_capture_level_frames = 0;
        portEXIT_CRITICAL(&s_fb_mux);

        uint8_t id = BRIDGE_SRC_NONE;
        if (aes67_session_add_source(s_session, "ESP32-P4 USB", 2, AES67_CODEC_L24, 0, &id) == ESP_OK) {
            s_src_id = id;
            ESP_LOGI(TAG, "USB playback active: source #%u added", id);
        } else {
            ESP_LOGE(TAG, "aes67_session_add_source failed");
        }
        /* First feedback value before the PI loop ticks. */
        tud_audio_n_fb_set(0, FB_NOMINAL_16_16);
        portENTER_CRITICAL(&s_status_mux);
        s_status.streaming = true;
        portEXIT_CRITICAL(&s_status_mux);
    } else {
        bridge_streaming_stop();
    }
    return true;
}

esp_err_t usb_audio_bridge_configure(aes67_config_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    cfg->output_mode = AES67_OUTPUT_CALLBACK;
    cfg->audio_cb = bridge_audio_cb;
    cfg->audio_cb_user_data = NULL;
    cfg->audio.capture_source = AES67_CAPTURE_APP;
    ESP_LOGI(TAG, "bridge configured: CALLBACK output, APP capture source");
    return ESP_OK;
}

esp_err_t usb_audio_bridge_start(aes67_node_handle_t node)
{
    if (node == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    const tinyusb_config_t tusb_cfg = {
        .port = TINYUSB_PORT_HIGH_SPEED_0,
        .task = {
            .size = 8192,
            .priority = CONFIG_USB_AUDIO_BRIDGE_TASK_PRIO,
            .xCoreID = 1,
        },
        .descriptor = {
            .device = &desc_bridge_device,
            .string = desc_bridge_strings,
            .string_count = 5,
            .full_speed_config = desc_bridge_fs_configuration,
            .high_speed_config = desc_bridge_hs_configuration,
        },
        .event_cb = usb_event_cb,
    };

    esp_err_t err = tinyusb_driver_install(&tusb_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tinyusb_driver_install failed: %s", esp_err_to_name(err));
        return err;
    }

    if (aes67_node_get_session(node, &s_session) != ESP_OK ||
        aes67_node_get_audio(node, &s_audio) != ESP_OK) {
        s_session = NULL;
        s_audio = NULL;
        tinyusb_driver_uninstall();
        ESP_LOGE(TAG, "node missing session/audio handles");
        return ESP_ERR_INVALID_STATE;
    }
    s_playout = aes67_audio_get_playout_buf(s_audio);

    s_node = node;
    s_src_id = BRIDGE_SRC_NONE;
    if (xTaskCreatePinnedToCore(bridge_worker, "usb_bridge", 4096, NULL,
                                CONFIG_USB_AUDIO_BRIDGE_TASK_PRIO, &s_worker, 1) != pdPASS) {
        s_node = NULL;
        s_session = NULL;
        s_audio = NULL;
        tinyusb_driver_uninstall();
        ESP_LOGE(TAG, "worker task creation failed");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "USB audio bridge started");
    return ESP_OK;
}

esp_err_t usb_audio_bridge_stop(void)
{
    TaskHandle_t worker = s_worker;
    s_worker = NULL;
    s_node = NULL;

    if (worker) {
        vTaskDelete(worker);
        s_worker = NULL;
    }
    s_mic_streaming = false;
    if (s_session != NULL && s_src_id != BRIDGE_SRC_NONE) {
        aes67_session_remove_source(s_session, s_src_id);
        s_src_id = BRIDGE_SRC_NONE;
    }
    s_session = NULL;
    s_audio = NULL;
    s_playout = NULL;

    portENTER_CRITICAL(&s_status_mux);
    s_status = (usb_audio_bridge_status_t){0};
    portEXIT_CRITICAL(&s_status_mux);

    return tinyusb_driver_uninstall();
}

esp_err_t usb_audio_bridge_get_status(usb_audio_bridge_status_t *st)
{
    if (st == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    portENTER_CRITICAL(&s_status_mux);
    *st = s_status;
    portEXIT_CRITICAL(&s_status_mux);
    return ESP_OK;
}

#else /* !CONFIG_USB_AUDIO_BRIDGE */

esp_err_t usb_audio_bridge_configure(aes67_config_t *cfg)
{
    (void)cfg;
    return ESP_OK;
}

esp_err_t usb_audio_bridge_start(aes67_node_handle_t node)
{
    (void)node;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t usb_audio_bridge_stop(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t usb_audio_bridge_get_status(usb_audio_bridge_status_t *st)
{
    (void)st;
    return ESP_ERR_NOT_SUPPORTED;
}

#endif /* CONFIG_USB_AUDIO_BRIDGE */
