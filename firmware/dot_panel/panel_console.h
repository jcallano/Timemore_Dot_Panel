// Consola del panel: el puerto serie (USB) y, sin cable, el PC por el coprocesador.
//
// Con escribe en el USB y, si hay un PC conectado a la consola del panel en el coprocesador (puerto 2323),
// también en un buffer que copro_link manda por I2C (CMD_CON). Lee del USB y de lo que llega del PC por el
// mismo camino: las órdenes de una letra funcionan igual por los dos. Desde el PC: tools/consola.ps1 -Panel.
// La captura de pantalla cruda (D, fb_dump) va solo por el USB: son 1,2 MB. Por WiFi, la orden P la manda
// comprimida por este mismo camino (tools/captura.ps1).
#pragma once

#include <Arduino.h>

class PanelConsole : public Stream {
 public:
  void begin();                                   // después de Serial.begin()
  size_t write(uint8_t c) override;
  size_t write(const uint8_t *buf, size_t n) override;
  int available() override;
  int read() override;
  int peek() override;
  void flush() override;
  using Print::write;

  // Lado del enlace I2C (tarea de copro_link)
  size_t takeOut(uint8_t *dst, size_t max);       // salida pendiente para el PC
  size_t pendingOut();
  void putIn(const uint8_t *src, size_t n);       // lo tecleado en el PC
  void setRemote(bool on);                        // hay un PC conectado (lo dice el coprocesador)
  bool remote() const { return remote_; }

  // Captura de pantalla por WiFi (orden P): mientras dura, el resto de la consola sale solo por el USB y
  // sendRaw() escribe datos binarios esperando a que haya sitio (false si el PC se desconecta o pasa timeoutMs).
  void beginRaw() { raw_ = true; }
  void endRaw() { raw_ = false; }
  bool sendRaw(const uint8_t *buf, size_t n, uint32_t timeoutMs);

 private:
  volatile bool remote_ = false;
  volatile bool raw_ = false;
};

extern PanelConsole Con;
