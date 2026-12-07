// Batería y energía, sin hardware (núcleo común del OLED y del panel).
//
// Battery: la tensión de una celda de litio 1S (18650), filtrada, en porcentaje, si está cargando y cuándo
// hay que apagar para protegerla. El anfitrión mide (divisor y ADC, un medidor de batería, el expansor de
// E/S del panel...) y llama a feed() con la tensión de la celda y la señal de carga si la tiene.
// SleepPolicy: cuándo puede dormirse el aparato sin estropear nada.
#pragma once

#include <stdint.h>

namespace core {

class Battery {
 public:
  struct Config {
    float cutoffV        = 3.25f;   // corte por software, antes de la protección del DW01A (~2,4 V)
    float chargingV      = 4.21f;   // por encima solo se llega cargando
    uint8_t cutoffReads  = 2;       // lecturas seguidas bajo cutoffV (sin cargar) para apagar
    float filterNew      = 0.25f;   // peso de la lectura nueva en el filtro (la primera se toma tal cual)
  };

  void setConfig(const Config& c) { cfg_ = c; }
  const Config& config() const { return cfg_; }

  // Una lectura de la tensión de la celda (V). chargePin: el cargador dice que está cargando.
  void feed(float cellV, bool chargePin);
  void reset() { has_ = false; lowReads_ = 0; }

  bool hasReading() const { return has_; }
  float volts() const { return volts_; }
  uint8_t percent() const { return pct_; }
  bool charging() const { return charging_; }
  // La última lectura confirma que hay que apagar (cutoffReads lecturas seguidas bajo el corte, sin cargar)
  bool cutoffDue() const { return lowReads_ >= cfg_.cutoffReads; }
  // Una sola lectura ya está bajo el corte (para el despertar periódico durante el reposo)
  bool belowCutoff() const { return has_ && volts_ < cfg_.cutoffV && !charging_; }

  // Curva de descarga típica por tramos de una celda Li-ion / LiPo 1S (3,7 V nominal)
  static uint8_t voltsToPercent(float v);

 private:
  Config cfg_;
  bool has_       = false;
  float volts_    = 0.0f;
  uint8_t pct_    = 0;
  bool charging_  = false;
  uint8_t lowReads_ = 0;
};

struct SleepPolicy {
  // Hay actividad que impide atenuar o dormir: cronómetro en marcha o cayendo agua
  static bool busy(bool timerRunning, float flowGps);
  // Puede dormirse por inactividad: no con la cafetera conectada por el puente (perdería la báscula), ni
  // conectado a un ordenador (el reposo apaga el USB), ni cargando o con alimentación externa (el ordenador
  // puede suspender el puerto USB y entonces no se nota que está conectado)
  static bool maySleep(uint32_t inactiveMs, uint32_t timeoutMs, bool machineConnected, bool usbHost, bool charging);
};

}  // namespace core
