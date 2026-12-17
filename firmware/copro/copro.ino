/*
 * Timemore Dot Panel — coprocesador (ESP32-S3-DevKitC-1 N8R8 v1.1)
 *
 * Esclavo I2C del panel de 7" en 0x42 (en la DevKitC: SDA 41, SCL 40). Lleva lo que la placa de la pantalla no puede:
 *  - 2 encoders KY-040 contados por hardware (PCNT, ESP32Encoder) y sus pulsadores por interrupción:
 *    pulsado, clic, doble clic y pulsación larga;
 *  - la PT100 a 3 hilos con el MAX31865 (SPI, Rref 430 ohm), ~10 lecturas/s en su propia tarea;
 *  - el zumbador (patrones del núcleo, pasivo por PWM o activo);
 *  - más adelante: WiFi + MQTT (Home Assistant) en el núcleo 0, y ajustes e historial en su flash.
 *
 * El protocolo es el del núcleo común (src/core/copro_protocol.*), igual en las dos placas:
 *  - el panel LEE un bloque de estado fijo (copro::STATUS_LEN bytes con CRC) con contadores que solo suben;
 *  - el panel ESCRIBE órdenes cortas [orden][longitud][datos][CRC] (pitido, tono, ajustes).
 * Detalle en docs/I2C_PROTOCOL.md.
 *
 * Conexiones (SPEC.md 2.3), todo a 3V3 y GND:
 *   Encoder "Ajustes": CLK 4, DT 5, SW 6     Encoder "Acción": CLK 15, DT 16, SW 7     "+" de los encoders: GPIO 17 (Ajustes) y 18 (Acción)
 *   MAX31865: SCK 12, SDI(MOSI) 11, SDO(MISO) 13, CS 10, VIN GPIO 14, GND GPIO 1     Zumbador: 2     I2C al panel: SDA 41, SCL 40, GND GPIO 42
 *   Batería: punto medio del divisor 100k/100k de la 18650 al GPIO 9 (ADC1)
 *
 * Consola (USB nativo, 115200): 's' estado, 'b' prueba del zumbador, 'p' pasivo/activo, 'm' silencio, 'V<n>' volumen (0-100), 'l' LED,
 * 'C0' / 'C<temp>' / 'Cs' / 'Cx' calibración de la sonda (hielo, ebullición, ver, borrar),
 * 'T' autotest del núcleo, 'v' traza de lo que pasa por el I2C.
 * Red (net_console.*): 'n' estado, 'W<red>|<clave>' guarda la WiFi ('W' solo la borra), 'O<clave>' clave de la subida.
 * La consola también va por TCP (puerto 23, tools/consola.ps1) y el firmware se sube por WiFi (tools/subir_copro.ps1).
 *
 * Placa: esp32:esp32:esp32s3:USBMode=hwcdc,CDCOnBoot=cdc,FlashSize=8M,PSRAM=opi,PartitionScheme=default_8MB
 */

#include <Wire.h>
#include <SPI.h>
#include <Preferences.h>
#include <ESP32Encoder.h>
#include <Adafruit_MAX31865.h>
#include "esp_timer.h"
#include "esp_random.h"

#include "src/core/copro_protocol.h"
#include "src/core/temperature.h"
#include "src/core/selftest.h"
#include "src/shared/ble_ota.h"
#include "net_console.h"

#define FW_VERSION "0.1.0"

// ---------------------------------------------------------------- pines
static const int ENC_A_CLK = 4,  ENC_A_DT = 5,  ENC_A_SW = 6;   // "Ajustes"
static const int ENC_B_CLK = 15, ENC_B_DT = 16, ENC_B_SW = 7;   // "Acción"
// Alimentación del "+" de cada KY-040 (sus pull-ups de 10k): salidas a nivel alto, ~0,7 mA cada una.
// Sin ella, el "+" al aire une CLK, DT y SW por las resistencias y el pulsador salta al girar.
static const int ENC_A_VCC = 17, ENC_B_VCC = 18;
// Alimentación del MAX31865 desde dos GPIO (faltan pines 3V3 y GND): ~3 mA del chip + ~6 mA de la sonda al medir,
// con la fuerza de salida al máximo. La medida es raciométrica (Rref y PT100 con la misma corriente): una caída
// de unas décimas de voltio en la alimentación no cambia la temperatura.
static const int MAX_VCC = 14, MAX_GND = 1;
static const int PIN_SCK = 12, PIN_MOSI = 11, PIN_MISO = 13, PIN_CS = 10;
static const int PIN_BUZZER = 2;
// I2C con el panel en 41/40, juntos en la tira derecha; el 42 hace de GND del cable (solo vuelve la corriente de los pull-ups)
static const int PIN_SDA = 41, PIN_SCL = 40, I2C_GND = 42;
// Tensión de la 18650: divisor 100k/100k con 100 nF en los pads del UPS (SPEC 2.4). ADC1: el ADC2 no va con el WiFi.
static const int PIN_BAT = 9;
// 2,0 nominal, corregido con el multímetro (2026-12-17): 4,106 V en el portapilas frente a 4,04 V leídos -> × 1,0163
// (tolerancia de las resistencias y del ADC). Propio de esta unidad.
static const float BAT_DIV = 2.0f * 4.106f / 4.04f;

static const float RTD_REF = 430.0f;   // resistencia de referencia del módulo MAX31865

