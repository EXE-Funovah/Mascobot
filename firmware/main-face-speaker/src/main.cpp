#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <ArduinoJson.h>
#include <ESP32Servo.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WebSocketsClient.h>
#include <driver/i2s.h>
#include <freertos/semphr.h>
#include <FS.h>
#include <LittleFS.h>
#include <math.h>

/*
  Mascobot main face + speaker firmware

  Wiring:
  TFT SCK/SCLK  -> ESP32 GPIO 13
  TFT SDI/MOSI  -> ESP32 GPIO 12
  TFT DC        -> ESP32 GPIO 11
  TFT RESET/RST -> ESP32 GPIO 10
  TFT CS        -> ESP32 GPIO 9

  Power:
  TFT VCC       -> ESP32 3V3
  TFT GND       -> ESP32 GND
  TFT LED/BL    -> ESP32 3V3

  MAX98357A speaker amp:
  MAX98357A VIN  -> ESP32 5V/VBUS
  MAX98357A GND  -> ESP32 GND
  MAX98357A DIN  -> GPIO5
  MAX98357A BCLK -> GPIO6
  MAX98357A LRC  -> GPIO7
*/

// ============================================================
// Backend command mode.
// Use your PC LAN IP when testing locally, not localhost.
// Example:
//   MAIN_COMMAND_URL = "http://192.168.1.23:5001/api/v1/mascobot/main/main-01/command"
//   MAIN_ACK_BASE_URL = "http://192.168.1.23:5001/api/v1/mascobot/main/main-01/command"
// ACK URL becomes:
//   {MAIN_ACK_BASE_URL}/{commandId}/ack
// ============================================================
constexpr bool ENABLE_BACKEND_COMMANDS = false;
constexpr bool ENABLE_BACKEND_LIVE_STREAM = true;
constexpr const char* WIFI_SSID = "BiBo FPT";
constexpr const char* WIFI_PASSWORD = "huynhdankhuong1";
constexpr const char* MAIN_DEVICE_ID = "main-01";
constexpr const char* MAIN_COMMAND_URL = "http://192.168.1.48:5001/api/v1/mascobot/main/main-01/command";
constexpr const char* MAIN_ACK_BASE_URL = "http://192.168.1.48:5001/api/v1/mascobot/main/main-01/command";
constexpr uint32_t COMMAND_POLL_MS = 1000;
constexpr const char* LIVE_WS_HOST = "ai.mascoteach.com";
constexpr uint16_t LIVE_WS_PORT = 443;
constexpr const char* LIVE_SESSION_ID = "live-test-01";
constexpr uint32_t LIVE_STREAM_TIMEOUT_MS = 250;
constexpr uint32_t LIVE_SAMPLE_RATE = 24000;
constexpr size_t LIVE_AUDIO_QUEUE_CAPACITY = 64;
constexpr size_t LIVE_AUDIO_QUEUE_MAX_BYTES = 1536;
constexpr size_t LIVE_AUDIO_PREBUFFER_CHUNKS = 6;
constexpr uint8_t LIVE_AUDIO_MAGIC_0 = 0x4d; // M
constexpr uint8_t LIVE_AUDIO_MAGIC_1 = 0x41; // A
constexpr uint8_t LIVE_AUDIO_CODEC_PCM16 = 0;
constexpr uint8_t LIVE_AUDIO_CODEC_ULAW = 1;
constexpr size_t LIVE_AUDIO_QUEUE_HIGH_WATERMARK = 48;
constexpr uint32_t LIVE_NETWORK_BACKOFF_MS = 4;
constexpr uint32_t LIVE_QUEUE_DROP_LOG_INTERVAL_MS = 500;
constexpr uint32_t LIVE_WS_HEARTBEAT_INTERVAL_MS = 10000;
constexpr uint32_t LIVE_WS_HEARTBEAT_TIMEOUT_MS = 5000;
constexpr uint8_t LIVE_WS_HEARTBEAT_MISSES = 5;
constexpr uint32_t SPEAKER_TASK_IDLE_MS = 1;
constexpr uint32_t RGB_LED_OFF_REFRESH_MS = 1000;
constexpr uint8_t RGB_LED_CANDIDATE_PINS[] = {48, 47, 38};

#define TFT_CS    9
#define TFT_DC    11
#define TFT_RST   10
#define TFT_SCK   13
#define TFT_MOSI  12
#define TFT_MISO  -1

#define SPK_DOUT 5
#define SPK_BCLK 6
#define SPK_LRC  7

#define SERVO_PIN 17

SPIClass tftSPI(HSPI);
Adafruit_ILI9341 tft(&tftSPI, TFT_DC, TFT_CS, TFT_RST);

constexpr float FACE_SCALE = 1.45f;
constexpr int FACE_CENTER_X = 160;
constexpr int FACE_CENTER_Y = 120;
constexpr int MOUTH_X = 122;
constexpr int MOUTH_Y = 156;
constexpr int MOUTH_W = 76;
constexpr int MOUTH_H = 58;
GFXcanvas16 mouthCanvas(MOUTH_W, MOUTH_H);
constexpr int EYE_LAYER_X = 0;
constexpr int EYE_LAYER_Y = 24;
constexpr int EYE_LAYER_W = 320;
constexpr int EYE_LAYER_H = 166;
GFXcanvas16 eyeCanvas(EYE_LAYER_W, EYE_LAYER_H);

constexpr uint16_t BLACK = ILI9341_BLACK;
constexpr uint16_t PANEL = 0x64F2;
constexpr uint16_t GRID = 0x7D16;
constexpr uint16_t PATCH = 0x33AD;
constexpr uint16_t PATCH_DARK = 0x21C8;
constexpr uint16_t CREAM = 0xF77C;
constexpr uint16_t WHITE = ILI9341_WHITE;
constexpr uint16_t NOSE = ILI9341_BLACK;
constexpr uint16_t MOUTH = ILI9341_BLACK;
constexpr uint16_t TONGUE = 0xA24E;
constexpr int MOUTH_CLOSED_OUTLINE_THICKNESS = 5;
constexpr int MOUTH_OPEN_OUTLINE_THICKNESS = 7;

constexpr int EYE_OPEN_HEIGHT = 44;
constexpr int EYE_CLOSED_HEIGHT = 5;
constexpr int EYE_BASE_LEFT_OFFSET = 7;
constexpr int EYE_BASE_RIGHT_OFFSET = -7;
constexpr bool ENABLE_EYE_GLANCE_DEMO = true;
constexpr bool ENABLE_TRACKING_UDP = true;
constexpr bool ENABLE_MOUTH_TALK_DEMO = false;
constexpr bool ENABLE_HEARTBEAT_LOG = true;
constexpr bool ENABLE_SERVO_TEST = false;
constexpr bool ENABLE_SERVO_TRACKING = true;
constexpr uint16_t TRACKING_UDP_PORT = 4210;
constexpr uint32_t TRACKING_PACKET_STALE_MS = 250;
constexpr uint32_t TRACKING_HOLD_LAST_GAZE_MS = 500;
constexpr uint32_t TRACKING_AUTO_RESET_MS = 3000;
constexpr uint32_t TRACKING_GAZE_MOVE_MS = 140;
constexpr uint32_t TRACKING_LOG_INTERVAL_MS = 1000;
constexpr uint32_t HEARTBEAT_LOG_INTERVAL_MS = 2000;
constexpr int TRACKING_MAX_GAZE_OFFSET = 24;
constexpr int SERVO_CENTER_ANGLE = 90;
constexpr int SERVO_TRACKING_MIN_ANGLE = 25;
constexpr int SERVO_TRACKING_MAX_ANGLE = 155;
constexpr uint32_t SERVO_MOVE_INTERVAL_MS = 20;
constexpr int SERVO_STEP_DEGREES = 3;
constexpr float SERVO_TRACKING_ALPHA = 0.25f;
constexpr float SERVO_CENTER_DEADBAND_NORM = 0.08f;
constexpr float SERVO_TRACKING_CONFIDENCE_MIN = 0.35f;
constexpr int SERVO_TARGET_DEADBAND_DEGREES = 1;
// Follow the rendered eye position, amplified for a pronounced head turn.
constexpr float SERVO_EYE_TO_HEAD_GAIN = 3.00f;
constexpr bool SERVO_TRACKING_INVERT = false;
const IPAddress SCREEN_STATIC_IP(192, 168, 1, 50);
const IPAddress SCREEN_GATEWAY_IP(192, 168, 1, 1);
const IPAddress SCREEN_SUBNET_MASK(255, 255, 255, 0);
const IPAddress SCREEN_DNS1_IP(192, 168, 1, 1);
const IPAddress SCREEN_DNS2_IP(1, 1, 1, 1);

bool blinking = false;
uint32_t blinkStartMs = 0;
uint32_t nextBlinkMs = 0;
uint32_t lastFrameMs = 0;
int lastEyeHeight = -1;
int lastEyeGazeOffset = 999;
int currentGazeOffset = 0;
int gazeFromOffset = 0;
int gazeTargetOffset = 0;
uint32_t gazeMoveStartMs = 0;
uint32_t nextGazeStepMs = 0;
uint8_t gazeStepIndex = 0;
int demoMouthLevel = 0;
uint32_t nextMouthStepMs = 0;
uint8_t mouthStepIndex = 0;

constexpr int AUDIO_SAMPLE_RATE = 22050;
constexpr int16_t AUDIO_VOLUME = 5000;
bool speakerReady = false;
uint32_t nextBeepMs = 0;
constexpr bool ENABLE_CONTINUOUS_BEEP = false;
constexpr bool ENABLE_WAV_FILE_PLAYBACK = false;
constexpr const char* WAV_FILE_PATH = "/song.wav";
volatile int mouthLevel = 0; // 0 closed, 100 max open
int lastDrawnMouthLevel = -1;
volatile bool backendReady = false;
volatile bool backendSpeaking = false;
volatile uint32_t lastLiveChunkMs = 0;
WebSocketsClient liveSocket;
SemaphoreHandle_t liveSocketMutex = nullptr;
SemaphoreHandle_t liveAudioQueueMutex = nullptr;
bool liveSocketConnected = false;
bool wifiWasConnected = false;
wl_status_t lastWiFiStatus = WL_IDLE_STATUS;
uint32_t lastHeartbeatLogMs = 0;
uint32_t lastLiveEventMs = 0;
uint32_t liveConnectCount = 0;
uint32_t liveDisconnectCount = 0;
uint32_t liveErrorCount = 0;
uint32_t liveTextCount = 0;
uint32_t liveBinChunkCount = 0;
uint32_t livePingCount = 0;
uint32_t livePongCount = 0;
uint32_t liveQueueFullDropCount = 0;
uint32_t lastLiveQueueDropLogMs = 0;
char lastLiveDetail[96] = "boot";
WiFiUDP trackingUdp;
uint32_t nextServoStepMs = 0;
int servoTestAngle = SERVO_CENTER_ANGLE;
bool servoTestAtMin = false;
Servo testServo;
int servoCurrentAngle = SERVO_CENTER_ANGLE;
int servoTargetAngle = SERVO_CENTER_ANGLE;
float servoFilteredXNorm = 0.0f;
bool servoFilterPrimed = false;

struct LiveAudioChunk {
  size_t length = 0;
  uint8_t data[LIVE_AUDIO_QUEUE_MAX_BYTES];
};

LiveAudioChunk liveAudioQueue[LIVE_AUDIO_QUEUE_CAPACITY];
size_t liveAudioQueueHead = 0;
size_t liveAudioQueueTail = 0;
size_t liveAudioQueueCount = 0;
bool livePlaybackPrimed = false;

struct WavInfo {
  uint32_t sampleRate = 0;
  uint16_t channels = 0;
  uint16_t bitsPerSample = 0;
  uint32_t dataOffset = 0;
  uint32_t dataSize = 0;
};

struct BackendCommand {
  String commandId;
  String type;
  String state;
  String face;
  String audioUrl;
};

struct TrackingState {
  bool seenPacket = false;
  bool visible = false;
  float xNorm = 0.0f;
  float yNorm = 0.0f;
  float confidence = 0.0f;
  float sizeNorm = 0.0f;
  uint32_t lastPacketMs = 0;
  uint32_t lastVisibleMs = 0;
};

TrackingState g_tracking;
bool trackingAutoResetApplied = false;
void resetLiveAudioQueue();

bool tryLockLiveSocket(TickType_t timeoutTicks = pdMS_TO_TICKS(20)) {
  return !liveSocketMutex || xSemaphoreTake(liveSocketMutex, timeoutTicks) == pdTRUE;
}

