# Tanuki Robot Build Context (2026-06-12)

## Current direction
- Voice + face + camera-tracking head-turning robot.
- Head-turning robot first, not wheeled drive.
- Camera tracks user.
- Screen shows robot eyes / face.
- Robot can listen through I2S microphone and respond through I2S amplifier/speaker.
- One servo turns the head left/right.

## Latest verified progress (2026-06-13)
- MKE-K01 ESP32-S3 is now the active bring-up board for the main output stack.
- 3.2" ILI9341 TFT works.
- MAX98357A I2S amplifier + speaker works.
- TFT face and speaker playback work together in `firmware/main-face-speaker`.
- Mascobot mouth has a speaking mode:
  - mouth opens while audio plays
  - mouth height follows WAV chunk loudness
  - mouth rendering is isolated to a small off-screen `GFXcanvas16` sprite to reduce flicker
  - eye blinking remains independent from audio playback
- WAV playback works from LittleFS:
  - file path in firmware: `/song.wav`
  - repo path: `firmware/main-face-speaker/data/song.wav`
  - current tested file: `yee-yee-ass-haircut-full.wav` copied as `song.wav`
  - current WAV header: mono, 16-bit PCM, 48000 Hz, about 14.1 sec, about 1.35 MB
- Previous tested WAV also worked:
  - mono, 16-bit PCM, 22050 Hz, about 12.57 sec, about 555 KB
- Raw `.pcm` playback was tested but glitched due to lack of header/format certainty. WAV is preferred for testing because the firmware can parse sample rate/channels/bit depth.

## Purchased components
- MKE-K01 ESP32-S3 Dev Kit N16R8 x1
- ESP32-S3-EYE V2.2 x1
- TFT 3.2" SPI ILI9341 screen x1
- MG90S metal gear servo x1
- DRV8833 motor driver x2
- VL53L0X ToF sensor x2
- 18650 battery x4
- 2-slot 18650 charger x1
- 2-cell 18650 battery holder x2
- LM2596 buck converter x2
- ON/OFF switch x1
- 470uF capacitor x2
- 100nF ceramic capacitor x5
- jumper wires
- red/black power wire
- soldering iron x1
- solder wire x1
- INMP441 I2S microphone x1
- MAX98357A I2S amplifier x1
- basic speaker x1

## Revised architecture using actual components

## ESP32 board comparison / current board roles
- MKE-K01 ESP32-S3 Dev Kit N16R8:
  - Currently wired successfully to the 3.2" ILI9341 TFT.
  - Easy to use because it exposes normal dev-board pins.
  - `N16R8` generally indicates the useful high-memory class: 16MB flash + 8MB PSRAM.
  - Good candidate for Main ESP32 if the pinout remains convenient.
- Original project ESP32-S3 / "DA06P":
  - Repo does not currently contain `DA06P` by name.
  - Root `platformio.ini` targets `4d_systems_esp32s3_gen4_r8n16`.
  - That target is also an ESP32-S3 R8/N16 class target, so compute capability should be broadly similar to MKE-K01 if the physical board really uses the same ESP32-S3 R8/N16 module class.
  - Main difference is likely board form factor, exposed pins, onboard display/peripherals, connector style, and power/interface layout rather than CPU speed.
- Practical conclusion:
  - If both are ESP32-S3 with 16MB flash + 8MB PSRAM, they are mostly the same "brain" class.
  - Use whichever board is easiest to wire reliably for TFT + speaker + servo.
  - Because MKE-K01 already drives the TFT successfully, it is currently the lower-risk Main ESP32 candidate.
  - Keep the original DA06P/4D target as fallback unless its pinout/display integration is better for the final enclosure.
- Need exact DA06P label/photo/schematic before claiming exact pin compatibility.

### Node Master: original project ESP32-S3
- Owns user-facing behavior:
  - Mascobot face on 3.2" SPI ILI9341 TFT.
  - Wi-Fi / cloud AI request path later.
  - I2S audio input/output for speaking and response.
  - High-level state machine: idle, listening, thinking, speaking, tracking.
- Components on this node:
  - TFT 3.2" SPI ILI9341 screen.
  - INMP441 I2S microphone.
  - MAX98357A I2S amplifier + speaker.