// ---------------------------------------------------------------- estado compartido
// Lo escriben las tareas (encoders, pulsadores, temperatura) y lo lee la petición del I2C: con un cerrojo.
static portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
static copro::Status g_st;
static uint8_t g_block[copro::STATUS_LEN];   // el bloque ya empaquetado, listo para la petición
static volatile bool g_trace = false;
static volatile uint32_t g_reads = 0, g_cmds = 0, g_badCmds = 0;
static bool g_i2cOk = false;          // esclavo I2C arrancado (ver i2c_start)
static volatile bool g_i2cHold = false;   // suelto hasta el reinicio (ver i2c_release)
static volatile uint32_t g_lastReadMs = 0;   // la última lectura del panel

// Marca de este firmware: la actualización por BLE solo acepta imágenes que la lleven (no el firmware del panel)
extern "C" const char FW_TAG[] = "@@DOTFW=COPRO@@";
static volatile bool g_otaReq = false, g_otaExit = false;   // orden CMD_OTA del panel (o 'U' por consola)
static char g_otaPin[7] = "000000";

// Empaqueta el estado. Se llama con cada cambio; la petición del I2C solo copia el bloque.
static void publish() {
  uint8_t tmp[copro::STATUS_LEN];
  portENTER_CRITICAL(&g_mux);
  g_st.beat++;
  copro::packStatus(g_st, tmp);
  memcpy(g_block, tmp, sizeof(tmp));
  portEXIT_CRITICAL(&g_mux);
}

// ---------------------------------------------------------------- ajustes (NVS del coprocesador)
static Preferences prefs;
static bool g_buzzerActive = false;
static bool g_muted = false;
static volatile bool g_ledOn = true;

// ---------------------------------------------------------------- LED RGB de diagnóstico (GPIO 38, DevKitC v1.1)
// Para la mesa de pruebas; ya montado detrás de la pantalla no se ve y se apaga ('l' o la orden SET_LED).
//   verde tenue: el panel lo lee · ámbar: arrancado, pero nadie lo lee · rojo: fallo de la sonda
//   destello azul: cada giro o clic de un encoder
static const int PIN_LED = 38;
static uint32_t g_ledFlashMs = 0;

static void led_service(uint32_t lastReadMs, bool probeFault) {
  static uint32_t shown = 0xFFFFFFFF;
  const uint32_t now = millis();
  uint8_t r = 0, g = 0, b = 0;
  if (!g_ledOn) {
  } else if (g_ledFlashMs && now - g_ledFlashMs < 80) { b = 40; }
  else if (probeFault)                               { r = 20; }
  else if (lastReadMs && now - lastReadMs < 500)     { g = 8; }
  else                                               { r = 14; g = 5; }
  const uint32_t rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
  if (rgb == shown) return;   // solo se escribe al cambiar
  shown = rgb;
  rgbLedWrite(PIN_LED, r, g, b);
}

static void set_flag(uint8_t f, bool on) {
  portENTER_CRITICAL(&g_mux);
  if (on) g_st.flags |= f; else g_st.flags &= ~f;
  portEXIT_CRITICAL(&g_mux);
}

// ---------------------------------------------------------------- zumbador
// Los patrones del núcleo se tocan en su propia tarea: la petición del I2C solo deja el número en una cola.
static QueueHandle_t g_beepQ;
struct BeepReq { uint8_t beep; uint16_t hz; uint16_t ms; };

// Volumen del pasivo: el LEDC genera la onda (sin CPU) y su ancho de pulso da el volumen. Al 50 % suena al
// máximo; la curva es cuadrática porque el oído no es lineal. El activo no tiene volumen.
static volatile uint8_t g_volume = 100;   // 0-100 %
static const uint8_t BUZ_BITS = 10;

static uint32_t volume_duty() {
  const float v = g_volume / 100.0f;
  const uint32_t half = 1u << (BUZ_BITS - 1);
  uint32_t d = (uint32_t)lroundf(half * v * v);
  if (g_volume && d == 0) d = 1;
  return d;
}

static void tone_on(uint16_t hz) {
  if (g_buzzerActive) { digitalWrite(PIN_BUZZER, HIGH); return; }
  ledcWriteTone(PIN_BUZZER, hz);            // fija la frecuencia (y un 50 %)
  ledcWrite(PIN_BUZZER, volume_duty());     // el volumen
}
static void tone_off() {
  if (g_buzzerActive) { digitalWrite(PIN_BUZZER, LOW); return; }
  ledcWriteTone(PIN_BUZZER, 0);
}

static void buzzer_setup() {
  if (g_buzzerActive) {
    ledcDetach(PIN_BUZZER);
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, LOW);
  } else {
    ledcAttach(PIN_BUZZER, 2000, BUZ_BITS);
    ledcWriteTone(PIN_BUZZER, 0);
  }
}

static void buzzer_task(void *) {
  BeepReq r;
  for (;;) {
    if (xQueueReceive(g_beepQ, &r, portMAX_DELAY) != pdTRUE) continue;
    if (g_muted || (!g_buzzerActive && g_volume == 0)) continue;
    if (r.beep == 0) {                          // tono suelto
      tone_on(r.hz); vTaskDelay(pdMS_TO_TICKS(r.ms)); tone_off();
      continue;
    }
    uint8_t n = 0;
    const copro::BeepStep *p = copro::beepPattern(r.beep, n);
    for (uint8_t i = 0; i < n; i++) {
      if (p[i].hz) tone_on(p[i].hz);
      vTaskDelay(pdMS_TO_TICKS(p[i].onMs));
      tone_off();
      if (p[i].offMs) vTaskDelay(pdMS_TO_TICKS(p[i].offMs));
    }
  }
}