void unlockLiveSocket() {
  if (liveSocketMutex) {
    xSemaphoreGive(liveSocketMutex);
  }
}

bool tryLockLiveAudioQueue(TickType_t timeoutTicks = pdMS_TO_TICKS(5)) {
  return !liveAudioQueueMutex || xSemaphoreTake(liveAudioQueueMutex, timeoutTicks) == pdTRUE;
}

void unlockLiveAudioQueue() {
  if (liveAudioQueueMutex) {
    xSemaphoreGive(liveAudioQueueMutex);
  }
}

size_t currentLiveAudioQueueCount() {
  if (!tryLockLiveAudioQueue()) {
    return liveAudioQueueCount;
  }

  const size_t count = liveAudioQueueCount;
  unlockLiveAudioQueue();
  return count;
}

void logLiveQueueDropSummary(size_t queueCount) {
  liveQueueFullDropCount++;
  const uint32_t now = millis();
  if (now - lastLiveQueueDropLogMs < LIVE_QUEUE_DROP_LOG_INTERVAL_MS) {
    return;
  }

  lastLiveQueueDropLogMs = now;
  Serial.printf("[LIVE] Drop chunk queue full count=%lu q=%u bin=%lu\n",
                static_cast<unsigned long>(liveQueueFullDropCount),
                static_cast<unsigned>(queueCount),
                static_cast<unsigned long>(liveBinChunkCount));
}

int16_t decodeMuLawSample(uint8_t value) {
  value = ~value;
  const int sign = value & 0x80;
  const int exponent = (value >> 4) & 0x07;
  const int mantissa = value & 0x0f;
  int sample = ((mantissa << 1) + 1) << (exponent + 2);
  sample -= 132;
  return static_cast<int16_t>(sign ? -sample : sample);
}

void forceBoardRgbLedOff() {
  for (uint8_t pin : RGB_LED_CANDIDATE_PINS) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
    neopixelWrite(pin, 0, 0, 0);
  }
}

uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

void writeServoAngle(int angle) {
  testServo.write(constrain(angle, 0, 180));
}

void setupServoControl() {
  if (!ENABLE_SERVO_TEST && !ENABLE_SERVO_TRACKING) {
    return;
  }

  testServo.setPeriodHertz(50);
  testServo.attach(SERVO_PIN, 500, 2400);
  servoTestAngle = SERVO_CENTER_ANGLE;
  servoCurrentAngle = SERVO_CENTER_ANGLE;
  servoTargetAngle = SERVO_CENTER_ANGLE;
  servoFilteredXNorm = 0.0f;
  servoFilterPrimed = false;
  servoTestAtMin = false;
  writeServoAngle(servoCurrentAngle);
  nextServoStepMs = millis() + 1000;
  Serial.printf("[SERVO] enabled pin=%d driver=ESP32Servo test=%d tracking=%d\n",
                SERVO_PIN,
                ENABLE_SERVO_TEST ? 1 : 0,
                ENABLE_SERVO_TRACKING ? 1 : 0);
}

void advanceServoTest(uint32_t now) {
  if (!ENABLE_SERVO_TEST || now < nextServoStepMs) {
    return;
  }

  nextServoStepMs = now + 1000;
  servoTestAtMin = !servoTestAtMin;
  servoTestAngle = servoTestAtMin ? 0 : 180;
  writeServoAngle(servoTestAngle);
  Serial.printf("[SERVO] angle=%d\n", servoTestAngle);
}

void retargetServoFromTracking(uint32_t now) {
  (void)now;
  if (!ENABLE_SERVO_TRACKING || !ENABLE_TRACKING_UDP) {
    return;
  }

  const bool packetFresh =
      g_tracking.seenPacket && (now - g_tracking.lastPacketMs <= TRACKING_PACKET_STALE_MS);
  const bool trackingVisible = packetFresh && g_tracking.visible;
  if (!trackingVisible) {
    return;
  }

  // Use the same smoothed gaze offset that is rendered into both eyes.
  // This keeps the servo synchronized with the visible face movement.
  float xNorm = static_cast<float>(currentGazeOffset) /
                static_cast<float>(max(1, TRACKING_MAX_GAZE_OFFSET));
  if (SERVO_TRACKING_INVERT) {
    xNorm = -xNorm;
  }

  if (fabsf(xNorm) <= SERVO_CENTER_DEADBAND_NORM) {
    xNorm = 0.0f;
  }

  xNorm = constrain(xNorm * SERVO_EYE_TO_HEAD_GAIN, -1.0f, 1.0f);

  if (!servoFilterPrimed) {
    servoFilteredXNorm = xNorm;
    servoFilterPrimed = true;
  } else {
    servoFilteredXNorm += (xNorm - servoFilteredXNorm) * SERVO_TRACKING_ALPHA;
  }

  const int minAngle = min(SERVO_TRACKING_MIN_ANGLE, SERVO_TRACKING_MAX_ANGLE);
  const int maxAngle = max(SERVO_TRACKING_MIN_ANGLE, SERVO_TRACKING_MAX_ANGLE);
  const int mappedAngle = map(static_cast<int>(roundf((servoFilteredXNorm + 1.0f) * 500.0f)), 0, 1000, minAngle, maxAngle);
  int filteredTargetAngle = constrain(mappedAngle, minAngle, maxAngle);
  if (abs(filteredTargetAngle - SERVO_CENTER_ANGLE) <= SERVO_TARGET_DEADBAND_DEGREES) {
    filteredTargetAngle = SERVO_CENTER_ANGLE;
  }

  if (abs(filteredTargetAngle - servoTargetAngle) < SERVO_TARGET_DEADBAND_DEGREES) {
    return;
  }

  servoTargetAngle = filteredTargetAngle;
}

void advanceServoTracking(uint32_t now) {
  if (!ENABLE_SERVO_TRACKING || ENABLE_SERVO_TEST || now < nextServoStepMs) {
    return;
  }

  nextServoStepMs = now + SERVO_MOVE_INTERVAL_MS;
  if (servoCurrentAngle == servoTargetAngle) {
    return;
  }

  if (servoCurrentAngle < servoTargetAngle) {
    servoCurrentAngle = min(servoCurrentAngle + SERVO_STEP_DEGREES, servoTargetAngle);
  } else {
    servoCurrentAngle = max(servoCurrentAngle - SERVO_STEP_DEGREES, servoTargetAngle);
  }

  writeServoAngle(servoCurrentAngle);
}

int smoothStepHeight(uint32_t elapsed, uint32_t duration, int from, int to) {
  if (elapsed >= duration) {
    return to;
  }

  const float x = (float)elapsed / (float)duration;
  const float eased = x * x * (3.0f - 2.0f * x);
  return from + (int)((to - from) * eased);
}

void retargetGaze(int targetOffset, uint32_t now) {
  const int constrained = constrain(targetOffset, -TRACKING_MAX_GAZE_OFFSET, TRACKING_MAX_GAZE_OFFSET);
  if (gazeTargetOffset == constrained) {
    return;
  }

  gazeFromOffset = currentGazeOffset;
  gazeTargetOffset = constrained;
  gazeMoveStartMs = now;
}

void resetTrackingPoseIfLost(uint32_t now) {
  const bool packetFresh =
      g_tracking.seenPacket && (now - g_tracking.lastPacketMs <= TRACKING_PACKET_STALE_MS);
  const bool trackingVisible = packetFresh && g_tracking.visible;

  if (trackingVisible) {
    trackingAutoResetApplied = false;
    return;
  }

  if (trackingAutoResetApplied || g_tracking.lastVisibleMs == 0 ||
      now - g_tracking.lastVisibleMs < TRACKING_AUTO_RESET_MS) {
    return;
  }

  trackingAutoResetApplied = true;

  // Smoothly return both actuators to neutral after a sustained tracking loss.
  retargetGaze(0, now);
  servoTargetAngle = SERVO_CENTER_ANGLE;
  servoFilteredXNorm = 0.0f;
  servoFilterPrimed = true;

  Serial.printf("[TRACK] auto-reset pose after %lu ms: eyes=0 servo=%d\n",
                static_cast<unsigned long>(now - g_tracking.lastVisibleMs),
                SERVO_CENTER_ANGLE);
}

void stepGazeMotion(uint32_t now, uint32_t moveMs) {
  if (currentGazeOffset == gazeTargetOffset) {
    return;
  }

  const uint32_t elapsed = now - gazeMoveStartMs;
  if (elapsed >= moveMs) {
    currentGazeOffset = gazeTargetOffset;
    return;
  }

  currentGazeOffset = smoothStepHeight(elapsed, moveMs, gazeFromOffset, gazeTargetOffset);
}

int faceX(int x) {
  return static_cast<int>(roundf(FACE_CENTER_X + ((x - FACE_CENTER_X) * FACE_SCALE)));
}

int faceY(int y) {
  return static_cast<int>(roundf(FACE_CENTER_Y + ((y - FACE_CENTER_Y) * FACE_SCALE)));
}

int faceLen(int value) {
  return max(1, static_cast<int>(roundf(value * FACE_SCALE)));
}

int faceDelta(int value) {
  return static_cast<int>(roundf(value * FACE_SCALE));
}

int mouthCanvasXFromGlobal(int x) {
  return faceX(x) - MOUTH_X;
}

int mouthCanvasYFromGlobal(int y) {
  return faceY(y) - MOUTH_Y;
}

bool muzzleSpanAtY(int y, int &skipX0, int &skipX1) {
  const int mx = faceX(160);
  const int my = faceY(155);
  const int rx = faceLen(46);
  const int ry = faceLen(38);

  const int dy = y - my;
  if (abs(dy) > ry) {
    return false;
  }

  const float ny = (float)dy / (float)ry;
  const int half = (int)(rx * sqrtf(1.0f - ny * ny));
  skipX0 = mx - half;
  skipX1 = mx + half;
  return true;
}

void drawHLineAvoidMuzzle(int x0, int x1, int y, uint16_t color) {
  if (x1 < x0) {
    return;
  }

  int skipX0;
  int skipX1;
  if (!muzzleSpanAtY(y, skipX0, skipX1) || x1 < skipX0 || x0 > skipX1) {
    tft.drawFastHLine(x0, y, x1 - x0 + 1, color);
    return;
  }

  if (x0 < skipX0) {
    tft.drawFastHLine(x0, y, skipX0 - x0, color);
  }
  if (x1 > skipX1) {
    tft.drawFastHLine(skipX1 + 1, y, x1 - skipX1, color);
  }
}

void fillEllipseAvoidMuzzle(int cx, int cy, int rx, int ry, uint16_t color) {
  for (int dy = -ry; dy <= ry; dy++) {
    const float ny = (float)dy / (float)ry;
    const int half = (int)(rx * sqrtf(1.0f - ny * ny));
    drawHLineAvoidMuzzle(cx - half, cx + half, cy + dy, color);
  }
}

void fillEllipseSolid(int cx, int cy, int rx, int ry, uint16_t color) {
  for (int dy = -ry; dy <= ry; dy++) {
    const float ny = (float)dy / (float)ry;
    const float inside = 1.0f - (ny * ny);
    const int half = (int)(rx * sqrtf(inside > 0.0f ? inside : 0.0f));
    tft.drawFastHLine(cx - half, cy + dy, half * 2 + 1, color);
  }
}

void eyeCanvasDrawFastHLineGlobal(int x0, int x1, int y, uint16_t color) {
  if (x1 < x0 || y < EYE_LAYER_Y || y >= (EYE_LAYER_Y + EYE_LAYER_H)) {
    return;
  }

  const int clippedX0 = max(x0, EYE_LAYER_X);
  const int clippedX1 = min(x1, EYE_LAYER_X + EYE_LAYER_W - 1);
  if (clippedX1 < clippedX0) {
    return;
  }

  eyeCanvas.drawFastHLine(clippedX0 - EYE_LAYER_X, y - EYE_LAYER_Y,
                          clippedX1 - clippedX0 + 1, color);
}

void fillEllipseSolidOnEyeCanvas(int cx, int cy, int rx, int ry,
                                 uint16_t color) {
  for (int dy = -ry; dy <= ry; dy++) {
    const float ny = (float)dy / (float)ry;
    const float inside = 1.0f - (ny * ny);
    const int half = (int)(rx * sqrtf(inside > 0.0f ? inside : 0.0f));
    eyeCanvasDrawFastHLineGlobal(cx - half, cx + half, cy + dy, color);
  }
}

