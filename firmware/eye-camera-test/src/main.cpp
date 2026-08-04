#include <Arduino.h>
#include <list>
#include <vector>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WebServer.h>
#include "esp_camera.h"
#include "driver/spi_master.h"
#include "img_converters.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "human_face_detect_msr01.hpp"
#include "human_face_detect_mnp01.hpp"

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

constexpr int LCD_SCLK_GPIO_NUM = 21;
constexpr int LCD_MOSI_GPIO_NUM = 47;
constexpr int LCD_DC_GPIO_NUM = 43;
constexpr int LCD_CS_GPIO_NUM = 44;
constexpr int LCD_BL_GPIO_NUM = 48;
constexpr int LCD_RST_GPIO_NUM = -1;
constexpr int LCD_WIDTH = 240;
constexpr int LCD_HEIGHT = 240;
constexpr uint32_t LCD_PIXEL_CLOCK_HZ = 10 * 1000 * 1000;
constexpr uint8_t LCD_BL_ON_LEVEL = LOW;
constexpr uint8_t LCD_BL_OFF_LEVEL = HIGH;

constexpr framesize_t CAMERA_FRAME_SIZE = FRAMESIZE_QVGA;
constexpr pixformat_t CAMERA_PIXEL_FORMAT = PIXFORMAT_RGB565;
constexpr int CAMERA_JPEG_QUALITY = 12;
constexpr int CAMERA_FB_COUNT_WITH_PSRAM = 1;
constexpr int CAMERA_FB_COUNT_NO_PSRAM = 1;
constexpr uint32_t FRAME_LOG_INTERVAL_MS = 1000;
constexpr float TRACK_SMOOTH_ALPHA = 0.35f;
constexpr uint32_t FACE_HOLD_MS = 700;
constexpr uint32_t LOOP_DELAY_MS = 10;
constexpr uint32_t CAMERA_XCLK_HZ = 10000000;
constexpr uint32_t WIFI_LOG_INTERVAL_MS = 5000;
constexpr uint8_t PREVIEW_JPEG_QUALITY = 70;
constexpr uint16_t TRACK_UDP_TARGET_PORT = 4210;
constexpr uint32_t TRACK_UDP_SEND_INTERVAL_MS = 33;
constexpr uint32_t TRACK_UDP_LOG_INTERVAL_MS = 1000;

const char* WIFI_SSID = "BiBo FPT";
const char* WIFI_PASSWORD = "huynhdankhuong1";
const IPAddress TRACK_UDP_TARGET_IP(192, 168, 1, 50);  // main-face-speaker fixed IP

HumanFaceDetectMSR01 g_stage1(0.08F, 0.35F, 10, 0.18F);
HumanFaceDetectMNP01 g_stage2(0.35F, 0.20F, 5);

struct TrackState {
  bool hasFace = false;
  float cxNorm = 0.0f;
  float cyNorm = 0.0f;
  float sizeNorm = 0.0f;
  float score = 0.0f;
  uint32_t lastSeenMs = 0;
};

TrackState g_track;
esp_lcd_panel_io_handle_t g_lcdIo = nullptr;
esp_lcd_panel_handle_t g_lcdPanel = nullptr;
uint16_t g_lcdLineBuffer[LCD_WIDTH];
WebServer g_server(80);
WiFiUDP g_trackUdp;

struct JpegChunkContext {
  WebServer* server = nullptr;
  size_t bytesSent = 0;
};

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
  const bool hasPsram = psramFound();

  Serial.printf("[CAM] PSRAM: %s\n", hasPsram ? "yes" : "no");
  Serial.printf("[CAM] frame_size=%d pixel_format=%d jpeg_quality=%d fb_count=%d\n",
                static_cast<int>(config.frame_size),
                static_cast<int>(config.pixel_format),
                config.jpeg_quality,
                config.fb_count);
  Serial.printf("[CAM] xclk=%lu smooth=%.2f holdMs=%lu\n",
                static_cast<unsigned long>(config.xclk_freq_hz),
                TRACK_SMOOTH_ALPHA,
                static_cast<unsigned long>(FACE_HOLD_MS));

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

