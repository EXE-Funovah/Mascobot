# Mascobot Firmware Layout

This repository keeps all Mascobot firmware under `firmware/`.

- `firmware/eye-ai/`
  - Active ESP32-S3-EYE firmware.
  - Handles onboard microphone capture, local VAD, backend AI uplink, and future camera/face tracking work.

- `firmware/main-face-speaker/`
  - Active MK101 firmware.
  - Handles the robot face display, speaker playback, robot state rendering, and mouth animation.

- `firmware/legacy-root-bot/`
  - Older all-in-one Mascobot firmware kept for reference.
  - Preserved as legacy code and not the main active path for current robot bring-up.
