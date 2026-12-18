#include <Arduino.h>
#include "status_led.h"
#include "pins.h"
#include "config.h"

namespace {

constexpr int CH_R = 0, CH_G = 1, CH_B = 2;
constexpr int PWM_FREQ = 5000;
constexpr int PWM_BITS = 8;

LedMode currentMode = LedMode::Off;
int finderLevel = 0;

// level: 0-255 of the configured brightness
void writeChannel(int ch, uint8_t level) {
  uint32_t duty = (uint32_t)level * LED_BRIGHTNESS / 255;
  ledcWrite(ch, LED_COMMON_ANODE ? 255 - duty : duty);
}

void setRgb(uint8_t r, uint8_t g, uint8_t b) {
  writeChannel(CH_R, r);
  writeChannel(CH_G, g);
  writeChannel(CH_B, b);
}

}  // namespace

void ledBegin() {
  const int pins[] = {PIN_LED_R, PIN_LED_G, PIN_LED_B};
  for (int ch = 0; ch < 3; ch++) {
    ledcSetup(ch, PWM_FREQ, PWM_BITS);
    ledcWrite(ch, LED_COMMON_ANODE ? 255 : 0);  // off before attaching
    ledcAttachPin(pins[ch], ch);
  }
}

void ledSetMode(LedMode mode) { currentMode = mode; }

void ledSetLevel(int level) { finderLevel = constrain(level, 0, 100); }

void ledUpdate() {
  uint32_t t = millis();
  switch (currentMode) {
    case LedMode::Off:         setRgb(0, 0, 0); break;
    case LedMode::Connecting:  (t / 250) % 2 ? setRgb(0, 0, 255) : setRgb(0, 0, 0); break;
    case LedMode::Connected:   setRgb(0, 255, 0); break;
    case LedMode::AccessPoint: (t / 700) % 2 ? setRgb(255, 0, 255) : setRgb(0, 0, 0); break;
    case LedMode::Error:       setRgb(255, 0, 0); break;
    case LedMode::Updating:    (t / 120) % 2 ? setRgb(0, 255, 255) : setRgb(0, 0, 0); break;
    case LedMode::Recording:   (t / 500) % 2 ? setRgb(255, 0, 0) : setRgb(0, 0, 0); break;
    case LedMode::CanTraffic:  (t / 60) % 2 ? setRgb(0, 255, 0) : setRgb(120, 255, 120); break;
    case LedMode::Finder: {
      // Like a Geiger counter: faster blinks and greener as the signal gets stronger
      uint32_t period = 1000 - finderLevel * 9;  // 1000 ms far .. 100 ms close
      bool on = (t % period) < period / 2;
      uint8_t g = finderLevel * 255 / 100;
      on ? setRgb(255 - g, g, 0) : setRgb(0, 0, 0);
      break;
    }
  }
}