void fillEllipseAvoidMuzzleOnEyeCanvas(int cx, int cy, int rx, int ry,
                                       uint16_t color) {
  for (int dy = -ry; dy <= ry; dy++) {
    const int y = cy + dy;
    const float ny = (float)dy / (float)ry;
    const int half = (int)(rx * sqrtf(1.0f - ny * ny));
    const int x0 = cx - half;
    const int x1 = cx + half;

    int skipX0;
    int skipX1;
    if (!muzzleSpanAtY(y, skipX0, skipX1) || x1 < skipX0 || x0 > skipX1) {
      eyeCanvasDrawFastHLineGlobal(x0, x1, y, color);
      continue;
    }

    if (x0 < skipX0) {
      eyeCanvasDrawFastHLineGlobal(x0, skipX0 - 1, y, color);
    }
    if (x1 > skipX1) {
      eyeCanvasDrawFastHLineGlobal(skipX1 + 1, x1, y, color);
    }
  }
}

void fillRotatedEllipseOnEyeCanvas(int cx, int cy, int rx, int ry,
                                   float angleDeg, uint16_t color) {
  const float angle = angleDeg * 0.01745329252f;
  const float ca = cosf(angle);
  const float sa = sinf(angle);

  for (int dy = -ry - 3; dy <= ry + 3; dy++) {
    for (int dx = -rx - 3; dx <= rx + 3; dx++) {
      const float xr = dx * ca + dy * sa;
      const float yr = -dx * sa + dy * ca;
      const float v = (xr * xr) / (float)(rx * rx) +
                      (yr * yr) / (float)(ry * ry);
      if (v <= 1.0f) {
        const int x = cx + dx;
        const int y = cy + dy;
        if (x >= EYE_LAYER_X && x < (EYE_LAYER_X + EYE_LAYER_W) &&
            y >= EYE_LAYER_Y && y < (EYE_LAYER_Y + EYE_LAYER_H)) {
          eyeCanvas.drawPixel(x - EYE_LAYER_X, y - EYE_LAYER_Y, color);
        }
      }
    }
  }
}

void fillRotatedEllipse(int cx, int cy, int rx, int ry, float angleDeg,
                        uint16_t color) {
  const float angle = angleDeg * 0.01745329252f;
  const float ca = cosf(angle);
  const float sa = sinf(angle);

  for (int dy = -ry - 3; dy <= ry + 3; dy++) {
    for (int dx = -rx - 3; dx <= rx + 3; dx++) {
      const float xr = dx * ca + dy * sa;
      const float yr = -dx * sa + dy * ca;
      const float v = (xr * xr) / (float)(rx * rx) + (yr * yr) / (float)(ry * ry);
      if (v <= 1.0f) {
        tft.drawPixel(cx + dx, cy + dy, color);
      }
    }
  }
}

void drawThickLine(int x0, int y0, int x1, int y1, uint16_t color, int thickness) {
  const int r = thickness / 2;
  tft.drawLine(x0, y0, x1, y1, color);
  tft.fillCircle(x0, y0, r, color);
  tft.fillCircle(x1, y1, r, color);

  for (int o = 1; o <= r; o++) {
    tft.drawLine(x0 - o, y0, x1 - o, y1, color);
    tft.drawLine(x0 + o, y0, x1 + o, y1, color);
    tft.drawLine(x0, y0 - o, x1, y1 - o, color);
    tft.drawLine(x0, y0 + o, x1, y1 + o, color);
  }
}

void drawThickLineOn(Adafruit_GFX& gfx, int x0, int y0, int x1, int y1,
                     uint16_t color, int thickness) {
  const int r = thickness / 2;
  gfx.drawLine(x0, y0, x1, y1, color);
  gfx.fillCircle(x0, y0, r, color);
  gfx.fillCircle(x1, y1, r, color);

  for (int o = 1; o <= r; o++) {
    gfx.drawLine(x0 - o, y0, x1 - o, y1, color);
    gfx.drawLine(x0 + o, y0, x1 + o, y1, color);
    gfx.drawLine(x0, y0 - o, x1, y1 - o, color);
    gfx.drawLine(x0, y0 + o, x1, y1 + o, color);
  }
}

void drawThickLineFlat(int x0, int y0, int x1, int y1, uint16_t color, int thickness) {
  const int r = thickness / 2;
  tft.drawLine(x0, y0, x1, y1, color);

  for (int o = 1; o <= r; o++) {
    tft.drawLine(x0 - o, y0, x1 - o, y1, color);
    tft.drawLine(x0 + o, y0, x1 + o, y1, color);
    tft.drawLine(x0, y0 - o, x1, y1 - o, color);
    tft.drawLine(x0, y0 + o, x1, y1 + o, color);
  }
}

void drawThickLineFlatOn(Adafruit_GFX& gfx, int x0, int y0, int x1, int y1,
                         uint16_t color, int thickness) {
  const int r = thickness / 2;
  gfx.drawLine(x0, y0, x1, y1, color);

  for (int o = 1; o <= r; o++) {
    gfx.drawLine(x0 - o, y0, x1 - o, y1, color);
    gfx.drawLine(x0 + o, y0, x1 + o, y1, color);
    gfx.drawLine(x0, y0 - o, x1, y1 - o, color);
    gfx.drawLine(x0, y0 + o, x1, y1 + o, color);
  }
}

void drawCubicCurve(int x0, int y0, int cx0, int cy0, int cx1, int cy1,
                    int x1, int y1, uint16_t color, int thickness) {
  int lastX = x0;
  int lastY = y0;

  for (int i = 1; i <= 24; i++) {
    const float t = i / 24.0f;
    const float inv = 1.0f - t;
    const int x = (int)(inv * inv * inv * x0 +
                        3.0f * inv * inv * t * cx0 +
                        3.0f * inv * t * t * cx1 +
                        t * t * t * x1);
    const int y = (int)(inv * inv * inv * y0 +
                        3.0f * inv * inv * t * cy0 +
                        3.0f * inv * t * t * cy1 +
                        t * t * t * y1);
    drawThickLine(lastX, lastY, x, y, color, thickness);
    lastX = x;
    lastY = y;
  }
}

void drawCubicCurveOn(Adafruit_GFX& gfx, int x0, int y0, int cx0, int cy0,
                      int cx1, int cy1, int x1, int y1,
                      uint16_t color, int thickness) {
  int lastX = x0;
  int lastY = y0;

  for (int i = 1; i <= 24; i++) {
    const float t = i / 24.0f;
    const float inv = 1.0f - t;
    const int x = (int)(inv * inv * inv * x0 +
                        3.0f * inv * inv * t * cx0 +
                        3.0f * inv * t * t * cx1 +
                        t * t * t * x1);
    const int y = (int)(inv * inv * inv * y0 +
                        3.0f * inv * inv * t * cy0 +
                        3.0f * inv * t * t * cy1 +
                        t * t * t * y1);
    drawThickLineOn(gfx, lastX, lastY, x, y, color, thickness);
    lastX = x;
    lastY = y;
  }
}

void drawCubicCurveFlat(int x0, int y0, int cx0, int cy0, int cx1, int cy1,
                        int x1, int y1, uint16_t color, int thickness) {
  int lastX = x0;
  int lastY = y0;

  for (int i = 1; i <= 24; i++) {
    const float t = i / 24.0f;
    const float inv = 1.0f - t;
    const int x = (int)(inv * inv * inv * x0 +
                        3.0f * inv * inv * t * cx0 +
                        3.0f * inv * t * t * cx1 +
                        t * t * t * x1);
    const int y = (int)(inv * inv * inv * y0 +
                        3.0f * inv * inv * t * cy0 +
                        3.0f * inv * t * t * cy1 +
                        t * t * t * y1);
    drawThickLineFlat(lastX, lastY, x, y, color, thickness);
    lastX = x;
    lastY = y;
  }
}

void drawCubicCurveFlatOn(Adafruit_GFX& gfx, int x0, int y0, int cx0, int cy0,
                          int cx1, int cy1, int x1, int y1,
                          uint16_t color, int thickness) {
  int lastX = x0;
  int lastY = y0;

  for (int i = 1; i <= 24; i++) {
    const float t = i / 24.0f;
    const float inv = 1.0f - t;
    const int x = (int)(inv * inv * inv * x0 +
                        3.0f * inv * inv * t * cx0 +
                        3.0f * inv * t * t * cx1 +
                        t * t * t * x1);
    const int y = (int)(inv * inv * inv * y0 +
                        3.0f * inv * inv * t * cy0 +
                        3.0f * inv * t * t * cy1 +
                        t * t * t * y1);
    drawThickLineFlatOn(gfx, lastX, lastY, x, y, color, thickness);
    lastX = x;
    lastY = y;
  }
}

void drawMouthCurve(int x0, int y0, int cx0, int cy0, int cx1, int cy1,
                    int x1, int y1, uint16_t color, int thickness) {
  int lastX = x0;
  int lastY = y0;
  const int r = max(1, thickness / 2 - 1);

  for (int i = 1; i <= 56; i++) {
    const float t = i / 56.0f;
    const float inv = 1.0f - t;
    const int x = (int)(inv * inv * inv * x0 +
                        3.0f * inv * inv * t * cx0 +
                        3.0f * inv * t * t * cx1 +
                        t * t * t * x1);
    const int y = (int)(inv * inv * inv * y0 +
                        3.0f * inv * inv * t * cy0 +
                        3.0f * inv * t * t * cy1 +
                        t * t * t * y1);
    drawThickLineFlat(lastX, lastY, x, y, color, thickness);
    if (i >= 4 && i <= 52) {
      tft.fillCircle(x, y, r, color);
    }
    lastX = x;
    lastY = y;
  }
}

void drawMouthCurveOn(Adafruit_GFX& gfx, int x0, int y0, int cx0, int cy0,
                      int cx1, int cy1, int x1, int y1,
                      uint16_t color, int thickness) {
  int lastX = x0;
  int lastY = y0;
  const int r = max(1, thickness / 2 - 1);

  for (int i = 1; i <= 56; i++) {
    const float t = i / 56.0f;
    const float inv = 1.0f - t;
    const int x = (int)(inv * inv * inv * x0 +
                        3.0f * inv * inv * t * cx0 +
                        3.0f * inv * t * t * cx1 +
                        t * t * t * x1);
    const int y = (int)(inv * inv * inv * y0 +
                        3.0f * inv * inv * t * cy0 +
                        3.0f * inv * t * t * cy1 +
                        t * t * t * y1);
    drawThickLineFlatOn(gfx, lastX, lastY, x, y, color, thickness);
    if (i >= 4 && i <= 52) {
      gfx.fillCircle(x, y, r, color);
    }
    lastX = x;
    lastY = y;
  }
}

void drawDecorDots() {
  for (int y = 0; y < 240; y += 6) {
    for (int x = 0; x < 320; x += 6) {
      if (((x + y) % 18) == 0) {
        tft.drawPixel(x, y, GRID);
      }
    }
  }

  tft.fillCircle(31, 30, 2, rgb565(150, 190, 220));
  tft.fillCircle(40, 24, 2, rgb565(150, 190, 220));
  tft.fillCircle(288, 30, 2, rgb565(150, 190, 220));
  tft.fillCircle(279, 24, 2, rgb565(150, 190, 220));
  tft.fillCircle(36, 199, 3, rgb565(105, 165, 205));
  tft.fillCircle(284, 199, 3, rgb565(105, 165, 205));
  tft.fillCircle(275, 36, 3, rgb565(170, 215, 235));
  tft.fillCircle(284, 36, 3, rgb565(170, 215, 235));
  tft.fillCircle(280, 28, 2, rgb565(170, 215, 235));
}

void drawScreenBackground() {
  tft.fillScreen(PANEL);
  drawDecorDots();
}

void drawMascotBrowMark(int cx, int cy, int dir) {
  const float angle = dir < 0 ? -24.0f : 24.0f;
  fillRotatedEllipse(faceX(cx), faceY(cy), faceLen(13), faceLen(6), angle, BLACK);
  fillRotatedEllipse(faceX(cx), faceY(cy), faceLen(8), faceLen(3), angle, PANEL);
}

void drawMascotBrowMarkOnEyeCanvas(int cx, int cy, int dir) {
  const float angle = dir < 0 ? -24.0f : 24.0f;
  fillRotatedEllipseOnEyeCanvas(faceX(cx), faceY(cy), faceLen(13), faceLen(6), angle, BLACK);
  fillRotatedEllipseOnEyeCanvas(faceX(cx), faceY(cy), faceLen(8), faceLen(3), angle, PANEL);
}

