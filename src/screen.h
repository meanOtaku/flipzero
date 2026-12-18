#pragma once

bool screenBegin();   // false if no OLED found
void screenUpdate();  // redraws from current Wi-Fi state; call from loop()
