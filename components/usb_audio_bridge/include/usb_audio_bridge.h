#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#include "aes67.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Runtime status of the USB audio bridge.
 */
typedef struct {
    bool enumerated;         /*!< Host has set a non-zero configuration. */
    bool streaming;          /*!< Alt setting 1 active on a streaming interface. */
    uint32_t feedback_16_16; /*!< Last feedback value handed to the driver. */
    uint32_t rx_drops;       /*!< Bytes dropped: capture buffer full on USB OUT. */
    uint32_t tx_underflows;  /*!< ISO IN completions with a short write. */
} usb_audio_bridge_status_t;

/**
 * @brief Apply bridge settings to a node configuration.
 *
 * When CONFIG_USB_AUDIO_BRIDGE is enabled this sets output_mode to
 * AES67_OUTPUT_CALLBACK, installs the bridge audio callback, and switches the
 * audio capture source to AES67_CAPTURE_APP (I2S RX disabled). Call before
 * aes67_node_init(). When the bridge is disabled this is a no-op.
 */
esp_err_t usb_audio_bridge_configure(aes67_config_t *cfg);

/**
 * @brief Start the USB device and the bridge worker.
 *
 * Boots TinyUSB on the high-speed OTG port (device task pinned to core 1 at
 * CONFIG_USB_AUDIO_BRIDGE_TASK_PRIO) and starts the bridge worker. Requires a
 * started node (session and audio handles available).
 */
esp_err_t usb_audio_bridge_start(aes67_node_handle_t node);

/**
 * @brief Stop the bridge and tear down the USB device.
 */
esp_err_t usb_audio_bridge_stop(void);

/**
 * @brief Copy the current bridge status.
 */
esp_err_t usb_audio_bridge_get_status(usb_audio_bridge_status_t *st);

#ifdef __cplusplus
}
#endif
