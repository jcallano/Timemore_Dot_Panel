// Comprobaciones de una imagen de firmware recibida por OTA (BLE), sin hardware.
//
// - looksLikeAppImage(): la cabecera es la de una aplicación ESP32 (magic 0xE9 y esp_app_desc_t en 0x20).
//   Rechaza el .bin "merged", el bootloader o cualquier otro archivo.
// - TagScanner: busca la marca del firmware en el flujo, troceado como llegue (KMP). Cada firmware lleva su
//   marca literal en la flash (p. ej. "@@DOTFW=PANEL@@") y solo acepta imágenes que la contengan: así no se
//   graba el firmware del coprocesador en el panel, ni el del OLED en ninguno de los dos.
//   La marca la define cada firmware; el núcleo no la conoce (si la conociera, estaría en los dos binarios).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ota {

bool looksLikeAppImage(const uint8_t* b, size_t n);

class TagScanner {
 public:
  static constexpr size_t MAX_TAG = 32;
  // false si la marca está vacía o es más larga que MAX_TAG
  bool begin(const char* tag);
  void feed(const uint8_t* d, size_t n);
  bool found() const { return found_; }

 private:
  char tag_[MAX_TAG] = {0};
  uint8_t fail_[MAX_TAG] = {0};
  size_t len_ = 0, k_ = 0;
  bool found_ = false;
};

}  // namespace ota
