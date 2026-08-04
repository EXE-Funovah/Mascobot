#include <Arduino.h>
#include <list>
#include <WiFi.h>
#include <WebSocketsClient.h>
#include <driver/i2s.h>
#include <freertos/semphr.h>
#include <WiFiUdp.h>
#include "esp_camera.h"
#include "human_face_detect_msr01.hpp"
#include "human_face_detect_mnp01.hpp"

// ============================================================
// ESP32-S3-EYE onboard mic pins.
// Source: Espressif ESP32-S3-EYE-MB v2.2 schematic.
// ============================================================
#define EYE_MIC_I2S_PORT I2S_NUM_0
#define EYE_MIC_SCK 41
#define EYE_MIC_WS 42
#define EYE_MIC_SD 2
#define EYE_MIC_CHANNEL_FORMAT I2S_CHANNEL_FMT_ONLY_LEFT

// ============================================================
// ESP32-S3-EYE camera pins from Espressif Arduino camera_pins.h
// (CAMERA_MODEL_ESP32S3_EYE).
// ============================================================
constexpr int PWDN_GPIO_NUM = -1;
constexpr int RESET_GPIO_NUM = -1;
constexpr int XCLK_GPIO_NUM = 15;
constexpr int SIOD_GPIO_NUM = 4;
constexpr int SIOC_GPIO_NUM = 5;
constexpr int Y2_GPIO_NUM = 11;
constexpr int Y3_GPIO_NUM = 9;
constexpr int Y4_GPIO_NUM = 8;
constexpr int Y5_GPIO_NUM = 10;
constexpr int Y6_GPIO_NUM = 12;
constexpr int Y7_GPIO_NUM = 18;
constexpr int Y8_GPIO_NUM = 17;
constexpr int Y9_GPIO_NUM = 16;
constexpr int VSYNC_GPIO_NUM = 6;
constexpr int HREF_GPIO_NUM = 7;
constexpr int PCLK_GPIO_NUM = 13;

// ============================================================
// Backend path:
//   /ws/mascobot/live/eye/:sessionId/:deviceId
// OpenAI Realtime PCM expects 24 kHz mono audio.
// ============================================================
const char* WIFI_SSID = "BiBo FPT";
const char* WIFI_PASSWORD = "huynhdankhuong1";
const char* WS_HOST = "ai.mascoteach.com";
constexpr uint16_t WS_PORT = 443;
const char* SESSION_ID = "live-test-01";
const char* DEVICE_ID = "eye-01";

constexpr bool EYE_USE_STATIC_WIFI = true;
const IPAddress EYE_STATIC_IP(192, 168, 1, 70);
const IPAddress EYE_GATEWAY_IP(192, 168, 1, 1);
const IPAddress EYE_SUBNET_MASK(255, 255, 255, 0);
const IPAddress EYE_DNS1_IP(192, 168, 1, 1);
const IPAddress EYE_DNS2_IP(1, 1, 1, 1);

constexpr uint32_t SAMPLE_RATE_HZ = 24000;
constexpr uint16_t CHUNK_SAMPLES = 384;    // ~16 ms at 24 kHz
constexpr uint16_t PCM_SHIFT = 14;         // 32-bit mic slot -> int16 output
constexpr uint32_t WIFI_RETRY_MS = 5000;
constexpr uint32_t WS_RETRY_MS = 2000;
constexpr uint32_t EYE_MIC_READ_TIMEOUT_MS = 50;
constexpr uint32_t WS_HEARTBEAT_INTERVAL_MS = 10000;
constexpr uint32_t WS_HEARTBEAT_TIMEOUT_MS = 5000;
constexpr uint8_t WS_HEARTBEAT_MISSES = 5;
constexpr uint32_t EYE_LED_OFF_REFRESH_MS = 1000;
constexpr uint8_t EYE_RGB_LED_PIN = 48;

#define ENABLE_CAMERA_TRACKING 1

