#pragma once
#include <stdint.h>
struct NativePrefsRadio {
  bool setRxBoostedGainMode(bool) { return true; }
  void setTxPower(int8_t) {}
};
inline NativePrefsRadio radio_driver;
