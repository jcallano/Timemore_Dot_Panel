// Actualización del firmware por BLE: servidor NimBLE (ver ble_ota.h y docs/BLE_OTA.md).
//
// PROTOCOLO (versión 1, el del Timemore Dot OLED). Enteros little-endian.
//   Control c0de0002-... (write con respuesta + notify):
//     -> 01 START [tamaño u32][PIN 6 ASCII]   <- 81 [estado][mtu u16][versión]
//     -> 03 END                               <- 83 [estado]          (0 = OK -> reinicio)
//     -> 04 ABORT                             <- 84 00
//                                             <- 82 [escritos u32]    progreso tras cada bloque de 4 KB
//                                             <- EE [código][recibidos u32]  error
//     -> 05 SET / 06 TIME (ajustes del OLED)  <- 85/86 02 (no válido aquí)
//     Estados de START: 0 OK, 1 PIN incorrecto, 2 tamaño no válido, 3 no cabe.
//     Errores EE: 1 desfase, 2 fallo de escritura, 3 búfer lleno, 4 no es firmware (o de otro aparato),
//     5 tiempo agotado, 6 recibido de más.
//   Datos c0de0003-... (write sin respuesta): [offset u32][bytes]. El cliente no envía más de 8 KB sin
//     confirmar por un progreso 82.
// La escritura en flash se hace en la tarea que llama a ble_ota_run(), nunca en la de NimBLE: el callback
// solo copia los datos a un StreamBuffer.
#include "ble_ota.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Update.h>
#include <freertos/stream_buffer.h>

#include "../core/ota_image.h"

namespace {

const char* SVC_UUID  = "c0de0001-7d2e-4b5a-9c1e-0a7e5d0f0a01";
const char* CTRL_UUID = "c0de0002-7d2e-4b5a-9c1e-0a7e5d0f0a01";
const char* DATA_UUID = "c0de0003-7d2e-4b5a-9c1e-0a7e5d0f0a01";
constexpr uint8_t  PROTO_VERSION = 1;
constexpr size_t   STREAM_BYTES  = 16384;   // el cliente usa una ventana de 8 KB
constexpr size_t   BLOCK_BYTES   = 4096;
constexpr uint32_t STALL_MS      = 20000;   // 20 s sin datos durante una subida -> abortar
constexpr uint8_t  MAX_PIN_TRIES = 5;

enum : uint8_t { CMD_START = 0x01, CMD_END = 0x03, CMD_ABORT = 0x04, CMD_SET = 0x05, CMD_TIME = 0x06 };

StreamBufferHandle_t g_stream = nullptr;
NimBLECharacteristic* g_ctrl  = nullptr;

// Compartido entre los callbacks de NimBLE y el bucle
volatile bool     g_receiving = false;
volatile uint32_t g_size      = 0;
volatile uint32_t g_rx        = 0;
volatile uint8_t  g_rxError   = 0;
volatile bool     g_connected = false;
volatile uint16_t g_mtu       = 23;
volatile uint32_t g_lastRxMs  = 0;
volatile bool     g_ctrlPending = false;
uint8_t           g_ctrlBuf[112];
volatile size_t   g_ctrlLen   = 0;

void notify(const uint8_t* d, size_t n) {
  if (g_ctrl == nullptr || !g_connected) return;
  g_ctrl->setValue(d, n);
  g_ctrl->notify();
}

void notifyError(uint8_t code, uint32_t v) {
  const uint8_t m[6] = {0xEE, code, (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
  notify(m, sizeof(m));
}

class ServerCb : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* s, NimBLEConnInfo& ci) override {
    g_connected = true;
    g_mtu = ci.getMTU();
    s->updateConnParams(ci.getConnHandle(), 6, 12, 0, 400);   // 7.5-15 ms: subida rápida
  }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) override { g_connected = false; }
  void onMTUChange(uint16_t mtu, NimBLEConnInfo&) override { g_mtu = mtu; }
};

class CtrlCb : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo& ci) override {
    g_mtu = ci.getMTU();
    NimBLEAttValue v = c->getValue();
    if (v.length() == 0 || v.length() > sizeof(g_ctrlBuf) || g_ctrlPending) return;
    memcpy(g_ctrlBuf, v.data(), v.length());
    g_ctrlLen = v.length();
    g_ctrlPending = true;
  }
};

class DataCb : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo&) override {
    if (!g_receiving || g_rxError != 0) return;
    NimBLEAttValue v = c->getValue();
    if (v.length() <= 4) return;
    const uint8_t* d = v.data();
    const uint32_t off = (uint32_t)d[0] | ((uint32_t)d[1] << 8) | ((uint32_t)d[2] << 16) | ((uint32_t)d[3] << 24);
    const size_t n = v.length() - 4;
    if (off != g_rx)          { g_rxError = 1; return; }
    if (g_rx + n > g_size)    { g_rxError = 6; return; }
    if (xStreamBufferSend(g_stream, d + 4, n, 0) != n) { g_rxError = 3; return; }
    g_rx = g_rx + n;
    g_lastRxMs = millis();
  }
};