#if ENABLE_CAMERA_TRACKING
// UDP tracking -> screen ESP
const IPAddress TRACK_UDP_TARGET_IP(192, 168, 1, 50);
constexpr uint16_t TRACK_UDP_TARGET_PORT = 4210;
constexpr uint32_t TRACK_UDP_SEND_INTERVAL_MS = 33;   // ~30 Hz
constexpr uint32_t TRACK_UDP_LOG_INTERVAL_MS = 1000;
constexpr uint32_t TRACK_CAPTURE_INTERVAL_MS = 66;    // ~15 Hz to reduce tracking load in merged firmware
constexpr uint32_t TRACK_AUDIO_COOLDOWN_MS = 900;     // let audio/VAD path settle before resuming tracking
constexpr float TRACK_SMOOTH_ALPHA = 0.22f;
constexpr uint32_t FACE_HOLD_MS = 1200;

// Camera config
constexpr framesize_t CAMERA_FRAME_SIZE = FRAMESIZE_QVGA;
constexpr pixformat_t CAMERA_PIXEL_FORMAT = PIXFORMAT_RGB565;
constexpr int CAMERA_JPEG_QUALITY = 12;
constexpr int CAMERA_FB_COUNT_WITH_PSRAM = 1;
constexpr int CAMERA_FB_COUNT_NO_PSRAM = 1;
constexpr uint32_t CAMERA_XCLK_HZ = 10000000;
#endif

// Original Mascobot local VAD shape.
constexpr uint32_t VAD_THRESHOLD = 500;
constexpr uint8_t VAD_PRE_ROLL = 10;         // ~160 ms
constexpr uint16_t VAD_SILENCE_FRAMES = 50;  // ~800 ms
constexpr uint16_t VAD_MAX_FRAMES = 375;     // ~6 s

enum VadState {
  VAD_IDLE,
  VAD_RECORDING,
};

#if ENABLE_CAMERA_TRACKING
struct TrackState {
  bool hasFace = false;
  float cxNorm = 0.0f;
  float cyNorm = 0.0f;
  float sizeNorm = 0.0f;
  float score = 0.0f;
  uint8_t missedFrames = 0;
  uint32_t lastSeenMs = 0;
  char source[8] = "none";
};
#endif

WebSocketsClient webSocket;
SemaphoreHandle_t wsMutex = nullptr;
#if ENABLE_CAMERA_TRACKING
WiFiUDP trackUdp;
HumanFaceDetectMSR01 g_stage1(0.08F, 0.35F, 10, 0.18F);
HumanFaceDetectMNP01 g_stage2(0.35F, 0.20F, 5);

bool cameraReady = false;
#endif
uint32_t lastWifiAttemptMs = 0;
uint32_t lastWsAttemptMs = 0;
volatile bool wsConnected = false;
volatile bool wsReconnectRequested = false;
volatile bool inputMuted = false;
volatile VadState vadState = VAD_IDLE;
volatile uint32_t lastAudioUploadMs = 0;
bool wifiWasConnected = false;
wl_status_t lastWiFiStatus = WL_IDLE_STATUS;
uint16_t recFrames = 0;
uint16_t silenceCount = 0;
uint16_t speechFrames = 0;
uint16_t preRollHead = 0;
int16_t preRoll[VAD_PRE_ROLL][CHUNK_SAMPLES];
size_t preRollSamples[VAD_PRE_ROLL] = {0};
#if ENABLE_CAMERA_TRACKING
TrackState g_track;
#endif

String livePath() {
  return String("/ws/mascobot/live/eye/") + SESSION_ID + "/" + DEVICE_ID;
}

bool tryLockWebSocket(TickType_t timeoutTicks = pdMS_TO_TICKS(20)) {
  return !wsMutex || xSemaphoreTake(wsMutex, timeoutTicks) == pdTRUE;
}

void unlockWebSocket() {
  if (wsMutex) {
    xSemaphoreGive(wsMutex);
  }
}

uint32_t frameEnergy(const int16_t* samples, size_t count) {
  if (count == 0) {
    return 0;
  }

  uint32_t sumAbs = 0;
  for (size_t i = 0; i < count; i++) {
    sumAbs += abs(samples[i]);
  }
  return sumAbs / count;
}

float smoothValue(float prev, float next, float alpha) {
  return prev + ((next - prev) * alpha);
}

void forceEyeLedOff() {
  pinMode(EYE_RGB_LED_PIN, OUTPUT);
  digitalWrite(EYE_RGB_LED_PIN, LOW);
  neopixelWrite(EYE_RGB_LED_PIN, 0, 0, 0);
}

