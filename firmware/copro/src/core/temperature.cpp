#include "temperature.h"

#include <math.h>

namespace core {

namespace {
// Coeficientes IEC 60751 de la PT100
constexpr float R0 = 100.0f;
constexpr float A  = 3.9083e-3f;
constexpr float B  = -5.775e-7f;
}  // namespace

float TempTracker::pt100ToCelsius(float ohms) {
  // T >= 0: R = R0 (1 + A T + B T^2) -> raíz de la cuadrática
  const float z = R0 * R0 * A * A - 4.0f * R0 * B * (R0 - ohms);
  float t = (-R0 * A + sqrtf(z > 0.0f ? z : 0.0f)) / (2.0f * R0 * B);
  if (t >= 0.0f) return t;
  // Debajo de 0 °C (no se usa con agua para café, pero la sonda puede estar fría): polinomio aproximado
  const float r = ohms / R0 * 100.0f;
  return -242.02f + 2.2228f * r + 2.5859e-3f * r * r - 4.8260e-6f * r * r * r - 2.8183e-8f * r * r * r * r +
         1.5243e-10f * r * r * r * r * r;
}

void TempTracker::reset() {
  has_ = lastOk_ = outOfRange_ = false;
  pendingN_ = 0;
  lastMs_   = 0;
  inBrew_   = false;
  stats_    = TempStats();
  sum_      = 0.0;
}

void TempTracker::feed(uint32_t ms, float c, bool probeOk) {
  lastMs_ = ms;
  lastOk_ = probeOk && !isnan(c);
  if (!lastOk_) return;
  outOfRange_ = (c < cfg_.minC || c > cfg_.maxC);
  if (outOfRange_) return;

  if (!has_) {
    filtered_ = c;
    has_      = true;
  } else if (fabsf(c - filtered_) > cfg_.jumpC) {
    // Un pico suelto (ruido, la sonda tocando el borde) no cuenta; si se repite, es de verdad
    if (pendingN_ > 0 && fabsf(c - pending_) <= cfg_.jumpC) {
      pendingN_++;
    } else {
      pending_  = c;
      pendingN_ = 1;
    }
    if (pendingN_ < cfg_.jumpConfirm) return;
    filtered_ = c;
    pendingN_ = 0;
  } else {
    pendingN_ = 0;
    filtered_ = cfg_.filterNew * c + (1.0f - cfg_.filterNew) * filtered_;
  }

  if (inBrew_) {
    if (stats_.n == 0) {
      stats_.startC = stats_.minC = stats_.maxC = filtered_;
    }
    if (filtered_ < stats_.minC) stats_.minC = filtered_;
    if (filtered_ > stats_.maxC) stats_.maxC = filtered_;
    sum_ += filtered_;
    if (stats_.n < 65535) stats_.n++;
    stats_.meanC = static_cast<float>(sum_ / stats_.n);
  }
}

ProbeStatus TempTracker::status(uint32_t nowMs) const {
  if (lastMs_ == 0 && !has_) return ProbeStatus::None;
  if ((uint32_t)(nowMs - lastMs_) > cfg_.staleMs) return ProbeStatus::Stale;
  if (!lastOk_) return ProbeStatus::Fault;
  if (outOfRange_) return ProbeStatus::OutOfRange;
  return has_ ? ProbeStatus::Ok : ProbeStatus::None;
}

void TempTracker::beginBrew() {
  stats_  = TempStats();
  sum_    = 0.0;
  inBrew_ = true;
}

int8_t TempTracker::rangeCheck(float c, float targetC, float tolC) {
  if (c < targetC - tolC) return -1;
  if (c > targetC + tolC) return 1;
  return 0;
}

}  // namespace core