void handleRoot() {
  String html;
  html.reserve(1200);
  html += F(
      "<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
      "<title>Mascobot Eye Preview</title>"
      "<style>body{font-family:Arial;background:#111;color:#eee;margin:0;padding:16px}"
      ".wrap{max-width:860px;margin:0 auto}.row{display:flex;gap:16px;flex-wrap:wrap}"
      ".card{background:#1b1b1b;border-radius:12px;padding:16px}.mono{font-family:monospace}"
      "img{width:min(100%,640px);height:auto;border-radius:12px;background:#000}</style></head><body><div class='wrap'>"
      "<h2>Mascobot Eye Preview</h2><div class='row'><div class='card'><img id='cam' src='/capture.jpg?t=0'></div>"
      "<div class='card'><div>IP: <span class='mono'>");
  html += WiFi.localIP().toString();
  html += F("</span></div><div>Face: <span id='face' class='mono'>");
  html += g_track.hasFace ? "yes" : "no";
  html += F("</span></div><div>normX: <span id='x' class='mono'>0</span></div>"
            "<div>normY: <span id='y' class='mono'>0</span></div>"
            "<div>size: <span id='s' class='mono'>0</span></div></div></div>"
            "<script>"
            "const img=document.getElementById('cam');"
            "let busy=false;"
            "async function tick(){"
            "if(busy)return;"
            "busy=true;"
            "try{"
            "const ir=await fetch('/capture.jpg?t='+Date.now(),{cache:'no-store'});"
            "const blob=await ir.blob();"
            "const url=URL.createObjectURL(blob);"
            "img.onload=()=>URL.revokeObjectURL(url);"
            "img.src=url;"
            "const r=await fetch('/track.json?t='+Date.now(),{cache:'no-store'});"
            "const d=await r.json();"
            "document.getElementById('face').textContent=d.hasFace?'yes':'no';"
            "document.getElementById('x').textContent=Number(d.normX).toFixed(2);"
            "document.getElementById('y').textContent=Number(d.normY).toFixed(2);"
            "document.getElementById('s').textContent=Number(d.faceSize).toFixed(2);"
            "}catch(e){}"
            "busy=false;"
            "setTimeout(tick,500);"
            "}"
            "tick();"
            "</script></body></html>");
  g_server.send(200, "text/html", html);
}

void handleTrackJson() {
  String json = "{\"hasFace\":";
  json += g_track.hasFace ? "true" : "false";
  json += ",\"normX\":";
  json += String(g_track.cxNorm, 3);
  json += ",\"normY\":";
  json += String(g_track.cyNorm, 3);
  json += ",\"faceSize\":";
  json += String(g_track.sizeNorm, 3);
  json += ",\"score\":";
  json += String(g_track.score, 3);
  json += "}";
  g_server.send(200, "application/json", json);
}

size_t jpgStreamCallback(void* arg, size_t index, const void* data, size_t len) {
  JpegChunkContext* ctx = reinterpret_cast<JpegChunkContext*>(arg);
  if (ctx == nullptr || ctx->server == nullptr || data == nullptr || len == 0) {
    return 0;
  }

  if (index == 0) {
    ctx->bytesSent = 0;
  }

  ctx->server->sendContent(reinterpret_cast<const char*>(data), len);
  ctx->bytesSent += len;
  return len;
}