#if ENABLE_CAMERA_TRACKING
void updateTrackPosition(float cxNorm,
                         float cyNorm,
                         float sizeNorm,
                         float score,
                         const char* source) {
  if (!g_track.hasFace) {
    g_track.cxNorm = cxNorm;
    g_track.cyNorm = cyNorm;
    g_track.sizeNorm = sizeNorm;
  } else {
    g_track.cxNorm = smoothValue(g_track.cxNorm, cxNorm, TRACK_SMOOTH_ALPHA);
    g_track.cyNorm = smoothValue(g_track.cyNorm, cyNorm, TRACK_SMOOTH_ALPHA);
    g_track.sizeNorm = smoothValue(g_track.sizeNorm, sizeNorm, TRACK_SMOOTH_ALPHA);
  }

  g_track.hasFace = true;
  g_track.score = constrain(score, 0.0f, 1.0f);
  g_track.missedFrames = 0;
  g_track.lastSeenMs = millis();
  strncpy(g_track.source, source, sizeof(g_track.source) - 1);
  g_track.source[sizeof(g_track.source) - 1] = '\0';
}
#endif

void resetVadState() {
  vadState = VAD_IDLE;
  recFrames = 0;
  silenceCount = 0;
  speechFrames = 0;
  preRollHead = 0;
  memset(preRollSamples, 0, sizeof(preRollSamples));
}

bool setupMic() {
  i2s_config_t cfg = {
      .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
      .sample_rate = SAMPLE_RATE_HZ,
      .bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT,
      .channel_format = EYE_MIC_CHANNEL_FORMAT,
      .communication_format = I2S_COMM_FORMAT_STAND_I2S,
      .intr_alloc_flags = 0,
      .dma_buf_count = 8,
      .dma_buf_len = CHUNK_SAMPLES,
      .use_apll = false,
      .tx_desc_auto_clear = false,
      .fixed_mclk = 0,
  };

  i2s_pin_config_t pins = {
      .mck_io_num = I2S_PIN_NO_CHANGE,
      .bck_io_num = EYE_MIC_SCK,
      .ws_io_num = EYE_MIC_WS,
      .data_out_num = I2S_PIN_NO_CHANGE,
      .data_in_num = EYE_MIC_SD,
  };

  esp_err_t err = i2s_driver_install(EYE_MIC_I2S_PORT, &cfg, 0, nullptr);
  if (err != ESP_OK) {
    Serial.printf("[I2S] driver install failed: %d\n", err);
    return false;
  }

  err = i2s_set_pin(EYE_MIC_I2S_PORT, &pins);
  if (err != ESP_OK) {
    Serial.printf("[I2S] set pin failed: %d\n", err);
    return false;
  }

  i2s_zero_dma_buffer(EYE_MIC_I2S_PORT);
  Serial.printf("[I2S] Mic ready SCK=%d WS=%d SD=%d rate=%lu\n",
                EYE_MIC_SCK, EYE_MIC_WS, EYE_MIC_SD, SAMPLE_RATE_HZ);
  Serial.printf("[VAD] threshold=%lu preroll=%u silenceFrames=%u maxFrames=%u\n",
                VAD_THRESHOLD, VAD_PRE_ROLL, VAD_SILENCE_FRAMES, VAD_MAX_FRAMES);
  return true;
}

#if ENABLE_CAMERA_TRACKING
camera_config_t makeCameraConfig() {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = CAMERA_XCLK_HZ;
  config.pixel_format = CAMERA_PIXEL_FORMAT;
  config.frame_size = CAMERA_FRAME_SIZE;
  config.jpeg_quality = CAMERA_JPEG_QUALITY;
  config.fb_location = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  config.grab_mode = CAMERA_GRAB_LATEST;
  config.fb_count = psramFound() ? CAMERA_FB_COUNT_WITH_PSRAM : CAMERA_FB_COUNT_NO_PSRAM;
  return config;
}

