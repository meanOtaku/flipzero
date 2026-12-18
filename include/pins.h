#pragma once

// ESP32-C3 Super Mini pin map for flipzero

// OLED SSD1306 128x64, I2C (display pins: GND VDD SCK SDA)
constexpr int PIN_OLED_SDA = 8;
constexpr int PIN_OLED_SCL = 9;   // display "SCK"

// RGB LED, common anode (common leg to 3V3, 220R on each colour; pin LOW = on)
constexpr int PIN_LED_R = 1;
constexpr int PIN_LED_G = 2;      // strapping pin: move to GPIO0 if boot issues
constexpr int PIN_LED_B = 3;
constexpr bool LED_COMMON_ANODE = true;

// CAN (TWAI) via SN65HVD230. Detected automatically: with the transceiver
// connected, CRX idles HIGH; without it, the internal pull-down reads LOW.
constexpr int PIN_CAN_TX = 4;     // -> CTX
constexpr int PIN_CAN_RX = 7;     // -> CRX

// Demo bus: the CAN controller talks to itself through this pin (TX and RX on
// the same pin) to simulate a car. Leave it unconnected while demo mode is on.
constexpr int PIN_CAN_DEMO = 10;