- Communicates with the vision/motion node over UART.
- Current original firmware target in legacy firmware `firmware/legacy-root-bot/platformio.ini`:
  - env: `4d_systems_esp32s3_gen4_r8n16`
  - board: `4d_systems_esp32s3_gen4_r8n16`
- The MKE-K01 ESP32-S3 was used as a practical TFT bring-up/dev kit in this thread. It should not be treated as replacing the original project ESP32-S3 unless explicitly decided later.

### Node Slave: ESP32-S3-EYE V2.2
- Owns camera/vision and physical motion:
  - Camera tracking / face tracking.
  - Head pan control with MG90S servo.
  - Optional VL53L0X distance sensing later.
- Sends simple tracking data to Master:
  - target visible / not visible
  - target x/y offset
  - distance if available
  - tracking confidence

## Backend audio / commercial architecture decision
- Chosen direction for voice response can be cloud/backend-centered.
- ESP32-S3-EYE can use its onboard microphone to capture speech and send audio to the AI backend.
- AI backend handles:
  - speech-to-text or direct audio input
  - Gemini/AI response logic
  - text-to-speech or audio response generation
  - response audio storage/streaming
- Main ESP32 handles:
  - big TFT face animation
  - MAX98357A speaker playback
  - servo/head movement
  - fetching/streaming backend response audio
- Recommended message flow:
  1. ESP32-S3-EYE records user speech.
  2. ESP32-S3-EYE uploads audio to backend.
  3. Backend generates response audio.
  4. Backend sends `face` / `state` / `audio_url` or streams audio to Main ESP32.
  5. Main ESP32 plays response through MAX98357A and animates face.
- This avoids raw audio streaming between ESP32 boards and avoids forcing the S3-EYE to drive the speaker.
- This approach is viable for a commercial product, similar to smart-speaker/AI-toy architecture, but production needs:
  - HTTPS/WSS instead of plain HTTP
  - device authentication
  - no hardcoded Wi-Fi/API secrets
  - privacy policy and user consent for audio
  - audio retention rules
  - OTA firmware updates
  - offline/fallback behavior when backend is down
  - rate limiting and AI cost controls
  - backend monitoring
  - safe battery/power design and enclosure/certification planning
- Prototype can stay local-backend-first; MVP can move to hosted backend later.

## Chosen implementation plan

### High-level split
- Use two ESP32-S3 boards for the prototype:
  - ESP32-S3-EYE = sensing / perception node.
  - Original project ESP32-S3 = output / interaction node.
- Do not force the ESP32-S3-EYE to drive the large TFT or speaker unless pin access becomes clean and reliable.
- Keep the MKE-K01 as a spare/dev board; it is not required for the final robot if the original project ESP32-S3 remains available.

### ESP32-S3-EYE responsibilities
- Use onboard camera for face/user tracking.
- Use onboard microphone for speech capture.
- Run lightweight local preprocessing only:
  - voice activity detection if practical
  - audio chunk capture
  - face target offset / confidence
- Send captured voice audio to AI backend.
- Send tracking state to backend and/or Main ESP32:
  - target visible
  - target x/y offset
  - confidence
  - optional distance later if VL53L0X is added
- Avoid speaker output on S3-EYE for now.
- Avoid large external TFT output on S3-EYE for now.

### Main/original ESP32-S3 responsibilities
- Drive the 3.2" ILI9341 Mascobot face screen.
- Drive MAX98357A speaker output.
- Drive MG90S head pan servo.
- Receive backend commands/state:
  - `idle`
  - `listening`
  - `thinking`
  - `speaking`
  - `tracking`
  - `audio_url` or audio stream metadata
  - target offset for servo movement
- Play response audio from backend through MAX98357A.
- Animate face according to robot state.
- Move servo smoothly based on tracking offset.

### Backend responsibilities
- Receive mic audio from ESP32-S3-EYE.
- Run speech-to-text or direct audio input path.
- Call Gemini / AI logic.
- Generate or receive response audio.
- Expose response audio to Main ESP32 as a URL or stream.
- Send state commands to Main ESP32:
  - face mode
  - speaking/listening state
  - audio playback URL/stream
  - optional servo/tracking hints

### Communication plan
- Prototype phase:
  - ESP32-S3-EYE -> Backend over Wi-Fi.
  - Main ESP32 -> Backend over Wi-Fi.
  - Backend coordinates both boards.
