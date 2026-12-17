#include "selftest.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "bookoo_protocol.h"
#include "difluid_protocol.h"
#include "tds_sampler.h"
#include "brew_advisor.h"
#include "taste_model.h"
#include "flow_engine.h"
#include "timemore_protocol.h"
#include "pour_segmenter.h"
#include "esp_guide.h"
#include "pour_guide.h"
#include "power.h"
#include "temperature.h"
#include "copro_protocol.h"
#include "ota_image.h"

namespace {

void (*g_print)(const char*) = nullptr;
int g_fail = 0;
int g_pass = 0;

void check(bool ok, const char* name, const char* detailFmt = nullptr, float a = 0.0f, float b = 0.0f) {
  char line[160];
  if (ok) {
    g_pass++;
    snprintf(line, sizeof(line), "  OK    %s", name);
  } else {
    g_fail++;
    if (detailFmt != nullptr) {
      char detail[80];
      snprintf(detail, sizeof(detail), detailFmt, a, b);
      snprintf(line, sizeof(line), "  FALLO %s (%s)", name, detail);
    } else {
      snprintf(line, sizeof(line), "  FALLO %s", name);
    }
  }
  g_print(line);
}

bool near(float x, float y, float tol) { return fabsf(x - y) <= tol; }

// Trama Open Scale de peso: int32 big-endian en décimas de gramo (+ caudal int16 y byte de estado)
size_t weightFrame(uint8_t* out, size_t cap, int32_t tenths, int16_t flowTenths = 0, uint8_t overload = 0) {
  uint8_t p[9] = {
      static_cast<uint8_t>((tenths >> 24) & 0xFF), static_cast<uint8_t>((tenths >> 16) & 0xFF),
      static_cast<uint8_t>((tenths >> 8) & 0xFF),  static_cast<uint8_t>(tenths & 0xFF),
      static_cast<uint8_t>((flowTenths >> 8) & 0xFF), static_cast<uint8_t>(flowTenths & 0xFF),
      0, 0, overload};
  return tmproto::buildFrame(0x01, 0x01, p, sizeof(p), out, cap);
}

void testProtocol() {
  g_print("[TEST] Protocolo Timemore (core/timemore_protocol)");
  uint8_t buf[64];

  // CRC conocido del protocolo Modbus/Open Scale: "123456789" -> 0x4B37
  const uint8_t ref[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  check(tmproto::crc16(ref, sizeof(ref)) == 0x4B37, "CRC16 (0xA001, 0xFFFF) vector de referencia");

  // Petición de batería: A5 5A 02 05 00 00 + CRC
  size_t n = tmproto::buildFrame(0x02, 0x05, nullptr, 0, buf, sizeof(buf));
  check(n == 8 && buf[0] == 0xA5 && buf[1] == 0x5A && buf[2] == 0x02 && buf[3] == 0x05,
        "buildFrame: peticion de bateria de 8 bytes");
  uint16_t crc = tmproto::crc16(buf, 6);
  check(buf[6] == (crc >> 8) && buf[7] == (crc & 0xFF), "buildFrame: CRC big-endian al final");
  check(tmproto::buildFrame(0x02, 0x05, buf, 40, buf, sizeof(buf)) == 0, "buildFrame: rechaza payload > 32");

  // Peso positivo y negativo
  n = weightFrame(buf, sizeof(buf), 1234);
  tmproto::ParseResult r = tmproto::parsePayload(buf, n);
  check(r.hasWeight && near(r.grams, 123.4f, 0.01f), "Peso Open Scale 123.4 g", "obtenido %.2f", r.grams);
  check(r.sawOpenScaleFrame && r.stable, "Peso Open Scale: trama valida y estable");
  n = weightFrame(buf, sizeof(buf), -52);
  r = tmproto::parsePayload(buf, n);
  check(r.hasWeight && near(r.grams, -5.2f, 0.01f), "Peso Open Scale negativo -5.2 g", "obtenido %.2f", r.grams);

  // Caudal nativo y sobrecarga
  n = weightFrame(buf, sizeof(buf), 2000, 25, 1);
  r = tmproto::parsePayload(buf, n);
  check(r.hasNativeFlow && near(r.nativeFlowGps, 2.5f, 0.01f), "Caudal nativo 2.5 g/s", "obtenido %.2f", r.nativeFlowGps);
  check(!r.stable, "Byte de sobrecarga != 0 -> no estable");

  // Dos tramas en el mismo paquete: gana la última
  size_t n1 = weightFrame(buf, sizeof(buf), 500);
  size_t n2 = weightFrame(buf + n1, sizeof(buf) - n1, 512);
  r = tmproto::parsePayload(buf, n1 + n2);
  check(r.hasWeight && near(r.grams, 51.2f, 0.01f), "Paquete con 2 tramas -> la mas reciente (51.2 g)", "obtenido %.2f", r.grams);
  check(r.frameCount == 2, "Paquete con 2 tramas -> frameCount = 2", "obtenido %.0f", r.frameCount);

  // Cola de la Dot con MTU grande: respuesta a la sonda (02 08) + aviso de bateria + peso en un paquete
  const uint8_t battMix[2] = {3, 80};
  size_t m1 = tmproto::buildFrame(0x01, 0x08, nullptr, 0, buf, sizeof(buf));
  size_t m2 = tmproto::buildFrame(0x01, 0x05, battMix, 2, buf + m1, sizeof(buf) - m1);
  size_t m3 = weightFrame(buf + m1 + m2, sizeof(buf) - m1 - m2, 630);
  r = tmproto::parsePayload(buf, m1 + m2 + m3);
  check(r.frameCount == 3 && r.sawProbeReply && r.hasBattery && r.batteryPct == 80 &&
        r.hasWeight && near(r.grams, 63.0f, 0.01f),
        "Paquete juntado (sonda+bateria+peso): 3 tramas, 63.0 g", "tramas %.0f, %.2f g", r.frameCount, r.grams);

  // Solo 01 01 es peso: una trama 02 01 no debe leerse como peso
  uint8_t p21[9] = {0, 0, 0x04, 0xD2, 0, 0, 0, 0, 0};
  n = tmproto::buildFrame(0x02, 0x01, p21, sizeof(p21), buf, sizeof(buf));
  r = tmproto::parsePayload(buf, n);
  check(!r.hasWeight && r.sawOpenScaleFrame, "Trama 02 01 NO se lee como peso (solo 01 01)");

  // Bytes basura delante de la trama
  uint8_t pre[64] = {0x00, 0x11, 0x22};
  n = weightFrame(pre + 3, sizeof(pre) - 3, 184);
  r = tmproto::parsePayload(pre, n + 3);
  check(r.hasWeight && near(r.grams, 18.4f, 0.01f), "Trama con bytes previos (18.4 g)", "obtenido %.2f", r.grams);

  // Trama truncada: ni peso ni trama válida
  n = weightFrame(buf, sizeof(buf), 1234);
  r = tmproto::parsePayload(buf, n - 3);
  check(!r.hasWeight && !r.sawOpenScaleFrame, "Trama truncada -> descartada");

  // Batería: A5 5A 01 05 00 02 [barras] [%]
  const uint8_t batt[2] = {3, 76};
  n = tmproto::buildFrame(0x01, 0x05, batt, 2, buf, sizeof(buf));
  r = tmproto::parsePayload(buf, n);
  check(r.hasBattery && r.batteryPct == 76 && r.batteryBars == 3 && !r.hasWeight,
        "Bateria 76 % / 3 barras, sin peso");

  // REGRESIÓN (auditoría M7): ACK de 9 bytes (opcode 0x03, 1 byte de payload). Antes caía en el
  // caso C1 y se leía como ~328 g.
  const uint8_t one[1] = {0x00};
  n = tmproto::buildFrame(0x03, 0x05, one, 1, buf, sizeof(buf));
  r = tmproto::parsePayload(buf, n);
  check(n == 9 && !r.hasWeight && r.sawOpenScaleFrame, "ACK de 9 bytes NO se lee como peso (regresion M7)");

  // Otros formatos
  const uint8_t c1[9] = {0x00, 0xE0, 0x47, 0x00, 0x00, 0, 0, 0, 0};  // 18400 mg LE
  r = tmproto::parsePayload(c1, sizeof(c1));
  check(r.hasWeight && near(r.grams, 18.4f, 0.01f), "0x2A6D: int32 LE en mg (18.4 g)", "obtenido %.2f", r.grams);
  const char ascii[] = "  18.4 g";
  r = tmproto::parsePayload(reinterpret_cast<const uint8_t*>(ascii), strlen(ascii));
  check(r.hasWeight && near(r.grams, 18.4f, 0.01f), "ASCII \"  18.4 g\"", "obtenido %.2f", r.grams);
  const uint8_t uart[8] = {0xAA, 0x55, 0x00, 0x00, 0x00, 0xB8, 0x50, 0x00};  // 18.4 g, bateria 80 %
  r = tmproto::parsePayload(uart, sizeof(uart));
  check(r.hasWeight && near(r.grams, 18.4f, 0.01f) && r.hasBattery && r.batteryPct == 80,
        "UART AA 55: 18.4 g y bateria 80 %");
}

// Simula la Dot: paquetes cada 100 ms, peso con resolución 0.1 g que el ADC actualiza cada 200 ms.
struct PourSim {
  FlowEngine fe;
  unsigned long t = 1000;
  float trueWeight = 0.0f;
  float reported = 0.0f;
  int tick = 0;

  void run(float gps, int ms, bool trackPeak = false, float noise = 0.0f) {
    for (int i = 0; i < ms / 100; i++) {
      trueWeight += gps * 0.1f;
      if ((tick++ % 2) == 0) {
        float n = (noise > 0.0f) ? (((tick / 2) % 2) ? noise : -noise) : 0.0f;
        reported = roundf((trueWeight + n) * 10.0f) / 10.0f;
      }
      fe.addSample(t, reported, trackPeak);
      t += 100;
    }
  }
  void jump(float grams) {
    trueWeight += grams;
    reported = roundf(trueWeight * 10.0f) / 10.0f;
    fe.addSample(t, reported, false);
    t += 100;
  }
};

void testFlowEngine() {
  g_print("[TEST] Motor de caudal (core/flow_engine)");

  PourSim s;
  s.run(0.0f, 1000);
  check(s.fe.currentGps == 0.0f && s.fe.stable, "Reposo -> 0 g/s y estable");

  s.run(5.0f, 3000, true);
  check(near(s.fe.currentGps, 5.0f, 0.8f), "Vertido constante 5 g/s -> ~5 g/s", "obtenido %.2f", s.fe.currentGps);
  check(near(s.fe.displayedGps, 5.0f, 0.8f), "Valor mostrado ~5 g/s", "obtenido %.2f", s.fe.displayedGps);
  check(!s.fe.stable, "Durante el vertido -> no estable");
  check(s.fe.peakGps >= 4.5f, "Pico registrado con trackPeak", "pico %.2f", s.fe.peakGps);

  s.run(0.0f, 800);
  check(s.fe.currentGps == 0.0f && s.fe.displayedGps == 0.0f, "Cortar el chorro -> 0 g/s en < 0.8 s",
        "obtenido %.2f", s.fe.currentGps);

  PourSim slow;
  slow.run(0.0f, 1000);
  slow.run(1.5f, 4000);
  check(near(slow.fe.currentGps, 1.5f, 0.5f), "Vertido lento 1.5 g/s -> ~1.5 g/s", "obtenido %.2f", slow.fe.currentGps);

  PourSim jitter;
  jitter.run(0.0f, 1000);
  jitter.run(0.0f, 3000, false, 0.1f);
  check(jitter.fe.currentGps == 0.0f, "Oscilacion +-0.1 g en reposo -> 0 g/s", "obtenido %.2f", jitter.fe.currentGps);

  PourSim carafe;
  carafe.run(0.0f, 1000);
  carafe.jump(300.0f);
  check(carafe.fe.currentGps == 0.0f && carafe.fe.lastStepMs == 0,
        "Colocar la jarra (+300 g) -> sin caudal y sin disparar auto-timer");
  carafe.run(4.0f, 2000);
  check(near(carafe.fe.currentGps, 4.0f, 0.8f), "Vertido tras colocar la jarra -> ~4 g/s", "obtenido %.2f", carafe.fe.currentGps);

  PourSim nopeak;
  nopeak.run(0.0f, 1000);
  nopeak.run(5.0f, 2000, false);
  check(nopeak.fe.peakGps == 0.0f, "Sin trackPeak (cronometro parado) no registra pico");

  PourSim stale;
  stale.run(0.0f, 1000);
  stale.run(5.0f, 2000);
  unsigned long lastRx = stale.t - 100;
  for (int i = 1; i <= 20; i++) stale.fe.decayIfStale(lastRx + 450 + i * 100, lastRx);
  check(stale.fe.currentGps == 0.0f, "Sin paquetes BLE -> el caudal decae a 0", "obtenido %.2f", stale.fe.currentGps);
}

// Vertidos y toques de la tetera: el peso pasa por el motor de caudal real y luego por el segmentador
struct SegSim {
  FlowEngine fe;
  pourseg::Segmenter seg;
  unsigned long t = 1000;
  float water = 0.0f;      // agua de verdad en la báscula
  float push = 0.0f;       // fuerza del toque (g aparentes, sin agua)
  int tick = 0;
  float reported = 0.0f;
  int accepted = 0, merged = 0, rejected = 0;

  void step(float gps) {
    water += gps * 0.1f;
    if ((tick++ % 2) == 0) reported = roundf((water + push) * 10.0f) / 10.0f;
    fe.addSample(t, reported, true);
    const pourseg::Event e = seg.add(static_cast<uint32_t>(t), reported, fe.currentGps);
    if (e == pourseg::Event::PourAccepted) accepted++;
    if (e == pourseg::Event::PourMerged) merged++;
    if (e == pourseg::Event::TapRejected) rejected++;
    t += 100;
  }
  void run(float gps, int ms) { for (int i = 0; i < ms / 100; i++) step(gps); }
  // Toque: empuja `grams` durante `ms` y suelta
  void tap(float grams, int ms) {
    push = grams;
    run(0.0f, ms);
    push = 0.0f;
  }
};

void testPourSegmenter() {
  g_print("[TEST] Vertidos y toques (core/pour_segmenter)");

  SegSim s;
  s.run(0.0f, 1000);
  s.run(5.0f, 8000);          // bloom: 40 g
  s.run(0.0f, 12000);
  s.tap(12.0f, 300);          // toque corto con el pico de la tetera
  s.run(0.0f, 15000);
  check(s.seg.pours() == 1 && s.seg.taps() == 1, "Bloom + toque corto -> 1 vertido y 1 toque",
        "vertidos %.0f toques %.0f", s.seg.pours(), s.seg.taps());

  s.run(4.0f, 20000);         // vertido 1: 80 g
  s.run(0.0f, 1500);          // la mano se recoloca
  s.run(4.0f, 5000);          // sigue la misma tanda
  s.run(0.0f, 10000);
  check(s.seg.pours() == 2 && s.merged == 1, "Pausa de 1.5 s dentro de una tanda -> se une",
        "vertidos %.0f uniones %.0f", s.seg.pours(), static_cast<float>(s.merged));

  s.tap(8.0f, 1500);          // apoyo largo (1.5 s) sin agua: dura, pero no deja peso
  s.run(0.0f, 5000);
  check(s.seg.pours() == 2 && s.seg.taps() == 2, "Apoyo largo sin agua -> toque, no vertido",
        "vertidos %.0f toques %.0f", s.seg.pours(), s.seg.taps());

  s.run(3.0f, 20000);         // vertido 2: 60 g
  check(s.seg.livePours(s.reported) == 3, "En pleno vertido ya se cuenta en vivo",
        "en vivo %.0f", s.seg.livePours(s.reported));
  s.run(0.0f, 5000);
  check(s.seg.pours() == 3, "Bloom + 2 tandas -> 3 vertidos", "vertidos %.0f", s.seg.pours());

  SegSim slowTap;
  slowTap.run(0.0f, 1000);
  slowTap.run(1.0f, 2000);    // 2 g: un chorrito, no un vertido
  slowTap.run(0.0f, 3000);
  check(slowTap.seg.pours() == 0, "Chorrito de 2 g -> no es vertido", "vertidos %.0f", slowTap.seg.pours());
}

void testBookoo() {
  uint8_t f[bkproto::WEIGHT_FRAME_LEN];
  // Trama inicial del puente (0.00 g, batería 90 %): vector conocido con XOR 0x37
  const uint8_t ref0[20] = {0x03, 0x0B, 0x00, 0x00, 0x00, 0x01, 0x2B, 0x00, 0x00, 0x00,
                            0x2B, 0x00, 0x00, 0x5A, 0x00, 0x64, 0x01, 0x01, 0x00, 0x37};
  size_t n = bkproto::buildWeightFrame(f, 0, 0.0f, 0.0f, 90);
  check(n == 20 && memcmp(f, ref0, 20) == 0, "BooKoo: trama 0 g identica a la del puente");

  bkproto::buildWeightFrame(f, 12345, 36.27f, 2.15f, 64);
  uint32_t cg = (static_cast<uint32_t>(f[7]) << 16) | (static_cast<uint32_t>(f[8]) << 8) | f[9];
  uint32_t ms = (static_cast<uint32_t>(f[2]) << 16) | (static_cast<uint32_t>(f[3]) << 8) | f[4];
  uint16_t cf = static_cast<uint16_t>((f[11] << 8) | f[12]);
  check(f[6] == 0x2B && cg == 3627, "BooKoo: peso +36.27 g -> 3627 centesimas", "obtenido %.0f", static_cast<float>(cg));
  check(ms == 12345 && cf == 215 && f[13] == 64, "BooKoo: cronometro, caudal y bateria");
  check(f[19] == bkproto::xorSum(f, 19), "BooKoo: XOR de los bytes 0..18");

  bkproto::buildWeightFrame(f, 0, -1.5f, -0.3f, 50);
  cg = (static_cast<uint32_t>(f[7]) << 16) | (static_cast<uint32_t>(f[8]) << 8) | f[9];
  check(f[6] == 0x2D && cg == 150 && f[10] == 0x2D, "BooKoo: peso y caudal negativos con signo '-'");
  bkproto::buildWeightFrame(f, 0, -0.001f, 0.0f, 50);
  check(f[6] == 0x2B, "BooKoo: -0.001 g se envia como +0.00");

  const uint8_t tare[6] = {0x03, 0x0A, 0x01, 0x00, 0x00, 0x08};
  bkproto::Command c = bkproto::parseCommand(tare, sizeof(tare));
  check(c.valid && c.xorOk && c.cmd == bkproto::CMD_TARE, "BooKoo: comando tara 03 0A 01 00 00 08");
  const uint8_t tareStart[6] = {0x03, 0x0A, 0x07, 0x00, 0x00, 0x0E};
  c = bkproto::parseCommand(tareStart, sizeof(tareStart));
  check(c.valid && c.xorOk && c.cmd == bkproto::CMD_TARE_START, "BooKoo: comando tara+start");
  const uint8_t junk[3] = {0x02, 0x00, 0x00};
  check(!bkproto::parseCommand(junk, sizeof(junk)).valid, "BooKoo: trama ajena ignorada");

  // Cliente de una BooKoo Mini real: leer la trama que fabrica el puente (ida y vuelta)
  bkproto::buildWeightFrame(f, 4321, -12.34f, 1.25f, 77);
  bkproto::WeightFrame wf = bkproto::parseWeightFrame(f, 20);
  check(wf.valid && wf.xorOk && near(wf.grams, -12.34f, 0.001f) && near(wf.flowGps, 1.25f, 0.001f) &&
        wf.timerMs == 4321 && wf.batteryPct == 77, "BooKoo Mini: lee peso, caudal, cronometro y bateria");
  f[9] ^= 0x01;
  check(!bkproto::parseWeightFrame(f, 20).xorOk, "BooKoo Mini: XOR incorrecto detectado");
  check(!bkproto::parseWeightFrame(f, 19).valid && !bkproto::parseWeightFrame(tare, 6).valid,
        "BooKoo Mini: trama corta o de comando ignorada");
  uint8_t cmd[6];
  bkproto::buildCommand(cmd, bkproto::CMD_TARE, 0, 0);
  check(memcmp(cmd, tare, 6) == 0, "BooKoo Mini: comando tara con XOR 08");
  bkproto::buildCommand(cmd, bkproto::CMD_KEEP_AWAKE, 0, 0);
  check(cmd[5] == (0x03 ^ 0x0A ^ 0x25), "BooKoo Mini: comando mantener despierta");

  const uint8_t mac[6] = {0xA4, 0x6D, 0x33, 0x89, 0x60, 0x58};
  char name[24];
  bkproto::formatAdvName(name, sizeof(name), mac);
  check(strcmp(name, "BOOKOO_SC_U 896058") == 0, "BooKoo: nombre de anuncio de 18 caracteres");
  uint8_t adv[31];
  size_t an = bkproto::buildAdvData(adv, sizeof(adv), name);
  check(an == 27 && adv[3] == 0x03 && adv[5] == 0xFE && adv[6] == 0x0F && adv[7] == 19 && adv[8] == 0x09,
        "BooKoo: anuncio de 27 bytes (flags + 0x0FFE + nombre)");
  check(bkproto::buildScanResponse(adv, sizeof(adv), name) == 24, "BooKoo: respuesta al escaneo de 24 bytes");
}

// Vectores de la documentación oficial de DiFluid (docs/protocolR2.md)
void testDifluid() {
  uint8_t c[16];
  size_t n = dfproto::buildCmd(dfproto::FUNC_INFO, dfproto::INFO_SN, nullptr, 0, c, sizeof(c));
  const uint8_t getSn[6] = {0xDF, 0xDF, 0x00, 0x00, 0x00, 0xBE};
  check(n == 6 && memcmp(c, getSn, 6) == 0, "R2: orden Get SN = DF DF 00 00 00 BE");
  const uint8_t unitC = 0;
  n = dfproto::buildCmd(dfproto::FUNC_SETTINGS, dfproto::SET_TEMP_UNIT, &unitC, 1, c, sizeof(c));
  const uint8_t setC[7] = {0xDF, 0xDF, 0x01, 0x00, 0x01, 0x00, 0xC0};
  check(n == 7 && memcmp(c, setC, 7) == 0, "R2: orden unidad de temperatura en C");
  n = dfproto::buildCmd(dfproto::FUNC_ACTION, dfproto::ACT_SINGLE, nullptr, 0, c, sizeof(c));
  const uint8_t single[6] = {0xDF, 0xDF, 0x03, 0x00, 0x00, 0xC1};
  check(n == 6 && memcmp(c, single, 6) == 0, "R2: orden prueba simple = DF DF 03 00 00 C1");

  const uint8_t model[14] = {0xDF, 0xDF, 0x00, 0x01, 0x08, 0x44, 0x46, 0x54, 0x2D, 0x52, 0x31, 0x30, 0x32, 0xB7};
  dfproto::Frame f = dfproto::parseFrame(model, sizeof(model));
  check(f.valid && f.func == 0 && f.cmd == 1 && f.len == 8 && memcmp(f.data, "DFT-R102", 8) == 0,
        "R2: respuesta de modelo DFT-R102");
  uint8_t bad[14];
  memcpy(bad, model, sizeof(bad));
  bad[13] ^= 1;
  check(!dfproto::parseFrame(bad, sizeof(bad)).valid, "R2: suma incorrecta rechazada");

  const uint8_t st[9] = {0xDF, 0xDF, 0x03, 0x00, 0x03, 0x00, 0x0B, 0x00, 0xCF};
  dfproto::TestEvent e = dfproto::decodeAction(dfproto::parseFrame(st, sizeof(st)));
  check(e.kind == dfproto::TestEvent::Status && e.status == dfproto::ST_TEST_START, "R2: estado 'prueba iniciada'");
  const uint8_t temp[12] = {0xDF, 0xDF, 0x03, 0x00, 0x06, 0x01, 0x03, 0x17, 0x03, 0x14, 0x01, 0xFA};
  e = dfproto::decodeAction(dfproto::parseFrame(temp, sizeof(temp)));
  check(e.kind == dfproto::TestEvent::Temperature && near(e.prismC, 26.17f, 0.02f) && near(e.sampleC, 26.0f, 0.02f),
        "R2: temperaturas 79.1/78.8 F -> 26.2/26.0 C", "prisma %.2f", e.prismC);
  const uint8_t res[13] = {0xDF, 0xDF, 0x03, 0x00, 0x07, 0x02, 0x00, 0x4F, 0x00, 0x02, 0x09, 0x3D, 0x61};
  e = dfproto::decodeAction(dfproto::parseFrame(res, sizeof(res)));
  check(e.kind == dfproto::TestEvent::Result && near(e.tds, 0.79f, 0.001f) && e.ri > 1.33436 && e.ri < 1.33438,
        "R2: resultado TDS 0.79 %, IR 1.33437", "TDS %.2f", e.tds);
  const uint8_t neg[13] = {0xDF, 0xDF, 0x03, 0x01, 0x07, 0x02, 0xFF, 0xF9, 0x00, 0x02, 0x08, 0xA6, 0x73};
  e = dfproto::decodeAction(dfproto::parseFrame(neg, sizeof(neg)));
  check(e.kind == dfproto::TestEvent::Result && near(e.tds, -0.07f, 0.001f), "R2: TDS negativo (agua) -0.07 %");
  // Trama real del R2 sin muestra en el prisma
  const uint8_t noLiq[9] = {0xDF, 0xDF, 0x03, 0xFE, 0x03, 0x00, 0x02, 0x03, 0xC7};
  e = dfproto::decodeAction(dfproto::parseFrame(noLiq, sizeof(noLiq)));
  check(e.kind == dfproto::TestEvent::Error && e.errClass == 2 && e.errCode == dfproto::ERR_NO_LIQUID,
        "R2: error real 'sin liquido' (DF DF 03 FE 03 00 02 03 C7)");

}

void testTdsSampler() {
  tds::Sampler s;
  // Espresso caliente: la muestra se enfría hacia el prisma (25 C) y luego tres lecturas estables
  const tds::Sample hot[] = {{9.20f, 25.0f, 60.0f}, {9.45f, 25.2f, 38.0f}, {9.58f, 25.3f, 27.5f},
                             {9.61f, 25.3f, 26.0f}, {9.63f, 25.3f, 25.8f}, {9.62f, 25.3f, 25.7f},
                             {9.62f, 25.3f, 25.6f}};
  s.reset();
  tds::Phase p = tds::Phase::Temperature;
  for (const auto& x : hot) p = s.add(x);
  check(p == tds::Phase::Done && s.flags() == tds::FLAG_VALID && near(s.result(), 9.62f, 0.005f),
        "TDS: espresso caliente -> ignora el enfriamiento, mediana 9.62", "obtenido %.2f", s.result());

  // Evaporación: temperatura estable desde el principio y el TDS sube sin parar
  s.reset();
  float v = 9.50f;
  for (int i = 0; i < 8 && s.phase() != tds::Phase::Done; i++, v += 0.05f) s.add({v, 25.0f, 25.2f});
  check(s.phase() == tds::Phase::Done && (s.flags() & tds::FLAG_EVAP) && near(s.result(), 9.50f, 0.005f),
        "TDS: evaporacion -> primera lectura estable y marca EVAP", "obtenido %.2f", s.result());

  // Filtrado (1.38 %) con ruido pequeño: converge enseguida
  s.reset();
  const float filt[] = {1.37f, 1.39f, 1.38f, 1.38f};
  for (float x : filt) s.add({x, 24.0f, 24.3f});
  check(s.phase() == tds::Phase::Done && near(s.result(), 1.38f, 0.005f) && s.flags() == tds::FLAG_VALID,
        "TDS: filtrado con ruido de +-0.01 converge en 1.38", "obtenido %.2f", s.result());

  // Sin estabilizar nunca la temperatura: resultado dudoso al llegar al máximo
  s.reset();
  for (int i = 0; i < tds::MAX_TESTS; i++) s.add({1.40f + 0.03f * (i % 2), 24.0f, 40.0f - i});
  check(s.phase() == tds::Phase::Done && (s.flags() & tds::FLAG_DOUBTFUL) && (s.flags() & tds::FLAG_TEMP),
        "TDS: temperatura sin estabilizar -> dudosa");

  const uint16_t pk = tds::pack(9.62f, tds::FLAG_VALID | tds::FLAG_EVAP);
  check(near(tds::unpackTds(pk), 9.62f, 0.001f) && tds::unpackFlags(pk) == (tds::FLAG_VALID | tds::FLAG_EVAP) &&
        tds::pack(1.0f, 0) == 0, "TDS: empaquetado en 16 bits con marcas");
  check(near(tds::eyEspresso(9.62f, 36.0f, 18.0f), 19.24f, 0.01f), "EY espresso: 9.62 % x 36 g / 18 g = 19.24 %");
  check(near(tds::eyPourOver(1.38f, 250.0f, 15.0f), 20.24f, 0.01f), "EY pour-over: 1.38 % x (250 - 2x15) / 15 = 20.24 %");
}

void testAdvisor() {
  advisor::Input in;
  in.ey = 23.6f; in.tds = 1.61f; in.grind = 1.5f; in.ratio = 17.0f;
  in.acidBitter = 1; in.strength = 1;
  advisor::Advice a = advisor::advise(in);
  check(!a.liked && !a.inZone && near(a.suggestedGrind, 1.6f, 0.001f) && near(a.suggestedRatio, 17.5f, 0.001f),
        "Consejo: EY 23.6 amargo e intenso -> molienda 1.6 y 1:17.5", "molienda %.2f", a.suggestedGrind);
  in.grindUpCoarser = false;
  a = advisor::advise(in);
  check(near(a.suggestedGrind, 1.4f, 0.001f), "Consejo: molino al reves (subir = mas fino) -> 1.4", "obtenido %.2f", a.suggestedGrind);

  advisor::Input s;
  s.ey = 17.0f; s.tds = 1.20f; s.grind = 2.0f; s.acidBitter = -2; s.hasBloom = false; s.ratio = 16.0f;
  a = advisor::advise(s);
  check(near(a.suggestedGrind, 1.8f, 0.001f) && a.suggestedRatio < 0.0f && a.nLines == 2,
        "Consejo: muy agrio sin bloom -> 2 pasos mas fino y bloom", "molienda %.2f", a.suggestedGrind);

  advisor::Input c;   // agrio con EY alta: no se toca la molienda
  c.ey = 23.5f; c.tds = 1.35f; c.grind = 1.5f; c.acidBitter = -1;
  a = advisor::advise(c);
  check(a.suggestedGrind < 0.0f && a.nLines >= 2, "Consejo: agrio con EY alta -> temperatura, no molienda");

  advisor::Input g;   // gusta fuera de la zona: no cambiar
  g.ey = 23.6f; g.tds = 1.61f; g.grind = 1.5f;
  a = advisor::advise(g);
  check(a.liked && !a.inZone && a.suggestedGrind < 0.0f && a.suggestedRatio < 0.0f,
        "Consejo: si gusta, no se cambia nada aunque este fuera de la zona");

  float tEy = 20.0f, tTds = 1.30f;
  advisor::learnSweetSpot(tEy, tTds, 23.0f, 1.50f);
  check(near(tEy, 20.6f, 0.001f) && near(tTds, 1.34f, 0.001f), "Punto dulce: se mueve un 20 % hacia el cafe que gusto");
}

void testTasteModel() {
  static taste::Model m;   // static: los pesos no caben cómodos en la pila del loop
  m.init();
  taste::Sample s;
  s.ey = 23.6f; s.tds = 1.61f; s.ratio = 17.0f; s.bloom = true;
  float ab, st;
  m.predict(s, &ab, &st);
  check(ab > 0.8f && st > 0.8f, "Red: preentrenada, EY 23.6/TDS 1.61 -> amargo e intenso", "agrio/amargo %.2f", ab);
  float ey, tv;
  m.sweetSpot(false, 16.0f, 20.0f, 1.30f, &ey, &tv);
  check(fabsf(ey - 20.0f) <= 1.0f && fabsf(tv - 1.30f) <= 0.1f, "Red: sin datos, punto dulce en la zona SCA", "EY %.2f", ey);

  // Una persona a la que le gustan las extracciones altas
  taste::Sample hist[6];
  int nh = 0;
  const float likedEy[4] = {22.5f, 22.8f, 22.2f, 22.6f};
  for (int i = 0; i < 4; i++) {
    taste::Sample l;
    l.ey = likedEy[i]; l.tds = 1.42f; l.ratio = 16.5f; l.bloom = true;
    l.acidBitter = 0; l.strength = 0;
    m.learn(l, hist, nh);
    hist[nh++] = l;
  }
  taste::Sample sour;
  sour.ey = 20.0f; sour.tds = 1.30f; sour.ratio = 16.5f; sour.bloom = true; sour.acidBitter = -1;
  m.learn(sour, hist, nh);
  m.sweetSpot(false, 16.5f, 22.0f, 1.40f, &ey, &tv);   // media de los cafés valorados
  check(ey >= 21.5f && m.weights().samplesSeen == 5, "Red: aprende que le gustan extracciones altas", "punto dulce EY %.2f", ey);
  m.predict(sour, &ab, nullptr);
  check(ab < -0.3f, "Red: ahora EY 20 le sabe agrio", "agrio/amargo %.2f", ab);
}

// ---------------------------------------------------------------------------
// Guía de espresso y AeroPress con un anfitrión simulado (báscula, tara, shot y cronómetro de mentira)
// ---------------------------------------------------------------------------
class FakeEspHost : public core::EspGuideHost {
 public:
  float rawG = 0.0f, tare = 0.0f;
  bool armed = false, timerOn = false;
  uint32_t timerStart = 0, timerAcc = 0;
  float aeroWater = 0.0f, bevStored = -1.0f;
  uint8_t retSaved = 0;
  float raw() override { return rawG; }
  float net() override { return rawG - tare; }
  float tareOffset() override { return tare; }
  void setTare(float o) override { tare = o; }
  uint32_t stableForMs() override { return 2000; }
  uint32_t msSinceTare() override { return 1000; }
  void stepChanged() override {}
  void changed() override {}
  void flash() override {}
  void activity() override {}
  void log(const char*) override {}
  bool persist() override { return true; }
  void saveVessel(core::Vessel, float) override {}
  void saveRetention(const int16_t*, uint8_t n) override { retSaved = n; }
  void armShot() override { armed = true; }
  void disarmShot() override { armed = false; }
  void shotClick() override {}
  bool shotIdle() override { return true; }
  void timerReset() override { timerOn = false; timerAcc = 0; }
  void resetRecording() override {}
  void timerStartAt(uint32_t s) override { timerStart = s; timerAcc = 0; timerOn = true; }
  uint32_t timerStopAt(uint32_t now, uint32_t s) override {
    if (timerOn) { timerAcc = now - s; timerOn = false; }
    return timerAcc;
  }
  uint32_t timerElapsed(uint32_t now) override { return timerOn ? now - timerStart + timerAcc : timerAcc; }
  bool timerRunning() override { return timerOn; }
  uint16_t aeroSave(uint32_t, uint32_t, float water, float) override { aeroWater = water; return 7; }
  void aeroBeverage(uint16_t, float bev, float, float) override { bevStored = bev; }
  bool r2Paired() override { return false; }
};

// Poner un peso y girar: guarda cuando el peso lleva quieto lo suficiente
void espWeigh(core::EspGuide& g, FakeEspHost& h, uint32_t& t, float raw) {
  h.rawG = raw;
  t += 1000;
  g.rotate(1, t);
  t += 700;
  g.service(t);
}

void testEspGuide() {
  g_print("[TEST] Guia de espresso y AeroPress (core/esp_guide)");
  using core::EspStep;
  FakeEspHost h;
  core::EspGuide g;
  g.setHost(&h);
  core::EspRecipe r;
  r.dose = 18.0f;
  g.setRecipe(r);
  g.setKnownVessels(38.0f, 53.9f, 0.0f, 0.0f);
  const core::EspGuideState& s = g.state();
  uint32_t t = 10000;

  t += 1000;
  g.rotate(1, t);
  check(s.step == EspStep::DoserCup && h.tare == 0.0f, "Guia: de la receta al dosificador, tara a 0");
  espWeigh(g, h, t, 38.0f);
  check(s.step == EspStep::Beans && near(s.doserG, 38.0f, 0.01f), "Guia: dosificador guardado (38 g)");
  espWeigh(g, h, t, 56.0f);
  check(s.step == EspStep::GrinderCup && near(s.beansG, 18.0f, 0.01f) && s.needsClear,
        "Guia: granos 18 g; el dosificador sigue encima");
  espWeigh(g, h, t, 56.0f);
  check(s.step == EspStep::GrinderCup && s.notice == core::ESPG_NOTICE_REMOVE_DOSER,
        "Despiste: girar con el dosificador encima -> QUITA EL DOSIFICADOR");
  h.rawG = 0.0f;
  t += 100;
  g.service(t);
  check(!s.needsClear, "Guia: dosificador quitado");
  espWeigh(g, h, t, 53.9f);
  check(s.step == EspStep::Ground && near(s.grinderG, 53.9f, 0.01f), "Guia: vaso del molino guardado");
  h.rawG = 71.7f;
  t += 1000;
  g.rotate(-1, t);
  check(s.step == EspStep::Ground && s.notice == core::ESPG_NOTICE_GROUND_IN,
        "Despiste: girar atras con el cafe molido -> no hay vuelta atras");
  espWeigh(g, h, t, 71.7f);
  check(s.step == EspStep::Puck && near(s.groundG, 17.8f, 0.01f) && s.retN == 1 && h.retSaved == 1,
        "Guia: cafe molido 17,8 g y retencion recordada");
  t += 1000;
  g.rotate(1, t);
  check(s.step == EspStep::Cup && h.tare == 0.0f, "Guia: del puck a la taza, tara contra la bascula vacia");
  espWeigh(g, h, t, 71.7f);
  check(s.step == EspStep::Cup && s.notice == core::ESPG_NOTICE_REMOVE_GRINDER,
        "Despiste: el vaso del molino como taza -> QUITA EL VASO MOLINO");
  espWeigh(g, h, t, 150.0f);
  check(s.step == EspStep::Shot && h.armed && near(h.tare, 150.0f, 0.01f), "Guia: taza puesta, shot armado");
  g.onShotStored(true, 5, t);
  check(s.step == EspStep::Summary && s.shotId == 5, "Guia: shot guardado -> resumen");
  t += 1000;
  const bool tds = g.rotate(1, t);
  check(!tds && s.step == EspStep::Recipe && h.tare == 0.0f, "Guia: del resumen a la receta (sin R2: sin TDS)");

  // Otro dosificador: avisa una vez y girar otra vez lo confirma
  core::EspGuide g2;
  g2.setHost(&h);
  g2.setRecipe(r);
  g2.setKnownVessels(38.0f, 0.0f, 0.0f, 0.0f);
  h.rawG = 0.0f;
  t += 1000;
  g2.rotate(1, t);
  espWeigh(g2, h, t, 45.0f);
  check(g2.state().step == EspStep::DoserCup && g2.state().warn == core::ESPG_WARN_OTHER_VESSEL,
        "Despiste: otro dosificador -> OTRO VASO? GIRA = SI");
  espWeigh(g2, h, t, 45.0f);
  check(g2.state().step == EspStep::Beans && near(g2.state().knownDoser, 45.0f, 0.01f),
        "Guia: girar otra vez confirma el vaso nuevo");

  // AeroPress invertida: agua, infusión, prensado y bebida
  core::EspGuide a;
  a.setHost(&h);
  core::EspRecipe ra;
  ra.aero = true;
  ra.dose = 14.0f;
  ra.aeroRatio = 15.0f;
  ra.aeroInverted = true;
  a.setRecipe(ra);
  a.setKnownVessels(38.0f, 53.9f, 0.0f, 212.7f);
  const core::EspGuideState& sa = a.state();
  h.rawG = 0.0f;
  h.tare = 0.0f;
  t += 1000;
  a.rotate(1, t);
  espWeigh(a, h, t, 38.0f);
  espWeigh(a, h, t, 52.0f);
  h.rawG = 0.0f;
  t += 100;
  a.service(t);
  espWeigh(a, h, t, 53.9f);
  espWeigh(a, h, t, 67.7f);
  check(sa.step == EspStep::AeroCup && near(sa.groundG, 13.8f, 0.01f), "AeroPress: dosis 13,8 g, a la taza");
  h.rawG = 0.0f;
  t += 100;
  a.service(t);
  espWeigh(a, h, t, 212.7f);
  check(sa.step == EspStep::AeroBrewer && sa.needsClear, "AeroPress invertida: hay que quitar la taza");
  h.rawG = 0.0f;
  t += 100;
  a.service(t);
  espWeigh(a, h, t, 243.8f);
  check(sa.step == EspStep::AeroWater && near(h.tare, 243.8f, 0.01f), "AeroPress: tara con la AeroPress y el cafe");
  h.rawG = 245.8f;
  t += 100;
  a.service(t);
  h.rawG = 253.8f;
  t += 1100;
  a.service(t);
  t += 100;
  a.service(t);
  check(sa.aeroStartMs != 0 && h.timerOn, "AeroPress: el cronometro arranca con el primer agua");
  h.rawG = 243.8f + 210.0f;
  t += 1000;
  a.rotate(1, t);
  check(sa.step == EspStep::AeroSteep && near(sa.aeroWaterG, 210.0f, 0.01f), "AeroPress: 210 g de agua");
  t += 30000;
  a.rotate(1, t);
  t += 15000;
  a.rotate(1, t);
  check(sa.step == EspStep::AeroYield && sa.aeroPourId == 7 && !h.timerOn && near(h.aeroWater, 210.0f, 0.01f),
        "AeroPress: prensada, guardada y cronometro parado");
  h.rawG = 212.7f + 185.0f;   // la taza sola con la bebida
  t += 100;
  a.service(t);
  t += 100;
  a.service(t);
  t += 1600;
  a.service(t);
  check(sa.aeroYieldMeasured && near(h.bevStored, 185.0f, 0.05f), "AeroPress: bebida medida 185 g", "bebida %.1f", h.bevStored);
}

// ---------------------------------------------------------------------------
// Pour-over guiado con un anfitrión simulado
// ---------------------------------------------------------------------------
class FakePourHost : public core::PourGuideHost {
 public:
  float rawG = 0.0f, tare = 0.0f;
  bool timerOn = false;
  uint32_t timerStart = 0, timerAcc = 0;
  bool saved = false;
  core::PourSave last = {0, 0.0f, false, 0, 0.0f};
  float bevStored = -1.0f;
  int traceSaves = 0;
  float raw() override { return rawG; }
  float net() override { return rawG - tare; }
  float tareOffset() override { return tare; }
  void setTare(float o) override { tare = o; }
  void stepChanged() override {}
  void changed() override {}
  void flash() override {}
  void activity() override {}
  void log(const char*) override {}
  bool persist() override { return true; }
  void timerReset() override { timerOn = false; timerAcc = 0; }
  void resetRecording() override {}
  void timerStartAt(uint32_t s) override { timerStart = s; timerAcc = 0; timerOn = true; }
  uint32_t timerStopAt(uint32_t now, uint32_t s) override {
    if (timerOn) { timerAcc = now - s; timerOn = false; }
    return timerAcc;
  }
  uint32_t timerElapsed(uint32_t now) override { return timerOn ? now - timerStart + timerAcc : timerAcc; }
  bool timerRunning() override { return timerOn; }
  void traceBegin() override {}
  void traceStop() override {}
  void traceSave(uint16_t) override { traceSaves++; }
  void traceEvent(core::PourTrace, uint8_t, float) override {}
  uint16_t savePour(const core::PourSave& s) override { saved = true; last = s; return 9; }
  void pourBeverage(uint16_t, float bev, float, float) override { bevStored = bev; }
  bool r2Paired() override { return false; }
};

// Lecturas de la báscula cada 100 ms (el peso quieto, para que cuente como estable)
void pourIdle(core::PourGuide& g, FakePourHost& h, uint32_t& t, uint32_t ms) {
  for (uint32_t k = 0; k < ms; k += 100) {
    t += 100;
    g.onWeightSample(t, h.rawG, h.net(), 0.0f, true);
  }
}

void pourWeigh(core::PourGuide& g, FakePourHost& h, uint32_t& t, float raw) {
  h.rawG = raw;
  pourIdle(g, h, t, 500);
  g.rotate(1, t);
  pourIdle(g, h, t, 800);
  g.service(t);
}

// Un vertido a gps g/s hasta añadir grams, y luego reposo
void pourWater(core::PourGuide& g, FakePourHost& h, uint32_t& t, float grams, float gps) {
  float left = grams;
  while (left > 0.0f) {
    const float d = (gps * 0.1f < left) ? gps * 0.1f : left;
    h.rawG += d;
    left -= d;
    t += 100;
    g.onWeightSample(t, h.rawG, h.net(), gps, true);
  }
  pourIdle(g, h, t, 2000);
}

void testPourGuide() {
  g_print("[TEST] Pour-over guiado (core/pour_guide)");
  using core::GuideStep;
  FakePourHost h;
  core::PourGuide g;
  g.setHost(&h);
  core::PourRecipe r;
  r.dose = 15.0f;
  r.ratio = 16.7f;
  r.bloomFactor = 3.0f;
  g.setRecipe(r);
  const core::PourGuideState& s = g.state();
  uint32_t t = 10000;

  pourIdle(g, h, t, 500);
  g.rotate(1, t);
  check(s.step == GuideStep::Cup, "Pour-over: de la receta al vaso");
  pourWeigh(g, h, t, 50.0f);
  check(s.step == GuideStep::Beans && near(s.cupG, 50.0f, 0.01f), "Pour-over: vaso 50 g");
  pourWeigh(g, h, t, 65.3f);
  check(s.step == GuideStep::Server && near(s.beansG, 15.3f, 0.01f) && s.serverNeedsClear,
        "Pour-over: granos 15,3 g; el vaso sigue encima");
  pourWeigh(g, h, t, 65.3f);
  check(s.step == GuideStep::Server && s.notice == core::GUIDE_NOTICE_REMOVE_CUP,
        "Despiste: girar con el vaso encima -> QUITA EL VASO");
  h.rawG = 0.0f;
  pourIdle(g, h, t, 200);
  g.service(t);
  pourWeigh(g, h, t, 300.0f);
  check(s.step == GuideStep::Dripper && near(s.serverRaw, 300.0f, 0.01f), "Pour-over: server 300 g");
  pourWeigh(g, h, t, 425.0f);
  check(s.step == GuideStep::Ground, "Pour-over: V60 125 g");
  pourWeigh(g, h, t, 440.1f);
  check(s.step == GuideStep::Bloom && near(s.groundG, 15.1f, 0.01f) && near(g.targetWaterGrams(), 15.1f * 16.7f, 0.05f),
        "Pour-over: cafe molido 15,1 g; el agua objetivo sale de la dosis pesada");
  check(near(h.tare, 440.1f, 0.01f) && !h.timerOn, "Pour-over: bloom armado, cronometro esperando");

  pourWater(g, h, t, 45.0f, 4.0f);
  check(h.timerOn && s.brewStartMs != 0, "Pour-over: el cronometro arranca con el primer chorro");
  t += 1000;
  g.rotate(-1, t);
  check(s.step == GuideStep::Bloom && s.notice == core::GUIDE_NOTICE_BREW_STARTED,
        "Despiste: girar atras con el agua cayendo -> no se tira el bloom");
  t += 1000;
  g.rotate(1, t);
  check(s.step == GuideStep::Brew && near(s.bloomWaterG, 45.0f, 0.2f), "Pour-over: fin del bloom con 45 g");
  t += 1000;
  g.rotate(-1, t);
  t += 1000;
  g.rotate(1, t);
  check(s.step == GuideStep::Brew && near(s.bloomWaterG, 45.0f, 0.2f), "Despiste: una muesca atras y adelante recupera el bloom");
  pourWater(g, h, t, 105.0f, 4.0f);
  pourIdle(g, h, t, 3000);   // otra tanda: más de 3 s después
  pourWater(g, h, t, 100.0f, 4.0f);
  t += 1000;
  g.rotate(1, t);
  check(s.step == GuideStep::Drawdown && near(s.waterTotalG, 250.0f, 0.2f), "Pour-over: 250 g de agua");
  t += 30000;
  g.rotate(1, t);
  check(s.step == GuideStep::Yield && h.saved && h.last.bloom && h.last.pulses == 3 && !h.timerOn && s.pourId == 9,
        "Pour-over: guardado con bloom y 2 vertidos, cronometro parado");
  h.rawG = 300.0f + 215.0f;   // el server con la bebida, sin el V60
  for (int k = 0; k < 5; k++) {
    t += 500;
    g.service(t);
  }
  check(s.yieldMeasured && near(h.bevStored, 215.0f, 0.05f), "Pour-over: yield medido 215 g", "bebida %.1f", h.bevStored);
  t += 1000;
  g.rotate(1, t);
  check(s.step == GuideStep::Summary && h.traceSaves == 1, "Pour-over: resumen y traza guardada");
  t += 1000;
  g.rotate(1, t);
  check(s.step == GuideStep::Ready && h.tare == 0.0f && s.beansG == 0.0f, "Pour-over: vuelta a la receta, tara de antes");
}

// ---------------------------------------------------------------------------
// Batería y temperatura
// ---------------------------------------------------------------------------
void testPower() {
  g_print("[TEST] Bateria y reposo (core/power)");
  using core::Battery;
  check(Battery::voltsToPercent(4.20f) == 100 && Battery::voltsToPercent(3.80f) == 50 &&
        Battery::voltsToPercent(3.20f) == 0, "Bateria: 4,20 V = 100 %, 3,80 V = 50 %, 3,20 V = 0 %");
  check(Battery::voltsToPercent(3.70f) == 29 || Battery::voltsToPercent(3.70f) == 30, "Bateria: 3,70 V ~ 30 %",
        "%.0f %%", Battery::voltsToPercent(3.70f));
  Battery b;
  b.feed(3.90f, false);
  check(near(b.volts(), 3.90f, 0.001f) && !b.charging(), "Bateria: la primera lectura se toma tal cual");
  b.feed(3.50f, false);
  check(near(b.volts(), 3.80f, 0.001f), "Bateria: filtro 0,25 / 0,75", "%.3f V", b.volts());
  for (int k = 0; k < 20; k++) b.feed(4.22f, false);   // el filtro tarda en pasar de 4,21 V
  check(b.charging(), "Bateria: por encima de 4,21 V solo se llega cargando");
  Battery low;
  low.feed(3.10f, false);
  check(!low.cutoffDue() && low.belowCutoff(), "Bateria: una lectura baja aun no apaga");
  low.feed(3.10f, false);
  check(low.cutoffDue(), "Bateria: dos lecturas bajas seguidas -> corte");
  low.feed(3.10f, true);
  check(!low.cutoffDue() && !low.belowCutoff(), "Bateria: cargando no se corta");
  using core::SleepPolicy;
  check(SleepPolicy::maySleep(700000, 600000, false, false, false) &&
        !SleepPolicy::maySleep(700000, 600000, false, false, true) &&
        !SleepPolicy::maySleep(700000, 600000, false, true, false) &&
        !SleepPolicy::maySleep(700000, 600000, true, false, false) &&
        !SleepPolicy::maySleep(500000, 600000, false, false, false),
        "Reposo: no con la cafetera, ni con ordenador, ni cargando, ni antes de tiempo");
  check(SleepPolicy::busy(true, 0.0f) && SleepPolicy::busy(false, 0.5f) && !SleepPolicy::busy(false, 0.05f),
        "Reposo: el cronometro o el agua cayendo cuentan como actividad");
}

void testTemperature() {
  g_print("[TEST] Temperatura PT100 (core/temperature)");
  using core::TempTracker;
  using core::ProbeStatus;
  check(near(TempTracker::pt100ToCelsius(100.0f), 0.0f, 0.02f) &&
        near(TempTracker::pt100ToCelsius(138.506f), 100.0f, 0.05f) &&
        near(TempTracker::pt100ToCelsius(134.707f), 90.0f, 0.05f),
        "PT100: 100 ohm = 0 C, 134,71 = 90 C, 138,51 = 100 C", "90 C -> %.2f", TempTracker::pt100ToCelsius(134.707f));
  check(near(TempTracker::pt100ToCelsius(96.09f), -10.0f, 0.2f), "PT100: 96,09 ohm = -10 C", "%.2f C",
        TempTracker::pt100ToCelsius(96.09f));
  check(near(TempTracker::max31865Ohms(7620, 430.0f), 100.0f, 0.02f), "MAX31865: codigo 7620 con 430 ohm = 100 ohm");

  TempTracker tt;
  check(tt.status(500) == ProbeStatus::None, "Temperatura: sin datos");
  tt.feed(1000, 93.0f, true);
  check(tt.valid(1100) && near(tt.celsius(), 93.0f, 0.01f), "Temperatura: primera lectura 93 C");
  tt.feed(1100, 120.0f, true);
  check(near(tt.celsius(), 93.0f, 0.01f), "Temperatura: un pico suelto no cuenta");
  tt.feed(1200, 93.2f, true);
  check(near(tt.celsius(), 93.06f, 0.01f), "Temperatura: filtro 0,3 / 0,7", "%.2f C", tt.celsius());
  tt.feed(1300, 50.0f, true);
  tt.feed(1400, 50.2f, true);
  check(near(tt.celsius(), 50.2f, 0.01f), "Temperatura: un salto que se repite es de verdad");
  tt.feed(1500, 0.0f, false);
  check(tt.status(1600) == ProbeStatus::Fault, "Temperatura: fallo de la sonda");
  tt.feed(1700, 250.0f, true);
  check(tt.status(1800) == ProbeStatus::OutOfRange, "Temperatura: fuera de rango (sonda abierta o en corto)");
  tt.feed(1900, 50.0f, true);
  check(tt.status(6000) == ProbeStatus::Stale, "Temperatura: sin lecturas en 3 s -> vieja");

  TempTracker br;
  TempTracker::Config c;
  c.filterNew = 1.0f;
  br.setConfig(c);
  br.feed(100, 95.0f, true);   // antes de empezar: no cuenta
  br.beginBrew();
  br.feed(200, 92.0f, true);
  br.feed(300, 93.0f, true);
  br.feed(400, 94.0f, true);
  br.endBrew();
  br.feed(500, 80.0f, true);   // después: tampoco
  const core::TempStats& st = br.stats();
  check(st.n == 3 && near(st.startC, 92.0f, 0.01f) && near(st.minC, 92.0f, 0.01f) && near(st.maxC, 94.0f, 0.01f) &&
        near(st.meanC, 93.0f, 0.01f), "Temperatura: estadisticas de la preparacion (92/94, media 93)");
  check(TempTracker::rangeCheck(88.0f, 93.0f, 2.0f) == -1 && TempTracker::rangeCheck(93.5f, 93.0f, 2.0f) == 0 &&
        TempTracker::rangeCheck(96.0f, 93.0f, 2.0f) == 1, "Temperatura: fria / en rango / caliente");
}

void testCopro() {
  g_print("[TEST] Enlace I2C con el coprocesador (core/copro_protocol)");
  const uint8_t ref[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  check(copro::crc8(ref, sizeof(ref)) == 0xF7, "CRC-8 0x31/0xFF: \"123456789\" -> 0xF7");

  copro::Status s;
  s.flags = copro::F_PROBE_SEEN | copro::F_PROBE_OK;
  s.session = 0x5A;
  s.beat = 200;
  s.down = copro::DOWN_B;
  s.knob[0].pos = -3;
  s.knob[1].pos = 32767;
  s.knob[1].press = 255;
  s.knob[1].click = 7;
  s.tempCx100 = 9345;
  s.tempSeq = 65535;
  s.rtdRaw = 10512;
  s.batt20mV = copro::battTo20mV(4.106f);
  uint8_t b[copro::STATUS_LEN];
  copro::packStatus(s, b);
  copro::Status r;
  const bool ok = copro::unpackStatus(b, sizeof(b), r);
  check(ok && r.session == 0x5A && r.beat == 200 && r.down == copro::DOWN_B && r.knob[0].pos == -3 &&
        r.knob[1].pos == 32767 && r.knob[1].press == 255 && r.knob[1].click == 7 && r.tempCx100 == 9345 &&
        r.tempSeq == 65535 && r.rtdRaw == 10512 && r.batt20mV == 205,
        "Copro: el bloque de estado va y vuelve igual");
  check(copro::battTo20mV(0.0f) == 0 && copro::battTo20mV(9.0f) == 255 &&
        fabsf(copro::battVolts(r.batt20mV) - 4.10f) < 0.001f, "Copro: bateria en pasos de 20 mV (4,106 V -> 4,10 V; 0 = sin lectura)");
  b[19] ^= 0x01;
  check(!copro::unpackStatus(b, sizeof(b), r), "Copro: un bit cambiado -> CRC mal, se descarta");
  uint8_t ff[copro::STATUS_LEN], zz[copro::STATUS_LEN];
  memset(ff, 0xFF, sizeof(ff));
  memset(zz, 0x00, sizeof(zz));
  check(!copro::unpackStatus(ff, sizeof(ff), r) && !copro::unpackStatus(zz, sizeof(zz), r) &&
        !copro::unpackStatus(b, 10, r), "Copro: bus sin coprocesador (todo 0xFF / 0x00) o trama corta -> nada");

  // Bloque de consola: ida y vuelta, y no se confunde con el de estado
  {
    copro::ConBlock cb;
    cb.flags = copro::CON_CLIENT;
    const char* txt = "k\nT\n";
    cb.len = 4;
    memcpy(cb.data, txt, 4);
    uint8_t cbuf[copro::STATUS_LEN];
    copro::packCon(cb, cbuf);
    copro::ConBlock cr;
    copro::Status sr;
    check(copro::unpackCon(cbuf, sizeof(cbuf), cr) && cr.flags == copro::CON_CLIENT && cr.len == 4 &&
              memcmp(cr.data, txt, 4) == 0 && !copro::unpackStatus(cbuf, sizeof(cbuf), sr),
          "Copro: bloque de consola, ida y vuelta (no pasa por bloque de estado)");
    copro::packStatus(s, cbuf);
    check(!copro::unpackCon(cbuf, sizeof(cbuf), cr) && !copro::unpackCon(ff, sizeof(ff), cr),
          "Copro: un bloque de estado o el bus vacio no pasan por bloque de consola");
    cb.len = 200;   // demasiado largo: se recorta a CON_DATA_MAX
    copro::packCon(cb, cbuf);
    check(copro::unpackCon(cbuf, sizeof(cbuf), cr) && cr.len == copro::CON_DATA_MAX,
          "Copro: bloque de consola, longitud recortada a CON_DATA_MAX");
  }

  // Sucesos: la primera lectura solo sincroniza; luego, diferencias con vuelta de los contadores
  copro::InputTracker in;
  copro::KnobEvents ev[2];
  copro::Status a;
  a.session = 1;
  a.knob[1].pos = 32766;
  a.knob[1].press = 254;
  check(!in.update(a, ev) && !ev[0].any() && !ev[1].any(), "Copro: la primera lectura no inventa giros ni clics");
  a.knob[1].pos = -32767;   // +3 clics dando la vuelta al int16
  a.knob[1].press = 1;      // +3 pulsaciones dando la vuelta al uint8
  a.knob[0].dbl = 1;
  check(in.update(a, ev) && ev[1].turn == 3 && ev[1].press == 3 && ev[0].dbl == 1 && ev[0].turn == 0,
        "Copro: +3 clics y +3 pulsaciones con vuelta del contador, 1 doble clic", "giro %.0f pulsa %.0f",
        ev[1].turn, ev[1].press);
  check(!in.update(a, ev), "Copro: la misma lectura repetida no da sucesos");
  a.knob[0].pos = -5;
  check(in.update(a, ev) && ev[0].turn == -5, "Copro: giro a la izquierda");
  a.session = 2;            // el coprocesador ha reiniciado: contadores a cero
  a.knob[0] = copro::Knob();
  a.knob[1] = copro::Knob();
  check(!in.update(a, ev) && !ev[0].any() && !ev[1].any(), "Copro: reinicio del coprocesador -> resincroniza");

  copro::Status t;
  t.tempSeq = 4;
  check(!in.newTemp(t), "Copro: sin MAX31865 no hay temperatura");
  t.flags = copro::F_PROBE_SEEN;
  const bool t1 = in.newTemp(t), t2 = in.newTemp(t);
  t.tempSeq = 5;
  check(t1 && !t2 && in.newTemp(t), "Copro: cada lectura de temperatura se ve una sola vez");

  // Órdenes
  uint8_t cmd[copro::CMD_MAX];
  const uint8_t beep[] = {copro::BEEP_STEP};
  const size_t n = copro::buildCommand(copro::CMD_BEEP, beep, 1, cmd, sizeof(cmd));
  copro::Command c;
  check(n == 4 && copro::parseCommand(cmd, n, c) && c.cmd == copro::CMD_BEEP && c.len == 1 &&
        c.data[0] == copro::BEEP_STEP, "Copro: orden de pitido va y vuelve");
  cmd[2] ^= 0x40;
  check(!copro::parseCommand(cmd, n, c), "Copro: orden con CRC mal -> se descarta");
  uint8_t big[40] = {0};
  check(copro::buildCommand(copro::CMD_SET, big, 30, cmd, sizeof(cmd)) == 0 && !copro::parseCommand(cmd, 2, c),
        "Copro: orden demasiado larga o corta -> nada");
  uint8_t np = 0;
  const copro::BeepStep* bp = copro::beepPattern(copro::BEEP_STEP, np);
  uint8_t nx = 9;
  check(bp && np == 2 && bp[0].hz == 2500 && copro::beepPattern(99, nx) == nullptr && nx == 0,
        "Copro: patrones de pitido (dos pitidos de 2,5 kHz; uno que no existe)");
}

void testOta() {
  g_print("[TEST] Imagen de firmware por OTA (core/ota_image)");
  uint8_t img[64] = {0};
  img[0] = 0xE9; img[0x20] = 0x32; img[0x21] = 0x54; img[0x22] = 0xCD; img[0x23] = 0xAB;
  check(ota::looksLikeAppImage(img, sizeof(img)), "OTA: cabecera de aplicacion ESP32 -> vale");
  img[0x22] = 0;
  check(!ota::looksLikeAppImage(img, sizeof(img)) && !ota::looksLikeAppImage(img, 0x20),
        "OTA: sin esp_app_desc_t o demasiado corta -> no vale");

  // Marca de prueba (no es la de ningun firmware: estas cadenas acaban en los dos binarios)
  ota::TagScanner sc;
  const char* tag = "@@DOTFW=PRUEBA@@";
  const char* data = "xx@@DOTF@@@DOTFW=PRUEBA@@yy";
  bool okAll = sc.begin(tag);
  for (const char* p = data; *p; p++) sc.feed((const uint8_t*)p, 1);   // de byte en byte, como en trozos
  okAll = okAll && sc.found();
  check(okAll, "OTA: marca encontrada aunque llegue troceada y tras un comienzo falso");
  sc.begin(tag);
  const char* other = "@@DOTFW=PRUEBO@@ @@DOTFW=PRUEB";
  sc.feed((const uint8_t*)other, strlen(other));
  char longTag[40];
  memset(longTag, 'A', sizeof(longTag) - 1);
  longTag[sizeof(longTag) - 1] = 0;
  check(!sc.found() && !sc.begin("") && !sc.begin(longTag), "OTA: otra marca o incompleta -> no; marca vacia o larga -> no");

  // Orden de actualizacion al coprocesador
  uint8_t cmd[copro::CMD_MAX];
  const uint8_t pin[6] = {'1', '2', '3', '4', '5', '6'};
  const size_t n = copro::buildCommand(copro::CMD_OTA, pin, 6, cmd, sizeof(cmd));
  copro::Command c;
  check(n == 9 && copro::parseCommand(cmd, n, c) && c.cmd == copro::CMD_OTA && c.len == 6 && c.data[5] == '6',
        "OTA: orden al coprocesador con el PIN va y vuelve");
}

}  // namespace

int runSelfTests(void (*print)(const char* line)) {
  g_print = print;
  g_fail  = 0;
  g_pass  = 0;
  testProtocol();
  testFlowEngine();
  testPourSegmenter();
  testBookoo();
  testDifluid();
  testTdsSampler();
  testAdvisor();
  testTasteModel();
  testEspGuide();
  testPourGuide();
  testPower();
  testTemperature();
  testCopro();
  testOta();
  char line[80];
  snprintf(line, sizeof(line), "[TEST] Resultado: %d OK, %d FALLOS", g_pass, g_fail);
  g_print(line);
  return g_fail;
}