bool setupCamera() {
  camera_config_t config = makeCameraConfig();
  Serial.printf("[CAM] PSRAM: %s frame=%d pixel=%d fb=%d xclk=%lu\n",
                psramFound() ? "yes" : "no",
                static_cast<int>(config.frame_size),
                static_cast<int>(config.pixel_format),
                config.fb_count,
                static_cast<unsigned long>(config.xclk_freq_hz));

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("[CAM] init failed: 0x%x\n", static_cast<unsigned>(err));
    return false;
  }

  sensor_t* s = esp_camera_sensor_get();
  if (s != nullptr) {
    Serial.printf("[CAM] sensor pid=0x%02x\n", s->id.PID);
    s->set_vflip(s, 1);
    s->set_hmirror(s, 0);
    s->set_brightness(s, 0);
    s->set_saturation(s, 0);
    s->set_contrast(s, 1);
  }

  Serial.println("[CAM] init ok");
  return true;
}

void setupTrackUdp() {
  Serial.printf("[UDP] target=%s:%u interval=%lums\n",
                TRACK_UDP_TARGET_IP.toString().c_str(),
                TRACK_UDP_TARGET_PORT,
                static_cast<unsigned long>(TRACK_UDP_SEND_INTERVAL_MS));
}
#endif

void ensureWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    return;
  }
  if (millis() - lastWifiAttemptMs < WIFI_RETRY_MS) {
    return;
  }

  lastWifiAttemptMs = millis();
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  if (EYE_USE_STATIC_WIFI) {
    const bool staticOk = WiFi.config(
        EYE_STATIC_IP,
        EYE_GATEWAY_IP,
        EYE_SUBNET_MASK,
        EYE_DNS1_IP,
        EYE_DNS2_IP);
    Serial.printf("[WiFi] Static IP %s -> %s dns1=%s dns2=%s\n",
                  staticOk ? "configured" : "config-failed",
                  EYE_STATIC_IP.toString().c_str(),
                  EYE_DNS1_IP.toString().c_str(),
                  EYE_DNS2_IP.toString().c_str());
  }

  Serial.printf("[WiFi] Connecting to %s\n", WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

void maintainConnectivityState() {
  const wl_status_t status = WiFi.status();

  if (status == WL_CONNECTED) {
    if (!wifiWasConnected) {
      wifiWasConnected = true;
      lastWiFiStatus = status;
      wsConnected = false;
      lastWsAttemptMs = 0;
      Serial.printf("[WiFi] Connected. IP=%s RSSI=%d\n",
                    WiFi.localIP().toString().c_str(),
                    WiFi.RSSI());
    }
    return;
  }

  if (status != lastWiFiStatus) {
    lastWiFiStatus = status;
    Serial.printf("[WiFi] Status=%d\n", static_cast<int>(status));
  }

  if (wifiWasConnected || wsConnected) {
    wifiWasConnected = false;
    wsConnected = false;
    inputMuted = false;
    resetVadState();
    if (tryLockWebSocket(pdMS_TO_TICKS(50))) {
      webSocket.disconnect();
      unlockWebSocket();
    }
    lastWsAttemptMs = 0;
    Serial.println("[WiFi] Lost connection, forcing live socket reconnect");
  }
}

void applyBackendControl(const char* text) {
  if (!text) {
    return;
  }

  if (strstr(text, "\"mute_input\"")) {
    if (!inputMuted) {
      inputMuted = true;
      resetVadState();
      Serial.println("[CTRL] mute_input");
    }
    return;
  }

  if (strstr(text, "\"unmute_input\"")) {
    if (inputMuted) {
      inputMuted = false;
      resetVadState();
      Serial.println("[CTRL] unmute_input");
    }
    return;
  }
}

void onWebSocketEvent(WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED:
      wsConnected = true;
      wsReconnectRequested = false;
      inputMuted = false;
      resetVadState();
      lastWsAttemptMs = millis();
      Serial.printf("[WS] Connected to %s\n",
                    payload ? reinterpret_cast<const char*>(payload) : "(unknown)");
      break;
    case WStype_DISCONNECTED:
      wsConnected = false;
      wsReconnectRequested = true;
      inputMuted = false;
      resetVadState();
      lastWsAttemptMs = 0;
      Serial.printf("[WS] Disconnected reason=%.*s wifi=%d heap=%u\n",
                    static_cast<int>(length),
                    payload ? reinterpret_cast<const char*>(payload) : "",
                    static_cast<int>(WiFi.status()),
                    static_cast<unsigned>(ESP.getFreeHeap()));
      break;
    case WStype_ERROR:
      wsConnected = false;
      wsReconnectRequested = true;
      lastWsAttemptMs = 0;
      Serial.printf("[WS] Error detail=%.*s wifi=%d heap=%u\n",
                    static_cast<int>(length),
                    payload ? reinterpret_cast<const char*>(payload) : "",
                    static_cast<int>(WiFi.status()),
                    static_cast<unsigned>(ESP.getFreeHeap()));
      break;
    case WStype_TEXT:
      Serial.printf("[WS] Text: %.*s\n",
                    static_cast<int>(length),
                    payload ? reinterpret_cast<const char*>(payload) : "");
      applyBackendControl(payload ? reinterpret_cast<const char*>(payload) : nullptr);
      break;
    default:
      break;
  }
}

