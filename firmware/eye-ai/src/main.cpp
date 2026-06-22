#include <Arduino.h>
#include <WiFi.h>
#include <WebSocketsClient.h>
#include <driver/i2s.h>

// ============================================================
// ESP32-S3-EYE onboard mic pins.
// Source: Espressif ESP32-S3-EYE-MB v2.2 schematic.
// No external wiring needed:
//   DMIC_I2S_SCK -> GPIO41
//   DMIC_I2S_WS  -> GPIO42
//   DMIC_I2S_SDO -> GPIO2
// ============================================================
#define EYE_MIC_I2S_PORT I2S_NUM_0
#define EYE_MIC_SCK 41
#define EYE_MIC_WS 42
#define EYE_MIC_SD 2
#define EYE_MIC_CHANNEL_FORMAT I2S_CHANNEL_FMT_ONLY_LEFT

// ============================================================
// Backend path:
//   /ws/mascobot/live/eye/:sessionId/:deviceId
// OpenAI Realtime PCM expects 24 kHz mono audio.
// ============================================================
const char* WIFI_SSID = "BiBo FPT";
const char* WIFI_PASSWORD = "huynhdankhuong1";
const char* WS_HOST = "192.168.1.48";
constexpr uint16_t WS_PORT = 5001;
const char* SESSION_ID = "live-test-01";
const char* DEVICE_ID = "eye-01";

constexpr uint32_t SAMPLE_RATE_HZ = 24000;
constexpr uint16_t CHUNK_SAMPLES = 384;   // ~16 ms at 24 kHz
constexpr uint16_t PCM_SHIFT = 14;        // 32-bit mic slot -> int16 output
constexpr uint32_t WIFI_RETRY_MS = 5000;
constexpr uint32_t WS_RETRY_MS = 2000;

// Original Mascobot local VAC/VAD shape.
constexpr uint32_t VAD_THRESHOLD = 500;
constexpr uint8_t VAD_PRE_ROLL = 10;       // ~160 ms
constexpr uint16_t VAD_SILENCE_FRAMES = 50; // ~800 ms
constexpr uint16_t VAD_MAX_FRAMES = 375;    // ~6 s

enum VadState {
  VAD_IDLE,
  VAD_RECORDING,
};

WebSocketsClient webSocket;
bool wsConnected = false;
bool inputMuted = false;
uint32_t lastWifiAttemptMs = 0;
uint32_t lastWsAttemptMs = 0;
VadState vadState = VAD_IDLE;
uint16_t recFrames = 0;
uint16_t silenceCount = 0;
uint16_t speechFrames = 0;
uint16_t preRollHead = 0;
int16_t preRoll[VAD_PRE_ROLL][CHUNK_SAMPLES];
size_t preRollSamples[VAD_PRE_ROLL] = {0};

String livePath() {
  return String("/ws/mascobot/live/eye/") + SESSION_ID + "/" + DEVICE_ID;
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

void ensureWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    return;
  }
  if (millis() - lastWifiAttemptMs < WIFI_RETRY_MS) {
    return;
  }

  lastWifiAttemptMs = millis();
  Serial.printf("[WiFi] Connecting to %s\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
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
      inputMuted = false;
      resetVadState();
      Serial.printf("[WS] Connected to %s\n", payload ? reinterpret_cast<const char*>(payload) : "(unknown)");
      break;
    case WStype_DISCONNECTED:
      wsConnected = false;
      inputMuted = false;
      resetVadState();
      Serial.println("[WS] Disconnected");
      break;
    case WStype_TEXT:
      Serial.printf("[WS] Text: %.*s\n", static_cast<int>(length), payload ? reinterpret_cast<const char*>(payload) : "");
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
  Serial.printf("[WS] Connecting ws://%s:%u%s\n", WS_HOST, WS_PORT, livePath().c_str());
  webSocket.begin(WS_HOST, WS_PORT, livePath().c_str());
  webSocket.onEvent(onWebSocketEvent);
  webSocket.setReconnectInterval(2000);
  webSocket.enableHeartbeat(15000, 3000, 2);
}

bool readMicFrame(int16_t* pcm, size_t& samplesRead, uint32_t& avgAbs) {
  int32_t raw[CHUNK_SAMPLES];
  size_t bytesRead = 0;
  const esp_err_t err = i2s_read(
      EYE_MIC_I2S_PORT,
      raw,
      sizeof(raw),
      &bytesRead,
      pdMS_TO_TICKS(1000));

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

  webSocket.sendBIN(reinterpret_cast<const uint8_t*>(pcm), samplesRead * sizeof(int16_t));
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

void setup() {
  Serial.begin(115200);
  delay(800);
  Serial.println();
  Serial.println("ESP32-S3-EYE OpenAI live sender starting...");
  Serial.printf("[Heap] internal=%u psram=%s freePsram=%u\n",
                static_cast<unsigned>(ESP.getFreeHeap()),
                psramFound() ? "yes" : "no",
                static_cast<unsigned>(ESP.getFreePsram()));

  setupMic();
  resetVadState();
  ensureWiFi();
}

void loop() {
  ensureWiFi();
  ensureWebSocket();
  webSocket.loop();

  int16_t pcm[CHUNK_SAMPLES];
  size_t samplesRead = 0;
  uint32_t avgAbs = 0;
  if (readMicFrame(pcm, samplesRead, avgAbs)) {
    processVadFrame(pcm, samplesRead, avgAbs);
  } else {
    delay(5);
  }
}