- Direct ESP-to-ESP UART is optional later, not required for first full prototype.
- Direct UART can still be useful for low-latency servo tracking if Wi-Fi/backend latency feels bad.
- Avoid raw audio streaming between ESP32 boards; keep audio routed through backend.

### Build milestones
1. Preserve current `firmware/main-face-speaker` Mascobot TFT face as display baseline.
2. Bring up ESP32-S3-EYE onboard mic capture using its actual onboard mic pins.
3. Send a short recorded utterance from S3-EYE to local backend.
4. Backend returns a test `audio_url` and state command.
5. Main ESP32 downloads/streams that audio and plays via MAX98357A.
6. Main ESP32 shows state face animations: idle/listening/thinking/speaking.
7. Bring up ESP32-S3-EYE camera tracking.
8. Send target offset to backend/Main ESP32.
9. Main ESP32 moves MG90S servo smoothly from target offset.
10. Integrate power system only after bench testing rails with multimeter.

### Current planned next motion feature
- Head pan servo remains owned by the main/screen ESP32-S3.
- Eye ESP continues sending normalized face-tracking UDP packets.
- Initial servo rollout uses horizontal `x` only.
- Packet loss or temporary face loss should hold the last head angle instead of snapping back to center.
- Detailed implementation plan: `D:\Study\SP26\EXE101\MVP\docs\superpowers\plans\2026-06-29-head-servo-tracking.md`

### ESP32-S3-EYE sizing decision
- ESP32-S3-EYE is overkill if used only as a microphone.
- ESP32-S3-EYE is appropriate / "just right" when used for:
  - onboard camera tracking
  - onboard microphone capture
  - light preprocessing
  - Wi-Fi upload to backend
- It should not be expected to also handle every output device in the first prototype because its convenient external GPIO access is limited and many pins are already assigned to onboard camera/LCD/mic/IMU/SD functions.
- Keeping S3-EYE as the perception node gives good use of its strengths without fighting its small connector/pin limitations.

### Communication between nodes
- Preferred for first full prototype: backend-mediated Wi-Fi state sync.
- UART remains optional for direct low-latency ESP-to-ESP tracking later.
- Message shape can stay simple text/JSON during bring-up.
- Example direction:
  - Slave -> Master: `{"target":true,"x":-0.22,"y":0.05,"distance_mm":650}`
  - Master -> Slave: `{"mode":"track","servo_center":90}`

## Display / face system
- Current screen is the 3.2" SPI ILI9341, not the older small OLED.
- Current master branch should keep the Mascobot bear face version.
- `firmware/main-face-speaker/` is the known-good PlatformIO bring-up project.
- Later improvement path:
  - Keep Adafruit_GFX for simple vector face while prototyping.
  - Consider TFT_eSPI sprites only if animation performance becomes limiting.
  - LVGL is not needed yet; it is too heavy for the current face-only UI.

### Current screen + speaker test project
- Project folder: `firmware/main-face-speaker/`
- Main files:
  - `firmware/main-face-speaker/platformio.ini`
  - `firmware/main-face-speaker/src/main.cpp`
  - `firmware/main-face-speaker/data/song.wav`
- Uses LittleFS:
  - `board_build.filesystem = littlefs`
- Firmware parses WAV headers and supports:
  - PCM format 1
  - 16-bit samples
  - mono
  - stereo downmix to mono if needed
  - sample rate read from WAV header and applied to I2S
- MAX98357A output is mono. True stereo would need two MAX98357A boards and two speakers.

### Known-good current TFT wiring on MKE-K01
- TFT SCK/SCLK -> ESP32 GPIO 13
- TFT SDI/MOSI -> ESP32 GPIO 12
- TFT DC -> ESP32 GPIO 11
- TFT RESET/RST -> ESP32 GPIO 10
- TFT CS -> ESP32 GPIO 9
- TFT VCC -> ESP32 3V3
- TFT GND -> ESP32 GND
- TFT LED/BL -> ESP32 3V3

### Known-good current MAX98357A wiring on MKE-K01
- MAX98357A VIN -> ESP32 5V/VBUS
- MAX98357A GND -> ESP32 GND
- MAX98357A DIN -> ESP32 GPIO 5
- MAX98357A BCLK -> ESP32 GPIO 6
- MAX98357A LRC -> ESP32 GPIO 7
- MAX98357A SD -> leave unconnected or connect to 3V3 if no sound
- MAX98357A GAIN -> leave unconnected first
- Speaker + -> MAX98357A speaker +
- Speaker - -> MAX98357A speaker -
- Speaker does not connect to GND.

