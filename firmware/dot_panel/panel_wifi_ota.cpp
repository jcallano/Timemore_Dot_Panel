#include "panel_wifi_ota.h"

#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include "esp_heap_caps.h"
#include "panel_console.h"

namespace {

constexpr const char *NVS_NS     = "pnet";
constexpr const char *HOSTNAME   = "dotpanel";
constexpr uint16_t OTA_PORT      = 3232;
constexpr const char *OTA_PASS_DEFAULT = "dotpanel";
constexpr uint32_t CONNECT_MS    = 30000;    // sin red en este tiempo: vuelve al modo normal
constexpr uint32_t IDLE_MS       = 300000;   // 5 min sin subida: vuelve al modo normal

volatile bool g_busy = false;   // subiendo
WotaStatusFn g_status = nullptr;

void show(const char *txt, int pct) {
  if (g_status) g_status(txt, pct);
}

void back_to_normal(const char *why) {
  Con.printf("[WOTA] %s: reinicio en modo normal\n", why);
  delay(300);
  ESP.restart();
}

}  // namespace

void wota_set_creds(const String &arg) {
  String a = arg;
  a.trim();
  Preferences p;
  p.begin(NVS_NS, false);
  if (a.length() == 0) {
    p.remove("ssid");
    p.remove("pass");
    Con.println("[WOTA] WiFi del panel borrada");
  } else {
    const int bar = a.indexOf('|');
    const String ssid = bar < 0 ? a : a.substring(0, bar);
    const String pass = bar < 0 ? String() : a.substring(bar + 1);
    p.putString("ssid", ssid);
    p.putString("pass", pass);
    Con.printf("[WOTA] WiFi del panel guardada (\"%s\", clave de %u caracteres)\n", ssid.c_str(),
               (unsigned)pass.length());
  }
  p.end();
}

bool wota_has_creds() {
  Preferences p;
  p.begin(NVS_NS, true);
  const bool r = p.getString("ssid", "").length() > 0;
  p.end();
  return r;
}

void wota_print() {
  Preferences p;
  p.begin(NVS_NS, true);
  const String ssid = p.getString("ssid", "");
  p.end();
  if (ssid.length()) Con.printf("[WOTA] WiFi del panel: \"%s\". 'U' entra en el modo actualizacion por WiFi\n", ssid.c_str());
  else Con.println("[WOTA] sin WiFi en el panel: 'N<red>|<clave>'");
}

void wota_run(WotaStatusFn status, volatile bool *cancel) {
  g_status = status;
  Preferences p;
  p.begin(NVS_NS, true);
  const String ssid = p.getString("ssid", "");
  const String pass = p.getString("pass", "");
  const String otaPass = p.getString("ota_pass", OTA_PASS_DEFAULT);
  p.end();
  if (!ssid.length()) {
    show("#FF1744 SIN WIFI CONFIGURADA#", -1);
    delay(3000);
    back_to_normal("sin WiFi configurada");
  }

  char b[96];
  snprintf(b, sizeof(b), "CONECTANDO A \"%s\"...", ssid.c_str());
  show(b, -1);
  Con.printf("[WOTA] conectando a \"%s\"\n", ssid.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);
  WiFi.begin(ssid.c_str(), pass.c_str());
  const uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (*cancel) back_to_normal("cancelado");
    if (millis() - t0 > CONNECT_MS) {
      show("#FF1744 NO CONECTA A LA WIFI#", -1);
      delay(3000);
      back_to_normal("la WiFi no conecta");
    }
    delay(100);
  }
  const String ip = WiFi.localIP().toString();
  if (MDNS.begin(HOSTNAME)) MDNS.addService("arduino", "tcp", OTA_PORT);

  ArduinoOTA.setHostname(HOSTNAME);
  ArduinoOTA.setPort(OTA_PORT);
  ArduinoOTA.setPassword(otaPass.c_str());
  ArduinoOTA.setMdnsEnabled(false);   // el mDNS ya está arriba
  ArduinoOTA.onStart([] {
    g_busy = true;
    Con.println("[WOTA] subida: empieza");
    show("#00E5FF RECIBIENDO 0 %#", 0);
  });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    static int shown = -1;
    const int pct = total ? (int)((uint64_t)done * 100 / total) : 0;
    if (pct == shown) return;
    shown = pct;
    char t[40];
    snprintf(t, sizeof(t), "#00E5FF RECIBIENDO %d %%#", pct);
    show(t, pct);
    if (pct % 20 == 0) Con.printf("[WOTA] subida %d %%\n", pct);
  });
  ArduinoOTA.onEnd([] {
    Con.println("[WOTA] subida completa: reiniciando");
    show("#00C853 LISTO: REINICIANDO#", 100);
  });
  ArduinoOTA.onError([](ota_error_t e) {
    g_busy = false;
    Con.printf("[WOTA] subida fallida (error %u)\n", (unsigned)e);
    show("#FF1744 ERROR: SIGUE EL FIRMWARE ANTERIOR#", -1);
  });
  ArduinoOTA.begin();

  snprintf(b, sizeof(b), "ESPERANDO EL FIRMWARE: %s.local (%s)", HOSTNAME, ip.c_str());
  show(b, -1);
  Con.printf("[WOTA] listo en %s.local (%s), puerto %u; heap interno libre %u KB\n", HOSTNAME, ip.c_str(),
             OTA_PORT, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

  const uint32_t t1 = millis();
  for (;;) {
    ArduinoOTA.handle();   // al acabar bien, reinicia él mismo
    if (*cancel && !g_busy) back_to_normal("cancelado");
    if (!g_busy && millis() - t1 > IDLE_MS) back_to_normal("5 minutos sin subida");
    delay(5);
  }
}