void handleCapture() {
  camera_fb_t* fb = esp_camera_fb_get();
  if (fb == nullptr) {
    g_server.send(500, "text/plain", "camera capture failed");
    return;
  }

  bool ok = false;
  if (fb->format == PIXFORMAT_JPEG) {
    g_server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    g_server.sendHeader("Access-Control-Allow-Origin", "*");
    g_server.send_P(200, "image/jpeg", reinterpret_cast<const char*>(fb->buf), fb->len);
    ok = true;
  } else {
    JpegChunkContext ctx;
    ctx.server = &g_server;
    ctx.bytesSent = 0;
    g_server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    g_server.sendHeader("Access-Control-Allow-Origin", "*");
    g_server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    g_server.send(200, "image/jpeg", "");
    ok = frame2jpg_cb(fb, PREVIEW_JPEG_QUALITY, jpgStreamCallback, &ctx);
    g_server.sendContent("");
  }

  if (!ok) {
    Serial.println("[WEB] jpeg conversion failed");
  }
  esp_camera_fb_return(fb);
}

void setupPreviewServer() {
  g_server.on("/", HTTP_GET, handleRoot);
  g_server.on("/capture.jpg", HTTP_GET, handleCapture);
  g_server.on("/track.json", HTTP_GET, handleTrackJson);
  g_server.begin();
  Serial.printf("[WEB] Preview ready: http://%s/\n", WiFi.localIP().toString().c_str());
}

void setupTrackUdp() {
  const String targetIp = TRACK_UDP_TARGET_IP.toString();
  Serial.printf("[UDP] target=%s:%u interval=%lums\n",
                targetIp.c_str(),
                TRACK_UDP_TARGET_PORT,
                static_cast<unsigned long>(TRACK_UDP_SEND_INTERVAL_MS));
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
                                 "{\"v\":%d,\"x\":%.3f,\"y\":%.3f,\"c\":%.3f}",
                                 visible ? 1 : 0,
                                 g_track.cxNorm,
                                 g_track.cyNorm,
                                 visible ? confidence : 0.0f);
  if (packetLen <= 0) {
    return;
  }

  g_trackUdp.beginPacket(TRACK_UDP_TARGET_IP, TRACK_UDP_TARGET_PORT);
  g_trackUdp.write(reinterpret_cast<const uint8_t*>(packet), static_cast<size_t>(packetLen));
  const bool ok = g_trackUdp.endPacket() == 1;

  if (now - lastLogMs >= TRACK_UDP_LOG_INTERVAL_MS) {
    lastLogMs = now;
    const String targetIp = TRACK_UDP_TARGET_IP.toString();
    Serial.printf("[UDP] %s %s:%u %s\n",
                  ok ? "sent" : "send-fail",
                  targetIp.c_str(),
                  TRACK_UDP_TARGET_PORT,
                  packet);
  }
}

void setupWiFi() {
  Serial.printf("[WiFi] Connecting to %s\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  uint32_t started = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
    if (millis() - started > 20000) {
      Serial.println();
      Serial.println("[WiFi] connect timeout");
      return;
    }
  }

  Serial.println();
  Serial.printf("[WiFi] Connected IP=%s RSSI=%d\n",
                WiFi.localIP().toString().c_str(),
                WiFi.RSSI());
  setupPreviewServer();
  setupTrackUdp();
}