void drawBearPatches() {
  fillEllipseSolid(faceX(102), faceY(124), faceLen(52), faceLen(68), PATCH_DARK);
  fillEllipseSolid(faceX(122), faceY(118), faceLen(26), faceLen(46), PATCH_DARK);

  fillEllipseSolid(faceX(218), faceY(124), faceLen(52), faceLen(68), PATCH_DARK);
  fillEllipseSolid(faceX(198), faceY(118), faceLen(26), faceLen(46), PATCH_DARK);
}

void drawBearPatchesOnEyeCanvas() {
  fillEllipseSolidOnEyeCanvas(faceX(102), faceY(124), faceLen(52), faceLen(68), PATCH_DARK);
  fillEllipseSolidOnEyeCanvas(faceX(122), faceY(118), faceLen(26), faceLen(46), PATCH_DARK);

  fillEllipseSolidOnEyeCanvas(faceX(218), faceY(124), faceLen(52), faceLen(68), PATCH_DARK);
  fillEllipseSolidOnEyeCanvas(faceX(198), faceY(118), faceLen(26), faceLen(46), PATCH_DARK);
}

void drawEye(int ex, int ey, int pupilOffset, int openHeight) {
  const int sx = faceX(ex);
  const int sy = faceY(ey);
  const int scaledPupilOffset = faceDelta(pupilOffset);
  fillEllipseAvoidMuzzle(sx, sy, faceLen(31), faceLen(39), PATCH_DARK);

  if (openHeight <= EYE_CLOSED_HEIGHT + 1) {
    drawCubicCurve(faceX(ex - 25), faceY(ey + 2),
                   faceX(ex - 13), faceY(ey - 6),
                   faceX(ex + 13), faceY(ey - 6),
                   faceX(ex + 25), faceY(ey + 2), BLACK, faceLen(4));
    return;
  }

  const int h = constrain(openHeight, EYE_CLOSED_HEIGHT, EYE_OPEN_HEIGHT);
  fillEllipseAvoidMuzzle(sx, sy, faceLen(24), faceLen(max(6, h / 2 + 5)), WHITE);

  if (h > 24) {
    const int px = sx + scaledPupilOffset + (pupilOffset >= 0 ? faceLen(2) : -faceLen(2));
    const int py = faceY(ey + 4);

    fillEllipseAvoidMuzzle(px, py, faceLen(12), faceLen(24), BLACK);
    fillEllipseAvoidMuzzle(px - faceLen(7), py - faceLen(11), faceLen(3), faceLen(6), WHITE);
  }
}

void drawEyeOnEyeCanvas(int ex, int ey, int pupilOffset, int openHeight) {
  const int sx = faceX(ex);
  const int sy = faceY(ey);
  const int scaledPupilOffset = faceDelta(pupilOffset);
  fillEllipseAvoidMuzzleOnEyeCanvas(sx, sy, faceLen(31), faceLen(39), PATCH_DARK);

  if (openHeight <= EYE_CLOSED_HEIGHT + 1) {
    drawCubicCurveOn(eyeCanvas, faceX(ex - 25) - EYE_LAYER_X, faceY(ey + 2) - EYE_LAYER_Y,
                     faceX(ex - 13) - EYE_LAYER_X, faceY(ey - 6) - EYE_LAYER_Y,
                     faceX(ex + 13) - EYE_LAYER_X, faceY(ey - 6) - EYE_LAYER_Y,
                     faceX(ex + 25) - EYE_LAYER_X, faceY(ey + 2) - EYE_LAYER_Y, BLACK, faceLen(4));
    return;
  }

  const int h = constrain(openHeight, EYE_CLOSED_HEIGHT, EYE_OPEN_HEIGHT);
  fillEllipseAvoidMuzzleOnEyeCanvas(sx, sy, faceLen(24), faceLen(max(6, h / 2 + 5)), WHITE);

  if (h > 24) {
    const int px = sx + scaledPupilOffset + (pupilOffset >= 0 ? faceLen(2) : -faceLen(2));
    const int py = faceY(ey + 4);

    fillEllipseAvoidMuzzleOnEyeCanvas(px, py, faceLen(12), faceLen(24), BLACK);
    fillEllipseAvoidMuzzleOnEyeCanvas(px - faceLen(7), py - faceLen(11), faceLen(3), faceLen(6), WHITE);
  }
}

void drawNoseOverlay() {
  tft.fillRoundRect(faceX(148), faceY(136), faceLen(24), faceLen(14), faceLen(8), NOSE);
  tft.fillCircle(faceX(160), faceY(143), faceLen(9), NOSE);
}

void drawNoseOverlayOnEyeCanvas() {
  eyeCanvas.fillRoundRect(faceX(148) - EYE_LAYER_X, faceY(136) - EYE_LAYER_Y,
                          faceLen(24), faceLen(14), faceLen(8), NOSE);
  eyeCanvas.fillCircle(faceX(160) - EYE_LAYER_X, faceY(143) - EYE_LAYER_Y,
                       faceLen(9), NOSE);
}

void drawNoseOverlayOnMouthCanvas() {
  mouthCanvas.fillRoundRect(faceX(148) - MOUTH_X, faceY(136) - MOUTH_Y,
                            faceLen(24), faceLen(14), faceLen(8), NOSE);
  mouthCanvas.fillCircle(faceX(160) - MOUTH_X, faceY(143) - MOUTH_Y,
                         faceLen(9), NOSE);
}

void drawMuzzleAndMouth() {
  tft.fillRoundRect(faceX(115), faceY(118), faceLen(90), faceLen(74), faceLen(37), CREAM);
  tft.drawRoundRect(faceX(115), faceY(118), faceLen(90), faceLen(74), faceLen(37), rgb565(225, 210, 175));
  tft.fillRoundRect(faceX(145), faceY(134), faceLen(30), faceLen(18), faceLen(10), CREAM);
  drawNoseOverlay();
}

void drawMuzzleOnEyeCanvas() {
  eyeCanvas.fillRoundRect(faceX(115) - EYE_LAYER_X, faceY(118) - EYE_LAYER_Y,
                          faceLen(90), faceLen(74), faceLen(37), CREAM);
  eyeCanvas.drawRoundRect(faceX(115) - EYE_LAYER_X, faceY(118) - EYE_LAYER_Y,
                          faceLen(90), faceLen(74), faceLen(37),
                          rgb565(225, 210, 175));
}

void drawClosedMouth() {
  drawMouthCurve(faceX(160), faceY(150), faceX(154), faceY(160),
                 faceX(146), faceY(164), faceX(139), faceY(157), MOUTH,
                 faceLen(MOUTH_CLOSED_OUTLINE_THICKNESS));
  drawMouthCurve(faceX(160), faceY(150), faceX(166), faceY(160),
                 faceX(174), faceY(164), faceX(181), faceY(157), MOUTH,
                 faceLen(MOUTH_CLOSED_OUTLINE_THICKNESS));
}

void drawMouthOverflowMaskOn(Adafruit_GFX& gfx, int originX, int originY) {
  struct MaskSpan {
    int y;
    int x0;
    int x1;
  };

  static const MaskSpan kMaskSpans[] = {
      {9, 9, 13},
      {9, 36, 40},
      {8, 7, 15},
      {8, 34, 42},
      {7, 5, 17},
      {7, 32, 44},
      {6, 4, 18},
      {6, 31, 46},
      {5, 4, 19},
      {5, 30, 46},
      {4, 4, 20},
      {4, 29, 46},
      {3, 4, 21},
      {3, 28, 46},
      {2, 4, 21},
      {2, 28, 46},
      {1, 4, 23},
      {1, 26, 46},
      {0, 4, 23},
      {0, 26, 46},
  };

  for (const auto& span : kMaskSpans) {
    gfx.fillRect(originX + faceDelta(span.x0),
                 originY + faceDelta(span.y),
                 max(1, faceDelta(span.x1 - span.x0 + 1)),
                 max(1, faceDelta(1)),
                 CREAM);
  }
}

void drawOpenMouth() {
  tft.fillRoundRect(faceX(140), faceY(147), faceLen(40), faceLen(26), faceLen(13), MOUTH);
  tft.fillRoundRect(faceX(145), faceY(151), faceLen(30), faceLen(18), faceLen(10), TONGUE);
  tft.fillCircle(faceX(138), faceY(158), faceLen(3), CREAM);
  tft.fillCircle(faceX(182), faceY(158), faceLen(3), CREAM);
  drawMouthOverflowMaskOn(tft, MOUTH_X, MOUTH_Y);
  drawClosedMouth();
}

void drawOpenMouthLevel(int level) {
  const int h = map(constrain(level, 1, 100), 1, 100, 11, 25);
  const int w = map(constrain(level, 1, 100), 1, 100, 24, 40);
  const int sw = faceLen(w);
  const int sh = faceLen(h);
  const int cx = faceX(160);
  const int cy = faceY(159);
  const int x = cx - sw / 2;
  const int y = cy - sh / 2;

  tft.fillRoundRect(x, y, sw, sh, min(sw, sh) / 2, MOUTH);
  tft.fillRoundRect(x + faceLen(4), y + faceLen(4), max(faceLen(8), sw - faceLen(8)), max(faceLen(5), sh - faceLen(7)),
                    min(max(faceLen(8), sw - faceLen(8)), max(faceLen(5), sh - faceLen(7))) / 2, TONGUE);
  tft.fillCircle(faceX(138), faceY(158), faceLen(3), CREAM);
  tft.fillCircle(faceX(182), faceY(158), faceLen(3), CREAM);
  drawMouthOverflowMaskOn(tft, MOUTH_X, MOUTH_Y);
  drawClosedMouth();
}

void drawClosedMouthOnCanvas() {
  drawMouthCurveOn(mouthCanvas, mouthCanvasXFromGlobal(160), mouthCanvasYFromGlobal(150),
                   mouthCanvasXFromGlobal(154), mouthCanvasYFromGlobal(160),
                   mouthCanvasXFromGlobal(146), mouthCanvasYFromGlobal(164),
                   mouthCanvasXFromGlobal(139), mouthCanvasYFromGlobal(157), MOUTH,
                   faceLen(MOUTH_CLOSED_OUTLINE_THICKNESS));
  drawMouthCurveOn(mouthCanvas, mouthCanvasXFromGlobal(160), mouthCanvasYFromGlobal(150),
                   mouthCanvasXFromGlobal(166), mouthCanvasYFromGlobal(160),
                   mouthCanvasXFromGlobal(174), mouthCanvasYFromGlobal(164),
                   mouthCanvasXFromGlobal(181), mouthCanvasYFromGlobal(157), MOUTH,
                   faceLen(MOUTH_CLOSED_OUTLINE_THICKNESS));
}

void drawOpenMouthLevelOnCanvas(int level) {
  const int h = map(constrain(level, 1, 100), 1, 100, 11, 24);
  const int w = map(constrain(level, 1, 100), 1, 100, 24, 38);
  const int sw = faceLen(w);
  const int sh = faceLen(h);
  const int cx = mouthCanvasXFromGlobal(160);
  const int cy = mouthCanvasYFromGlobal(159);
  const int x = cx - sw / 2;
  const int y = cy - sh / 2;

  mouthCanvas.fillRoundRect(x, y, sw, sh, min(sw, sh) / 2, MOUTH);
  mouthCanvas.fillRoundRect(x + faceLen(3), y + faceLen(4), max(faceLen(8), sw - faceLen(6)), max(faceLen(5), sh - faceLen(7)),
                            min(max(faceLen(8), sw - faceLen(6)), max(faceLen(5), sh - faceLen(7))) / 2, TONGUE);
  mouthCanvas.fillCircle(mouthCanvasXFromGlobal(138), mouthCanvasYFromGlobal(158), faceLen(2), CREAM);
  mouthCanvas.fillCircle(mouthCanvasXFromGlobal(182), mouthCanvasYFromGlobal(158), faceLen(2), CREAM);
  drawClosedMouthOnCanvas();
}

struct LipMaskPoint {
  int x;
  int y;
};

// User-approved closed manual mask boundary in mouthCanvas (x,y) pixels.
static const LipMaskPoint kLipMaskBoundary[] = {
    {9, 4}, {20, 4},
    {21, 4}, {22, 5}, {23, 6}, {24, 6}, {25, 6},
    {26, 7}, {27, 8}, {28, 8},
    {29, 9}, {30, 9}, {31, 9}, {32, 9}, {33, 10},
    {32, 11}, {31, 12}, {30, 13}, {29, 14}, {28, 15},
    {27, 16}, {26, 17}, {25, 17}, {24, 18}, {23, 18},
    {22, 19}, {21, 19}, {20, 19}, {19, 19}, {18, 19},
    {17, 19}, {16, 19}, {15, 19}, {14, 19},
    {13, 18}, {12, 18}, {11, 17}, {10, 16}, {9, 15},
};