void ensureWebSocket() {
  if (WiFi.status() != WL_CONNECTED || wsConnected) {
    return;
  }
  if (millis() - lastWsAttemptMs < WS_RETRY_MS) {
    return;
  }

  lastWsAttemptMs = millis();
  Serial.printf("[WS] Connecting wss://%s:%u%s\n", WS_HOST, WS_PORT, livePath().c_str());
  webSocket.beginSSL(WS_HOST, WS_PORT, livePath().c_str());
  webSocket.onEvent(onWebSocketEvent);
  webSocket.setReconnectInterval(2000);
  webSocket.disableHeartbeat();
}

bool readMicFrame(int16_t* pcm, size_t& samplesRead, uint32_t& avgAbs) {
  int32_t raw[CHUNK_SAMPLES];
  size_t bytesRead = 0;
  const esp_err_t err = i2s_read(
      EYE_MIC_I2S_PORT,
      raw,
      sizeof(raw),
      &bytesRead,
      pdMS_TO_TICKS(EYE_MIC_READ_TIMEOUT_MS));

  if (err != ESP_OK || bytesRead == 0) {
    Serial.printf("[I2S] read failed err=%d bytes=%u\n", err, static_cast<unsigned>(bytesRead));
    samplesRead = 0;
    avgAbs = 0;
    return false;
  }

  samplesRead = bytesRead / sizeof(int32_t);
  for (size_t i = 0; i < samplesRead; i++) {
    pcm[i] = static_cast<int16_t>(raw[i] >> PCM_SHIFT);
  }
  avgAbs = frameEnergy(pcm, samplesRead);
  return true;
}

void sendPcmChunk(const int16_t* pcm, size_t samplesRead, uint32_t avgAbs) {
  if (!wsConnected || inputMuted || samplesRead == 0) {
    return;
  }

  static uint32_t nextLogMs = 0;
  if (millis() >= nextLogMs) {
    nextLogMs = millis() + 1000;
    Serial.printf("[LIVE] sent %u samples avgAbs=%lu muted=%s state=%s\n",
                  static_cast<unsigned>(samplesRead),
                  avgAbs,
                  inputMuted ? "yes" : "no",
                  vadState == VAD_IDLE ? "idle" : "recording");
  }

  lastAudioUploadMs = millis();
  if (tryLockWebSocket()) {
    webSocket.sendBIN(reinterpret_cast<const uint8_t*>(pcm), samplesRead * sizeof(int16_t));
    unlockWebSocket();
  }
}

