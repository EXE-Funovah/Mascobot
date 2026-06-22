# Mascobot Eye AI Firmware

Purpose: run the active ESP32-S3-EYE firmware used for Mascobot voice input.

This firmware currently handles:
- onboard microphone capture
- local VAD / speech windowing
- WebSocket connection to the Mascobot backend
- clean-mode input mute / unmute while the robot is speaking

## Mic wiring

No external mic wiring is needed. ESP32-S3-EYE V2.2 already has an onboard digital I2S MEMS microphone.

Firmware pin map:

```txt
DMIC_I2S_SCK -> GPIO41
DMIC_I2S_WS  -> GPIO42
DMIC_I2S_SDO -> GPIO2
```

If audio is always near-silent, change `EYE_MIC_CHANNEL_FORMAT` in `src/main.cpp` from:

```cpp
#define EYE_MIC_CHANNEL_FORMAT I2S_CHANNEL_FMT_ONLY_LEFT
```

to:

```cpp
#define EYE_MIC_CHANNEL_FORMAT I2S_CHANNEL_FMT_ONLY_RIGHT
```

## Configure before upload

Edit `src/main.cpp` and set:

```cpp
const char* WIFI_SSID = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* WS_HOST = "YOUR_BACKEND_LAN_IP";
constexpr uint16_t WS_PORT = 5001;
const char* SESSION_ID = "live-test-01";
const char* DEVICE_ID = "eye-01";
```

Use your PC/server LAN IP, not `localhost`, because `localhost` on the ESP32 means the ESP32 itself.

## Commands

From the `Mascobot` repo root:

```powershell
pio run -d firmware/eye-ai
pio run -d firmware/eye-ai -t upload
pio device monitor -d firmware/eye-ai
```

## Expected serial behavior

A healthy run should show:
- Wi-Fi connection
- WebSocket connection
- `listening` / `thinking` state messages from backend
- local VAD speech start / speech end logs
- `mute_input` and `unmute_input` around assistant playback
