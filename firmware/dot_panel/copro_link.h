// Enlace con el coprocesador (ESP32-S3-DevKitC en 0x42, por el I2C del táctil): encoders, temperatura de
// la PT100 y zumbador. El protocolo es el del núcleo común (src/core/copro_protocol.*), en docs/I2C_PROTOCOL.md.
//
// Una tarea propia lee el bloque de estado cada 20 ms y manda las órdenes pendientes; la interfaz no espera
// nunca al I2C. Sin coprocesador, la tarea lo busca cada 2 s y no hace nada más.
#pragma once

#include <stdint.h>
#include "src/core/copro_protocol.h"

struct CoproInfo {
  bool present;            // responde con tramas válidas
  uint8_t flags;           // copro::F_*
  uint8_t session;         // cambia en cada arranque del coprocesador
  uint8_t probeFault;
  uint16_t rtdRaw;
  uint8_t batt20mV;        // tensión de la 18650 en pasos de 20 mV (copro::battVolts); 0 = sin lectura
  uint32_t reads, badCrc, nacks;
  uint32_t maxReadUs;      // la lectura más lenta (el estiramiento del reloj del coprocesador)
};

void copro_begin();

// Sucesos de los encoders desde la última llamada (desde la interfaz). Devuelve false si no hay.
bool copro_take_events(copro::KnobEvents out[2]);

// Lectura de temperatura nueva desde la última llamada: °C, sonda bien (true) o fallo, y su hora (millis)
bool copro_take_temp(float *celsius, bool *ok, uint32_t *ms);

void copro_beep(uint8_t beep);                         // copro::BEEP_*
void copro_tone(uint16_t hz, uint16_t ms);
void copro_set(uint8_t key, uint8_t value);            // copro::SET_*
void copro_set_volume(uint8_t pct);                    // 0-100 %; se vuelve a mandar en cada conexión
void copro_ota(const char *pin);                       // PIN de 6 cifras: modo actualización por BLE; nullptr: salir
void copro_info(CoproInfo *out);
void copro_set_trace(bool on);                         // una línea por cada suceso y cada cambio de enlace
