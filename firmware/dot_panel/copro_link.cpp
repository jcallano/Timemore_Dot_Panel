#include "copro_link.h"

#include <Arduino.h>
#include <string.h>
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "i2c.h"
#include "panel_console.h"

extern DEV_I2C_Port handle;   // el bus del táctil y del expansor (i2c.cpp)

namespace {

constexpr uint32_t PERIOD_MS   = 20;     // lectura del estado
constexpr uint32_t SEARCH_MS   = 2000;   // sin coprocesador: buscarlo cada 2 s
constexpr int TIMEOUT_MS       = 10;     // por transacción (el coprocesador estira el reloj al contestar)
constexpr int MAX_FAILS        = 5;      // lecturas fallidas seguidas para darlo por perdido

i2c_master_dev_handle_t g_dev = nullptr;
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
QueueHandle_t g_txq = nullptr;           // órdenes ya empaquetadas
struct Tx { uint8_t len; uint8_t b[copro::CMD_MAX]; };

copro::InputTracker g_in;
copro::KnobEvents g_ev[2];               // acumulados hasta que la interfaz los recoge
bool g_evPending = false;
bool g_tempNew = false;
float g_tempC = 0.0f;
bool g_tempOk = false;
uint32_t g_tempMs = 0;
CoproInfo g_info = {};
volatile bool g_trace = false;
volatile int g_volume = -1;             // el del panel (-1: aún no fijado); se manda en cada conexión
uint8_t g_lastSession = 0;

void add(copro::KnobEvents& a, const copro::KnobEvents& b) {
  a.turn += b.turn; a.press += b.press; a.click += b.click; a.dbl += b.dbl; a.hold += b.hold;
}

bool attach() {
  if (g_dev) return true;
  if (!handle.bus) return false;
  if (i2c_master_probe(handle.bus, copro::I2C_ADDR, TIMEOUT_MS) != ESP_OK) return false;
  i2c_device_config_t cfg = {};
  cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  cfg.device_address  = copro::I2C_ADDR;
  cfg.scl_speed_hz    = 400000;
  return i2c_master_bus_add_device(handle.bus, &cfg, &g_dev) == ESP_OK;
}

// Consola del panel por el coprocesador (panel_console.h). Sin PC conectado, solo pregunta cada CON_POLL_MS si
// hay uno; con PC, en cada ciclo manda hasta CON_CHUNKS trozos de salida (~5,8 KB/s) y recoge lo tecleado.
constexpr uint32_t CON_POLL_MS = 250;
constexpr int CON_CHUNKS       = 4;
// Con mucho pendiente (la captura de pantalla, orden P) se mandan más trozos por ciclo: ~23 KB/s. Cada trozo
// ocupa el bus del táctil ~1 ms; en una captura el táctil va lento unos segundos.
constexpr int CON_CHUNKS_FAST  = 16;
constexpr size_t CON_FAST_FROM = 1024;

void console_exchange() {
  static uint32_t last = 0;
  if (!Con.remote() && millis() - last < CON_POLL_MS) return;
  last = millis();
  uint8_t chunk[copro::CMD_PAYLOAD];
  uint8_t frame[copro::CMD_MAX];
  const int chunks = Con.pendingOut() >= CON_FAST_FROM ? CON_CHUNKS_FAST : CON_CHUNKS;
  for (int i = 0; i < chunks; i++) {
    const size_t n = Con.remote() ? Con.takeOut(chunk, sizeof(chunk)) : 0;
    const size_t len = copro::buildCommand(copro::CMD_CON, chunk, (uint8_t)n, frame, sizeof(frame));
    if (!len || i2c_master_transmit(g_dev, frame, len, TIMEOUT_MS) != ESP_OK) return;
    if (!Con.pendingOut()) break;
  }
  uint8_t b[copro::STATUS_LEN];
  if (i2c_master_receive(g_dev, b, sizeof(b), TIMEOUT_MS) != ESP_OK) return;
  copro::ConBlock cb;
  if (!copro::unpackCon(b, sizeof(b), cb)) return;   // coprocesador sin consola (firmware viejo): nada
  Con.setRemote(cb.flags & copro::CON_CLIENT);
  if (cb.len) Con.putIn(cb.data, cb.len);
}

void lost() {
  g_lastSession = 0;
  bool was;
  portENTER_CRITICAL(&g_mux);
  was = g_info.present;
  g_info.present = false;
  portEXIT_CRITICAL(&g_mux);
  g_in.reset();
  Con.setRemote(false);
  if (was) Con.println("[COP] coprocesador perdido");
}

void link_task(void*) {
  int fails = 0;
  uint32_t lastSearch = 0;
  bool announced = false;
  bool searching = false;   // perdido: se prueba con una lectura cada SEARCH_MS
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(PERIOD_MS));
    // Sin coprocesador (nunca visto, o perdido: reinicio, subida de firmware), un intento cada SEARCH_MS en
    // vez de leer a 50 Hz, para no ocupar el bus del táctil con lecturas que fallan.
    if (!g_dev || searching) {
      if (millis() - lastSearch < SEARCH_MS && lastSearch) continue;
      lastSearch = millis();
      if (!attach()) continue;
    }

    // Órdenes pendientes (pitidos, ajustes)
    Tx tx;
    while (xQueueReceive(g_txq, &tx, 0) == pdTRUE) {
      if (i2c_master_transmit(g_dev, tx.b, tx.len, TIMEOUT_MS) != ESP_OK) {
        portENTER_CRITICAL(&g_mux); g_info.nacks++; portEXIT_CRITICAL(&g_mux);
      }
    }

