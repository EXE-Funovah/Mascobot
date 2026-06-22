# Mascobot Main Face + Speaker Firmware

Purpose: run the active MK101 firmware used for Mascobot output.

This firmware currently handles:
- TFT face rendering
- robot state display (`idle`, `listening`, `thinking`, `speaking`)
- WebSocket audio receive from backend
- speaker playback through MAX98357A
- mouth animation from playback amplitude

## Wiring

### TFT display

```txt
TFT SCK / SCLK  -> GPIO13
TFT SDI / MOSI  -> GPIO12
TFT DC          -> GPIO11
TFT RESET / RST -> GPIO10
TFT CS          -> GPIO9
TFT VCC         -> 3V3
TFT GND         -> GND
TFT LED / BL    -> 3V3
```

### MAX98357A speaker amplifier

```txt
MAX98357A VIN  -> 5V / VBUS
MAX98357A GND  -> GND
MAX98357A DIN  -> GPIO5
MAX98357A BCLK -> GPIO6
MAX98357A LRC  -> GPIO7
```

## Configure before upload

Edit `src/main.cpp` and set:

```cpp
constexpr const char* WIFI_SSID = "YOUR_WIFI_SSID";
constexpr const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
constexpr const char* LIVE_WS_HOST = "YOUR_BACKEND_LAN_IP";
constexpr const char* LIVE_SESSION_ID = "live-test-01";
```

## Commands

From the `Mascobot` repo root:

```powershell
pio run -d firmware/main-face-speaker
pio run -d firmware/main-face-speaker -t upload
pio device monitor -d firmware/main-face-speaker
```
