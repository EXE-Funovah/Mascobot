#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>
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

// If audio is near-silent, try I2S_CHANNEL_FMT_ONLY_RIGHT.
#define EYE_MIC_CHANNEL_FORMAT I2S_CHANNEL_FMT_ONLY_LEFT

// ============================================================
// Configure these before upload.
// Backend URL should point to Mascoteach-AI-Service running the
// Mascobot module:
//   POST /api/v1/mascobot/eye/:deviceId/audio
// Example LAN URL:
//   http://192.168.1.23:5001/api/v1/mascobot/eye/eye-01/audio
// ============================================================
const char* WIFI_SSID = "BiBo FPT";
const char* WIFI_PASSWORD = "huynhdankhuong1";
const char* DEVICE_ID = "eye-01";
const char* BACKEND_AUDIO_URL = "http://192.168.1.42:5001/api/v1/mascobot/eye/eye-01/audio";

constexpr uint32_t SAMPLE_RATE_HZ = 16000;
constexpr uint16_t BITS_PER_SAMPLE = 16;
constexpr uint16_t CHANNELS = 1;
constexpr uint32_t RECORD_MS = 2500;
constexpr size_t I2S_READ_FRAMES = 256;

bool uploadedOnce = false;

void writeLE16(uint8_t* out, uint16_t value) {
  out[0] = value & 0xFF;
  out[1] = (value >> 8) & 0xFF;
}

void writeLE32(uint8_t* out, uint32_t value) {
  out[0] = value & 0xFF;
  out[1] = (value >> 8) & 0xFF;
  out[2] = (value >> 16) & 0xFF;
  out[3] = (value >> 24) & 0xFF;
}

void writeWavHeader(uint8_t* wav, uint32_t pcmBytes) {
  memcpy(wav + 0, "RIFF", 4);
  writeLE32(wav + 4, 36 + pcmBytes);
  memcpy(wav + 8, "WAVE", 4);

  memcpy(wav + 12, "fmt ", 4);
  writeLE32(wav + 16, 16);
  writeLE16(wav + 20, 1); // PCM
  writeLE16(wav + 22, CHANNELS);
  writeLE32(wav + 24, SAMPLE_RATE_HZ);
  writeLE32(wav + 28, SAMPLE_RATE_HZ * CHANNELS * (BITS_PER_SAMPLE / 8));
  writeLE16(wav + 32, CHANNELS * (BITS_PER_SAMPLE / 8));
  writeLE16(wav + 34, BITS_PER_SAMPLE);

  memcpy(wav + 36, "data", 4);
  writeLE32(wav + 40, pcmBytes);
}

String base64Encode(const uint8_t* data, size_t len) {
  static const char alphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

  String out;
  out.reserve(((len + 2) / 3) * 4);

  for (size_t i = 0; i < len; i += 3) {
    const uint32_t a = data[i];
    const uint32_t b = (i + 1 < len) ? data[i + 1] : 0;
    const uint32_t c = (i + 2 < len) ? data[i + 2] : 0;
    const uint32_t triple = (a << 16) | (b << 8) | c;

    out += alphabet[(triple >> 18) & 0x3F];
    out += alphabet[(triple >> 12) & 0x3F];
    out += (i + 1 < len) ? alphabet[(triple >> 6) & 0x3F] : '=';
    out += (i + 2 < len) ? alphabet[triple & 0x3F] : '=';
  }

  return out;
}

size_t base64EncodedLength(size_t len) {
  return ((len + 2) / 3) * 4;
}

bool parseHttpUrl(const char* url, String& host, uint16_t& port, String& path) {
  String value(url);
  const String prefix = "http://";
  if (!value.startsWith(prefix)) {
    Serial.println("[HTTP] Only http:// URLs are supported by this test firmware");
    return false;
  }

  value.remove(0, prefix.length());
  const int slashIndex = value.indexOf('/');
  if (slashIndex < 0) {
    Serial.println("[HTTP] URL path is missing");
    return false;
  }

  String hostPort = value.substring(0, slashIndex);
  path = value.substring(slashIndex);
  port = 80;

  const int colonIndex = hostPort.indexOf(':');
  if (colonIndex >= 0) {
    host = hostPort.substring(0, colonIndex);
    port = static_cast<uint16_t>(hostPort.substring(colonIndex + 1).toInt());
  } else {
    host = hostPort;
  }

  if (host.length() == 0 || port == 0 || path.length() == 0) {
    Serial.println("[HTTP] URL parse failed");
    return false;
  }

  return true;
}

