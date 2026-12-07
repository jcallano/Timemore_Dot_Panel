// Protocolo BooKoo Themis (Mini/Ultra): trama de peso de 20 bytes y comandos de 6 bytes.
// Módulo puro (sin Arduino ni NimBLE) para poder probarlo con el autotest ('x' por el monitor serie).
// Referencia: BooKooCode/OpenSource bookoo_ultra_scale/protocols.md y docs/PROTOCOLS.md del puente.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace bkproto {

static constexpr size_t WEIGHT_FRAME_LEN = 20;

// Comandos que envía la app o la máquina por 0xFF12: 03 0A cmd d1 d2 xor
enum : uint8_t {
  CMD_TARE        = 0x01,
  CMD_TIMER_START = 0x04,
  CMD_TIMER_STOP  = 0x05,
  CMD_TIMER_RESET = 0x06,
  CMD_TARE_START  = 0x07,
  CMD_SMOOTHING   = 0x08,
  // Solo del lado cliente (lo que mandamos nosotros a una BooKoo Mini real)
  CMD_BEEP        = 0x02,   // d2 = volumen 0..5 (0 = silencio)
  CMD_AUTO_OFF    = 0x03,   // d2 = minutos hasta apagarse (5..30)
  CMD_SHUTDOWN    = 0x15,   // desde el firmware V1.4.3
  CMD_KEEP_AWAKE  = 0x25,   // reinicia la cuenta del auto-apagado (desde V1.4.3)
};

// Trama de telemetría 03 0B recibida de una BooKoo real (lado cliente). Referencia:
// BooKooCode/OpenSource bookoo_mini_scale/protocols.md
struct WeightFrame {
  bool valid            = false;  // cabecera 03 0B y 20 bytes
  bool xorOk            = false;
  uint32_t timerMs      = 0;      // cronómetro propio de la báscula
  float grams           = 0.0f;
  float flowGps         = 0.0f;
  uint8_t batteryPct    = 0;
  uint16_t standbyMin10 = 0;      // minutos hasta el auto-apagado × 10
  uint8_t beepLevel     = 0;
  uint8_t smoothing     = 0;
};

WeightFrame parseWeightFrame(const uint8_t* data, size_t len);

// Comando 03 0A cmd d1 d2 xor (6 bytes). Devuelve 6.
size_t buildCommand(uint8_t* out, uint8_t cmd, uint8_t d1, uint8_t d2);

struct Command {
  bool valid    = false;  // cabecera 03 0A y al menos 3 bytes
  bool xorOk    = false;  // checksum correcto (se acepta igualmente: hay clientes que no lo calculan)
  uint8_t cmd   = 0;
  uint8_t d1    = 0;
  uint8_t d2    = 0;
};

uint8_t xorSum(const uint8_t* data, size_t len);

// Trama de telemetría 03 0B: cronómetro (ms, uint24), peso (centésimas con signo), caudal (centésimas
// de g/s con signo), batería (%). Devuelve WEIGHT_FRAME_LEN.
size_t buildWeightFrame(uint8_t* out, uint32_t timerMs, float grams, float flowGps, uint8_t batteryPct);

Command parseCommand(const uint8_t* data, size_t len);

// "BOOKOO_SC_U XXXXXX" (18 caracteres + '\0') con los 3 últimos bytes de la MAC BLE.
// La máquina Wendougee solo acepta escalas cuyo nombre empiece por "BOOKOO" y tenga este formato.
void formatAdvName(char* out, size_t cap, const uint8_t mac[6]);

// Bloque de anuncio legacy: flags + UUID 0x0FFE + nombre completo (27 bytes con el nombre de 18).
size_t buildAdvData(uint8_t* out, size_t cap, const char* name);
// Respuesta al escaneo: nombre completo + UUID 0x0FFE.
size_t buildScanResponse(uint8_t* out, size_t cap, const char* name);

}  // namespace bkproto