constexpr size_t LIP_MASK_BOUNDARY_COUNT =
    sizeof(kLipMaskBoundary) / sizeof(kLipMaskBoundary[0]);

bool lipMaskPointInside(int x, int y, bool mirrored) {
  bool inside = false;

  for (size_t i = 0, j = LIP_MASK_BOUNDARY_COUNT - 1;
       i < LIP_MASK_BOUNDARY_COUNT; j = i++) {
    const int xi = mirrored ? (MOUTH_W - 1 - kLipMaskBoundary[i].x)
                            : kLipMaskBoundary[i].x;
    const int yi = kLipMaskBoundary[i].y;
    const int xj = mirrored ? (MOUTH_W - 1 - kLipMaskBoundary[j].x)
                            : kLipMaskBoundary[j].x;
    const int yj = kLipMaskBoundary[j].y;

    if ((yi > y) != (yj > y)) {
      const float crossingX =
          ((float)(xj - xi) * (float)(y - yi) / (float)(yj - yi)) + xi;
      if ((float)x < crossingX) {
        inside = !inside;
      }
    }
  }

  return inside;
}

bool lipMaskPointOnBoundary(int x, int y, bool mirrored) {
  for (size_t i = 0; i < LIP_MASK_BOUNDARY_COUNT; i++) {
    const int boundaryX = mirrored ? (MOUTH_W - 1 - kLipMaskBoundary[i].x)
                                   : kLipMaskBoundary[i].x;
    if (x == boundaryX && y == kLipMaskBoundary[i].y) {
      return true;
    }
  }
  return false;
}

void mirrorLeftMouthHalfOnCanvas() {
  uint16_t* buffer = mouthCanvas.getBuffer();
  if (buffer == nullptr) {
    return;
  }

  // The 76px canvas is mirrored from source columns x=0..37 onto x=38..75.
  for (int y = 0; y < MOUTH_H; y++) {
    for (int x = 0; x < 38; x++) {
      buffer[(y * MOUTH_W) + (MOUTH_W - 1 - x)] = buffer[(y * MOUTH_W) + x];
    }
  }
}

void drawManualLipMasksOnCanvas() {
  for (int y = 0; y < MOUTH_H; y++) {
    for (int x = 0; x < MOUTH_W; x++) {
      const bool originalBoundary = lipMaskPointOnBoundary(x, y, false);
      const bool mirroredBoundary = lipMaskPointOnBoundary(x, y, true);
      if (originalBoundary || mirroredBoundary) {
        continue;
      }

      if (lipMaskPointInside(x, y, false) || lipMaskPointInside(x, y, true)) {
        mouthCanvas.drawPixel(x, y, CREAM);
      }
    }
  }
}

void setMouthLevel(int level) {
  level = constrain(level, 0, 100);

  // Quantize small changes to avoid excessive redraws/flicker.
  const int quantized = (level / 8) * 8;
  if (lastDrawnMouthLevel == quantized) {
    return;
  }

  lastDrawnMouthLevel = quantized;

  // Compose mouth off-screen, then push it in one small bitmap update.
  mouthCanvas.fillScreen(CREAM);
  if (quantized > 8) {
    drawOpenMouthLevelOnCanvas(quantized);
  } else {
    drawClosedMouthOnCanvas();
  }
  drawNoseOverlayOnMouthCanvas();

  if (quantized > 8) {
    mirrorLeftMouthHalfOnCanvas();
    drawManualLipMasksOnCanvas();
  }

  tft.drawRGBBitmap(MOUTH_X, MOUTH_Y, mouthCanvas.getBuffer(), MOUTH_W, MOUTH_H);
  drawNoseOverlay();
}

void drawCheeks() {
  tft.fillRoundRect(faceX(74), faceY(154), faceLen(7), faceLen(18), faceLen(3), WHITE);
  tft.fillRoundRect(faceX(88), faceY(152), faceLen(7), faceLen(18), faceLen(3), WHITE);
  tft.fillRoundRect(faceX(225), faceY(152), faceLen(7), faceLen(18), faceLen(3), WHITE);
  tft.fillRoundRect(faceX(239), faceY(154), faceLen(7), faceLen(18), faceLen(3), WHITE);
}

void drawCheeksOnEyeCanvas() {
  eyeCanvas.fillRoundRect(faceX(74) - EYE_LAYER_X, faceY(154) - EYE_LAYER_Y,
                          faceLen(7), faceLen(18), faceLen(3), WHITE);
  eyeCanvas.fillRoundRect(faceX(88) - EYE_LAYER_X, faceY(152) - EYE_LAYER_Y,
                          faceLen(7), faceLen(18), faceLen(3), WHITE);
  eyeCanvas.fillRoundRect(faceX(225) - EYE_LAYER_X, faceY(152) - EYE_LAYER_Y,
                          faceLen(7), faceLen(18), faceLen(3), WHITE);
  eyeCanvas.fillRoundRect(faceX(239) - EYE_LAYER_X, faceY(154) - EYE_LAYER_Y,
                          faceLen(7), faceLen(18), faceLen(3), WHITE);
}

void drawDecorDotsOnEyeCanvas() {
  for (int y = 0; y < 240; y += 6) {
    for (int x = 0; x < 320; x += 6) {
      if (((x + y) % 18) == 0 &&
          x >= EYE_LAYER_X && x < (EYE_LAYER_X + EYE_LAYER_W) &&
          y >= EYE_LAYER_Y && y < (EYE_LAYER_Y + EYE_LAYER_H)) {
        eyeCanvas.drawPixel(x - EYE_LAYER_X, y - EYE_LAYER_Y, GRID);
      }
    }
  }
}

void renderEyeLayer(int eyeHeight, int gazeOffset) {
  eyeCanvas.fillScreen(PANEL);
  drawDecorDotsOnEyeCanvas();
  drawBearPatchesOnEyeCanvas();
  drawMascotBrowMarkOnEyeCanvas(118, 66, -1);
  drawMascotBrowMarkOnEyeCanvas(202, 66, 1);
  drawMuzzleOnEyeCanvas();
  drawEyeOnEyeCanvas(113, 112, EYE_BASE_LEFT_OFFSET + gazeOffset, eyeHeight);
  drawEyeOnEyeCanvas(207, 112, EYE_BASE_RIGHT_OFFSET + gazeOffset, eyeHeight);
  drawNoseOverlayOnEyeCanvas();
  drawCheeksOnEyeCanvas();
  tft.drawRGBBitmap(EYE_LAYER_X, EYE_LAYER_Y, eyeCanvas.getBuffer(),
                    EYE_LAYER_W, EYE_LAYER_H);
}

void drawStaticBearFace() {
  drawBearPatches();
  drawMascotBrowMark(118, 66, -1);
  drawMascotBrowMark(202, 66, 1);
  drawMuzzleAndMouth();
  drawClosedMouth();
  drawCheeks();
}

void drawBlinkFrame(int eyeHeight, int gazeOffset) {
  renderEyeLayer(eyeHeight, gazeOffset);
}

void setupI2SSpeaker() {
  i2s_config_t cfg = {
      .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
      .sample_rate = AUDIO_SAMPLE_RATE,
      .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
      .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
      .communication_format = I2S_COMM_FORMAT_STAND_I2S,
      .intr_alloc_flags = 0,
      .dma_buf_count = 8,
      .dma_buf_len = 256,
      .use_apll = false,
      .tx_desc_auto_clear = true,
      .fixed_mclk = 0,
  };

  i2s_pin_config_t pins = {
      .mck_io_num = I2S_PIN_NO_CHANGE,
      .bck_io_num = SPK_BCLK,
      .ws_io_num = SPK_LRC,
      .data_out_num = SPK_DOUT,
      .data_in_num = I2S_PIN_NO_CHANGE,
  };

  esp_err_t err = i2s_driver_install(I2S_NUM_0, &cfg, 0, nullptr);
  if (err != ESP_OK) {
    Serial.printf("[Speaker] I2S driver install failed: %d\n", err);
    return;
  }

  err = i2s_set_pin(I2S_NUM_0, &pins);
  if (err != ESP_OK) {
    Serial.printf("[Speaker] I2S pin setup failed: %d\n", err);
    return;
  }

  i2s_zero_dma_buffer(I2S_NUM_0);
  speakerReady = true;
  Serial.println("[Speaker] MAX98357A ready");
}

void setSpeakerSampleRate(uint32_t sampleRate) {
  if (!speakerReady) {
    return;
  }

  esp_err_t err = i2s_set_clk(
      I2S_NUM_0,
      sampleRate,
      I2S_BITS_PER_SAMPLE_16BIT,
      I2S_CHANNEL_MONO);

  if (err != ESP_OK) {
    Serial.printf("[Speaker] Failed to set sample rate %lu: %d\n",
                  (unsigned long)sampleRate,
                  err);
  }
}

void playTone(float frequencyHz, uint32_t durationMs) {
  if (!speakerReady) {
    return;
  }

  constexpr int SAMPLES_PER_CHUNK = 128;
  int16_t samples[SAMPLES_PER_CHUNK];

  const uint32_t totalSamples = (AUDIO_SAMPLE_RATE * durationMs) / 1000;
  float phase = 0.0f;
  const float phaseStep = 2.0f * PI * frequencyHz / AUDIO_SAMPLE_RATE;

  uint32_t produced = 0;
  while (produced < totalSamples) {
    const int count = min<uint32_t>(SAMPLES_PER_CHUNK, totalSamples - produced);

    // Test "speech" envelope. Later real PCM can set mouthLevel from RMS/peak.
    const float t = (float)produced / (float)AUDIO_SAMPLE_RATE;
    const float envelope = 0.25f + 0.75f * (0.5f + 0.5f * sinf(2.0f * PI * 6.0f * t));
    const int16_t chunkVolume = (int16_t)(AUDIO_VOLUME * envelope);
    mouthLevel = (int)(envelope * 100.0f);

    for (int i = 0; i < count; i++) {
      samples[i] = (int16_t)(sinf(phase) * chunkVolume);
      phase += phaseStep;
      if (phase > 2.0f * PI) {
        phase -= 2.0f * PI;
      }
    }

    size_t bytesWritten = 0;
    i2s_write(I2S_NUM_0, samples, count * sizeof(int16_t), &bytesWritten, portMAX_DELAY);
    produced += count;
  }
}

void playSilence(uint32_t durationMs) {
  if (!speakerReady) {
    return;
  }

  mouthLevel = 0;

  constexpr int SAMPLES_PER_CHUNK = 128;
  int16_t samples[SAMPLES_PER_CHUNK] = {0};

  const uint32_t totalSamples = (AUDIO_SAMPLE_RATE * durationMs) / 1000;
  uint32_t produced = 0;

  while (produced < totalSamples) {
    const int count = min<uint32_t>(SAMPLES_PER_CHUNK, totalSamples - produced);
    size_t bytesWritten = 0;
    i2s_write(I2S_NUM_0, samples, count * sizeof(int16_t), &bytesWritten, portMAX_DELAY);
    produced += count;
  }
}

void playContinuousBeeps() {
  if (!ENABLE_CONTINUOUS_BEEP || !speakerReady || millis() < nextBeepMs) {
    return;
  }

  Serial.println("[Speaker] Beep");
  playTone(440.0f, 180);
  playSilence(70);
  playTone(660.0f, 180);
  playSilence(70);
  playTone(880.0f, 180);
  playSilence(80);
  nextBeepMs = millis() + 700;
}

