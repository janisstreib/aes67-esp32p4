# USB Audio Bridge (UAC2 <-> AES67)

Turns the ESP32-P4 into a USB class-compliant sound card whose playback and
capture are bridged to the AES67 network: the host sees a plain 48 kHz /
24-bit stereo USB speaker + microphone, and the audio flows to and from AES67
streams instead of the local I2S codec.

- **Speaker path** (USB -> LAN): USB host plays audio; the bridge unpacks the
  24-bit packed samples into int32 and feeds the existing AES67 capture
  buffer, so the RTP engine treats the host like any other capture source.
  The AES67 session source ("ESP32-P4 USB") is created when the host selects
  alt setting 1 and removed when it goes back to 0.
- **Microphone path** (LAN -> USB): subscribed AES67 streams are delivered to
  the node's audio callback; the bridge packs them to 24-bit and writes them
  to the USB ISO IN endpoint. The same samples are fanned out to the local
  I2S playout buffer so the onboard DAC/amp keeps monitoring.
- **Clocking**: the node stays PTP-steered. The bridge reports explicit USB
  feedback values from a PI controller on the capture-buffer level, scaled by
  the media clock's residual rate error, so the host converges to the PTP
  grid rather than to a free-running crystal.

## Quick start

1. Enable the bridge and flash the node:

   ```
   idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.bridge" build flash monitor
   ```

   or turn on `USB_AUDIO_BRIDGE` in menuconfig. Wait for `node ready` and a
   PTP lock on the console.

2. Connect a USB cable from your computer to the board's **USB Type-A
   socket**. That socket is the board's USB OTG 2.0 HS port, where the
   bridge lives. The Type-C connector is only the serial console — it stays
   free for flashing and monitoring, and can stay plugged in the whole time.
   If the board is PoE-powered, nothing else is needed.
3. The computer enumerates a USB sound card: "ESP32-P4 AES67 Bridge",
   stereo in and out, 48 kHz / 24-bit. Select it as playback and/or capture
   device (on macOS: Audio MIDI Setup).
4. Play something to it: the bridge publishes an AES67 source named
   "ESP32-P4 USB" (48 kHz, L24, PTP-locked) on the network, announced via
   SAP. Any AES67 receiver can subscribe to it. Stopping the player removes
   the source again.
5. Play an AES67 stream *to* the node (48 kHz sources only): it appears at
   the computer's recording inputs, and the board's local DAC/amp plays it
   as a monitor at the same time.
6. Open the Web UI at `http://<board-ip>/` to watch it work:
   `usb.feedback_ppm` settles near 0 about a minute after the host starts
   streaming, `usb.rx_drops` and `usb.tx_underflows` stay 0 in steady state,
   and the clock's `dropouts` counter stays 0.
7. Unplugging and replugging the USB cable while streaming is safe: the
   device re-enumerates and the AES67 source is re-created.

The bridge replaces the onboard ES8311 microphone when enabled: I2S capture
is switched off and the example's boot mic source is not created. There is
no runtime I2S <-> USB fallback.

## Fixed format

Single alt setting per direction: 48 kHz, 24-bit packed (3 bytes per sample),
stereo. FS and HS both supported (HS gives 6 frames per microframe). No
resampling: remote AES67 sources are only subscribed at 48 kHz (the example's
SAP discovery filters on sample rate).

## Volume and mute

The UAC2 feature unit (mute + volume) accepts host requests but does not
apply them to the audio; the WebUI shows bridge status as read-only controls.

## Kconfig options (`Component config` -> `USB Audio Bridge`)

| Option | Default | Meaning |
|--------|---------|---------|
| `USB_AUDIO_BRIDGE` | n | Enable the bridge (needs a SoC with OTG, e.g. ESP32-P4). |
| `USB_AUDIO_BRIDGE_TASK_PRIO` | 20 (3..25) | Priority of the TinyUSB device task (core 1). Must stay at/above the AES67 audio task priority or ISO packets are silently lost. |
| `USB_AUDIO_BRIDGE_FB_TARGET_FRAMES` | 480 (8..2000) | Capture-buffer level the PI controller steers to (frames). 480 frames = ~10 ms of backlog: enough slack that a USB burst cannot dip below one packet. |
| `USB_AUDIO_BRIDGE_FB_RANGE_PPM` | 20000 (1000..50000) | Max feedback deviation from nominal in ppm. Sets how much of a buffer deficit the controller may recover per step; 20000 gives ~7 frames/ms recovery. |

## Configuration notes for the default image

`sdkconfig.bridge` collects the settings the default image was tuned with
(`idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.bridge" ...`):

- `CONFIG_USB_AUDIO_BRIDGE=y`, `USB_AUDIO_BRIDGE_TASK_PRIO=20`,
  `USB_AUDIO_BRIDGE_FB_TARGET_FRAMES=480`,
  `USB_AUDIO_BRIDGE_FB_RANGE_PPM=20000`.
- `CONFIG_AES67_RTP_MCAST_BASE="239.170.250.1"` — a private multicast range
  so the node's own sources do not collide with Dante traffic on the LAN.
- Core scheduling (required, not bridge-specific):
  `CONFIG_AES67_TASK_PRIORITY_AUDIO=24` must stay **above** the lwIP TCPIP
  task priority (`CONFIG_LWIP_TCPIP_TASK_PRIO`, default 23). TCP send bursts
  (WebUI, HTTP) preempting the audio task stall the RTP packet clock and are
  audible as periodic glitches on every stream. Management traffic is TCP
  anyway — keep it below audio.

## Latency

Board-side measured budget (1 ms packet time, 48 kHz):

- **Speaker path** (USB in -> network out): capture backlog as steered by the
  PI controller (~10 ms at the default target) + 1 ms packet time + ~1 ms USB
  microframe cadence ≈ **~12 ms** from host playback to the network.
  (Receivers add their own playout/jitter buffer; Dante/AES67 receivers
  typically 1-10 ms more.)
- **Microphone path** (network in -> USB out): RTP receive jitter buffer
  (~2 ms) + USB ISO IN FIFO (SW buffer sized at ~5 ms) ≈ **~7 ms** from the
  network to the host's recording input.
