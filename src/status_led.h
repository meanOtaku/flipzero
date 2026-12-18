#pragma once

enum class LedMode {
  Off,
  Connecting,   // blue, blinking
  Connected,    // green, steady
  AccessPoint,  // purple, slow blink
  Error,        // red, steady
  Updating,     // cyan, fast blink (firmware update)
  Finder,       // red (far) to green (close), blinks faster when closer
  Recording,    // red, slow blink
  CanTraffic,   // green with a white flicker on traffic
};

void ledBegin();
void ledSetMode(LedMode mode);
void ledSetLevel(int level);  // 0-100, used by Finder mode
void ledUpdate();  // call often from loop() to animate
