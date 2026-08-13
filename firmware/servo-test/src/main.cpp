#include <Arduino.h>
#include <ESP32Servo.h>

namespace {
constexpr int SERVO_PIN = 17;       // Orange/yellow signal wire
constexpr int SERVO_LEFT = 45;
constexpr int SERVO_RIGHT = 135;
constexpr int SERVO_CENTER = 90;
constexpr uint32_t HOLD_MS = 1000;

Servo servo;

void moveAndReport(const char* label, int angle) {
  servo.write(angle);
  Serial.printf("[SERVO-TEST] %s angle=%d\n", label, angle);
  delay(HOLD_MS);
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(500);

  servo.setPeriodHertz(50);
  servo.attach(SERVO_PIN, 500, 2400);
  servo.write(SERVO_CENTER);

  Serial.printf("[SERVO-TEST] ESP32Servo pin=%d\n", SERVO_PIN);
  Serial.println("[SERVO-TEST] pattern: left -> right -> center");
}

void loop() {
  moveAndReport("left", SERVO_LEFT);
  moveAndReport("right", SERVO_RIGHT);
  moveAndReport("center", SERVO_CENTER);
}
