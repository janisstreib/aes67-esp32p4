set(srcs "src/usb_audio_format.c"
         "src/usb_audio_fb.c"
         "src/usb_audio_bridge.c")
set(reqs aes67)
set(priv_reqs driver esp_timer)

if(CONFIG_USB_AUDIO_BRIDGE)
    list(APPEND srcs "src/uac_descriptors.c" "src/uac_callbacks.c")
    list(APPEND reqs esp_tinyusb)

    # The UAC2 class driver in esp_tinyusb is always compiled, but its public
    # tusb_config.h does not enable audio. Supply the audio configuration as
    # global compile definitions so esp_tinyusb's own objects (audio_device.c,
    # usbd.c) and this component all see the same values.
    set(usb_audio_defs
        "-DCFG_TUD_AUDIO=1"
        # ISO traffic + SOF fill the usbd event queue in bursts; the 16-event
        # default overflows (assert panic from the dwc2 ISR) under playback.
        "-DCFG_TUD_TASK_QUEUE_SZ=256"
        "-DCFG_TUD_AUDIO_ENABLE_EP_IN=1"
        "-DCFG_TUD_AUDIO_ENABLE_EP_OUT=1"
        "-DCFG_TUD_AUDIO_ENABLE_FEEDBACK_EP=1"
        "-DCFG_TUD_AUDIO_FUNC_1_N_FORMATS=1"
        "-DCFG_TUD_AUDIO_FUNC_1_MAX_SAMPLE_RATE=48000"
        "-DCFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX=2"
        "-DCFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX=2"
        "-DCFG_TUD_AUDIO_FUNC_1_FORMAT_1_N_BYTES_PER_SAMPLE_TX=3"
        "-DCFG_TUD_AUDIO_FUNC_1_FORMAT_1_RESOLUTION_TX=24"
        "-DCFG_TUD_AUDIO_FUNC_1_FORMAT_1_N_BYTES_PER_SAMPLE_RX=3"
        "-DCFG_TUD_AUDIO_FUNC_1_FORMAT_1_RESOLUTION_RX=24"
        "-DCFG_TUD_AUDIO20_FUNC_1_FORMAT_1_EP_SZ_IN=TUD_AUDIO_EP_SIZE(true,CFG_TUD_AUDIO_FUNC_1_MAX_SAMPLE_RATE,CFG_TUD_AUDIO_FUNC_1_FORMAT_1_N_BYTES_PER_SAMPLE_TX,CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX)"
        "-DCFG_TUD_AUDIO20_FUNC_1_FORMAT_1_EP_SZ_OUT=TUD_AUDIO_EP_SIZE(true,CFG_TUD_AUDIO_FUNC_1_MAX_SAMPLE_RATE,CFG_TUD_AUDIO_FUNC_1_FORMAT_1_N_BYTES_PER_SAMPLE_RX,CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX)"
        "-DCFG_TUD_AUDIO10_FUNC_1_FORMAT_1_EP_SZ_IN=TUD_AUDIO_EP_SIZE(false,CFG_TUD_AUDIO_FUNC_1_MAX_SAMPLE_RATE,CFG_TUD_AUDIO_FUNC_1_FORMAT_1_N_BYTES_PER_SAMPLE_TX,CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX)"
        "-DCFG_TUD_AUDIO10_FUNC_1_FORMAT_1_EP_SZ_OUT=TUD_AUDIO_EP_SIZE(false,CFG_TUD_AUDIO_FUNC_1_MAX_SAMPLE_RATE,CFG_TUD_AUDIO_FUNC_1_FORMAT_1_N_BYTES_PER_SAMPLE_RX,CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX)"
        "-DCFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX=CFG_TUD_AUDIO10_FUNC_1_FORMAT_1_EP_SZ_IN"
        "-DCFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX=CFG_TUD_AUDIO10_FUNC_1_FORMAT_1_EP_SZ_OUT"
        "-DCFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ=TU_MAX(4*CFG_TUD_AUDIO10_FUNC_1_FORMAT_1_EP_SZ_IN,32*CFG_TUD_AUDIO20_FUNC_1_FORMAT_1_EP_SZ_IN)"
        "-DCFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ=TU_MAX(4*CFG_TUD_AUDIO10_FUNC_1_FORMAT_1_EP_SZ_OUT,32*CFG_TUD_AUDIO20_FUNC_1_FORMAT_1_EP_SZ_OUT)")
    idf_build_set_property(COMPILE_DEFINITIONS "${usb_audio_defs}" APPEND)
endif()

idf_component_register(SRCS ${srcs}
                       INCLUDE_DIRS "include"
                       REQUIRES ${reqs}
                       PRIV_REQUIRES ${priv_reqs}
                       WHOLE_ARCHIVE)
# WHOLE_ARCHIVE is required: the UAC2 class-driver overrides in uac_callbacks.c
# (tud_audio_* strong symbols overriding TinyUSB weak defaults) would otherwise
# never be pulled from the static archive — the weak defaults already satisfy
# every reference, so the linker skips the object entirely.