uint16_t readLE16(const uint8_t* p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

uint32_t readLE32(const uint8_t* p) {
  return (uint32_t)p[0] |
         ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

bool parseWavHeader(File& file, WavInfo& info) {
  uint8_t header[12];
  if (file.read(header, sizeof(header)) != sizeof(header)) {
    return false;
  }

  if (memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0) {
    Serial.println("[WAV] Not a RIFF/WAVE file");
    return false;
  }

  bool sawFmt = false;
  bool sawData = false;

  while (file.available()) {
    uint8_t chunkHeader[8];
    if (file.read(chunkHeader, sizeof(chunkHeader)) != sizeof(chunkHeader)) {
      break;
    }

    const uint32_t chunkSize = readLE32(chunkHeader + 4);

    if (memcmp(chunkHeader, "fmt ", 4) == 0) {
      uint8_t fmt[32] = {0};
      const size_t toRead = min<uint32_t>(chunkSize, sizeof(fmt));
      if (file.read(fmt, toRead) != toRead) {
        return false;
      }

      const uint16_t audioFormat = readLE16(fmt + 0);
      info.channels = readLE16(fmt + 2);
      info.sampleRate = readLE32(fmt + 4);
      info.bitsPerSample = readLE16(fmt + 14);

      if (chunkSize > toRead) {
        file.seek(file.position() + (chunkSize - toRead));
      }

      if (audioFormat != 1) {
        Serial.printf("[WAV] Unsupported format %u, need PCM format 1\n", audioFormat);
        return false;
      }

      sawFmt = true;
    } else if (memcmp(chunkHeader, "data", 4) == 0) {
      info.dataOffset = file.position();
      info.dataSize = chunkSize;
      sawData = true;
      break;
    } else {
      file.seek(file.position() + chunkSize);
    }

    if (chunkSize & 1) {
      file.seek(file.position() + 1);
    }
  }

  return sawFmt && sawData;
}

void playWavFile(const char* path) {
  if (!speakerReady) {
    Serial.println("[WAV] Speaker not ready");
    return;
  }

  File file = LittleFS.open(path, "r");
  if (!file) {
    Serial.printf("[WAV] Failed to open %s\n", path);
    return;
  }

  WavInfo wav;
  if (!parseWavHeader(file, wav)) {
    Serial.println("[WAV] Header parse failed");
    file.close();
    return;
  }

  Serial.printf("[WAV] %s rate=%lu channels=%u bits=%u data=%lu bytes\n",
                path,
                (unsigned long)wav.sampleRate,
                wav.channels,
                wav.bitsPerSample,
                (unsigned long)wav.dataSize);

  if (wav.bitsPerSample != 16 || (wav.channels != 1 && wav.channels != 2)) {
    Serial.println("[WAV] Need 16-bit mono or stereo PCM");
    file.close();
    return;
  }

  setSpeakerSampleRate(wav.sampleRate);
  file.seek(wav.dataOffset);

  constexpr int FRAMES_PER_CHUNK = 256;
  int16_t raw[FRAMES_PER_CHUNK * 2];
  int16_t mono[FRAMES_PER_CHUNK];

  uint32_t remaining = wav.dataSize;
  while (remaining > 0 && file.available()) {
    const size_t bytesPerFrame = wav.channels * sizeof(int16_t);
    const size_t maxBytes = min<uint32_t>(sizeof(raw), remaining);
    const size_t bytesToRead = maxBytes - (maxBytes % bytesPerFrame);
    const size_t bytesRead = file.read((uint8_t*)raw, bytesToRead);
    if (bytesRead == 0) break;

    remaining -= bytesRead;
    const size_t frames = bytesRead / bytesPerFrame;
    uint32_t sumAbs = 0;

    for (size_t i = 0; i < frames; i++) {
      int16_t sample;
      if (wav.channels == 1) {
        sample = raw[i];
      } else {
        const int32_t left = raw[i * 2];
        const int32_t right = raw[i * 2 + 1];
        sample = (int16_t)((left + right) / 2);
      }

      mono[i] = sample;
      sumAbs += abs(sample);
    }

    const uint32_t avgAbs = frames > 0 ? sumAbs / frames : 0;
    mouthLevel = constrain((int)(avgAbs / 75), 0, 100);

    size_t bytesWritten = 0;
    i2s_write(I2S_NUM_0, mono, frames * sizeof(int16_t), &bytesWritten, portMAX_DELAY);
  }

  mouthLevel = 0;
  file.close();
  Serial.println("[WAV] Playback done");
}

String liveMainPath() {
  return String("/ws/mascobot/live/main/") + LIVE_SESSION_ID + "/" + MAIN_DEVICE_ID;
}

bool backendConfigLooksReady() {
  return strcmp(WIFI_SSID, "YOUR_WIFI_SSID") != 0 &&
         strcmp(WIFI_PASSWORD, "YOUR_WIFI_PASSWORD") != 0 &&
         strlen(LIVE_WS_HOST) > 0;
}

void connectWiFi() {
  if (!ENABLE_BACKEND_COMMANDS && !ENABLE_BACKEND_LIVE_STREAM) {
    return;
  }

  if (!backendConfigLooksReady()) {
    Serial.println("[WiFi] Backend mode enabled, but Wi-Fi/backend placeholders are not configured.");
    Serial.println("[WiFi] Edit WIFI_SSID, WIFI_PASSWORD, and LIVE_WS_HOST.");
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  if (ENABLE_TRACKING_UDP) {
    const bool staticIpOk = WiFi.config(
        SCREEN_STATIC_IP,
        SCREEN_GATEWAY_IP,
        SCREEN_SUBNET_MASK,
        SCREEN_DNS1_IP,
        SCREEN_DNS2_IP);
    Serial.printf("[WiFi] Static IP %s -> %s dns1=%s dns2=%s\n",
                  staticIpOk ? "configured" : "config-failed",
                  SCREEN_STATIC_IP.toString().c_str(),
                  SCREEN_DNS1_IP.toString().c_str(),
                  SCREEN_DNS2_IP.toString().c_str());
  }
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("[WiFi] Connecting to %s", WIFI_SSID);

  const uint32_t startMs = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startMs < 20000) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    backendReady = true;
    Serial.printf("[WiFi] Connected. IP=%s RSSI=%d device=%s\n",
                  WiFi.localIP().toString().c_str(),
                  WiFi.RSSI(),
                  MAIN_DEVICE_ID);
    if (ENABLE_TRACKING_UDP) {
      trackingUdp.stop();
      if (trackingUdp.begin(TRACKING_UDP_PORT)) {
        Serial.printf("[TRACK-UDP] Listening on %s:%u\n",
                      WiFi.localIP().toString().c_str(),
                      TRACKING_UDP_PORT);
      } else {
        Serial.printf("[TRACK-UDP] Failed to listen on port %u\n", TRACKING_UDP_PORT);
      }
    }
  } else {
    backendReady = false;
    Serial.println("[WiFi] Connect timeout; backend polling disabled until reconnect.");
  }
}

void maintainMainConnectivityState() {
  const wl_status_t status = WiFi.status();

  if (status == WL_CONNECTED) {
    if (!wifiWasConnected) {
      wifiWasConnected = true;
      lastWiFiStatus = status;
      liveSocketConnected = false;
      backendReady = true;
      Serial.printf("[WiFi] Reconnected. IP=%s RSSI=%d\n",
                    WiFi.localIP().toString().c_str(),
                    WiFi.RSSI());
    }
    return;
  }

  if (status != lastWiFiStatus) {
    lastWiFiStatus = status;
    Serial.printf("[WiFi] Status=%d\n", static_cast<int>(status));
  }

  if (wifiWasConnected || liveSocketConnected) {
    wifiWasConnected = false;
    liveSocketConnected = false;
    backendReady = false;
    backendSpeaking = false;
    mouthLevel = 0;
    resetLiveAudioQueue();
    if (tryLockLiveSocket(pdMS_TO_TICKS(50))) {
      liveSocket.disconnect();
      unlockLiveSocket();
    }
    Serial.println("[WiFi] Lost connection, forcing live socket reconnect");
  }
}

void playLivePcmChunk(const uint8_t* payload, size_t length) {
  if (!speakerReady || length < sizeof(int16_t)) {
    return;
  }

  const size_t sampleCount = length / sizeof(int16_t);
  const int16_t* samples = reinterpret_cast<const int16_t*>(payload);
  uint32_t sumAbs = 0;

  for (size_t i = 0; i < sampleCount; i++) {
    sumAbs += abs(samples[i]);
  }

  const uint32_t avgAbs = sampleCount > 0 ? sumAbs / sampleCount : 0;
  mouthLevel = constrain((int)(avgAbs / 75), 0, 100);

  size_t bytesWritten = 0;
  i2s_write(I2S_NUM_0, payload, sampleCount * sizeof(int16_t), &bytesWritten, pdMS_TO_TICKS(20));
  lastLiveChunkMs = millis();
  backendSpeaking = true;
}

void enqueueLivePcmChunk(const uint8_t* payload, size_t length) {
  if (!payload || length < sizeof(int16_t)) {
    return;
  }

  if (length > LIVE_AUDIO_QUEUE_MAX_BYTES) {
    Serial.printf("[LIVE] Drop oversized chunk len=%u max=%u\n",
                  static_cast<unsigned>(length),
                  static_cast<unsigned>(LIVE_AUDIO_QUEUE_MAX_BYTES));
    return;
  }

  if (!tryLockLiveAudioQueue()) {
    Serial.println("[LIVE] Drop chunk queue lock timeout");
    return;
  }

  if (liveAudioQueueCount >= LIVE_AUDIO_QUEUE_CAPACITY) {
    const size_t queueCount = liveAudioQueueCount;
    unlockLiveAudioQueue();
    logLiveQueueDropSummary(queueCount);
    return;
  }

  LiveAudioChunk& slot = liveAudioQueue[liveAudioQueueTail];
  memcpy(slot.data, payload, length);
  slot.length = length;
  liveAudioQueueTail = (liveAudioQueueTail + 1) % LIVE_AUDIO_QUEUE_CAPACITY;
  liveAudioQueueCount++;
  unlockLiveAudioQueue();
}

void enqueueLiveAudioChunk(const uint8_t* payload, size_t length) {
  if (!payload || length == 0) {
    return;
  }

  if (length >= 4 && payload[0] == LIVE_AUDIO_MAGIC_0 && payload[1] == LIVE_AUDIO_MAGIC_1) {
    const uint8_t codec = payload[2];
    const uint8_t* framedPayload = payload + 4;
    const size_t framedLength = length - 4;

    if (codec == LIVE_AUDIO_CODEC_PCM16) {
      enqueueLivePcmChunk(framedPayload, framedLength);
      return;
    }

    if (codec == LIVE_AUDIO_CODEC_ULAW) {
      const size_t decodedBytes = framedLength * sizeof(int16_t);
      if (decodedBytes > LIVE_AUDIO_QUEUE_MAX_BYTES) {
        Serial.printf("[LIVE] Drop ulaw chunk decoded=%u max=%u\n",
                      static_cast<unsigned>(decodedBytes),
                      static_cast<unsigned>(LIVE_AUDIO_QUEUE_MAX_BYTES));
        return;
      }

      int16_t decoded[LIVE_AUDIO_QUEUE_MAX_BYTES / sizeof(int16_t)];
      for (size_t i = 0; i < framedLength; i++) {
        decoded[i] = decodeMuLawSample(framedPayload[i]);
      }

      enqueueLivePcmChunk(reinterpret_cast<const uint8_t*>(decoded), decodedBytes);
      return;
    }

    Serial.printf("[LIVE] Drop unknown audio codec=%u len=%u\n",
                  static_cast<unsigned>(codec),
                  static_cast<unsigned>(length));
    return;
  }

  enqueueLivePcmChunk(payload, length);
}

void resetLiveAudioQueue() {
  if (!tryLockLiveAudioQueue(pdMS_TO_TICKS(20))) {
    liveAudioQueueHead = 0;
    liveAudioQueueTail = 0;
    liveAudioQueueCount = 0;
    livePlaybackPrimed = false;
    for (size_t i = 0; i < LIVE_AUDIO_QUEUE_CAPACITY; i++) {
      liveAudioQueue[i].length = 0;
    }
    return;
  }

  liveAudioQueueHead = 0;
  liveAudioQueueTail = 0;
  liveAudioQueueCount = 0;
  livePlaybackPrimed = false;
  for (size_t i = 0; i < LIVE_AUDIO_QUEUE_CAPACITY; i++) {
    liveAudioQueue[i].length = 0;
  }
  unlockLiveAudioQueue();
}

void drainLiveAudioQueue() {
  uint8_t payload[LIVE_AUDIO_QUEUE_MAX_BYTES];
  size_t length = 0;

  if (!tryLockLiveAudioQueue()) {
    return;
  }

  if (liveAudioQueueCount == 0) {
    livePlaybackPrimed = false;
    unlockLiveAudioQueue();
    return;
  }

  if (!livePlaybackPrimed) {
    if (liveAudioQueueCount < LIVE_AUDIO_PREBUFFER_CHUNKS) {
      unlockLiveAudioQueue();
      return;
    }
    livePlaybackPrimed = true;
  }

  LiveAudioChunk& slot = liveAudioQueue[liveAudioQueueHead];
  length = slot.length;
  if (length > 0) {
    memcpy(payload, slot.data, length);
  }
  slot.length = 0;
  liveAudioQueueHead = (liveAudioQueueHead + 1) % LIVE_AUDIO_QUEUE_CAPACITY;
  liveAudioQueueCount--;
  unlockLiveAudioQueue();

  playLivePcmChunk(payload, length);
}

void setLastLiveDetail(const uint8_t* payload, size_t length, const char* fallback) {
  if (payload && length > 0) {
    const size_t copyLen = min(length, sizeof(lastLiveDetail) - 1);
    memcpy(lastLiveDetail, payload, copyLen);
    lastLiveDetail[copyLen] = '\0';
    return;
  }

  snprintf(lastLiveDetail, sizeof(lastLiveDetail), "%s", fallback ? fallback : "");
}

void onLiveSocketEvent(WStype_t type, uint8_t* payload, size_t length) {
  lastLiveEventMs = millis();
  switch (type) {
    case WStype_CONNECTED:
      liveSocketConnected = true;
      backendReady = true;
      liveConnectCount++;
      resetLiveAudioQueue();
      setSpeakerSampleRate(LIVE_SAMPLE_RATE);
      setLastLiveDetail(payload, length, "connected");
      Serial.printf("[LIVE] Connected to %s\n",
                    payload ? reinterpret_cast<const char*>(payload) : "(unknown)");
      break;
    case WStype_DISCONNECTED:
      liveSocketConnected = false;
      backendSpeaking = false;
      mouthLevel = 0;
      liveDisconnectCount++;
      resetLiveAudioQueue();
      setLastLiveDetail(payload, length, "disconnected");
      Serial.printf("[LIVE] Disconnected reason=%s queue=%u heap=%u lastChunkAge=%lu\n",
                    lastLiveDetail,
                    static_cast<unsigned>(liveAudioQueueCount),
                    static_cast<unsigned>(ESP.getFreeHeap()),
                    lastLiveChunkMs == 0 ? 0UL : static_cast<unsigned long>(millis() - lastLiveChunkMs));
      break;
    case WStype_ERROR:
      liveErrorCount++;
      setLastLiveDetail(payload, length, "error");
      Serial.printf("[LIVE] Error detail=%s heap=%u wifi=%d live=%d\n",
                    lastLiveDetail,
                    static_cast<unsigned>(ESP.getFreeHeap()),
                    static_cast<int>(WiFi.status()),
                    liveSocketConnected ? 1 : 0);
      break;
    case WStype_TEXT:
      liveTextCount++;
      setLastLiveDetail(payload, length, "text");
      Serial.printf("[LIVE] Text: %.*s\n", static_cast<int>(length),
                    payload ? reinterpret_cast<const char*>(payload) : "");
      break;
    case WStype_BIN:
      liveBinChunkCount++;
      enqueueLiveAudioChunk(payload, length);
      break;
    case WStype_PING:
      livePingCount++;
      break;
    case WStype_PONG:
      livePongCount++;
      break;
    default:
      break;
  }
}

void ensureLiveSocket() {
  if (!ENABLE_BACKEND_LIVE_STREAM || WiFi.status() != WL_CONNECTED || liveSocketConnected) {
    return;
  }

  static uint32_t lastAttemptMs = 0;
  if (millis() - lastAttemptMs < 2000) {
    return;
  }
  lastAttemptMs = millis();

  Serial.printf("[LIVE] Connecting wss://%s:%u%s\n", LIVE_WS_HOST, LIVE_WS_PORT, liveMainPath().c_str());
  liveSocket.beginSSL(LIVE_WS_HOST, LIVE_WS_PORT, liveMainPath().c_str());
  liveSocket.onEvent(onLiveSocketEvent);
  liveSocket.setReconnectInterval(2000);
  liveSocket.disableHeartbeat();
}

void liveNetworkTask(void*) {
  while (true) {
    maintainMainConnectivityState();

    if (WiFi.status() != WL_CONNECTED) {
      backendReady = false;
      connectWiFi();
    }

    if (currentLiveAudioQueueCount() >= LIVE_AUDIO_QUEUE_HIGH_WATERMARK) {
      vTaskDelay(pdMS_TO_TICKS(LIVE_NETWORK_BACKOFF_MS));
      continue;
    }

    if (backendReady && tryLockLiveSocket()) {
      ensureLiveSocket();
      liveSocket.loop();
      unlockLiveSocket();
    }

    vTaskDelay(pdMS_TO_TICKS(1));
  }
}

bool readStreamExact(Stream& stream, uint8_t* buffer, size_t length) {
  size_t readTotal = 0;
  const uint32_t startMs = millis();

  while (readTotal < length) {
    const size_t bytesRead = stream.readBytes(buffer + readTotal, length - readTotal);
    if (bytesRead > 0) {
      readTotal += bytesRead;
      continue;
    }

    if (millis() - startMs > 5000) {
      return false;
    }

    vTaskDelay(pdMS_TO_TICKS(5));
  }

  return true;
}

bool skipStreamBytes(Stream& stream, uint32_t count) {
  uint8_t scratch[64];
  uint32_t remaining = count;

  while (remaining > 0) {
    const size_t chunk = min<uint32_t>(sizeof(scratch), remaining);
    if (!readStreamExact(stream, scratch, chunk)) {
      return false;
    }
    remaining -= chunk;
  }

  return true;
}

bool parseWavHeaderStream(Stream& stream, WavInfo& info) {
  uint8_t header[12];
  if (!readStreamExact(stream, header, sizeof(header))) {
    return false;
  }

  if (memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0) {
    Serial.println("[HTTP-WAV] Not a RIFF/WAVE stream");
    return false;
  }

  bool sawFmt = false;

  while (true) {
    uint8_t chunkHeader[8];
    if (!readStreamExact(stream, chunkHeader, sizeof(chunkHeader))) {
      return false;
    }

    const uint32_t chunkSize = readLE32(chunkHeader + 4);

    if (memcmp(chunkHeader, "fmt ", 4) == 0) {
      uint8_t fmt[32] = {0};
      const size_t toRead = min<uint32_t>(chunkSize, sizeof(fmt));
      if (!readStreamExact(stream, fmt, toRead)) {
        return false;
      }
      if (chunkSize > toRead && !skipStreamBytes(stream, chunkSize - toRead)) {
        return false;
      }

      const uint16_t audioFormat = readLE16(fmt + 0);
      info.channels = readLE16(fmt + 2);
      info.sampleRate = readLE32(fmt + 4);
      info.bitsPerSample = readLE16(fmt + 14);

      if (audioFormat != 1) {
        Serial.printf("[HTTP-WAV] Unsupported format %u, need PCM format 1\n", audioFormat);
        return false;
      }

      sawFmt = true;
    } else if (memcmp(chunkHeader, "data", 4) == 0) {
      info.dataSize = chunkSize;
      return sawFmt;
    } else {
      if (!skipStreamBytes(stream, chunkSize)) {
        return false;
      }
    }

    if ((chunkSize & 1) && !skipStreamBytes(stream, 1)) {
      return false;
    }
  }
}

bool playWavPcmStream(Stream& stream, const WavInfo& wav) {
  if (wav.bitsPerSample != 16 || (wav.channels != 1 && wav.channels != 2)) {
    Serial.println("[HTTP-WAV] Need 16-bit mono or stereo PCM");
    return false;
  }

  setSpeakerSampleRate(wav.sampleRate);

  constexpr int FRAMES_PER_CHUNK = 256;
  int16_t raw[FRAMES_PER_CHUNK * 2];
  int16_t mono[FRAMES_PER_CHUNK];

  uint32_t remaining = wav.dataSize;
  while (remaining > 0) {
    const size_t bytesPerFrame = wav.channels * sizeof(int16_t);
    const size_t maxBytes = min<uint32_t>(sizeof(raw), remaining);
    const size_t bytesToRead = maxBytes - (maxBytes % bytesPerFrame);

    if (bytesToRead == 0) {
      break;
    }

    const size_t bytesRead = stream.readBytes((uint8_t*)raw, bytesToRead);
    if (bytesRead == 0) {
      Serial.println("[HTTP-WAV] Stream ended early");
      break;
    }

    remaining -= bytesRead;
    const size_t frames = bytesRead / bytesPerFrame;
    uint32_t sumAbs = 0;

    for (size_t i = 0; i < frames; i++) {
      int16_t sample;
      if (wav.channels == 1) {
        sample = raw[i];
      } else {
        const int32_t left = raw[i * 2];
        const int32_t right = raw[i * 2 + 1];
        sample = (int16_t)((left + right) / 2);
      }

      mono[i] = sample;
      sumAbs += abs(sample);
    }

    const uint32_t avgAbs = frames > 0 ? sumAbs / frames : 0;
    mouthLevel = constrain((int)(avgAbs / 75), 0, 100);

    size_t bytesWritten = 0;
    i2s_write(I2S_NUM_0, mono, frames * sizeof(int16_t), &bytesWritten, portMAX_DELAY);
  }

  mouthLevel = 0;
  return true;
}

bool playWavFromUrl(const String& audioUrl) {
  if (!speakerReady) {
    Serial.println("[HTTP-WAV] Speaker not ready");
    return false;
  }
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[HTTP-WAV] Wi-Fi not connected");
    return false;
  }

  HTTPClient http;
  Serial.printf("[HTTP-WAV] GET %s\n", audioUrl.c_str());
  if (!http.begin(audioUrl)) {
    Serial.println("[HTTP-WAV] http.begin failed");
    return false;
  }

  const int status = http.GET();
  if (status != HTTP_CODE_OK) {
    Serial.printf("[HTTP-WAV] GET failed status=%d body=%s\n", status, http.getString().c_str());
    http.end();
    return false;
  }

  WiFiClient* stream = http.getStreamPtr();
  stream->setTimeout(5000);

  WavInfo wav;
  if (!parseWavHeaderStream(*stream, wav)) {
    Serial.println("[HTTP-WAV] Header parse failed");
    http.end();
    return false;
  }

  Serial.printf("[HTTP-WAV] rate=%lu channels=%u bits=%u data=%lu bytes\n",
                (unsigned long)wav.sampleRate,
                wav.channels,
                wav.bitsPerSample,
                (unsigned long)wav.dataSize);

  backendSpeaking = true;
  const bool ok = playWavPcmStream(*stream, wav);
  backendSpeaking = false;
  http.end();
  Serial.println(ok ? "[HTTP-WAV] Playback done" : "[HTTP-WAV] Playback failed");
  return ok;
}