void processVadFrame(const int16_t* pcm, size_t samplesRead, uint32_t avgAbs) {
  if (samplesRead == 0) {
    return;
  }

  if (!wsConnected || inputMuted) {
    resetVadState();
    return;
  }

  const bool speech = avgAbs > VAD_THRESHOLD;

  if (vadState == VAD_IDLE) {
    memcpy(preRoll[preRollHead % VAD_PRE_ROLL], pcm, samplesRead * sizeof(int16_t));
    preRollSamples[preRollHead % VAD_PRE_ROLL] = samplesRead;
    preRollHead++;

    if (!speech) {
      return;
    }

    vadState = VAD_RECORDING;
    silenceCount = 0;
    recFrames = 0;
    speechFrames = 1;
    Serial.printf("[VAD] Speech start avgAbs=%lu\n", avgAbs);

    const uint16_t preCount = preRollHead < VAD_PRE_ROLL ? preRollHead : VAD_PRE_ROLL;
    const uint16_t startIdx = preRollHead >= VAD_PRE_ROLL ? (preRollHead % VAD_PRE_ROLL) : 0;
    for (uint16_t i = 0; i < preCount && recFrames < VAD_MAX_FRAMES; i++) {
      const uint16_t idx = (startIdx + i) % VAD_PRE_ROLL;
      const size_t preSamples = preRollSamples[idx];
      sendPcmChunk(preRoll[idx], preSamples, frameEnergy(preRoll[idx], preSamples));
      recFrames++;
    }
    return;
  }

  sendPcmChunk(pcm, samplesRead, avgAbs);
  if (recFrames < VAD_MAX_FRAMES) {
    recFrames++;
  }

  if (speech) {
    speechFrames++;
    silenceCount = 0;
  } else {
    silenceCount++;
  }

  const bool hitSilence = silenceCount >= VAD_SILENCE_FRAMES;
  const bool hitMax = recFrames >= VAD_MAX_FRAMES;
  if (hitSilence || hitMax) {
    Serial.printf("[VAD] Speech end reason=%s recFrames=%u speechFrames=%u\n",
                  hitMax ? "max" : "silence",
                  recFrames,
                  speechFrames);
    resetVadState();
  }
}

#if ENABLE_CAMERA_TRACKING
float scoreFaceCandidate(const dl::detect::result_t& face,
                         uint16_t frameWidth,
                         uint16_t frameHeight) {
  if (face.box.size() < 4 || frameWidth == 0 || frameHeight == 0) {
    return -1.0f;
  }

  const float left = static_cast<float>(face.box[0]);
  const float top = static_cast<float>(face.box[1]);
  const float right = static_cast<float>(face.box[2]);
  const float bottom = static_cast<float>(face.box[3]);
  const float w = right - left;
  const float h = bottom - top;
  if (w <= 0.0f || h <= 0.0f) {
    return -1.0f;
  }

  const float areaNorm =
      (w * h) / (static_cast<float>(frameWidth) * static_cast<float>(frameHeight));
  const float detectorScore = constrain(face.score, 0.0f, 1.0f);

  float positionBias = 0.0f;
  if (g_track.hasFace) {
    const float cx = (left + right) * 0.5f;
    const float cy = (top + bottom) * 0.5f;
    const float cxNorm = ((cx / static_cast<float>(frameWidth)) * 2.0f) - 1.0f;
    const float cyNorm = ((cy / static_cast<float>(frameHeight)) * 2.0f) - 1.0f;
    const float distance = min(2.0f,
                               fabsf(cxNorm - g_track.cxNorm) + fabsf(cyNorm - g_track.cyNorm));
    positionBias = 1.0f - (distance * 0.5f);
  }

  return (areaNorm * 0.30f) + (detectorScore * 0.30f) + (positionBias * 0.40f);
}

bool chooseBestFace(const std::list<dl::detect::result_t>& results,
                    dl::detect::result_t& bestFace,
                    uint16_t frameWidth,
                    uint16_t frameHeight) {
  if (results.empty()) {
    return false;
  }

  bool found = false;
  float bestRank = -1.0f;
  for (const auto& face : results) {
    const float rank = scoreFaceCandidate(face, frameWidth, frameHeight);
    if (rank < 0.0f) {
      continue;
    }

    if (!found || rank > bestRank) {
      bestFace = face;
      bestRank = rank;
      found = true;
    }
  }

  return found;
}

bool detectFace(camera_fb_t* fb, dl::detect::result_t& bestFace, size_t& faceCount) {
  faceCount = 0;
  if (fb == nullptr || fb->format != PIXFORMAT_RGB565) {
    return false;
  }

  std::list<dl::detect::result_t>& candidates =
      g_stage1.infer(reinterpret_cast<uint16_t*>(fb->buf), {(int)fb->height, (int)fb->width, 3});
  const size_t candidateCount = candidates.size();
  std::list<dl::detect::result_t>& results =
      g_stage2.infer(reinterpret_cast<uint16_t*>(fb->buf), {(int)fb->height, (int)fb->width, 3}, candidates);

  faceCount = results.size();
  if (chooseBestFace(results, bestFace, fb->width, fb->height)) {
    return true;
  }

  faceCount = candidateCount;
  return chooseBestFace(candidates, bestFace, fb->width, fb->height);
}

