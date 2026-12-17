#include "panel_console.h"

#include <esp_heap_caps.h>

PanelConsole Con;

namespace {

// Salida hacia el PC: anillo en PSRAM (la RAM interna es para el BLE y LVGL). Escriben varias tareas
// (interfaz, BLE, enlace) y lee la del enlace: todo bajo g_mux, con copias cortas.
constexpr size_t OUT_SIZE = 16384;
constexpr size_t IN_SIZE  = 512;
uint8_t *g_out = nullptr;
size_t g_outHead = 0, g_outLen = 0;
uint8_t g_in[IN_SIZE];
size_t g_inHead = 0, g_inLen = 0;
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;

}  // namespace

void PanelConsole::begin() {
  if (!g_out) g_out = (uint8_t *)heap_caps_malloc(OUT_SIZE, MALLOC_CAP_SPIRAM);
}

size_t PanelConsole::write(uint8_t c) { return write(&c, 1); }

size_t PanelConsole::write(const uint8_t *buf, size_t n) {
  Serial.write(buf, n);
  if (remote_ && !raw_ && g_out) {
    portENTER_CRITICAL(&g_mux);
    for (size_t i = 0; i < n && g_outLen < OUT_SIZE; i++, g_outLen++)   // lleno: lo que no cabe se pierde
      g_out[(g_outHead + g_outLen) % OUT_SIZE] = buf[i];
    portEXIT_CRITICAL(&g_mux);
  }
  return n;
}

int PanelConsole::available() {
  portENTER_CRITICAL(&g_mux);
  const int r = (int)g_inLen;
  portEXIT_CRITICAL(&g_mux);
  return Serial.available() + r;
}

int PanelConsole::read() {
  if (Serial.available()) return Serial.read();
  int c = -1;
  portENTER_CRITICAL(&g_mux);
  if (g_inLen) { c = g_in[g_inHead]; g_inHead = (g_inHead + 1) % IN_SIZE; g_inLen--; }
  portEXIT_CRITICAL(&g_mux);
  return c;
}

int PanelConsole::peek() {
  if (Serial.available()) return Serial.peek();
  int c = -1;
  portENTER_CRITICAL(&g_mux);
  if (g_inLen) c = g_in[g_inHead];
  portEXIT_CRITICAL(&g_mux);
  return c;
}

void PanelConsole::flush() { Serial.flush(); }

bool PanelConsole::sendRaw(const uint8_t *buf, size_t n, uint32_t timeoutMs) {
  const uint32_t t0 = millis();
  while (n) {
    if (!remote_ || !g_out || millis() - t0 > timeoutMs) return false;
    portENTER_CRITICAL(&g_mux);
    size_t k = 0;
    for (; k < n && g_outLen < OUT_SIZE; k++, g_outLen++) g_out[(g_outHead + g_outLen) % OUT_SIZE] = buf[k];
    portEXIT_CRITICAL(&g_mux);
    buf += k;
    n -= k;
    if (n) vTaskDelay(pdMS_TO_TICKS(5));   // lleno: espera a que el enlace lo mande
  }
  return true;
}

size_t PanelConsole::takeOut(uint8_t *dst, size_t max) {
  portENTER_CRITICAL(&g_mux);
  size_t n = g_outLen < max ? g_outLen : max;
  for (size_t i = 0; i < n; i++) dst[i] = g_out[(g_outHead + i) % OUT_SIZE];
  g_outHead = (g_outHead + n) % OUT_SIZE;
  g_outLen -= n;
  portEXIT_CRITICAL(&g_mux);
  return n;
}

size_t PanelConsole::pendingOut() {
  portENTER_CRITICAL(&g_mux);
  const size_t n = g_outLen;
  portEXIT_CRITICAL(&g_mux);
  return n;
}

void PanelConsole::putIn(const uint8_t *src, size_t n) {
  portENTER_CRITICAL(&g_mux);
  for (size_t i = 0; i < n && g_inLen < IN_SIZE; i++, g_inLen++) g_in[(g_inHead + g_inLen) % IN_SIZE] = src[i];
  portEXIT_CRITICAL(&g_mux);
}

void PanelConsole::setRemote(bool on) {
  if (on == remote_) return;
  remote_ = on;
  if (!on) {   // sin PC: lo pendiente ya no le llega a nadie
    portENTER_CRITICAL(&g_mux);
    g_outHead = g_outLen = 0;
    portEXIT_CRITICAL(&g_mux);
  }
}