bool fetchBackendCommand(BackendCommand& command) {
  if (WiFi.status() != WL_CONNECTED) {
    backendReady = false;
    return false;
  }

  HTTPClient http;
  if (!http.begin(MAIN_COMMAND_URL)) {
    Serial.println("[Backend] command http.begin failed");
    return false;
  }

  const int status = http.GET();
  const String body = http.getString();
  http.end();

  if (status != HTTP_CODE_OK) {
    Serial.printf("[Backend] command GET status=%d body=%s\n", status, body.c_str());
    return false;
  }

  JsonDocument doc;
  const DeserializationError error = deserializeJson(doc, body);
  if (error) {
    Serial.printf("[Backend] JSON parse failed: %s\n", error.c_str());
    return false;
  }

  JsonVariant data = doc["data"];
  if (data.isNull()) {
    return false;
  }

  command.commandId = data["commandId"] | "";
  command.type = data["type"] | "";
  command.state = data["state"] | "";
  command.face = data["face"] | "";
  command.audioUrl = data["audioUrl"] | "";

  return command.commandId.length() > 0;
}

bool ackBackendCommand(const String& commandId) {
  if (commandId.length() == 0 || WiFi.status() != WL_CONNECTED) {
    return false;
  }

  String url = MAIN_ACK_BASE_URL;
  if (!url.endsWith("/")) {
    url += "/";
  }
  url += commandId;
  url += "/ack";

  HTTPClient http;
  Serial.printf("[Backend] ACK %s\n", url.c_str());
  if (!http.begin(url)) {
    Serial.println("[Backend] ack http.begin failed");
    return false;
  }

  http.addHeader("Content-Type", "application/json");
  const int status = http.POST("{}");
  const String body = http.getString();
  http.end();

  if (status < 200 || status >= 300) {
    Serial.printf("[Backend] ACK failed status=%d body=%s\n", status, body.c_str());
    return false;
  }

  return true;
}

