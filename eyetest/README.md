# ESP32-S3-EYE Mic Test for Mascobot

Purpose: record a short WAV from the ESP32-S3-EYE onboard mic and upload it to the Mascobot backend endpoint:

```txt
POST /api/v1/mascobot/eye/:deviceId/audio
```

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

Edit `src/main.cpp`:

```cpp
const char* WIFI_SSID = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* BACKEND_AUDIO_URL = "http://YOUR_BACKEND_LAN_IP:5001/api/v1/mascobot/eye/eye-01/audio";
```

Use your PC/server LAN IP, not `localhost`, because `localhost` on the ESP32 means the ESP32 itself.

## Commands

From this folder's parent `Mascobot`:

```powershell
pio run -d eyetest
pio run -d eyetest -t upload
pio device monitor -d eyetest
```

The firmware records/uploads once after Wi-Fi connects. You can type `r` in the serial monitor to record/upload again.

