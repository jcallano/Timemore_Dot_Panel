// Enlace I2C entre el panel de 7" (maestro) y su coprocesador (ESP32-S3-DevKitC, esclavo en 0x42).
// Sin hardware: las dos placas usan este mismo código para empaquetar y leer las tramas.
//
// El coprocesador lleva los dos encoders, la sonda PT100 (MAX31865), el zumbador y, más adelante, el WiFi y el
// almacenamiento. El panel lee cada 20 ms un bloque de estado fijo (STATUS_LEN bytes, CRC-8 al final) y le
// manda órdenes cortas (zumbador, ajustes).
//
// Los encoders y los pulsadores van como CONTADORES que solo suben (posición, pulsaciones, clics, dobles
// clics y pulsaciones largas). El panel resta la lectura anterior: una lectura perdida o repetida no pierde ni
// duplica nada, y no hace falta confirmar lo leído. Cada arranque del coprocesador lleva su número de sesión
// (aleatorio): al cambiar, el panel se resincroniza sin inventar giros ni clics.
//
// Detalle de las tramas y de las órdenes en el panel: docs/I2C_PROTOCOL.md.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace copro {

constexpr uint8_t I2C_ADDR   = 0x42;
constexpr uint8_t VERSION    = 1;
constexpr size_t STATUS_LEN  = 28;
constexpr size_t CMD_MAX     = 32;   // trama de orden completa: orden, longitud, datos y CRC
constexpr size_t CMD_PAYLOAD = CMD_MAX - 3;

// flags del bloque de estado
enum : uint8_t {
  F_PROBE_SEEN   = 0x01,   // el MAX31865 responde
  F_PROBE_OK     = 0x02,   // lectura válida (sin fallo del MAX31865)
  F_WIFI         = 0x04,
  F_MQTT         = 0x08,
  F_STORAGE      = 0x10,
  F_BUZZER_MUTED = 0x20,
  F_OTA          = 0x40,   // en modo actualización por BLE (anuncia "DotCopro-OTA")
  F_OTA_LINK     = 0x80,   // ... con el navegador conectado
};

// Pulsadores: bits de "down"
enum : uint8_t { DOWN_A = 0x01, DOWN_B = 0x02 };

// Contadores de un encoder (todos dan la vuelta: se restan en uint8_t / int16_t)
struct Knob {
  int16_t pos   = 0;   // clics mecánicos acumulados (girar a la derecha suma)
  uint8_t press = 0;   // pulsado (en cuanto se confirma, sin esperar a soltar: la tara responde al instante)
  uint8_t click = 0;   // clic simple (tras la ventana del doble clic)
  uint8_t dbl   = 0;   // doble clic
  uint8_t hold  = 0;   // pulsación larga
};

struct Status {
  uint8_t version     = VERSION;
  uint8_t flags       = 0;
  uint8_t session     = 0;   // cambia en cada arranque del coprocesador
  uint8_t beat        = 0;   // sube con cada bloque nuevo (el panel sabe si el coprocesador sigue vivo)
  uint8_t probeFault  = 0;   // registro de fallos del MAX31865 (0 = bien)
  uint8_t down        = 0;   // DOWN_A | DOWN_B
  Knob knob[2];              // 0 = "Ajustes" (izquierda), 1 = "Acción" (derecha)
  int16_t tempCx100   = 0;   // °C × 100 (sin filtrar: el panel filtra con core::TempTracker)
  uint16_t tempSeq    = 0;   // número de lectura (sube con cada una nueva)
  uint16_t settingsRev = 0;  // cambia cuando hay ajustes nuevos (Home Assistant)
  uint16_t rtdRaw     = 0;   // código RTD de 15 bits del MAX31865 (diagnóstico)
  uint8_t batt20mV    = 0;   // tensión de la 18650 en pasos de 20 mV (0-5,10 V); 0 = sin lectura (sin divisor,
                             // interruptor abierto). Era el byte reservado: un panel antiguo lo ignora
};

constexpr uint8_t battTo20mV(float volts) {
  return volts <= 0.0f ? 0 : volts >= 5.1f ? 255 : (uint8_t)(volts * 50.0f + 0.5f);
}
constexpr float battVolts(uint8_t b20) { return b20 * 0.02f; }

uint8_t crc8(const uint8_t* data, size_t n);   // CRC-8 polinomio 0x31, inicial 0xFF (el de Sensirion)

void packStatus(const Status& s, uint8_t out[STATUS_LEN]);
// false si la longitud, la versión o el CRC no cuadran (bus sin coprocesador: todo 0xFF o 0x00)
bool unpackStatus(const uint8_t* in, size_t n, Status& s);

