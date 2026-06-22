#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WebSocketsClient.h>
#include <driver/i2s.h>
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
constexpr const char* LIVE_WS_HOST = "192.168.1.48";
constexpr uint16_t LIVE_WS_PORT = 5001;
constexpr const char* LIVE_SESSION_ID = "live-test-01";
constexpr uint32_t LIVE_STREAM_TIMEOUT_MS = 250;
constexpr uint32_t LIVE_SAMPLE_RATE = 24000;
constexpr size_t LIVE_AUDIO_QUEUE_CAPACITY = 24;
constexpr size_t LIVE_AUDIO_QUEUE_MAX_BYTES = 4096;
constexpr size_t LIVE_AUDIO_PREBUFFER_CHUNKS = 4;

#define TFT_CS    9
#define TFT_DC    11
#define TFT_RST   10
#define TFT_SCK   13
#define TFT_MOSI  12
#define TFT_MISO  -1

#define SPK_DOUT 5
#define SPK_BCLK 6
#define SPK_LRC  7

SPIClass tftSPI(HSPI);
Adafruit_ILI9341 tft(&tftSPI, TFT_DC, TFT_CS, TFT_RST);

constexpr int MOUTH_X = 135;
constexpr int MOUTH_Y = 145;
constexpr int MOUTH_W = 50;
constexpr int MOUTH_H = 33;
GFXcanvas16 mouthCanvas(MOUTH_W, MOUTH_H);

constexpr uint16_t BLACK = ILI9341_BLACK;
constexpr uint16_t PANEL = 0x0028;
constexpr uint16_t GRID = 0x08A7;
constexpr uint16_t PATCH = 0x2A6D;
constexpr uint16_t PATCH_DARK = 0x194A;
constexpr uint16_t CREAM = 0xF73A;
constexpr uint16_t WHITE = ILI9341_WHITE;
constexpr uint16_t NOSE = 0x194A;
constexpr uint16_t MOUTH = 0x0804;

constexpr int EYE_OPEN_HEIGHT = 44;
constexpr int EYE_CLOSED_HEIGHT = 5;

bool blinking = false;
uint32_t blinkStartMs = 0;
uint32_t nextBlinkMs = 0;
uint32_t lastFrameMs = 0;
int lastEyeHeight = -1;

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
bool liveSocketConnected = false;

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

uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

int smoothStepHeight(uint32_t elapsed, uint32_t duration, int from, int to) {
  if (elapsed >= duration) {
    return to;
  }

  const float x = (float)elapsed / (float)duration;
  const float eased = x * x * (3.0f - 2.0f * x);
  return from + (int)((to - from) * eased);
}