static void beep(uint8_t b) { BeepReq r{b, 0, 0}; xQueueSend(g_beepQ, &r, 0); }

// ---------------------------------------------------------------- encoders (PCNT)
static ESP32Encoder encA, encB;

// Un KY-040 da 4 flancos (un ciclo de cuadratura) por cada clic mecánico
static int32_t detents(ESP32Encoder &e) {
  int64_t c = e.getCount();
  return (int32_t)((c >= 0 ? c + 2 : c - 2) / 4);
}

// ---------------------------------------------------------------- pulsadores (por interrupción)
// Como en copro_test_01: la ISR anota el flanco y despierta la tarea, que espera el rebote y clasifica.
struct Button {
  int pin;
  bool stable;                 // nivel confirmado (true = suelto, con pull-up)
  volatile int64_t t_edge;
  uint32_t t_press;
  bool long_sent;
  uint8_t clicks;
  uint32_t t_release;
};
static Button btns[2] = {{ENC_A_SW, true, 0, 0, false, 0, 0}, {ENC_B_SW, true, 0, 0, false, 0, 0}};
static TaskHandle_t btn_task_h = NULL;
static const uint32_t DEBOUNCE_MS = 10, LONG_MS = 600, DOUBLE_MS = 300;

static void IRAM_ATTR btn_isr(void *arg) {
  int i = (int)(intptr_t)arg;
  if (btns[i].t_edge == 0) btns[i].t_edge = esp_timer_get_time();
  BaseType_t woken = pdFALSE;
  xTaskNotifyFromISR(btn_task_h, 1u << i, eSetBits, &woken);
  portYIELD_FROM_ISR(woken);
}

static void btn_task(void *) {
  for (;;) {
    bool busy = false;
    for (auto &b : btns) busy |= (!b.stable && !b.long_sent) || b.clicks;
    uint32_t bits = 0;
    xTaskNotifyWait(0, 0xFFFFFFFF, &bits, busy ? pdMS_TO_TICKS(10) : pdMS_TO_TICKS(20));
    if (bits) vTaskDelay(pdMS_TO_TICKS(DEBOUNCE_MS));

    bool changed = false;
    const uint32_t now = millis();
    for (int i = 0; i < 2; i++) {
      Button &b = btns[i];
      copro::Knob &k = g_st.knob[i];
      if (bits & (1u << i)) {
        b.t_edge = 0;
        const bool level = digitalRead(b.pin);
        if (level != b.stable) {
          b.stable = level;
          portENTER_CRITICAL(&g_mux);
          if (!level) { k.press++; g_st.down |= (1u << i); }
          else        g_st.down &= ~(1u << i);
          portEXIT_CRITICAL(&g_mux);
          if (!level) { b.t_press = now; b.long_sent = false; }
          else if (!b.long_sent) { b.clicks++; b.t_release = now; }
          changed = true;
        }
      }
      if (!b.stable && !b.long_sent && now - b.t_press >= LONG_MS) {
        b.long_sent = true; b.clicks = 0;
        portENTER_CRITICAL(&g_mux); k.hold++; portEXIT_CRITICAL(&g_mux);
        changed = true;
      }
      if (b.clicks && b.stable && now - b.t_release >= DOUBLE_MS) {
        portENTER_CRITICAL(&g_mux);
        if (b.clicks >= 2) k.dbl++; else k.click++;
        portEXIT_CRITICAL(&g_mux);
        b.clicks = 0;
        changed = true;
      }
    }

    // Los giros: el PCNT cuenta solo; aquí se pasa la cuenta al bloque (cada 10-20 ms)
    const int16_t pa = (int16_t)detents(encA), pb = (int16_t)detents(encB);
    if (pa != g_st.knob[0].pos || pb != g_st.knob[1].pos) {
      portENTER_CRITICAL(&g_mux);
      g_st.knob[0].pos = pa;
      g_st.knob[1].pos = pb;
      portEXIT_CRITICAL(&g_mux);
      changed = true;
    }
    if (changed) publish();
  }
}

// ---------------------------------------------------------------- MAX31865 + PT100
static Adafruit_MAX31865 rtd(PIN_CS);

// La conversión del núcleo (Callendar-Van Dusen), la misma que usará el OLED
float copro_pt100(uint16_t raw) {
  return core::TempTracker::pt100ToCelsius(core::TempTracker::max31865Ohms(raw, RTD_REF));
}

static volatile float g_tempC = NAN;

// ---------------------------------------------------------------- calibración de la sonda (2 puntos)
// T = gain * T_sin_corregir + offset. Punto bajo (hielo, 0 °C) y punto alto (ebullición, ~100 °C según la altitud).
// Con un solo punto se corrige solo el desfase. Se guarda en la NVS y se aplica antes de mandar la temperatura.
struct CalPoint { bool set; float meas, ref; };
static CalPoint g_cal[2];                    // [0] bajo (< 50 °C), [1] alto
static volatile float g_calGain = 1.0f, g_calOffset = 0.0f;
static constexpr int CAL_N = 30;             // ~3 s de lecturas para promediar
static float g_win[CAL_N];
static int g_winN = 0, g_winI = 0;

