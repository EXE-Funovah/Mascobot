# Mascobot Eye Camera Test Firmware

Purpose: bring up the ESP32-S3-EYE onboard camera and basic face tracking in isolation without touching the active audio firmware.

This test firmware:
- initializes the ESP32-S3-EYE camera
- captures frames continuously
- runs basic local face detection / tracking
- prints face box, normalized face center, and approximate FPS to serial
- lets you confirm the sensor, pin map, PSRAM, and basic tracking pipeline are healthy

## Commands

From the `Mascobot` repo root:

```powershell
pio run -d firmware/eye-camera-test
pio run -d firmware/eye-camera-test -t upload
pio device monitor -d firmware/eye-camera-test
```

## Expected serial behavior

A healthy run should show:
- PSRAM detected
- camera sensor PID
- camera init success
- repeated tracking logs with face box / normalized center / fps

If camera init fails, serial should print an `esp_err_t` code.

## Notes

- This is a standalone local vision test only. It does not do Wi-Fi or backend uplink yet.
- If your image later looks upside down in a visual test, that is a sensor setting issue, not a pin-map failure.
