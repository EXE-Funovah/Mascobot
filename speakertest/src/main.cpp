#include <Arduino.h>
#include <driver/i2s.h>
#include <math.h>

// MAX98357A wiring.
#define I2S_DOUT 5
#define I2S_BCLK 6
#define I2S_LRC  7

constexpr int SAMPLE_RATE = 22050;
constexpr int16_t VOLUME = 6000; // Keep modest first. Max int16 is 32767.

void setupI2SSpeaker() {
  i2s_config_t cfg = {
      .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
      .sample_rate = SAMPLE_RATE,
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
      .bck_io_num = I2S_BCLK,
      .ws_io_num = I2S_LRC,
      .data_out_num = I2S_DOUT,
      .data_in_num = I2S_PIN_NO_CHANGE,
  };

  esp_err_t err = i2s_driver_install(I2S_NUM_0, &cfg, 0, nullptr);
  if (err != ESP_OK) {
    Serial.printf("[I2S] driver install failed: %d\n", err);
    return;
  }

  err = i2s_set_pin(I2S_NUM_0, &pins);
  if (err != ESP_OK) {
    Serial.printf("[I2S] set pin failed: %d\n", err);
    return;
  }

  i2s_zero_dma_buffer(I2S_NUM_0);
  Serial.println("[I2S] MAX98357A speaker ready");
}

void playTone(float frequencyHz, uint32_t durationMs) {
  constexpr int SAMPLES_PER_CHUNK = 256;
  int16_t samples[SAMPLES_PER_CHUNK];

  const uint32_t totalSamples = (SAMPLE_RATE * durationMs) / 1000;
  float phase = 0.0f;
  const float phaseStep = 2.0f * PI * frequencyHz / SAMPLE_RATE;

  uint32_t produced = 0;
  while (produced < totalSamples) {
    const int count = min<uint32_t>(SAMPLES_PER_CHUNK, totalSamples - produced);

    for (int i = 0; i < count; i++) {
      samples[i] = (int16_t)(sinf(phase) * VOLUME);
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
  constexpr int SAMPLES_PER_CHUNK = 256;
  int16_t samples[SAMPLES_PER_CHUNK] = {0};

  const uint32_t totalSamples = (SAMPLE_RATE * durationMs) / 1000;
  uint32_t produced = 0;

  while (produced < totalSamples) {
    const int count = min<uint32_t>(SAMPLES_PER_CHUNK, totalSamples - produced);
    size_t bytesWritten = 0;
    i2s_write(I2S_NUM_0, samples, count * sizeof(int16_t), &bytesWritten, portMAX_DELAY);
    produced += count;
  }
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\nMAX98357A speaker test starting...");
  setupI2SSpeaker();
}

void loop() {
  Serial.println("Playing beep pattern...");

  playTone(440.0f, 300);
  playSilence(120);
  playTone(660.0f, 300);
  playSilence(120);
  playTone(880.0f, 300);
  playSilence(1000);
}