static void cal_compute() {
  float gain = 1.0f, off = 0.0f;
  if (g_cal[0].set && g_cal[1].set) {
    gain = (g_cal[1].ref - g_cal[0].ref) / (g_cal[1].meas - g_cal[0].meas);
    off = g_cal[0].ref - gain * g_cal[0].meas;
  } else if (g_cal[0].set) off = g_cal[0].ref - g_cal[0].meas;
  else if (g_cal[1].set) off = g_cal[1].ref - g_cal[1].meas;
  g_calGain = gain;
  g_calOffset = off;
}

static void cal_load() {
  for (int i = 0; i < 2; i++) {
    char k[4] = {'c', (char)('0' + i), 'm', 0};
    g_cal[i].set = prefs.isKey(k);
    g_cal[i].meas = prefs.getFloat(k, 0);
    k[2] = 'r';
    g_cal[i].ref = prefs.getFloat(k, 0);
  }
  cal_compute();
}

static void cal_print() {
  for (int i = 0; i < 2; i++)
    if (g_cal[i].set) Con.printf("[CAL] punto %s: medida %.2f C -> real %.2f C\n", i ? "alto" : "bajo", g_cal[i].meas, g_cal[i].ref);
    else Con.printf("[CAL] punto %s: sin tomar\n", i ? "alto" : "bajo");
  Con.printf("[CAL] T = %.5f * T_sin_corregir %+.3f C\n", g_calGain, g_calOffset);
}

// Media y margen (max - min) de la ventana; false si aún no hay lecturas suficientes
static bool cal_window(float *mean, float *span) {
  float w[CAL_N];
  int n;
  portENTER_CRITICAL(&g_mux);
  n = g_winN;
  memcpy(w, g_win, sizeof(w));
  portEXIT_CRITICAL(&g_mux);
  if (n < CAL_N) return false;
  float s = 0, lo = w[0], hi = w[0];
  for (int i = 0; i < n; i++) { s += w[i]; lo = fminf(lo, w[i]); hi = fmaxf(hi, w[i]); }
  *mean = s / n;
  *span = hi - lo;
  return true;
}

static void cal_command(const String &arg) {
  String a = arg;
  a.trim();
  if (a == "s" || a == "") { cal_print(); return; }
  if (a == "x") {
    prefs.remove("c0m"); prefs.remove("c0r"); prefs.remove("c1m"); prefs.remove("c1r");
    g_cal[0].set = g_cal[1].set = false;
    cal_compute();
    Con.println("[CAL] calibracion borrada");
    return;
  }
  const float ref = a.toFloat();
  if (ref < -5.0f || ref > 110.0f || (ref == 0.0f && a[0] != '0')) { Con.println("[CAL] uso: C0 (hielo), C<temp> (p. ej. C99.3), Cs, Cx"); return; }
  float mean, span;
  if (!cal_window(&mean, &span)) { Con.println("[CAL] no hay lecturas de la sonda"); return; }
  if (span > 0.15f) {
    Con.printf("[CAL] la lectura no esta estable (varia %.2f C en 3 s): espera y repite\n", span);
    return;
  }
  const int slot = ref < 50.0f ? 0 : 1;
  CalPoint p = {true, mean, ref};
  // Comprobación: la corrección resultante tiene que ser pequeña (una sonda y un Rref razonables)
  CalPoint save = g_cal[slot];
  g_cal[slot] = p;
  cal_compute();
  if (g_calGain < 0.97f || g_calGain > 1.03f || fabsf(g_calOffset) > 3.0f) {
    Con.printf("[CAL] rechazado: daria T = %.4f * T %+.2f C. Comprueba la temperatura de referencia\n", g_calGain, g_calOffset);
    g_cal[slot] = save;
    cal_compute();
    return;
  }
  char k[4] = {'c', (char)('0' + slot), 'm', 0};
  prefs.putFloat(k, p.meas);
  k[2] = 'r';
  prefs.putFloat(k, p.ref);
  Con.printf("[CAL] punto %s guardado: medida %.2f C (margen %.2f) -> real %.2f C\n", slot ? "alto" : "bajo", mean, span, ref);
  cal_print();
  beep(copro::BEEP_STEP);
}

// readRTD() bloquea ~75 ms (conversión de una vez): en su tarea, para no frenar ni el I2C ni los pulsadores
static void temp_task(void *) {
  for (;;) {
    const uint16_t raw = rtd.readRTD();
    uint8_t f = rtd.readFault();
    if (f) rtd.clearFault();
    // Sin módulo, MISO queda fijo: 0 o 32767 sin fallo -> el MAX31865 no responde
    const bool seen = f || (raw != 0 && raw < 32767);
    const float cRaw = copro_pt100(raw);
    const float c = g_calGain * cRaw + g_calOffset;
    portENTER_CRITICAL(&g_mux);
    g_st.rtdRaw = raw;
    g_st.probeFault = f;
    if (seen) g_st.flags |= copro::F_PROBE_SEEN; else g_st.flags &= ~copro::F_PROBE_SEEN;
    if (seen && !f) g_st.flags |= copro::F_PROBE_OK; else g_st.flags &= ~copro::F_PROBE_OK;
    g_st.tempCx100 = (seen && !f) ? (int16_t)lroundf(c * 100.0f) : 0;
    g_st.tempSeq++;
    if (seen && !f) { g_win[g_winI] = cRaw; g_winI = (g_winI + 1) % CAL_N; if (g_winN < CAL_N) g_winN++; }
    else g_winN = 0;
    portEXIT_CRITICAL(&g_mux);
    g_tempC = (seen && !f) ? c : NAN;
    publish();
    vTaskDelay(pdMS_TO_TICKS(25));             // ~10 lecturas/s
  }
}

