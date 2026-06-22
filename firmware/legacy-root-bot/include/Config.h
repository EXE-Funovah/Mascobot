#ifndef CONFIG_H
#define CONFIG_H

#include <Arduino.h>

// --- WiFi Credentials ---
#define WIFI_SSID "BiBo FPT"
#define WIFI_PASS "huynhdankhuong1"

// --- Mascoteach AI Service WebSocket ---
// Use the original mascot endpoint shared with web clients.
#define AI_WS_HOST "192.168.1.21"
#define AI_WS_PORT 5001
#define AI_WS_PATH "/ws/mascot-live"

// 1 = wss, 0 = ws.
#define AI_WS_USE_SSL 0

// In production, use TLS certificate pinning. Set to 1 only for development.
#define AI_WS_ALLOW_INSECURE_TLS 1

// --- Mascoteach audio protocol hints (ESP32 -> backend) ---
// Keep these aligned with backend expectations.
#define AI_WS_AUDIO_ENCODING "pcm_s16le"
#define AI_WS_AUDIO_SAMPLE_RATE MIC_SAMPLE_RATE
#define AI_WS_AUDIO_CHANNELS 1

// Set to 1 only if backend expects these fields on every audio frame.
#define AI_WS_SEND_AUDIO_METADATA 0

// Explicit turn-end signal after streamed audio. Set to "" to disable.
#define AI_WS_END_TURN_TYPE ""

// 1 = ignore server "interrupted" messages entirely on ESP32 side.
// Use this only if interrupt handling causes instability in your firmware.
#define AI_WS_DISABLE_INTERRUPTS 1

// --- I2S Audio Pins (Verified Setup) ---
#define I2S_WS      12
#define I2S_BCK     13
#define I2S_DIN     14  // Mic Data In (INMP441)
#define I2S_DOUT    5   // Amp Data Out (MAX98357A)

// --- Audio Settings ---
#define MIC_SAMPLE_RATE     16000
#define SPEAKER_SAMPLE_RATE 24000 

#endif