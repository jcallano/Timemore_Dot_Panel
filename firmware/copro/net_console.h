// Red del coprocesador: WiFi (cliente), consola por TCP y actualización por WiFi (ArduinoOTA).
//
// - La consola Con escribe a la vez en el USB y en el cliente TCP conectado (puerto 23), y lee de los dos:
//   las mismas órdenes de una letra que por el puerto serie. Desde el PC: tools/consola.ps1.
// - El firmware se sube por WiFi con tools/subir_copro.ps1 (espota del core, puerto 3232, con clave).
// - La red y las claves viven en la NVS del coprocesador (nunca en el repo): órdenes 'W' y 'O' por el USB.
// - Nombre en la red: dotcopro (dotcopro.local por mDNS).
#pragma once

#include <Arduino.h>
#include <Preferences.h>

class Console : public Stream {
 public:
  void begin();
  size_t write(uint8_t c) override;
  size_t write(const uint8_t *buf, size_t n) override;
  int available() override;
  int read() override;
  int peek() override;
  void flush() override;
  using Print::write;
};
extern Console Con;

void net_begin(Preferences &prefs);
void net_loop();                                   // en loop(): OTA, clientes de la consola, reconexión
bool net_connected();                              // WiFi con IP
bool net_ota_active();                             // subiendo un firmware por WiFi
void net_print_status();
void net_set_wifi(Preferences &prefs, const String &arg);       // "red|clave" (vacío: borra y desconecta)
void net_set_ota_pass(Preferences &prefs, const String &pass);  // clave de la subida por WiFi

// Definida en copro.ino: suelta el esclavo I2C en el hueco entre dos lecturas del panel y reinicia. Si el
// coprocesador se reinicia a mitad de una lectura, el maestro I2C del panel se queda colgado (táctil incluido)
// hasta que se reinicia el panel. Todo reinicio voluntario pasa por aquí.
void safe_restart();
void i2c_release();   // suelta el esclavo I2C hasta el reinicio (antes de grabar la flash)