bool setupDisplay() {
  pinMode(LCD_BL_GPIO_NUM, OUTPUT);
  digitalWrite(LCD_BL_GPIO_NUM, LCD_BL_OFF_LEVEL);

  spi_bus_config_t buscfg = {};
  buscfg.sclk_io_num = LCD_SCLK_GPIO_NUM;
  buscfg.mosi_io_num = LCD_MOSI_GPIO_NUM;
  buscfg.miso_io_num = -1;
  buscfg.quadwp_io_num = -1;
  buscfg.quadhd_io_num = -1;
  buscfg.max_transfer_sz = LCD_WIDTH * 40 * sizeof(uint16_t);

  esp_err_t err = spi_bus_initialize(SPI3_HOST, &buscfg, SPI_DMA_CH_AUTO);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    Serial.printf("[LCD] spi bus init failed: 0x%x\n", static_cast<unsigned>(err));
    return false;
  }

  esp_lcd_panel_io_spi_config_t io_config = {};
  io_config.cs_gpio_num = LCD_CS_GPIO_NUM;
  io_config.dc_gpio_num = LCD_DC_GPIO_NUM;
  io_config.spi_mode = 0;
  io_config.pclk_hz = LCD_PIXEL_CLOCK_HZ;
  io_config.trans_queue_depth = 10;
  io_config.lcd_cmd_bits = 8;
  io_config.lcd_param_bits = 8;

  err = esp_lcd_new_panel_io_spi(reinterpret_cast<esp_lcd_spi_bus_handle_t>(SPI3_HOST), &io_config, &g_lcdIo);
  if (err != ESP_OK) {
    Serial.printf("[LCD] panel io init failed: 0x%x\n", static_cast<unsigned>(err));
    return false;
  }

  esp_lcd_panel_dev_config_t panel_config = {};
  panel_config.reset_gpio_num = LCD_RST_GPIO_NUM;
  panel_config.color_space = ESP_LCD_COLOR_SPACE_RGB;
  panel_config.bits_per_pixel = 16;

  err = esp_lcd_new_panel_st7789(g_lcdIo, &panel_config, &g_lcdPanel);
  if (err != ESP_OK) {
    Serial.printf("[LCD] panel init failed: 0x%x\n", static_cast<unsigned>(err));
    return false;
  }

  esp_lcd_panel_reset(g_lcdPanel);
  esp_lcd_panel_init(g_lcdPanel);
  esp_lcd_panel_invert_color(g_lcdPanel, false);
  esp_lcd_panel_mirror(g_lcdPanel, false, true);
  esp_lcd_panel_swap_xy(g_lcdPanel, false);
  esp_lcd_panel_set_gap(g_lcdPanel, 0, 80);
  esp_lcd_panel_disp_on_off(g_lcdPanel, true);
  digitalWrite(LCD_BL_GPIO_NUM, LCD_BL_ON_LEVEL);

  Serial.printf("[LCD] init ok st7789 %dx%d sclk=%d mosi=%d dc=%d cs=%d rst=%d bl=%d(on=%s)\n",
                LCD_WIDTH,
                LCD_HEIGHT,
                LCD_SCLK_GPIO_NUM,
                LCD_MOSI_GPIO_NUM,
                LCD_DC_GPIO_NUM,
                LCD_CS_GPIO_NUM,
                LCD_RST_GPIO_NUM,
                LCD_BL_GPIO_NUM,
                LCD_BL_ON_LEVEL == LOW ? "LOW" : "HIGH");
  return true;
}

float smoothValue(float prev, float next, float alpha) {
  return prev + ((next - prev) * alpha);
}

