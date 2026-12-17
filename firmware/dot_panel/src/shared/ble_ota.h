// Actualización del firmware por Bluetooth (BLE OTA), común al panel de 7" y al coprocesador.
//
// Mismo protocolo (versión 1) y servicio que el Timemore Dot OLED: la página web Web Bluetooth de ese
// proyecto (docs/ota/) sirve también aquí. Detalle del protocolo en docs/BLE_OTA.md.
//
// Copia de firmware/shared/: no editar en src/shared de cada sketch (tools/sync_core.ps1 la trae).
#pragma once

#include <stdint.h>

enum BleOtaState : uint8_t {
  BLE_OTA_WAITING = 0,   // anunciando, sin navegador
  BLE_OTA_CONNECTED,     // navegador conectado
  BLE_OTA_RECEIVING,     // recibiendo (done / total)
  BLE_OTA_VERIFYING,     // comprobando la imagen
  BLE_OTA_DONE,          // grabada y verificada: reinicia en un momento
  BLE_OTA_WRONG_PIN,
  BLE_OTA_NOT_FIRMWARE,  // no es una aplicación ESP32
  BLE_OTA_WRONG_DEVICE,  // es un firmware, pero de otro aparato (sin la marca de este)
  BLE_OTA_TOO_LARGE,
  BLE_OTA_FAILED,        // error al escribir, datos perdidos o tiempo agotado
  BLE_OTA_LOST,          // se cortó la conexión a medias
};

struct BleOtaConfig {
  const char* name;      // nombre BLE que se anuncia ("DotPanel-OTA")
  const char* pin;       // 6 cifras ASCII que muestra el aparato
  const char* tag;       // marca que debe llevar la imagen (la del propio firmware)
  uint32_t idleMs;       // sin actividad durante este tiempo -> sale
  bool (*cancel)();      // true = salir (puede ser nullptr)
  void (*status)(BleOtaState st, uint32_t done, uint32_t total);   // para la pantalla o el LED (nullptr)
  void (*beforeFlash)() = nullptr;   // justo antes de empezar a grabar, con el PIN ya comprobado (nullptr):
                                     // el coprocesador suelta ahí su I2C (al grabar no puede atenderlo)
};

// Arranca NimBLE como servidor con el servicio OTA y atiende la subida. La pila BLE debe estar parada
// (ningún otro uso de NimBLE). Tras una subida correcta reinicia y no vuelve; si se cancela, se agota el
// tiempo o hay 5 PIN incorrectos, devuelve el control (el llamador decide: normalmente reiniciar).
void ble_ota_run(const BleOtaConfig& cfg);

const char* ble_ota_state_text(BleOtaState st);   // texto corto en mayúsculas, para la pantalla