void handleBackendCommand(const BackendCommand& command) {
  Serial.printf("[Backend] command=%s type=%s state=%s audioUrl=%s\n",
                command.commandId.c_str(),
                command.type.c_str(),
                command.state.c_str(),
                command.audioUrl.c_str());

  if (command.state == "thinking") {
    mouthLevel = 8;
  }

  if (command.audioUrl.length() > 0) {
    playWavFromUrl(command.audioUrl);
  }

  ackBackendCommand(command.commandId);
  mouthLevel = 0;
}

void speakerTask(void*) {
  if (ENABLE_BACKEND_LIVE_STREAM) {
    setSpeakerSampleRate(LIVE_SAMPLE_RATE);
    while (true) {
      drainLiveAudioQueue();

      if (backendSpeaking && (millis() - lastLiveChunkMs > LIVE_STREAM_TIMEOUT_MS)) {
        backendSpeaking = false;
        mouthLevel = 0;
        resetLiveAudioQueue();
      }

      vTaskDelay(pdMS_TO_TICKS(SPEAKER_TASK_IDLE_MS));
    }
  }

  if (ENABLE_BACKEND_COMMANDS) {
    while (true) {
      if (WiFi.status() != WL_CONNECTED) {
        backendReady = false;
        connectWiFi();
      }

      BackendCommand command;
      if (backendReady && fetchBackendCommand(command)) {
        handleBackendCommand(command);
      }

      vTaskDelay(pdMS_TO_TICKS(COMMAND_POLL_MS));
    }
  }

  if (ENABLE_WAV_FILE_PLAYBACK) {
    while (true) {
      playWavFile(WAV_FILE_PATH);
      vTaskDelay(pdMS_TO_TICKS(5000));
    }
  }

  while (true) {
    playContinuousBeeps();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void startBlink() {
  blinking = true;
  blinkStartMs = millis();
}

int currentBlinkHeight() {
  if (!blinking) {
    return EYE_OPEN_HEIGHT;
  }

  const uint32_t elapsed = millis() - blinkStartMs;
  constexpr uint32_t closeMs = 90;
  constexpr uint32_t holdMs = 35;
  constexpr uint32_t openMs = 130;
  constexpr uint32_t totalMs = closeMs + holdMs + openMs;

  if (elapsed >= totalMs) {
    blinking = false;
    nextBlinkMs = millis() + 2200 + random(1800);
    return EYE_OPEN_HEIGHT;
  }

  if (elapsed < closeMs) {
    return smoothStepHeight(elapsed, closeMs, EYE_OPEN_HEIGHT, EYE_CLOSED_HEIGHT);
  }

  if (elapsed < closeMs + holdMs) {
    return EYE_CLOSED_HEIGHT;
  }

  return smoothStepHeight(elapsed - closeMs - holdMs, openMs, EYE_CLOSED_HEIGHT, EYE_OPEN_HEIGHT);
}

void advanceGazeDemo(uint32_t now) {
  if (!ENABLE_EYE_GLANCE_DEMO) {
    currentGazeOffset = 0;
    return;
  }

  constexpr int kPattern[] = {0, -9, 0, 9, 0};
  constexpr uint32_t kMoveMs = 220;
  constexpr uint32_t kHoldMs = 850;
  constexpr size_t kPatternCount = sizeof(kPattern) / sizeof(kPattern[0]);

  if (nextGazeStepMs == 0) {
    gazeStepIndex = 0;
    currentGazeOffset = kPattern[0];
    gazeFromOffset = currentGazeOffset;
    gazeTargetOffset = currentGazeOffset;
    gazeMoveStartMs = now;
    nextGazeStepMs = now + 700;
    return;
  }

  if (currentGazeOffset != gazeTargetOffset) {
    const uint32_t elapsed = now - gazeMoveStartMs;
    if (elapsed >= kMoveMs) {
      currentGazeOffset = gazeTargetOffset;
    } else {
      currentGazeOffset = smoothStepHeight(elapsed, kMoveMs, gazeFromOffset,
                                           gazeTargetOffset);
    }
  }

  if (now >= nextGazeStepMs) {
    gazeStepIndex = (gazeStepIndex + 1) % kPatternCount;
    gazeFromOffset = currentGazeOffset;
    gazeTargetOffset = kPattern[gazeStepIndex];
    gazeMoveStartMs = now;
    nextGazeStepMs = now + kMoveMs + kHoldMs;
  }
}

void pollTrackingUdp(uint32_t now) {
  if (!ENABLE_TRACKING_UDP || WiFi.status() != WL_CONNECTED) {
    return;
  }

  static uint32_t lastLogMs = 0;

  int packetSize = trackingUdp.parsePacket();
  while (packetSize > 0) {
    char packet[128];
    const int bytesRead = trackingUdp.read(packet, min(packetSize, static_cast<int>(sizeof(packet) - 1)));
    if (bytesRead <= 0) {
      packetSize = trackingUdp.parsePacket();
      continue;
    }
    packet[bytesRead] = '\0';

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, packet);
    if (!err) {
      g_tracking.seenPacket = true;
      g_tracking.visible = (doc["v"] | 0) != 0;
      g_tracking.xNorm = constrain(static_cast<float>(doc["x"] | 0.0f), -1.0f, 1.0f);
      g_tracking.yNorm = constrain(static_cast<float>(doc["y"] | 0.0f), -1.0f, 1.0f);
      g_tracking.confidence = constrain(static_cast<float>(doc["c"] | 0.0f), 0.0f, 1.0f);
      g_tracking.sizeNorm = constrain(static_cast<float>(doc["s"] | 0.0f), 0.0f, 1.0f);
      g_tracking.lastPacketMs = now;
      if (g_tracking.visible) {
        g_tracking.lastVisibleMs = now;
      }

      if (now - lastLogMs >= TRACKING_LOG_INTERVAL_MS) {
        lastLogMs = now;
        Serial.printf("[TRACK-UDP] v=%d x=%.2f y=%.2f c=%.2f s=%.2f from=%s:%u\n",
                      g_tracking.visible ? 1 : 0,
                      g_tracking.xNorm,
                      g_tracking.yNorm,
                      g_tracking.confidence,
                      g_tracking.sizeNorm,
                      trackingUdp.remoteIP().toString().c_str(),
                      trackingUdp.remotePort());
      }
    }

    packetSize = trackingUdp.parsePacket();
  }
}

void advanceTrackingGaze(uint32_t now) {
  if (!ENABLE_TRACKING_UDP) {
    advanceGazeDemo(now);
    return;
  }

  resetTrackingPoseIfLost(now);

  const bool packetFresh =
      g_tracking.seenPacket && (now - g_tracking.lastPacketMs <= TRACKING_PACKET_STALE_MS);
  const bool trackingVisible = packetFresh && g_tracking.visible;

  if (trackingVisible) {
    const int targetOffset = static_cast<int>(roundf(g_tracking.xNorm * TRACKING_MAX_GAZE_OFFSET));
    retargetGaze(targetOffset, now);
  }

  stepGazeMotion(now, TRACKING_GAZE_MOVE_MS);
}

int currentMouthDemoLevel(uint32_t now) {
  if (!ENABLE_MOUTH_TALK_DEMO || backendSpeaking) {
    return mouthLevel;
  }

  constexpr int kPattern[] = {0, 24, 56, 20, 72, 32, 12, 64, 28, 0, 44, 16};
  constexpr uint32_t kDurationsMs[] = {220, 70, 85, 60, 90, 70, 55, 90, 70, 180, 75, 140};
  constexpr size_t kPatternCount = sizeof(kPattern) / sizeof(kPattern[0]);

  if (nextMouthStepMs == 0) {
    mouthStepIndex = 0;
    demoMouthLevel = kPattern[0];
    nextMouthStepMs = now + kDurationsMs[0];
    return demoMouthLevel;
  }

  if (now >= nextMouthStepMs) {
    mouthStepIndex = (mouthStepIndex + 1) % kPatternCount;
    demoMouthLevel = kPattern[mouthStepIndex];
    nextMouthStepMs = now + kDurationsMs[mouthStepIndex];
  }

  return demoMouthLevel;
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("Mascobot bear face starting...");
  forceBoardRgbLedOff();

  tftSPI.begin(TFT_SCK, TFT_MISO, TFT_MOSI, TFT_CS);
  tft.begin(40000000);
  tft.setRotation(1); // Landscape: 320x240
  setupServoControl();
  setupI2SSpeaker();
  connectWiFi();
  if (!LittleFS.begin()) {
    Serial.println("[LittleFS] Mount failed. Did you run uploadfs?");
  } else {
    Serial.println("[LittleFS] Mounted");
  }

  randomSeed(analogRead(0));
  drawScreenBackground();
  drawStaticBearFace();
  drawBlinkFrame(EYE_OPEN_HEIGHT, 0);

  nextBlinkMs = millis() + 1000;
  nextBeepMs = millis() + 500;

  liveSocketMutex = xSemaphoreCreateMutex();
  liveAudioQueueMutex = xSemaphoreCreateMutex();
  if (!liveSocketMutex || !liveAudioQueueMutex) {
    Serial.printf("[Task] mutex create failed liveSocket=%d liveAudioQueue=%d\n",
                  liveSocketMutex ? 1 : 0,
                  liveAudioQueueMutex ? 1 : 0);
  }

  if ((ENABLE_BACKEND_LIVE_STREAM || ENABLE_BACKEND_COMMANDS || ENABLE_WAV_FILE_PLAYBACK || ENABLE_CONTINUOUS_BEEP) && speakerReady) {
    xTaskCreatePinnedToCore(speakerTask, "SpeakerTask", 8192, nullptr, 3, nullptr, 0);
  }
  if (ENABLE_BACKEND_LIVE_STREAM) {
    xTaskCreatePinnedToCore(liveNetworkTask, "LiveNetworkTask", 6144, nullptr, 1, nullptr, 0);
  }
}

void loop() {
  const uint32_t now = millis();
  static uint32_t lastRgbLedOffMs = 0;
  if (now - lastRgbLedOffMs >= RGB_LED_OFF_REFRESH_MS) {
    lastRgbLedOffMs = now;
    forceBoardRgbLedOff();
  }

  setMouthLevel(currentMouthDemoLevel(now));
  pollTrackingUdp(now);

  if (ENABLE_HEARTBEAT_LOG && now - lastHeartbeatLogMs >= HEARTBEAT_LOG_INTERVAL_MS) {
    lastHeartbeatLogMs = now;
    Serial.printf("[HB] wifi=%d ready=%d live=%d ip=%s seen=%d visible=%d gaze=%d mouth=%d q=%u conn=%lu disc=%lu err=%lu txt=%lu bin=%lu ping=%lu pong=%lu age=%lu heap=%u detail=%s\n",
                  static_cast<int>(WiFi.status()),
                  backendReady ? 1 : 0,
                  liveSocketConnected ? 1 : 0,
                  WiFi.localIP().toString().c_str(),
                  g_tracking.seenPacket ? 1 : 0,
                  g_tracking.visible ? 1 : 0,
                  currentGazeOffset,
                  mouthLevel,
                  static_cast<unsigned>(currentLiveAudioQueueCount()),
                  static_cast<unsigned long>(liveConnectCount),
                  static_cast<unsigned long>(liveDisconnectCount),
                  static_cast<unsigned long>(liveErrorCount),
                  static_cast<unsigned long>(liveTextCount),
                  static_cast<unsigned long>(liveBinChunkCount),
                  static_cast<unsigned long>(livePingCount),
                  static_cast<unsigned long>(livePongCount),
                  lastLiveEventMs == 0 ? 0UL : static_cast<unsigned long>(now - lastLiveEventMs),
                  static_cast<unsigned>(ESP.getFreeHeap()),
                  lastLiveDetail);
  }

  if (!blinking && now >= nextBlinkMs) {
    startBlink();
  }

  if (now - lastFrameMs >= 16) {
    lastFrameMs = now;
    advanceTrackingGaze(now);
    retargetServoFromTracking(now);
    const int eyeHeight = currentBlinkHeight();
    if (eyeHeight != lastEyeHeight || currentGazeOffset != lastEyeGazeOffset) {
      lastEyeHeight = eyeHeight;
      lastEyeGazeOffset = currentGazeOffset;
      drawBlinkFrame(eyeHeight, currentGazeOffset);
      lastDrawnMouthLevel = -1;
      setMouthLevel(currentMouthDemoLevel(now));
    }
  }

  advanceServoTest(now);
  advanceServoTracking(now);
}