bool chooseBestFace(const std::list<dl::detect::result_t>& results,
                    dl::detect::result_t& bestFace) {
  if (results.empty()) {
    return false;
  }

  bool found = false;
  int bestArea = -1;
  for (const auto& face : results) {
    if (face.box.size() < 4) {
      continue;
    }

    const int w = face.box[2] - face.box[0];
    const int h = face.box[3] - face.box[1];
    const int area = w * h;
    if (!found || area > bestArea) {
      bestFace = face;
      bestArea = area;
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
  if (chooseBestFace(results, bestFace)) {
    return true;
  }

  faceCount = candidateCount;
  return chooseBestFace(candidates, bestFace);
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
  g_track.score = face.score;
  g_track.lastSeenMs = millis();
}

uint16_t swap565(uint16_t c) {
  return static_cast<uint16_t>((c << 8) | (c >> 8));
}

void fillDisplayColor(uint16_t color565) {
  if (g_lcdPanel == nullptr) {
    return;
  }
  const uint16_t color = swap565(color565);
  for (int x = 0; x < LCD_WIDTH; x++) {
    g_lcdLineBuffer[x] = color;
  }
  for (int y = 0; y < LCD_HEIGHT; y++) {
    esp_lcd_panel_draw_bitmap(g_lcdPanel, 0, y, LCD_WIDTH, y + 1, g_lcdLineBuffer);
  }
}

void drawStartupPattern() {
  if (g_lcdPanel == nullptr) {
    return;
  }

  for (int y = 0; y < LCD_HEIGHT; y++) {
    for (int x = 0; x < LCD_WIDTH; x++) {
      uint16_t color = 0x0000;
      if (y < LCD_HEIGHT / 2 && x < LCD_WIDTH / 2) {
        color = 0xF800;
      } else if (y < LCD_HEIGHT / 2 && x >= LCD_WIDTH / 2) {
        color = 0x07E0;
      } else if (y >= LCD_HEIGHT / 2 && x < LCD_WIDTH / 2) {
        color = 0x001F;
      } else {
        color = 0xFFFF;
      }

      if (abs(x - (LCD_WIDTH / 2)) <= 2 || abs(y - (LCD_HEIGHT / 2)) <= 2) {
        color = 0xFFE0;
      }

      g_lcdLineBuffer[x] = swap565(color);
    }
    esp_lcd_panel_draw_bitmap(g_lcdPanel, 0, y, LCD_WIDTH, y + 1, g_lcdLineBuffer);
  }
}

void presentFrameOnDisplay(camera_fb_t* fb, const dl::detect::result_t* face) {
  if (g_lcdPanel == nullptr || fb == nullptr || fb->format != PIXFORMAT_RGB565) {
    return;
  }

  const int srcWidth = fb->width;
  const int srcHeight = fb->height;
  const int cropX = max(0, (srcWidth - LCD_WIDTH) / 2);
  const int cropY = max(0, (srcHeight - LCD_HEIGHT) / 2);
  const uint16_t* src = reinterpret_cast<const uint16_t*>(fb->buf);

  bool hasFace = false;
  int faceLeft = 0;
  int faceTop = 0;
  int faceRight = 0;
  int faceBottom = 0;
  int faceCx = 0;
  int faceCy = 0;

  if (face != nullptr && face->box.size() >= 4) {
    hasFace = true;
    faceLeft = face->box[0] - cropX;
    faceTop = face->box[1] - cropY;
    faceRight = face->box[2] - cropX;
    faceBottom = face->box[3] - cropY;
    faceCx = (faceLeft + faceRight) / 2;
    faceCy = (faceTop + faceBottom) / 2;
  }

  for (int y = 0; y < LCD_HEIGHT; y++) {
    const uint16_t* srcRow = src + ((y + cropY) * srcWidth) + cropX;
    for (int x = 0; x < LCD_WIDTH; x++) {
      uint16_t color = srcRow[x];
      color = swap565(color);

      const bool centerCross = (abs(x - (LCD_WIDTH / 2)) <= 1) || (abs(y - (LCD_HEIGHT / 2)) <= 1);
      if (centerCross && ((x + y) % 12 < 2)) {
        color = 0x07E0;
      }

      if (hasFace) {
        const bool onBox =
            ((x >= faceLeft && x <= faceRight) && (abs(y - faceTop) <= 1 || abs(y - faceBottom) <= 1)) ||
            ((y >= faceTop && y <= faceBottom) && (abs(x - faceLeft) <= 1 || abs(x - faceRight) <= 1));
        const bool onFaceCenter = (abs(x - faceCx) <= 2) || (abs(y - faceCy) <= 2);

        if (onBox) {
          color = 0x001F;
        } else if (onFaceCenter && abs(x - faceCx) <= 8 && abs(y - faceCy) <= 8) {
          color = 0xF800;
        }
      }

      g_lcdLineBuffer[x] = color;
    }

    esp_lcd_panel_draw_bitmap(g_lcdPanel, 0, y, LCD_WIDTH, y + 1, g_lcdLineBuffer);
  }
}

void setup() {
  Serial.begin(115200);
  delay(1500);

  Serial.println();
  Serial.println("ESP32-S3-EYE camera bring-up test starting...");

  if (!setupCamera()) {
    Serial.println("[CAM] halt due to init failure");
    while (true) {
      delay(1000);
    }
  }

  if (!setupDisplay()) {
    Serial.println("[LCD] preview disabled due to init failure");
  } else {
    Serial.println("[LCD] drawing startup pattern");
    drawStartupPattern();
    delay(1200);
    fillDisplayColor(0x0000);
  }

  setupWiFi();
}

void loop() {
  static uint32_t frameCount = 0;
  static uint32_t lastLogMs = millis();
  static uint32_t lastFrameMs = millis();
  static uint32_t lostLogMs = 0;
  static uint32_t lastWifiLogMs = 0;

  camera_fb_t* fb = esp_camera_fb_get();
  if (fb == nullptr) {
    Serial.println("[CAM] frame capture failed");
    delay(250);
    return;
  }

  frameCount++;
  const uint32_t now = millis();
  const uint32_t deltaMs = now - lastFrameMs;
  lastFrameMs = now;
  const float instFps = deltaMs > 0 ? (1000.0f / static_cast<float>(deltaMs)) : 0.0f;

  dl::detect::result_t bestFace;
  size_t faceCount = 0;
  const bool foundFace = detectFace(fb, bestFace, faceCount);

  if (foundFace) {
    updateTrackState(bestFace, fb->width, fb->height);
  } else if (g_track.hasFace && (now - g_track.lastSeenMs > FACE_HOLD_MS)) {
    g_track.hasFace = false;
    g_track.score = 0.0f;
    g_track.sizeNorm = 0.0f;
  }

  presentFrameOnDisplay(fb, foundFace ? &bestFace : nullptr);
  sendTrackUdpPacket(now, foundFace, foundFace ? bestFace.score : 0.0f);

  if (now - lastLogMs >= FRAME_LOG_INTERVAL_MS) {
    if (foundFace) {
      const int left = bestFace.box[0];
      const int top = bestFace.box[1];
      const int right = bestFace.box[2];
      const int bottom = bestFace.box[3];
      const int boxW = right - left;
      const int boxH = bottom - top;

      Serial.printf(
          "[TRACK] count=%lu fps=%.2f faces=%u score=%.2f box=[%d,%d,%d,%d] size=%dx%d norm=(%.2f,%.2f) faceSize=%.2f\n",
          static_cast<unsigned long>(frameCount),
          instFps,
          static_cast<unsigned>(faceCount),
          bestFace.score,
          left,
          top,
          right,
          bottom,
          boxW,
          boxH,
          g_track.cxNorm,
          g_track.cyNorm,
          g_track.sizeNorm);
    } else {
      Serial.printf("[TRACK] count=%lu fps=%.2f faces=0 frame=%ux%u len=%u state=%s holdAge=%lu\n",
                    static_cast<unsigned long>(frameCount),
                    instFps,
                    static_cast<unsigned>(fb->width),
                    static_cast<unsigned>(fb->height),
                    static_cast<unsigned>(fb->len),
                    g_track.hasFace ? "hold" : "search",
                    g_track.hasFace ? static_cast<unsigned long>(now - g_track.lastSeenMs) : 0UL);
      lostLogMs = now;
    }
    lastLogMs = now;
  }

  esp_camera_fb_return(fb);
  g_server.handleClient();

  if (WiFi.status() == WL_CONNECTED && millis() - lastWifiLogMs >= WIFI_LOG_INTERVAL_MS) {
    lastWifiLogMs = millis();
    Serial.printf("[WiFi] IP=%s RSSI=%d preview=http://%s/\n",
                  WiFi.localIP().toString().c_str(),
                  WiFi.RSSI(),
                  WiFi.localIP().toString().c_str());
  }

  delay(LOOP_DELAY_MS);
}