void writeBase64ToClient(WiFiClient& client, const uint8_t* data, size_t len) {
  static const char alphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char out[4];

  for (size_t i = 0; i < len; i += 3) {
    const uint32_t a = data[i];
    const uint32_t b = (i + 1 < len) ? data[i + 1] : 0;
    const uint32_t c = (i + 2 < len) ? data[i + 2] : 0;
    const uint32_t triple = (a << 16) | (b << 8) | c;

    out[0] = alphabet[(triple >> 18) & 0x3F];
    out[1] = alphabet[(triple >> 12) & 0x3F];
    out[2] = (i + 1 < len) ? alphabet[(triple >> 6) & 0x3F] : '=';
    out[3] = (i + 2 < len) ? alphabet[triple & 0x3F] : '=';
    client.write(reinterpret_cast<const uint8_t*>(out), sizeof(out));
  }
}

bool looksConfigured() {
  return strcmp(WIFI_SSID, "YOUR_WIFI_SSID") != 0 &&
         strcmp(WIFI_PASSWORD, "YOUR_WIFI_PASSWORD") != 0 &&
         strstr(BACKEND_AUDIO_URL, "192.168.1.23") == nullptr;
}

void connectWiFi() {
  Serial.printf("[WiFi] Connecting to %s\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  const uint32_t startMs = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startMs < 20000) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[WiFi] Connected. IP=%s RSSI=%d\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  } else {
    Serial.println("[WiFi] Failed to connect within timeout");
  }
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
      .dma_buf_len = 256,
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
  Serial.printf("[I2S] ESP32-S3-EYE mic ready: SCK=%d WS=%d SD=%d rate=%lu\n",
                EYE_MIC_SCK, EYE_MIC_WS, EYE_MIC_SD, SAMPLE_RATE_HZ);
  return true;
}

uint8_t* allocateWavBuffer(size_t bytes) {
  uint8_t* buffer = nullptr;

  if (psramFound()) {
    buffer = static_cast<uint8_t*>(ps_malloc(bytes));
  }
  if (!buffer) {
    buffer = static_cast<uint8_t*>(malloc(bytes));
  }

  return buffer;
}

uint8_t* recordWav(size_t& wavBytesOut, uint32_t& avgAbsOut) {
  const uint32_t totalFrames = (SAMPLE_RATE_HZ * RECORD_MS) / 1000;
  const uint32_t pcmBytes = totalFrames * sizeof(int16_t);
  const size_t wavBytes = 44 + pcmBytes;

  uint8_t* wav = allocateWavBuffer(wavBytes);
  if (!wav) {
    Serial.printf("[REC] Failed to allocate %u bytes\n", (unsigned)wavBytes);
    wavBytesOut = 0;
    avgAbsOut = 0;
    return nullptr;
  }

  writeWavHeader(wav, pcmBytes);

  int32_t raw[I2S_READ_FRAMES];
  int16_t* pcm = reinterpret_cast<int16_t*>(wav + 44);
  uint32_t framesWritten = 0;
  uint64_t sumAbs = 0;

  Serial.printf("[REC] Recording %lu ms...\n", RECORD_MS);

  while (framesWritten < totalFrames) {
    const uint32_t framesWanted = min<uint32_t>(I2S_READ_FRAMES, totalFrames - framesWritten);
    size_t bytesRead = 0;
    const esp_err_t err = i2s_read(
        EYE_MIC_I2S_PORT,
        raw,
        framesWanted * sizeof(int32_t),
        &bytesRead,
        pdMS_TO_TICKS(1000));

    if (err != ESP_OK || bytesRead == 0) {
      Serial.printf("[REC] i2s_read failed err=%d bytes=%u\n", err, (unsigned)bytesRead);
      free(wav);
      wavBytesOut = 0;
      avgAbsOut = 0;
      return nullptr;
    }

    const uint32_t framesRead = bytesRead / sizeof(int32_t);
    for (uint32_t i = 0; i < framesRead && framesWritten < totalFrames; i++) {
      // Many I2S MEMS mics output 24-bit data left-aligned in a 32-bit slot.
      const int16_t sample = static_cast<int16_t>(raw[i] >> 14);
      pcm[framesWritten++] = sample;
      sumAbs += abs(sample);
    }
  }

  wavBytesOut = wavBytes;
  avgAbsOut = framesWritten > 0 ? static_cast<uint32_t>(sumAbs / framesWritten) : 0;
  Serial.printf("[REC] Done. wav=%u bytes avgAbs=%lu\n", (unsigned)wavBytesOut, avgAbsOut);
  return wav;
}