bool muzzleSpanAtY(int y, int &skipX0, int &skipX1) {
  constexpr int mx = 160;
  constexpr int my = 155;
  constexpr int rx = 41;
  constexpr int ry = 34;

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

void drawDecorDots() {
  for (int y = 25; y < 215; y += 6) {
    for (int x = 25; x < 295; x += 6) {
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
  tft.fillScreen(BLACK);
  tft.fillRoundRect(5, 5, 310, 230, 34, BLACK);
  tft.drawRoundRect(7, 7, 306, 226, 32, rgb565(10, 45, 70));
  tft.fillRoundRect(17, 18, 286, 204, 25, PANEL);
  drawDecorDots();
}

void drawBearPatches() {
  tft.fillCircle(112, 58, 15, PATCH);
  tft.fillCircle(208, 58, 15, PATCH);

  tft.fillRoundRect(57, 66, 96, 114, 48, PATCH);
  tft.fillRoundRect(167, 66, 96, 114, 48, PATCH);
  tft.drawRoundRect(57, 66, 96, 114, 48, PATCH_DARK);
  tft.drawRoundRect(167, 66, 96, 114, 48, PATCH_DARK);
}

void drawEye(int ex, int ey, int pupilOffset, int openHeight) {
  fillEllipseAvoidMuzzle(ex, ey, 25, 30, PATCH);

  if (openHeight <= EYE_CLOSED_HEIGHT + 1) {
    tft.fillRoundRect(ex - 19, ey - 3, 38, 6, 3, PATCH_DARK);
    return;
  }

  const int h = constrain(openHeight, EYE_CLOSED_HEIGHT, EYE_OPEN_HEIGHT);
  fillEllipseAvoidMuzzle(ex, ey, 22, max(3, h / 2), WHITE);

  if (h > 24) {
    const int pupilR = map(h, 24, EYE_OPEN_HEIGHT, 7, 14);
    const int px = ex + pupilOffset;
    const int py = ey + 2;

    fillEllipseAvoidMuzzle(px, py, pupilR, pupilR, BLACK);
    const int shineR = max(2, pupilR / 4);
    fillEllipseAvoidMuzzle(px - pupilR / 3, py - pupilR / 3, shineR, shineR, WHITE);
  }
}

void drawMuzzleAndMouth() {
  tft.fillRoundRect(119, 121, 82, 68, 34, CREAM);
  tft.drawRoundRect(119, 121, 82, 68, 34, rgb565(225, 210, 175));

  tft.fillRoundRect(146, 126, 28, 17, 9, NOSE);
  tft.fillCircle(160, 134, 10, NOSE);
}

void drawClosedMouth() {
  drawCubicCurve(160, 152, 157, 163, 148, 163, 143, 153, MOUTH, 3);
  drawCubicCurve(160, 152, 163, 163, 172, 163, 177, 153, MOUTH, 3);
  tft.fillCircle(160, 152, 2, MOUTH);
}

void drawOpenMouth() {
  tft.fillRoundRect(142, 148, 36, 27, 13, MOUTH);
  tft.fillRoundRect(150, 164, 20, 9, 5, rgb565(235, 80, 75));
  tft.fillRoundRect(149, 148, 22, 5, 3, WHITE);
}

void drawOpenMouthLevel(int level) {
  const int h = map(constrain(level, 1, 100), 1, 100, 7, 28);
  const int w = map(constrain(level, 1, 100), 1, 100, 18, 38);
  const int cx = 160;
  const int cy = 161;
  const int x = cx - w / 2;
  const int y = cy - h / 2;

  tft.fillRoundRect(x, y, w, h, min(w, h) / 2, MOUTH);

  if (h > 16) {
    tft.fillRoundRect(cx - 10, y, 20, 5, 3, WHITE);
  }

  if (h > 20) {
    tft.fillRoundRect(cx - 10, y + h - 8, 20, 7, 4, rgb565(235, 80, 75));
  }
}

void drawClosedMouthOnCanvas() {
  drawCubicCurveOn(mouthCanvas, 25, 7, 22, 18, 13, 18, 8, 8, MOUTH, 3);
  drawCubicCurveOn(mouthCanvas, 25, 7, 28, 18, 37, 18, 42, 8, MOUTH, 3);
  mouthCanvas.fillCircle(25, 7, 2, MOUTH);
}

void drawOpenMouthLevelOnCanvas(int level) {
  const int h = map(constrain(level, 1, 100), 1, 100, 7, 28);
  const int w = map(constrain(level, 1, 100), 1, 100, 18, 38);
  const int cx = 25;
  const int cy = 16;
  const int x = cx - w / 2;
  const int y = cy - h / 2;

  mouthCanvas.fillRoundRect(x, y, w, h, min(w, h) / 2, MOUTH);

  if (h > 16) {
    mouthCanvas.fillRoundRect(cx - 10, y, 20, 5, 3, WHITE);
  }

  if (h > 20) {
    mouthCanvas.fillRoundRect(cx - 10, y + h - 8, 20, 7, 4, rgb565(235, 80, 75));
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
  tft.drawRGBBitmap(MOUTH_X, MOUTH_Y, mouthCanvas.getBuffer(), MOUTH_W, MOUTH_H);
}

void drawCheeks() {
  tft.fillRoundRect(74, 151, 6, 17, 3, WHITE);
  tft.fillRoundRect(87, 149, 6, 17, 3, WHITE);
  tft.fillRoundRect(228, 149, 6, 17, 3, WHITE);
  tft.fillRoundRect(241, 151, 6, 17, 3, WHITE);
}

void drawStaticBearFace() {
  drawBearPatches();
  drawMuzzleAndMouth();
  drawClosedMouth();
  drawCheeks();
}

void drawBlinkFrame(int eyeHeight) {
  drawEye(117, 112, 8, eyeHeight);
  drawEye(203, 112, -8, eyeHeight);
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
  } else {
    backendReady = false;
    Serial.println("[WiFi] Connect timeout; backend polling disabled until reconnect.");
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

  if (liveAudioQueueCount >= LIVE_AUDIO_QUEUE_CAPACITY) {
    Serial.println("[LIVE] Drop chunk queue full");
    return;
  }

  LiveAudioChunk& slot = liveAudioQueue[liveAudioQueueTail];
  memcpy(slot.data, payload, length);
  slot.length = length;
  liveAudioQueueTail = (liveAudioQueueTail + 1) % LIVE_AUDIO_QUEUE_CAPACITY;
  liveAudioQueueCount++;
}

void resetLiveAudioQueue() {
  liveAudioQueueHead = 0;
  liveAudioQueueTail = 0;
  liveAudioQueueCount = 0;
  livePlaybackPrimed = false;
  for (size_t i = 0; i < LIVE_AUDIO_QUEUE_CAPACITY; i++) {
    liveAudioQueue[i].length = 0;
  }
}

void drainLiveAudioQueue() {
  if (liveAudioQueueCount == 0) {
    livePlaybackPrimed = false;
    return;
  }

  if (!livePlaybackPrimed) {
    if (liveAudioQueueCount < LIVE_AUDIO_PREBUFFER_CHUNKS) {
      return;
    }
    livePlaybackPrimed = true;
  }

  LiveAudioChunk& slot = liveAudioQueue[liveAudioQueueHead];
  playLivePcmChunk(slot.data, slot.length);
  slot.length = 0;
  liveAudioQueueHead = (liveAudioQueueHead + 1) % LIVE_AUDIO_QUEUE_CAPACITY;
  liveAudioQueueCount--;
}

void onLiveSocketEvent(WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED:
      liveSocketConnected = true;
      backendReady = true;
      resetLiveAudioQueue();
      setSpeakerSampleRate(LIVE_SAMPLE_RATE);
      Serial.printf("[LIVE] Connected to %s\n",
                    payload ? reinterpret_cast<const char*>(payload) : "(unknown)");
      break;
    case WStype_DISCONNECTED:
      liveSocketConnected = false;
      backendSpeaking = false;
      mouthLevel = 0;
      resetLiveAudioQueue();
      Serial.println("[LIVE] Disconnected");
      break;
    case WStype_TEXT:
      Serial.printf("[LIVE] Text: %.*s\n", static_cast<int>(length),
                    payload ? reinterpret_cast<const char*>(payload) : "");
      break;
    case WStype_BIN:
      enqueueLivePcmChunk(payload, length);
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

  Serial.printf("[LIVE] Connecting ws://%s:%u%s\n", LIVE_WS_HOST, LIVE_WS_PORT, liveMainPath().c_str());
  liveSocket.begin(LIVE_WS_HOST, LIVE_WS_PORT, liveMainPath().c_str());
  liveSocket.onEvent(onLiveSocketEvent);
  liveSocket.setReconnectInterval(2000);
  liveSocket.enableHeartbeat(15000, 3000, 2);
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
      if (WiFi.status() != WL_CONNECTED) {
        backendReady = false;
        connectWiFi();
      }

      if (backendReady) {
        ensureLiveSocket();
        liveSocket.loop();
        drainLiveAudioQueue();
      }

      if (backendSpeaking && (millis() - lastLiveChunkMs > LIVE_STREAM_TIMEOUT_MS)) {
        backendSpeaking = false;
        mouthLevel = 0;
        resetLiveAudioQueue();
      }

      vTaskDelay(pdMS_TO_TICKS(5));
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

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("Mascobot bear face starting...");

  tftSPI.begin(TFT_SCK, TFT_MISO, TFT_MOSI, TFT_CS);
  tft.begin(40000000);
  tft.setRotation(1); // Landscape: 320x240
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
  drawBlinkFrame(EYE_OPEN_HEIGHT);

  nextBlinkMs = millis() + 1000;
  nextBeepMs = millis() + 500;

  if ((ENABLE_BACKEND_LIVE_STREAM || ENABLE_BACKEND_COMMANDS || ENABLE_WAV_FILE_PLAYBACK || ENABLE_CONTINUOUS_BEEP) && speakerReady) {
    xTaskCreatePinnedToCore(speakerTask, "SpeakerTask", 8192, nullptr, 1, nullptr, 0);
  }
}

void loop() {
  const uint32_t now = millis();
  setMouthLevel(mouthLevel);

  if (!blinking && now >= nextBlinkMs) {
    startBlink();
  }

  if (now - lastFrameMs >= 16) {
    lastFrameMs = now;
    const int eyeHeight = currentBlinkHeight();
    if (eyeHeight != lastEyeHeight) {
      lastEyeHeight = eyeHeight;
      drawBlinkFrame(eyeHeight);
    }
  }
}