// ---------------------------------------------------------------- batería
// Cada 250 ms: media de 16 lecturas calibradas (mV) y un filtro lento; al bloque de estado en pasos de 20 mV
// (el panel la pasa a % con core::Battery). Bajo 300 mV en el pin no hay divisor o el interruptor está
// abierto: 0 = sin lectura.
static volatile float g_batPinMv = NAN;
static const float BAT_MIN_PIN_MV = 300.0f;

static void bat_service() {
  static uint32_t t = 0;
  if (millis() - t < 250) return;
  t = millis();
  uint32_t sum = 0;
  for (int i = 0; i < 16; i++) sum += analogReadMilliVolts(PIN_BAT);
  const float mv = sum / 16.0f;
  // Al conectar la celda, la primera lectura buena se toma tal cual (si no, el filtro tarda en subir desde 0)
  const float prev = g_batPinMv;
  const float f = (isnan(prev) || prev < BAT_MIN_PIN_MV) ? mv : prev + 0.2f * (mv - prev);
  g_batPinMv = f;
  const uint8_t b20 = f < BAT_MIN_PIN_MV ? 0 : copro::battTo20mV(f * BAT_DIV / 1000.0f);
  bool changed;
  portENTER_CRITICAL(&g_mux);
  changed = g_st.batt20mV != b20;
  g_st.batt20mV = b20;
  portEXIT_CRITICAL(&g_mux);
  if (changed) publish();
}

// ---------------------------------------------------------------- esclavo I2C
// Petición de lectura: copia el bloque ya empaquetado (la S3 estira el reloj mientras tanto).
// Tras una orden CMD_CON, la lectura siguiente es un bloque de consola (lo tecleado en el PC para el panel).
static volatile bool g_conNext = false;

static void on_request() {
  uint8_t tmp[copro::STATUS_LEN];
  if (g_conNext) {
    g_conNext = false;
    copro::ConBlock cb;
    cb.flags = panelcon_client() ? copro::CON_CLIENT : 0;
    cb.len = (uint8_t)panelcon_to_panel(cb.data, copro::CON_DATA_MAX);
    copro::packCon(cb, tmp);
  } else {
    portENTER_CRITICAL(&g_mux);
    memcpy(tmp, g_block, sizeof(tmp));
    portEXIT_CRITICAL(&g_mux);
  }
  Wire.write(tmp, sizeof(tmp));
  g_reads++;
  g_lastReadMs = millis();
}

static void apply_command(const copro::Command &c) {
  switch (c.cmd) {
    case copro::CMD_PING: break;
    case copro::CMD_BEEP: if (c.len >= 1) beep(c.data[0]); break;
    case copro::CMD_TONE:
      if (c.len >= 4) {
        BeepReq r{0, (uint16_t)(c.data[0] | (c.data[1] << 8)), (uint16_t)(c.data[2] | (c.data[3] << 8))};
        if (r.ms > 2000) r.ms = 2000;
        xQueueSend(g_beepQ, &r, 0);
      }
      break;
    case copro::CMD_SET:
      if (c.len >= 2 && c.data[0] == copro::SET_MUTE) {
        g_muted = c.data[1] != 0;
        set_flag(copro::F_BUZZER_MUTED, g_muted);
        prefs.putBool("mute", g_muted);
        publish();
      } else if (c.len >= 2 && c.data[0] == copro::SET_BUZZER_ACTIVE) {
        g_buzzerActive = c.data[1] != 0;
        prefs.putBool("bz_act", g_buzzerActive);
        buzzer_setup();
      } else if (c.len >= 2 && c.data[0] == copro::SET_VOLUME) {
        const uint8_t v = c.data[1] > 100 ? 100 : c.data[1];
        if (v != g_volume) { g_volume = v; prefs.putUChar("vol", v); }
      } else if (c.len >= 2 && c.data[0] == copro::SET_LED) {
        g_ledOn = c.data[1] != 0;
        prefs.putBool("led", g_ledOn);
      }
      break;
    case copro::CMD_OTA:
      if (c.len == 0) { g_otaExit = true; break; }
      if (c.len < 6) { g_badCmds++; return; }
      for (int i = 0; i < 6; i++) {
        if (c.data[i] < '0' || c.data[i] > '9') { g_badCmds++; return; }
        g_otaPin[i] = (char)c.data[i];
      }
      g_otaExit = false;
      g_otaReq = true;   // lo atiende loop(): aquí estamos en el callback del I2C
      break;
    case copro::CMD_CON:
      panelcon_from_panel(c.data, c.len);
      g_conNext = true;
      return;   // no cuenta como orden: va a 50 Hz con un PC conectado
    default: g_badCmds++; return;
  }
  g_cmds++;
}

