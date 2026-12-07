// Temperatura del agua (PT100 + MAX31865), sin hardware (núcleo común del OLED y del panel).
//
// El anfitrión lee la sonda (en el panel, el coprocesador por I2C; en el OLED, el MAX31865 por SPI en su
// próxima revisión de hardware) y llama a feed() con la hora, la temperatura y si la sonda está bien. Aquí:
//   - la conversión de la PT100 (resistencia -> °C, Callendar-Van Dusen), por si el anfitrión lee ohmios;
//   - el filtro con rechazo de picos (una lectura suelta que salta mucho no cuenta hasta que se repite);
//   - el estado de la sonda: sin datos, bien, fallo o fuera de rango, y si la lectura es vieja;
//   - las estadísticas de una preparación (al empezar, mínima, máxima y media), para guardarlas en el café;
//   - el aviso de agua fuera de la temperatura de la receta.
#pragma once

#include <stdint.h>

namespace core {

enum class ProbeStatus : uint8_t { None, Ok, Fault, OutOfRange, Stale };

struct TempStats {
  uint16_t n    = 0;
  float startC  = 0.0f;   // la primera lectura de la preparación
  float minC    = 0.0f;
  float maxC    = 0.0f;
  float meanC   = 0.0f;
};

class TempTracker {
 public:
  struct Config {
    float minC      = -5.0f;    // fuera de esto, la sonda está mal conectada o rota
    float maxC      = 130.0f;
    float filterNew = 0.3f;     // peso de la lectura nueva en el filtro
    float jumpC     = 8.0f;     // un salto mayor que esto en una sola lectura es un pico...
    uint8_t jumpConfirm = 2;    // ... salvo que se repita estas veces seguidas
    uint32_t staleMs = 3000;    // sin lecturas en este tiempo: vieja
  };

  void setConfig(const Config& c) { cfg_ = c; }
  void feed(uint32_t ms, float celsius, bool probeOk);
  void reset();

  ProbeStatus status(uint32_t nowMs) const;
  bool valid(uint32_t nowMs) const { return status(nowMs) == ProbeStatus::Ok; }
  float celsius() const { return filtered_; }

  // Estadísticas de una preparación: entre beginBrew() y endBrew() (las lecturas válidas)
  void beginBrew();
  void endBrew() { inBrew_ = false; }
  const TempStats& stats() const { return stats_; }

  // -1 fría, 0 en rango, +1 caliente (respecto a la de la receta, con tolerancia)
  static int8_t rangeCheck(float c, float targetC, float tolC);

  // PT100: resistencia (ohmios) -> °C (Callendar-Van Dusen; inversa exacta para T >= 0, polinómica debajo)
  static float pt100ToCelsius(float ohms);
  // MAX31865: código RTD de 15 bits -> ohmios, con la resistencia de referencia (430 ohmios en la placa típica)
  static float max31865Ohms(uint16_t rtd15, float refOhms) { return rtd15 * refOhms / 32768.0f; }

 private:
  Config cfg_;
  bool has_          = false;
  bool lastOk_       = false;
  bool outOfRange_   = false;
  float filtered_    = 0.0f;
  float pending_     = 0.0f;
  uint8_t pendingN_  = 0;
  uint32_t lastMs_   = 0;
  bool inBrew_       = false;
  TempStats stats_;
  double sum_        = 0.0;
};

}  // namespace core