void updateTrackState(const dl::detect::result_t& face, uint16_t frameWidth, uint16_t frameHeight) {
  const float left = static_cast<float>(face.box[0]);
  const float top = static_cast<float>(face.box[1]);
  const float right = static_cast<float>(face.box[2]);
  const float bottom = static_cast<float>(face.box[3]);

  const float cx = (left + right) * 0.5f;
  const float cy = (top + bottom) * 0.5f;
  const float w = right - left;
  const float h = bottom - top;

  const float cxNorm = ((cx / static_cast<float>(frameWidth)) * 2.0f) - 1.0f;
  const float cyNorm = ((cy / static_cast<float>(frameHeight)) * 2.0f) - 1.0f;
  const float sizeNorm = max(w / static_cast<float>(frameWidth), h / static_cast<float>(frameHeight));
  updateTrackPosition(cxNorm, cyNorm, sizeNorm, face.score, "face");
}

void sendTrackUdpPacket(uint32_t now, bool visible, float confidence) {
  static uint32_t lastSendMs = 0;
  static uint32_t lastLogMs = 0;

  if (WiFi.status() != WL_CONNECTED) {
    return;
  }
  if (now - lastSendMs < TRACK_UDP_SEND_INTERVAL_MS) {
    return;
  }
  lastSendMs = now;

  char packet[96];
  const int packetLen = snprintf(packet,
                                 sizeof(packet),
                                 "{\"v\":%d,\"x\":%.3f,\"y\":%.3f,\"c\":%.3f,\"s\":%.3f}",
                                 visible ? 1 : 0,
                                 g_track.cxNorm,
                                 g_track.cyNorm,
                                 visible ? confidence : 0.0f,
                                 visible ? g_track.sizeNorm : 0.0f);
  if (packetLen <= 0) {
    return;
  }

  trackUdp.beginPacket(TRACK_UDP_TARGET_IP, TRACK_UDP_TARGET_PORT);
  trackUdp.write(reinterpret_cast<const uint8_t*>(packet), static_cast<size_t>(packetLen));
  const bool ok = trackUdp.endPacket() == 1;

  if (now - lastLogMs >= TRACK_UDP_LOG_INTERVAL_MS) {
    lastLogMs = now;
    Serial.printf("[UDP] %s %s:%u %s\n",
                  ok ? "sent" : "send-fail",
                  TRACK_UDP_TARGET_IP.toString().c_str(),
                  TRACK_UDP_TARGET_PORT,
                  packet);
  }
}

bool shouldRunTrackingNow(uint32_t now) {
  (void)now;
  if (!cameraReady) {
    return false;
  }

  return true;
}

void processCameraTracking(uint32_t now) {
  static uint32_t lastCaptureMs = 0;
  static uint32_t lastLogMs = 0;
  static uint32_t lastFailureLogMs = 0;

  if (!shouldRunTrackingNow(now) || now - lastCaptureMs < TRACK_CAPTURE_INTERVAL_MS) {
    return;
  }
  lastCaptureMs = now;

  camera_fb_t* fb = esp_camera_fb_get();
  if (fb == nullptr) {
    if (now - lastFailureLogMs >= 1000) {
      lastFailureLogMs = now;
      Serial.println("[CAM] frame capture failed");
    }
    return;
  }

  dl::detect::result_t bestFace;
  size_t faceCount = 0;
  const bool foundFace = detectFace(fb, bestFace, faceCount);

  if (foundFace) {
    updateTrackState(bestFace, fb->width, fb->height);
  } else if (g_track.hasFace && (now - g_track.lastSeenMs > FACE_HOLD_MS)) {
    g_track.hasFace = false;
    g_track.score = 0.0f;
    g_track.sizeNorm = 0.0f;
    g_track.missedFrames = 0;
    strncpy(g_track.source, "none", sizeof(g_track.source) - 1);
    g_track.source[sizeof(g_track.source) - 1] = '\0';
  } else if (g_track.hasFace && g_track.missedFrames < 255) {
    g_track.missedFrames++;
  }

  const bool trackingVisible = g_track.hasFace;
  const float trackingConfidence = trackingVisible ? g_track.score : 0.0f;
  sendTrackUdpPacket(now, trackingVisible, trackingConfidence);

  if (now - lastLogMs >= 1000) {
    lastLogMs = now;
    if (trackingVisible) {
      Serial.printf("[TRACK] src=%s face=%d faces=%u score=%.2f norm=(%.2f,%.2f) size=%.2f miss=%u\n",
                    g_track.source,
                    foundFace ? 1 : 0,
                    static_cast<unsigned>(faceCount),
                    g_track.score,
                    g_track.cxNorm,
                    g_track.cyNorm,
                    g_track.sizeNorm,
                    static_cast<unsigned>(g_track.missedFrames));
    } else {
      Serial.printf("[TRACK] src=none face=%d faces=%u state=%s holdAge=%lu miss=%u score=%.2f\n",
                    foundFace ? 1 : 0,
                    static_cast<unsigned>(faceCount),
                    g_track.hasFace ? "hold" : "search",
                    g_track.hasFace ? static_cast<unsigned long>(now - g_track.lastSeenMs) : 0UL,
                    static_cast<unsigned>(g_track.missedFrames),
                    g_track.score);
    }
  }

  esp_camera_fb_return(fb);
}
#endif