// Escritura del panel: una orden por transacción
static void on_receive(int n) {
  uint8_t buf[copro::CMD_MAX + 4];
  int k = 0;
  while (Wire.available() && k < (int)sizeof(buf)) buf[k++] = (uint8_t)Wire.read();
  while (Wire.available()) Wire.read();
  copro::Command c;
  if (copro::parseCommand(buf, k, c)) apply_command(c);
  else g_badCmds++;
  if (g_trace) Con.printf("[I2C] escritura de %d bytes: orden 0x%02X\n", n, k ? buf[0] : 0);
}

// ---------------------------------------------------------------- arduino
static void print_status() {
  copro::Status s;
  portENTER_CRITICAL(&g_mux);
  s = g_st;
  portEXIT_CRITICAL(&g_mux);
  Con.printf("[COP] esclavo I2C %s, ultima lectura hace %lu ms\n", g_i2cOk ? "activo" : g_i2cHold ? "suelto (subida)" : "SIN ARRANCAR",
             (unsigned long)(millis() - g_lastReadMs));
  Con.printf("[COP] sesion %02X beat %u  lecturas I2C %lu  ordenes %lu (malas %lu)\n", s.session, s.beat,
                (unsigned long)g_reads, (unsigned long)g_cmds, (unsigned long)g_badCmds);
  for (int i = 0; i < 2; i++)
    Con.printf("[COP] %s: pos %d  pulsa %u clic %u doble %u larga %u  %s\n", i ? "Accion " : "Ajustes",
                  s.knob[i].pos, s.knob[i].press, s.knob[i].click, s.knob[i].dbl, s.knob[i].hold,
                  (s.down & (1u << i)) ? "PULSADO" : "");
  if (!(s.flags & copro::F_PROBE_SEEN)) Con.printf("[COP] MAX31865: no responde (raw %u)\n", s.rtdRaw);
  else if (s.probeFault) Con.printf("[COP] MAX31865: fallo 0x%02X (raw %u)\n", s.probeFault, s.rtdRaw);
  else Con.printf("[COP] PT100 %.2f C (sin corregir %.2f C; raw %u, %.2f ohm)\n", s.tempCx100 / 100.0f,
                     copro_pt100(s.rtdRaw), s.rtdRaw, s.rtdRaw * RTD_REF / 32768.0f);
  float mean, span;
  if (cal_window(&mean, &span))   // ruido de la sonda: oscilación pico a pico de las últimas 30 lecturas (~3 s)
    Con.printf("[COP] PT100 ultimos 3 s: media %.2f C, oscilacion %.3f C\n", mean, span);
  const float pin = g_batPinMv;
  if (isnan(pin)) Con.println("[COP] bateria: sin lectura");
  else if (pin < BAT_MIN_PIN_MV) Con.printf("[COP] bateria: sin lectura (sin divisor o interruptor abierto; pin %.0f mV)\n", pin);
  else Con.printf("[COP] bateria %.2f V (pin %.0f mV)\n", pin * BAT_DIV / 1000.0f, pin);
  Con.printf("[COP] zumbador %s%s, volumen %u %%\n", g_buzzerActive ? "ACTIVO" : "pasivo",
                g_muted ? ", silenciado" : "", g_volume);
  Con.printf("[COP] LED de diagnostico %s\n", g_ledOn ? "encendido" : "apagado");
  net_print_status();
}

// Arranca el esclavo I2C. El core lo abandona si al empezar ve el bus ocupado ("Bus busy", solo un aviso):
// pasa cuando el coprocesador arranca con el panel ya leyendo a 50 Hz. Se reintenta unas cuantas veces
// con pausas cortas, y si aun así no entra, loop() vuelve a probar cada segundo.

static void i2c_start(bool boot) {   // boot: avisa por la consola (los reintentos de loop() callan)
  for (int i = 0; i < 25 && !g_i2cOk; i++) {
    g_i2cOk = Wire.begin((uint8_t)copro::I2C_ADDR, PIN_SDA, PIN_SCL, 400000);
    if (!g_i2cOk) delay(1 + (esp_random() % 7));   // cae en otro punto del ciclo de lecturas del panel
  }
  if (g_i2cOk && boot)
    Con.printf("[COP] esclavo I2C en 0x%02X (SDA %d, SCL %d)\n", copro::I2C_ADDR, PIN_SDA, PIN_SCL);
  else if (boot)
    Con.println("[COP] el esclavo I2C no arranca (bus ocupado?): se reintenta cada segundo");
}

// Suelta el esclavo I2C sin dejar colgado al panel: espera a que empiece una lectura suya (cada 20 ms), deja
// que acabe (28 bytes a 400 kHz y el estiramiento: < 2 ms) y lo suelta en el hueco hasta la siguiente. Se
// usa al empezar una subida de firmware: mientras se graba la flash, el esclavo no puede contestar, estira
// SCL y el maestro del panel se quedaba bloqueado (táctil incluido) hasta reiniciarlo. Hasta el reinicio,
// loop() no lo vuelve a arrancar (g_i2cHold).
void i2c_release() {
  g_i2cHold = true;
  if (!g_i2cOk) return;
  const uint32_t r0 = g_reads, t0 = millis();
  while (g_reads == r0 && millis() - t0 < 100) delayMicroseconds(200);   // sin panel: 100 ms y sigue
  delay(4);
  Wire.end();
  g_i2cOk = false;
}

