#include "power.h"

#include <math.h>

namespace core {

uint8_t Battery::voltsToPercent(float v) {
  if (v >= 4.18f) return 100;
  if (v <= 3.25f) return 0;
  if (v >= 4.00f) return static_cast<uint8_t>(80.0f + (v - 4.00f) * (20.0f / 0.18f));
  if (v >= 3.80f) return static_cast<uint8_t>(50.0f + (v - 3.80f) * (30.0f / 0.20f));
  if (v >= 3.65f) return static_cast<uint8_t>(20.0f + (v - 3.65f) * (30.0f / 0.15f));
  return static_cast<uint8_t>((v - 3.25f) * (20.0f / 0.40f));
}

void Battery::feed(float cellV, bool chargePin) {
  if (!has_) {
    volts_ = cellV;   // la primera lectura tal cual (si no, tarda en reflejar una batería baja)
    has_   = true;
  } else {
    volts_ = cfg_.filterNew * cellV + (1.0f - cfg_.filterNew) * volts_;
  }
  pct_      = voltsToPercent(volts_);
  charging_ = chargePin || volts_ >= cfg_.chargingV;
  if (volts_ < cfg_.cutoffV && !charging_) {
    if (lowReads_ < 255) lowReads_++;
  } else {
    lowReads_ = 0;
  }
}

bool SleepPolicy::busy(bool timerRunning, float flowGps) {
  return timerRunning || fabsf(flowGps) >= 0.10f;
}

bool SleepPolicy::maySleep(uint32_t inactiveMs, uint32_t timeoutMs, bool machineConnected, bool usbHost,
                           bool charging) {
  return inactiveMs >= timeoutMs && !machineConnected && !usbHost && !charging;
}

}  // namespace core