### Current PlatformIO commands
- `pio` is not always in PATH on this machine. Use the full PlatformIO path:
  - `& "$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe" run -d firmware/main-face-speaker -t upload`
  - `& "$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe" run -d firmware/main-face-speaker -t uploadfs`
  - `& "$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe" device monitor -d firmware/main-face-speaker`
- Important:
  - upload firmware with `upload`
  - upload WAV/LittleFS data with `uploadfs`
  - close Serial Monitor before `uploadfs`, otherwise the COM port may be busy

## Audio system
- Actual microphone: INMP441 I2S mic.
- Actual amplifier: MAX98357A I2S amp.
- Planned basic wiring from current audio prototype:
  - INMP441 VDD -> 3.3V only
  - INMP441 GND -> GND
  - INMP441 L/R -> GND, left channel
  - INMP441 SD -> GPIO 14 / I2S_DIN
  - INMP441 WS -> GPIO 12 / I2S_WS
  - INMP441 SCK -> GPIO 13 / I2S_BCK
  - MAX98357A Vin -> 5V preferred, or 3.3V for quieter volume
  - MAX98357A GND -> GND
  - MAX98357A DIN -> GPIO 5 / I2S_DOUT
  - MAX98357A LRC -> GPIO 12 shared with mic WS
  - MAX98357A BCLK -> GPIO 13 shared with mic SCK

### Important pin conflict
- Current known-good TFT screen wiring already uses:
  - TFT SCK -> GPIO 13
  - TFT MOSI/SDI -> GPIO 12
- The audio plan also uses:
  - I2S_BCK -> GPIO 13
  - I2S_WS -> GPIO 12
- Do not run final TFT SPI and I2S audio on the same GPIO12/GPIO13 lines.
- Safe path:
  1. Keep current TFT wiring/code as screen-only baseline.
  2. Bring up audio separately on GPIO12/GPIO13/GPIO14/GPIO5 if needed.
  3. Before combining screen + audio, remap either the TFT SPI pins or the I2S pins to unused safe ESP32-S3 GPIOs.
  4. Verify the original Master ESP32-S3 pinout before choosing final remap pins.

### Updated audio direction after hardware tests
- For the MKE-K01 main/output board, MAX98357A now uses GPIO5/6/7 and does not conflict with TFT GPIO12/13.
- The INMP441 external mic is no longer required on the main/output board for the current plan.
- ESP32-S3-EYE onboard mic should be used for capture/perception instead.
- Backend should handle AI response audio and provide WAV/stream/audio URL to the main/output ESP32.

## Motion system
- Current physical motion target: one-axis head pan only.
- Actual actuator: MG90S metal gear servo.
- DRV8833 boards are available but not needed for head-pan-only design.
- DRV8833 boards become useful only if the design returns to wheels or adds DC motors.
- Old 4WD plan is deferred because current parts list does not include 4x N20 motors.

## Sensors
- VL53L0X ToF sensors are available.
- Use later for:
  - user/object distance
  - front proximity safety
  - simple interaction trigger
- Not needed for first speaking face + head tracking milestone.

## Power architecture
- Actual power parts:
  - 4x 18650 cells
  - 2x 2-cell holders
  - 2x LM2596 buck converters
  - ON/OFF switch
  - 470uF capacitors
  - 100nF ceramic capacitors
- Recommended rails:
  - Logic/UI/audio rail: 5V from LM2596 for ESP32 boards, screen module input if applicable, and MAX98357A Vin.
  - Servo rail: separate 5V-ish LM2596 for MG90S.
  - Common GND between all rails and boards.
- Do not connect buck converters to ESP32/screen/audio until LM2596 output has been checked with a multimeter.
- Use 470uF bulk capacitor near servo power.
- Use 100nF ceramic capacitors near noisy modules/power inputs where possible.