ServerCb g_serverCb;
CtrlCb   g_ctrlCb;
DataCb   g_dataCb;

}  // namespace

const char* ble_ota_state_text(BleOtaState st) {
  switch (st) {
    case BLE_OTA_WAITING:      return "ESPERANDO AL NAVEGADOR";
    case BLE_OTA_CONNECTED:    return "NAVEGADOR CONECTADO";
    case BLE_OTA_RECEIVING:    return "RECIBIENDO";
    case BLE_OTA_VERIFYING:    return "COMPROBANDO";
    case BLE_OTA_DONE:         return "LISTO: REINICIANDO";
    case BLE_OTA_WRONG_PIN:    return "PIN INCORRECTO";
    case BLE_OTA_NOT_FIRMWARE: return "ESE ARCHIVO NO ES UN FIRMWARE";
    case BLE_OTA_WRONG_DEVICE: return "FIRMWARE DE OTRO APARATO";
    case BLE_OTA_TOO_LARGE:    return "NO CABE";
    case BLE_OTA_FAILED:       return "ERROR: NO SE HA INSTALADO";
    case BLE_OTA_LOST:         return "CONEXI\xC3\x93N PERDIDA";
  }
  return "";
}

void ble_ota_run(const BleOtaConfig& cfg) {
  auto flash_begin = [&](uint32_t n) {   // avisa antes de grabar (cfg.beforeFlash) y abre la partición
    if (cfg.beforeFlash) cfg.beforeFlash();
    return Update.begin(n);
  };
  auto report = [&](BleOtaState st, uint32_t done, uint32_t total) {
    if (cfg.status) cfg.status(st, done, total);
  };
  Serial.printf("[OTA] Modo actualizacion por BLE: '%s', PIN %s\n", cfg.name, cfg.pin);

  if (g_stream == nullptr) g_stream = xStreamBufferCreate(STREAM_BYTES, 1);
  static uint8_t stage[BLOCK_BYTES];
  if (g_stream == nullptr) { report(BLE_OTA_FAILED, 0, 0); return; }

  NimBLEDevice::init(cfg.name);
  NimBLEDevice::setMTU(247);
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);
  NimBLEServer* srv = NimBLEDevice::createServer();
  srv->setCallbacks(&g_serverCb, false);
  srv->advertiseOnDisconnect(true);
  NimBLEService* svc = srv->createService(SVC_UUID);
  g_ctrl = svc->createCharacteristic(CTRL_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::NOTIFY);
  g_ctrl->setCallbacks(&g_ctrlCb);
  NimBLECharacteristic* data = svc->createCharacteristic(DATA_UUID, NIMBLE_PROPERTY::WRITE_NR, 512);
  data->setCallbacks(&g_dataCb);
  srv->start();

  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  NimBLEAdvertisementData advData, scanData;
  advData.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
  advData.addServiceUUID(NimBLEUUID(SVC_UUID));
  scanData.setName(cfg.name);
  adv->setAdvertisementData(advData);
  adv->setScanResponseData(scanData);
  adv->enableScanResponse(true);
  adv->start();
  report(BLE_OTA_WAITING, 0, 0);

  ota::TagScanner tag;
  uint32_t written = 0;
  size_t stageLen = 0;
  uint8_t pinFails = 0;
  bool open = false, wasConnected = false;
  uint32_t lastActivity = millis();

  auto abortUpload = [&](BleOtaState st, uint8_t code) {
    if (open) Update.abort();
    open = false;
    g_receiving = false;
    if (code) notifyError(code, g_rx);
    xStreamBufferReset(g_stream);
    stageLen = 0;
    written = 0;
    Serial.printf("[OTA] Subida cancelada: %s\n", ble_ota_state_text(st));
    report(st, 0, 0);
  };

  for (;;) {
    const uint32_t now = millis();
    if (cfg.cancel && cfg.cancel()) break;
    if (!g_receiving && now - lastActivity > cfg.idleMs) break;

    if (g_connected != wasConnected) {
      wasConnected = g_connected;
      lastActivity = now;
      if (wasConnected) report(BLE_OTA_CONNECTED, 0, 0);
      else if (g_receiving || open) abortUpload(BLE_OTA_LOST, 0);
      else report(BLE_OTA_WAITING, 0, 0);
    }

    if (g_ctrlPending) {
      uint8_t cmd[112];
      const size_t len = g_ctrlLen;
      memcpy(cmd, g_ctrlBuf, len);
      g_ctrlPending = false;
      lastActivity = now;

      if (cmd[0] == CMD_START && len >= 11) {
        const uint32_t size = (uint32_t)cmd[1] | ((uint32_t)cmd[2] << 8) | ((uint32_t)cmd[3] << 16) | ((uint32_t)cmd[4] << 24);
        uint8_t st = 0;
        if (open) { Update.abort(); open = false; }
        g_receiving = false;
        xStreamBufferReset(g_stream);
        stageLen = 0;
        written = 0;
        if (memcmp(&cmd[5], cfg.pin, 6) != 0) {
          st = 1;
          pinFails++;
          report(BLE_OTA_WRONG_PIN, 0, 0);
        } else if (size < 0x24) {
          st = 2;
          report(BLE_OTA_NOT_FIRMWARE, 0, 0);
        } else if (!flash_begin(size)) {
          st = 3;
          Serial.printf("[OTA] Update.begin(%lu): %s\n", (unsigned long)size, Update.errorString());
          report(BLE_OTA_TOO_LARGE, 0, size);
        } else {
          open = true;
          tag.begin(cfg.tag);
          g_size = size;
          g_rx = 0;
          g_rxError = 0;
          g_lastRxMs = now;
          g_receiving = true;
          Serial.printf("[OTA] Recibiendo %lu bytes (MTU %u)\n", (unsigned long)size, (unsigned)g_mtu);
          report(BLE_OTA_RECEIVING, 0, size);
        }
        const uint16_t mtu = g_mtu;
        const uint8_t resp[5] = {0x81, st, (uint8_t)mtu, (uint8_t)(mtu >> 8), PROTO_VERSION};
        notify(resp, sizeof(resp));
        if (pinFails >= MAX_PIN_TRIES) break;

      } else if (cmd[0] == CMD_END) {
        uint8_t st = 1;
        BleOtaState why = BLE_OTA_FAILED;
        report(BLE_OTA_VERIFYING, written, g_size);
        if (open && written == g_size && !tag.found()) {
          why = BLE_OTA_WRONG_DEVICE;          // imagen buena, pero no es de este aparato
          Update.abort();
        } else if (open && written == g_size && Update.end(true)) {
          st = 0;
        } else if (open) {
          Serial.printf("[OTA] Update.end (%lu/%lu): %s\n", (unsigned long)written, (unsigned long)g_size,
                        Update.errorString());
          Update.abort();
        }
        open = false;
        g_receiving = false;
        const uint8_t resp[2] = {0x83, st};
        notify(resp, sizeof(resp));
        if (st == 0) {
          Serial.println("[OTA] Firmware verificado y grabado. Reiniciando...");
          report(BLE_OTA_DONE, written, written);
          delay(800);
          ESP.restart();
        }
        report(why, 0, 0);

      } else if (cmd[0] == CMD_SET || cmd[0] == CMD_TIME) {
        const uint8_t resp[2] = {(uint8_t)(cmd[0] | 0x80), 2};   // ajustes del OLED: no aplican aquí
        notify(resp, sizeof(resp));

      } else if (cmd[0] == CMD_ABORT) {
        abortUpload(BLE_OTA_WAITING, 0);
        const uint8_t resp[2] = {0x84, 0x00};
        notify(resp, sizeof(resp));
      }
    }

    if (g_receiving) {
      if (g_rxError != 0) {
        abortUpload(BLE_OTA_FAILED, g_rxError);
        continue;
      }
      stageLen += xStreamBufferReceive(g_stream, stage + stageLen, BLOCK_BYTES - stageLen, pdMS_TO_TICKS(5));
      const bool last = written + stageLen == g_size;
      if (stageLen == BLOCK_BYTES || (last && stageLen > 0)) {
        if (written == 0 && !ota::looksLikeAppImage(stage, stageLen)) {
          abortUpload(BLE_OTA_NOT_FIRMWARE, 4);
          continue;
        }
        tag.feed(stage, stageLen);
        if (Update.write(stage, stageLen) != stageLen) {
          Serial.printf("[OTA] Update.write: %s\n", Update.errorString());
          abortUpload(BLE_OTA_FAILED, 2);
          continue;
        }
        written += stageLen;
        stageLen = 0;
        const uint8_t prog[5] = {0x82, (uint8_t)written, (uint8_t)(written >> 8), (uint8_t)(written >> 16), (uint8_t)(written >> 24)};
        notify(prog, sizeof(prog));
        lastActivity = millis();
        report(BLE_OTA_RECEIVING, written, g_size);
        if (last && !tag.found()) {
          // toda la imagen recibida sin la marca: se avisa ya (el END también la rechazaría)
          abortUpload(BLE_OTA_WRONG_DEVICE, 4);
          continue;
        }
      } else if (millis() - g_lastRxMs > STALL_MS) {
        abortUpload(BLE_OTA_FAILED, 5);
      }
    } else {
      delay(5);
    }
  }

  Serial.println("[OTA] Saliendo del modo actualizacion");
  if (open) Update.abort();
  adv->stop();
}