bool uploadWav(const uint8_t* wav, size_t wavBytes, uint32_t avgAbs) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[HTTP] Wi-Fi not connected; skipping upload");
    return false;
  }

  String host;
  String path;
  uint16_t port = 80;
  if (!parseHttpUrl(BACKEND_AUDIO_URL, host, port, path)) {
    return false;
  }

  const String prefix =
      String("{\"deviceId\":\"") + DEVICE_ID +
      "\",\"contentType\":\"audio/wav\",\"sampleRateHz\":" + SAMPLE_RATE_HZ +
      ",\"durationMs\":" + RECORD_MS +
      ",\"avgAbs\":" + avgAbs +
      ",\"audioBase64\":\"";
  const String suffix = "\"}";
  const size_t contentLength = prefix.length() + base64EncodedLength(wavBytes) + suffix.length();

  WiFiClient client;
  Serial.printf("[HTTP] POST %s:%u%s contentLength=%u wav=%u\n",
                host.c_str(),
                port,
                path.c_str(),
                (unsigned)contentLength,
                (unsigned)wavBytes);

  if (!client.connect(host.c_str(), port)) {
    Serial.println("[HTTP] TCP connect failed");
    return false;
  }

  client.printf("POST %s HTTP/1.1\r\n", path.c_str());
  client.printf("Host: %s:%u\r\n", host.c_str(), port);
  client.print("Content-Type: application/json\r\n");
  client.printf("Content-Length: %u\r\n", (unsigned)contentLength);
  client.print("Connection: close\r\n\r\n");
  client.print(prefix);
  writeBase64ToClient(client, wav, wavBytes);
  client.print(suffix);

  const uint32_t startMs = millis();
  while (client.connected() && !client.available() && millis() - startMs < 10000) {
    delay(10);
  }

  String statusLine = client.readStringUntil('\n');
  statusLine.trim();
  int status = 0;
  if (statusLine.startsWith("HTTP/1.1 ") || statusLine.startsWith("HTTP/1.0 ")) {
    status = statusLine.substring(9, 12).toInt();
  }

  String response;
  while (client.available()) {
    response += client.readString();
  }
  client.stop();

  Serial.printf("[HTTP] status=%d\n", status);
  if (response.length() > 0) {
    Serial.println("[HTTP] response:");
    Serial.println(response);
  }

  return status >= 200 && status < 300;
}

void recordAndUpload() {
  size_t wavBytes = 0;
  uint32_t avgAbs = 0;
  uint8_t* wav = recordWav(wavBytes, avgAbs);
  if (!wav) {
    return;
  }

  if (avgAbs < 10) {
    Serial.println("[REC] Warning: signal is very low. If always silent, try I2S_CHANNEL_FMT_ONLY_RIGHT.");
  }

  uploadWav(wav, wavBytes, avgAbs);
  free(wav);
}

void setup() {
  Serial.begin(115200);
  delay(800);
  Serial.println();
  Serial.println("ESP32-S3-EYE Mascobot mic test starting...");
  Serial.printf("[Heap] internal=%u psram=%s freePsram=%u\n",
                (unsigned)ESP.getFreeHeap(),
                psramFound() ? "yes" : "no",
                (unsigned)ESP.getFreePsram());

  setupMic();

  if (!looksConfigured()) {
    Serial.println("[Config] Edit WIFI_SSID, WIFI_PASSWORD, and BACKEND_AUDIO_URL before upload.");
    Serial.println("[Config] Mic still records locally, but upload is disabled until configured.");
  } else {
    connectWiFi();
  }

  Serial.println("[Control] Type 'r' in serial monitor to record/upload once.");
}

void loop() {
  if (!uploadedOnce && looksConfigured() && WiFi.status() == WL_CONNECTED) {
    uploadedOnce = true;
    delay(1000);
    recordAndUpload();
  }

  while (Serial.available() > 0) {
    const char c = static_cast<char>(Serial.read());
    if (c == 'r' || c == 'R') {
      recordAndUpload();
    }
  }

  delay(50);
}