## Notes
- DRV8833 boards are already bought, but may be unused in the current head-turn-only design.
- Original wheeled robot plan was simplified into a head-turning design.
- User already has invoices for the Hshop purchases.
- Old plan mentioned SPH0645, 4x N20 motors, MicroSD voice storage, LiPo 2S, and 3.5"-4.0" display. Those are not the current in-hand baseline.
- Current baseline uses INMP441, MAX98357A, 3.2" ILI9341 TFT, MG90S, 18650 cells, and two ESP32-S3 boards.

## Verified progress
- TFT screen works with the MKE-K01 ESP32-S3 using PlatformIO as a bring-up/dev test.
- Original project firmware already targets another ESP32-S3 board via legacy firmware `firmware/legacy-root-bot/platformio.ini`.
- Known-good TFT wiring:
  - TFT SCK/SCLK -> ESP32 GPIO 13
  - TFT SDI/MOSI -> ESP32 GPIO 12
  - TFT DC -> ESP32 GPIO 11
  - TFT RESET/RST -> ESP32 GPIO 10
  - TFT CS -> ESP32 GPIO 9
  - TFT VCC -> ESP32 3V3
  - TFT GND -> ESP32 GND
  - TFT LED/BL -> ESP32 3V3
- Known-good PlatformIO test project:
  - `firmware/main-face-speaker/platformio.ini`
  - `firmware/main-face-speaker/src/main.cpp`
- Current master should keep the Mascobot bear face version.
- Fun/experimental portrait faces should stay on a separate branch, not overwrite the mascot face.
- Speaker output now also works on MKE-K01 using MAX98357A.
- `firmware/main-face-speaker` currently combines screen + speaker + WAV playback + speaking mouth animation.

## New components still needed / recommended

### Must-have before full robot assembly
- Digital multimeter.
  - Needed to set LM2596 output before connecting ESP32, screen, servo, or batteries.
- Heat-shrink tubing or proper electrical tape.
  - Needed to insulate soldered wire splits and battery/power joints.
- Small perfboard/protoboard or screw-terminal power distribution board.
  - Needed for clean 3V3/GND/5V/GND splitting without fragile twisted joints.
- JST/Dupont connector kit or screw terminals.
  - Needed so screen, servo, battery, and buck modules can be unplugged during debugging.
- M2/M2.5/M3 screws, nuts, spacers/standoffs.
  - Needed for mounting the screen, boards, and internal frame.
- Servo horn/screws/bracket or 3D-printed head-turn mount.
  - Needed to mechanically connect the MG90S to the rotating head.

### Strongly recommended for power safety
- 2S BMS/protection board for 18650 pack if using two cells in series.
  - The 2-slot charger charges cells individually; it is not the same as an installed robot battery protection board.
- Inline fuse or resettable polyfuse on battery positive.
  - Useful safety layer for shorts during robot assembly.
- Proper battery connector pair, e.g. XT30/JST-VH/terminal block rated for the current.
  - Avoid loose jumper wires on battery power.
- Extra bulk capacitor for servo rail, around 470uF to 1000uF, voltage rating above the rail voltage.
  - Helps reduce servo brownout/noise.

### Nice-to-have for sensors/camera wiring
- JST-SH/STEMMA-QT/Qwiic cables if the VL53L0X boards have matching connectors.
- Extra female-female and female-male Dupont wires.
- Cable ties or adhesive cable clips.
- Small on/off panel switch mount or power switch bracket.

### Mechanical build items
- Plastic/acrylic/3D-printed internal frame.
- Rotating neck bearing/turntable or low-friction pivot.
- Screen bezel/front face plate.
- Servo mounting plate.
- Rubber feet or foam tape for vibration/noise isolation.

## Next build order
1. Preserve current `firmware/main-face-speaker` as the known-good screen+speaker+speaking-mouth baseline.
2. Decide whether current MKE-K01 becomes the final Main/output ESP32.
3. Add MG90S servo test on a safe free GPIO, powered from separate 5V-ish rail with common GND.
4. Buy/prepare multimeter + insulation + connectors before battery work.
5. Bench-test LM2596 outputs with multimeter only; no ESP32 connected yet.
6. Add ESP32-S3-EYE onboard mic capture test.
7. Add ESP32-S3-EYE camera tracking.
8. Backend integration:
   - ESP32-S3-EYE uploads audio/tracking
   - backend provides response audio/state
   - Main ESP32 plays audio and animates face
9. Build head-turn mechanism and mount the screen.