    // Bloque de estado
    uint8_t b[copro::STATUS_LEN];
    const int64_t t0 = esp_timer_get_time();
    const esp_err_t err = i2c_master_receive(g_dev, b, sizeof(b), TIMEOUT_MS);
    const uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
    copro::Status s;
    const bool ok = err == ESP_OK && copro::unpackStatus(b, sizeof(b), s);
    if (!ok) {
      portENTER_CRITICAL(&g_mux);
      if (err == ESP_OK) g_info.badCrc++; else g_info.nacks++;
      portEXIT_CRITICAL(&g_mux);
      if (searching) continue;
      if (++fails >= MAX_FAILS) {
        fails = 0; lost(); announced = false;
        searching = true;
        lastSearch = millis();   // el siguiente intento, dentro de SEARCH_MS
      }
      continue;
    }
    fails = 0;
    searching = false;

    // Coprocesador nuevo o reiniciado: los ajustes del panel mandan
    if (s.session != g_lastSession) {
      g_lastSession = s.session;
      if (g_volume >= 0) {
        uint8_t d[2] = {copro::SET_VOLUME, (uint8_t)g_volume};
        Tx t;
        t.len = (uint8_t)copro::buildCommand(copro::CMD_SET, d, 2, t.b, sizeof(t.b));
        if (t.len) xQueueSend(g_txq, &t, 0);
      }
    }

    copro::KnobEvents ev[2];
    const bool got = g_in.update(s, ev);
    const bool tnew = g_in.newTemp(s);
    portENTER_CRITICAL(&g_mux);
    g_info.present = true;
    g_info.flags = s.flags;
    g_info.session = s.session;
    g_info.probeFault = s.probeFault;
    g_info.rtdRaw = s.rtdRaw;
    g_info.batt20mV = s.batt20mV;
    g_info.reads++;
    if (us > g_info.maxReadUs) g_info.maxReadUs = us;
    if (got) { add(g_ev[0], ev[0]); add(g_ev[1], ev[1]); g_evPending = true; }
    if (tnew) {
      g_tempNew = true;
      g_tempC = s.tempCx100 / 100.0f;
      g_tempOk = (s.flags & copro::F_PROBE_OK) != 0;
      g_tempMs = millis();
    }
    portEXIT_CRITICAL(&g_mux);

    if (!announced) {
      announced = true;
      Con.printf("[COP] coprocesador en 0x%02X (sesion %02X, lectura %lu us)\n", copro::I2C_ADDR, s.session,
                    (unsigned long)us);
    }
    if (g_trace && got)
      for (int i = 0; i < 2; i++)
        if (ev[i].any())
          Con.printf("[COP] %s: giro %+d pulsa %u clic %u doble %u larga %u\n", i ? "Accion " : "Ajustes",
                        ev[i].turn, ev[i].press, ev[i].click, ev[i].dbl, ev[i].hold);

    console_exchange();
  }
}

void send(uint8_t cmd, const uint8_t* data, uint8_t len) {
  if (!g_txq) return;
  Tx tx;
  tx.len = (uint8_t)copro::buildCommand(cmd, data, len, tx.b, sizeof(tx.b));
  if (tx.len) xQueueSend(g_txq, &tx, 0);
}

}  // namespace

void copro_begin() {
  esp_log_level_set("i2c.master", ESP_LOG_NONE);   // sin coprocesador, cada NACK escribiría un error
  g_txq = xQueueCreate(8, sizeof(Tx));
  // Núcleo 0, con el BLE: el núcleo 1 es de LVGL. La tarea pasa casi todo el tiempo dormida o esperando al bus.
  xTaskCreatePinnedToCore(link_task, "copro", 4096, nullptr, 3, nullptr, 0);
}

bool copro_take_events(copro::KnobEvents out[2]) {
  portENTER_CRITICAL(&g_mux);
  const bool p = g_evPending;
  out[0] = g_ev[0];
  out[1] = g_ev[1];
  g_ev[0] = copro::KnobEvents();
  g_ev[1] = copro::KnobEvents();
  g_evPending = false;
  portEXIT_CRITICAL(&g_mux);
  return p;
}

bool copro_take_temp(float* celsius, bool* ok, uint32_t* ms) {
  portENTER_CRITICAL(&g_mux);
  const bool n = g_tempNew;
  *celsius = g_tempC;
  *ok = g_tempOk;
  *ms = g_tempMs;
  g_tempNew = false;
  portEXIT_CRITICAL(&g_mux);
  return n;
}

void copro_beep(uint8_t beep) { send(copro::CMD_BEEP, &beep, 1); }
void copro_tone(uint16_t hz, uint16_t ms) {
  const uint8_t d[4] = {(uint8_t)(hz & 0xFF), (uint8_t)(hz >> 8), (uint8_t)(ms & 0xFF), (uint8_t)(ms >> 8)};
  send(copro::CMD_TONE, d, 4);
}
void copro_set(uint8_t key, uint8_t value) {
  const uint8_t d[2] = {key, value};
  send(copro::CMD_SET, d, 2);
}
void copro_set_volume(uint8_t pct) {
  if (pct > 100) pct = 100;
  g_volume = pct;
  copro_set(copro::SET_VOLUME, pct);
}
void copro_ota(const char* pin) {
  static const uint8_t none = 0;
  if (pin == nullptr) { send(copro::CMD_OTA, &none, 0); return; }
  send(copro::CMD_OTA, (const uint8_t*)pin, 6);
}
void copro_info(CoproInfo* out) {
  portENTER_CRITICAL(&g_mux);
  *out = g_info;
  portEXIT_CRITICAL(&g_mux);
}
void copro_set_trace(bool on) { g_trace = on; }