void safe_restart() {
  Con.flush();
  i2c_release();
  delay(100);
  ESP.restart();
}

void setup() {
  // Lo primero, para que los encoders tengan sus pull-ups antes de contar nada
  pinMode(ENC_A_VCC, OUTPUT); digitalWrite(ENC_A_VCC, HIGH);
  pinMode(ENC_B_VCC, OUTPUT); digitalWrite(ENC_B_VCC, HIGH);
  pinMode(I2C_GND, OUTPUT); digitalWrite(I2C_GND, LOW);
  gpio_set_drive_capability((gpio_num_t)I2C_GND, GPIO_DRIVE_CAP_3);
  pinMode(MAX_GND, OUTPUT); digitalWrite(MAX_GND, LOW);
  gpio_set_drive_capability((gpio_num_t)MAX_GND, GPIO_DRIVE_CAP_3);
  pinMode(MAX_VCC, OUTPUT); digitalWrite(MAX_VCC, HIGH);
  gpio_set_drive_capability((gpio_num_t)MAX_VCC, GPIO_DRIVE_CAP_3);
  // 2026-12-17: con el USB enchufado a un PC que no lee el puerto, cada escritura esperaba hasta 2 s
  // (20 x 100 ms) con la consola bloqueada, y el bucle (consola WiFi, subida) se paraba. Ahora, si el
  // buffer se llena, se descarta el texto sin esperar; el buffer grande evita perderlo con el puerto abierto.
  Serial.setTxBufferSize(4096);
  Serial.setTxTimeoutMs(0);
  Serial.begin(115200);
  Con.begin();
  const uint32_t t0 = millis();
  while (!Serial && millis() - t0 < 1500) delay(10);
  Con.println("\n[COP] Timemore Dot Panel coprocesador v" FW_VERSION);

  analogSetPinAttenuation(PIN_BAT, ADC_11db);   // hasta ~3,1 V en el pin: la celda llena da 2,1 V

  prefs.begin("copro", false);
  cal_load();
  g_buzzerActive = prefs.getBool("bz_act", false);
  g_muted = prefs.getBool("mute", false);
  g_ledOn = prefs.getBool("led", true);
  g_volume = prefs.getUChar("vol", 100);
  rgbLedWrite(PIN_LED, 0, 0, 0);

  g_st.session = (uint8_t)(esp_random() | 1);   // nunca 0: el panel arranca con 0
  if (g_muted) g_st.flags |= copro::F_BUZZER_MUTED;
  publish();

  // Zumbador
  g_beepQ = xQueueCreate(8, sizeof(BeepReq));
  buzzer_setup();
  xTaskCreatePinnedToCore(buzzer_task, "buzz", 3072, NULL, 3, NULL, 1);

  // Encoders por PCNT con filtro antirrebote por hardware
  ESP32Encoder::useInternalWeakPullResistors = puType::up;
  encA.attachFullQuad(ENC_A_CLK, ENC_A_DT);
  encB.attachFullQuad(ENC_B_CLK, ENC_B_DT);
  encA.setFilter(1023);
  encB.setFilter(1023);
  encA.clearCount();
  encB.clearCount();

  // Pulsadores por interrupción
  xTaskCreatePinnedToCore(btn_task, "btn", 4096, NULL, 5, &btn_task_h, 1);
  for (int i = 0; i < 2; i++) {
    pinMode(btns[i].pin, INPUT_PULLUP);
    btns[i].stable = digitalRead(btns[i].pin);
    attachInterruptArg(btns[i].pin, btn_isr, (void *)(intptr_t)i, CHANGE);
  }

  // MAX31865
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, PIN_CS);
  rtd.begin(MAX31865_3WIRE);
  xTaskCreatePinnedToCore(temp_task, "temp", 4096, NULL, 2, NULL, 1);

  // Esclavo I2C: el panel es el maestro, a 400 kHz
  Wire.onRequest(on_request);
  Wire.onReceive(on_receive);
  i2c_start(true);

  Con.printf("[COP] sesion %02X, zumbador %s. 's' estado, 'b' prueba del zumbador, 'p' pasivo/activo, "
                "'m' silencio, 'V<n>' volumen, 'l' LED, 'C' calibrar sonda, 'U' actualizar por BLE, 'T' autotest, 'v' traza I2C, 'n' red, 'W<red>|<clave>' WiFi, 'O<clave>' clave de subida\n", g_st.session, g_buzzerActive ? "activo" : "pasivo");
  net_begin(prefs);
  beep(copro::BEEP_CLICK);
}

// ---------------------------------------------------------------- actualización por BLE
// La pide el panel (CMD_OTA con el PIN que muestra en su pantalla) o la consola ('U'). El resto de tareas
// sigue (encoders, sonda, I2C): el panel ve F_OTA y F_OTA_LINK en el bloque de estado hasta que empieza a
// grabar; ahí suelta el I2C (i2c_release) y el panel lo ve ausente hasta el reinicio. Al salir, reinicia.
static void ota_status(BleOtaState st, uint32_t done, uint32_t total) {
  set_flag(copro::F_OTA_LINK, st == BLE_OTA_CONNECTED || st == BLE_OTA_RECEIVING || st == BLE_OTA_VERIFYING);
  if (st == BLE_OTA_RECEIVING && total) {
    static int shown = -1;
    const int pct = (int)((uint64_t)done * 100 / total);
    if (pct / 10 != shown / 10) { shown = pct; Con.printf("[OTA] %d %%\n", pct); }
    rgbLedWrite(PIN_LED, (pct & 1) ? 30 : 6, 0, (pct & 1) ? 30 : 6);   // magenta parpadeando
  } else {
    Con.printf("[OTA] %s\n", ble_ota_state_text(st));
  }
}