// ------------------------------------------------------------------------------------------- órdenes
enum Cmd : uint8_t {
  CMD_PING   = 0x01,   // sin datos
  CMD_BEEP   = 0x02,   // [patrón Beep]
  CMD_TONE   = 0x03,   // [Hz lo, Hz hi, ms lo, ms hi]
  CMD_SET    = 0x04,   // [clave Set, valor]
  CMD_OTA    = 0x05,   // [PIN: 6 cifras ASCII] entra en modo actualización por BLE; sin datos: sale (reinicia)
  CMD_CON    = 0x06,   // [salida de la consola del panel, 0-29 bytes]. La lectura siguiente devuelve un bloque
                       // de consola (packCon) en vez del de estado: lo tecleado en el PC para el panel
  // 0x10-0x1F almacenamiento (historial, ajustes, trazas) · 0x20-0x2F telemetría (Home Assistant): por definir
};

enum Beep : uint8_t {
  BEEP_CLICK = 1,   // tara, confirmación: clic corto
  BEEP_STEP  = 2,   // fin del bloom, etapa alcanzada: dos pitidos
  BEEP_GOAL  = 3,   // objetivo de espresso o de leche: pitido largo
  BEEP_LOW   = 4,   // batería baja: tres pitidos graves
  BEEP_ERROR = 5,   // aviso, no se puede: dos graves
  BEEP_TEST  = 6,   // prueba: los tonos de 500 a 4000 Hz
};

enum Set : uint8_t {
  SET_MUTE          = 1,   // 0/1
  SET_BUZZER_ACTIVE = 2,   // 0 = zumbador pasivo (tono por PWM), 1 = activo (tono fijo, solo duraciones)
  SET_LED           = 3,   // 0/1: LED RGB de diagnóstico de la DevKitC (se apaga ya montado en la caja)
  SET_VOLUME        = 4,   // 0-100 %: ancho de pulso del zumbador pasivo (0 = sin sonido)
};

struct Command {
  uint8_t cmd = 0;
  uint8_t len = 0;
  uint8_t data[CMD_PAYLOAD] = {0};
};

// Empaqueta [cmd][len][datos][crc]; devuelve los bytes escritos (0 si no cabe)
size_t buildCommand(uint8_t cmd, const uint8_t* data, uint8_t len, uint8_t* out, size_t outMax);
bool parseCommand(const uint8_t* in, size_t n, Command& c);

// ------------------------------------------------------------------------------------------- consola del panel
// La consola del panel viaja por el coprocesador hasta el PC (TCP). El panel manda su salida con CMD_CON y lee
// a continuación un bloque de consola, del mismo tamaño que el de estado y con otra marca en el byte 0:
//   [CON_MAGIC][flags][len][datos: hasta CON_DATA_MAX][relleno 0][crc]
// flags: CON_CLIENT = hay un PC conectado (si no, el panel no manda su salida).
constexpr uint8_t CON_MAGIC    = 0xC1;   // nunca coincide con VERSION: el panel distingue los dos bloques
constexpr size_t CON_DATA_MAX  = STATUS_LEN - 4;
enum : uint8_t { CON_CLIENT = 0x01 };

struct ConBlock {
  uint8_t flags = 0;
  uint8_t len   = 0;
  uint8_t data[CON_DATA_MAX] = {0};
};

void packCon(const ConBlock& c, uint8_t out[STATUS_LEN]);
bool unpackCon(const uint8_t* in, size_t n, ConBlock& c);   // false si no es un bloque de consola válido

// Patrones de pitido: pasos de tono (Hz, ms sonando, ms de silencio). Hz = 0: silencio.
struct BeepStep { uint16_t hz; uint16_t onMs; uint16_t offMs; };
// Devuelve el patrón y su número de pasos (nullptr y 0 si no existe)
const BeepStep* beepPattern(uint8_t beep, uint8_t& n);

// ------------------------------------------------------------------------------------------- lado del panel
// Convierte bloques de estado sucesivos en sucesos: giros y pulsaciones desde la lectura anterior.
struct KnobEvents {
  int16_t turn  = 0;   // clics de giro (+ derecha)
  uint8_t press = 0;
  uint8_t click = 0;
  uint8_t dbl   = 0;
  uint8_t hold  = 0;
  bool any() const { return turn || press || click || dbl || hold; }
};

class InputTracker {
 public:
  // Devuelve false (sin sucesos) en la primera lectura y cuando el coprocesador ha reiniciado (sesión nueva)
  bool update(const Status& s, KnobEvents out[2]);
  bool newTemp(const Status& s);   // hay una lectura de temperatura que no se había visto
  void reset() { synced_ = false; }

 private:
  bool synced_      = false;
  uint8_t session_  = 0;
  Knob last_[2];
  bool tempSeen_    = false;
  uint16_t tempSeq_ = 0;
};

}  // namespace copro