void audioTask(void*) {
  while (true) {
    maintainConnectivityState();
    ensureWiFi();

    int16_t pcm[CHUNK_SAMPLES];
    size_t samplesRead = 0;
    uint32_t avgAbs = 0;
    if (readMicFrame(pcm, samplesRead, avgAbs)) {
      processVadFrame(pcm, samplesRead, avgAbs);
    } else {
      vTaskDelay(pdMS_TO_TICKS(2));
    }
  }
}

void networkTask(void*) {
  uint32_t lastLedOffMs = 0;
  while (true) {
    const uint32_t now = millis();
    if (now - lastLedOffMs >= EYE_LED_OFF_REFRESH_MS) {
      lastLedOffMs = now;
      forceEyeLedOff();
    }

    maintainConnectivityState();
    ensureWiFi();

    if (WiFi.status() == WL_CONNECTED && tryLockWebSocket()) {
      if (wsReconnectRequested) {
        webSocket.disconnect();
        wsReconnectRequested = false;
      }
      ensureWebSocket();
      webSocket.loop();
      unlockWebSocket();
    }

    vTaskDelay(pdMS_TO_TICKS(1));
  }
}

#if ENABLE_CAMERA_TRACKING
void trackingTask(void*) {
  while (true) {
    processCameraTracking(millis());
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}
#endif

void setup() {
  Serial.begin(115200);
  delay(800);
  forceEyeLedOff();
  Serial.println();
  Serial.println("ESP32-S3-EYE live sender starting...");
  Serial.printf("[Heap] internal=%u psram=%s freePsram=%u\n",
                static_cast<unsigned>(ESP.getFreeHeap()),
                psramFound() ? "yes" : "no",
                static_cast<unsigned>(ESP.getFreePsram()));

  setupMic();
#if ENABLE_CAMERA_TRACKING
  cameraReady = setupCamera();
  setupTrackUdp();
#endif
  resetVadState();
  wsMutex = xSemaphoreCreateMutex();
  if (!wsMutex) {
    Serial.println("[TASK] ws mutex create failed");
  }

  BaseType_t audioTaskOk = xTaskCreatePinnedToCore(
      audioTask,
      "AudioTask",
      8192,
      nullptr,
      3,
      nullptr,
      1);
  BaseType_t networkTaskOk = xTaskCreatePinnedToCore(
      networkTask,
      "NetworkTask",
      6144,
      nullptr,
      4,
      nullptr,
      0);
#if ENABLE_CAMERA_TRACKING
  BaseType_t trackingTaskOk = xTaskCreatePinnedToCore(
      trackingTask,
      "TrackingTask",
      16384,
      nullptr,
      1,
      nullptr,
      0);

  Serial.printf("[TASK] audio=%s network=%s tracking=%s\n",
                audioTaskOk == pdPASS ? "ok" : "fail",
                networkTaskOk == pdPASS ? "ok" : "fail",
                trackingTaskOk == pdPASS ? "ok" : "fail");
#endif
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(1000));
}