static void run_ota() {
  g_otaReq = false;
  set_flag(copro::F_OTA, true);
  publish();
  rgbLedWrite(PIN_LED, 30, 0, 30);   // magenta: modo actualización
  BleOtaConfig cfg;
  cfg.name = "DotCopro-OTA";
  cfg.pin = g_otaPin;
  cfg.tag = FW_TAG;
  cfg.idleMs = 300000UL;             // 5 min sin actividad
  cfg.cancel = [] { return (bool)g_otaExit; };
  cfg.status = ota_status;
  cfg.beforeFlash = i2c_release;   // al grabar no puede atender al panel: el panel lo verá ausente hasta el reinicio
  ble_ota_run(cfg);
  Con.println("[OTA] Fin del modo actualización: reiniciando");
  safe_restart();
}

void loop() {
  if (g_otaReq) run_ota();
  static uint32_t t_i2c = 0;
  if (!g_i2cOk && !g_i2cHold && millis() - t_i2c >= 1000) { t_i2c = millis(); i2c_start(false); }
  // Muestra los cambios de los encoders y de la sonda (como copro_test_01), para probar sin el panel
  static copro::Knob last[2];
  static uint32_t t_tmp = 0;
  copro::Status s;
  portENTER_CRITICAL(&g_mux);
  s = g_st;
  portEXIT_CRITICAL(&g_mux);
  for (int i = 0; i < 2; i++) {
    const copro::Knob &k = s.knob[i], &l = last[i];
    if (k.pos != l.pos || k.press != l.press || k.click != l.click || k.dbl != l.dbl || k.hold != l.hold) {
      const char *ev = k.hold != l.hold ? "PULSACION LARGA" : k.dbl != l.dbl ? "DOBLE CLIC" :
                       k.click != l.click ? "CLIC" : k.press != l.press ? "pulsado" : "gira";
      Con.printf("[ENC] %s: %s (pos %d)\n", i ? "Accion " : "Ajustes", ev, k.pos);
      g_ledFlashMs = millis();
      last[i] = k;
    }
  }
  bat_service();
  net_loop();
  {   // F_WIFI en el bloque de estado
    static bool wifi = false;
    if (net_connected() != wifi) { wifi = net_connected(); set_flag(copro::F_WIFI, wifi); publish(); }
  }
  if (g_trace && millis() - t_tmp >= 1000) { t_tmp = millis(); print_status(); }
  led_service(g_lastReadMs, (s.flags & copro::F_PROBE_SEEN) && s.probeFault);

  while (Con.available()) {
    const int c = Con.read();
    if (c == 's') print_status();
    else if (c == 'b') beep(copro::BEEP_TEST);
    else if (c == 'p') {
      g_buzzerActive = !g_buzzerActive;
      prefs.putBool("bz_act", g_buzzerActive);
      buzzer_setup();
      Con.printf("[COP] zumbador %s\n", g_buzzerActive ? "ACTIVO (tono fijo)" : "pasivo (tono por PWM)");
      beep(copro::BEEP_STEP);
    }
    else if (c == 'm') {
      g_muted = !g_muted;
      prefs.putBool("mute", g_muted);
      set_flag(copro::F_BUZZER_MUTED, g_muted);
      publish();
      Con.printf("[COP] zumbador %s\n", g_muted ? "silenciado" : "con sonido");
    }
    else if (c == 'l') {
      g_ledOn = !g_ledOn;
      prefs.putBool("led", g_ledOn);
      Con.printf("[COP] LED de diagnostico %s\n", g_ledOn ? "encendido" : "apagado");
    }
    else if (c == 'V') {                     // V<0-100>: volumen
      const long v = Con.parseInt();
      g_volume = (uint8_t)constrain(v, 0, 100);
      prefs.putUChar("vol", g_volume);
      Con.printf("[COP] volumen %u %%\n", g_volume);
      beep(copro::BEEP_STEP);
    }
    else if (c == 'U') {                     // actualización por BLE sin el panel: PIN aleatorio
      snprintf(g_otaPin, sizeof(g_otaPin), "%06lu", (unsigned long)(esp_random() % 1000000UL));
      g_otaExit = false;
      g_otaReq = true;
    }
    else if (c == 'C') cal_command(Con.readStringUntil('\n'));
    else if (c == 'T') runSelfTests([](const char *line) { Con.println(line); });
    else if (c == 'v') { g_trace = !g_trace; Con.printf("[COP] traza %s\n", g_trace ? "ACTIVADA" : "desactivada"); }
    else if (c == 'n') net_print_status();
    else if (c == 'W') net_set_wifi(prefs, Con.readStringUntil('\n'));   // W<red>|<clave>  (W solo: borrar)
    else if (c == 'O') net_set_ota_pass(prefs, Con.readStringUntil('\n'));
  }
  delay(5);
}
