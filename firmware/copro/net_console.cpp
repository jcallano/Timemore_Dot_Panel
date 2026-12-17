#include "net_console.h"

#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>

Console Con;

namespace {

constexpr const char *HOSTNAME   = "dotcopro";
constexpr uint16_t CONSOLE_PORT  = 23;
constexpr uint16_t OTA_PORT      = 3232;
constexpr const char *OTA_PASS_DEFAULT = "dotpanel";   // cámbiala con 'O<clave>' (se guarda en la NVS)

SemaphoreHandle_t g_lock = nullptr;   // la consola se escribe desde varias tareas (bucle, I2C, OTA)
WiFiServer g_server(CONSOLE_PORT);
WiFiClient g_client;
bool g_haveCreds = false, g_connected = false, g_mdns = false, g_otaReady = false;
volatile bool g_otaActive = false;
String g_ssid;
String g_otaPass;

void lock()   { if (g_lock) xSemaphoreTakeRecursive(g_lock, portMAX_DELAY); }
void unlock() { if (g_lock) xSemaphoreGiveRecursive(g_lock); }

void ota_setup() {
  ArduinoOTA.setHostname(HOSTNAME);
  ArduinoOTA.setPort(OTA_PORT);
  ArduinoOTA.setPassword(g_otaPass.c_str());
  ArduinoOTA.setMdnsEnabled(false);   // el mDNS lo lleva net_loop()
  ArduinoOTA.onStart([] {
    g_otaActive = true;
    i2c_release();   // antes de grabar la flash (ver copro.ino)
    Con.println("[NET] subida por WiFi: empieza");
  });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    static int shown = -1;
    const int pct = total ? (int)((uint64_t)done * 100 / total) : 0;
    if (pct / 20 != shown / 20) { shown = pct; Con.printf("[NET] subida %d %%\n", pct); }
  });
  ArduinoOTA.setRebootOnSuccess(false);   // reinicia safe_restart(), que antes suelta el I2C
  ArduinoOTA.onEnd([] { Con.println("[NET] subida completa: reiniciando"); safe_restart(); });
  ArduinoOTA.onError([](ota_error_t e) {
    g_otaActive = false;
    Con.printf("[NET] subida fallida (error %u)\n", (unsigned)e);
  });
  ArduinoOTA.begin();
  g_otaReady = true;
}

}  // namespace

// ---------------------------------------------------------------- consola
void Console::begin() {
  if (!g_lock) g_lock = xSemaphoreCreateRecursiveMutex();
}

size_t Console::write(uint8_t c) { return write(&c, 1); }

size_t Console::write(const uint8_t *buf, size_t n) {
  lock();
  Serial.write(buf, n);
  if (g_client && g_client.connected()) {
    // Un cliente que no lee no debe parar el coprocesador: si no acepta los datos, se le desconecta
    if (g_client.write(buf, n) != n) g_client.stop();
  }
  unlock();
  return n;
}

int Console::available() {
  int n = Serial.available();
  lock();
  if (g_client && g_client.connected()) n += g_client.available();
  unlock();
  return n;
}

int Console::read() {
  if (Serial.available()) return Serial.read();
  lock();
  int c = (g_client && g_client.connected() && g_client.available()) ? g_client.read() : -1;
  unlock();
  return c;
}

int Console::peek() {
  if (Serial.available()) return Serial.peek();
  lock();
  int c = (g_client && g_client.connected() && g_client.available()) ? g_client.peek() : -1;
  unlock();
  return c;
}

void Console::flush() { Serial.flush(); }

// ---------------------------------------------------------------- red
void net_begin(Preferences &prefs) {
  Con.begin();
  g_ssid = prefs.getString("wifi_ssid", "");
  const String pass = prefs.getString("wifi_pass", "");
  g_otaPass = prefs.getString("ota_pass", OTA_PASS_DEFAULT);
  g_haveCreds = g_ssid.length() > 0;
  if (!g_haveCreds) {
    Con.println("[NET] sin WiFi configurada: 'W<red>|<clave>' por el USB");
    return;
  }
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(true);   // modem-sleep: menos consumo; la consola y la subida van igual
  WiFi.begin(g_ssid.c_str(), pass.c_str());
  Con.printf("[NET] conectando a \"%s\"...\n", g_ssid.c_str());
}

void net_loop() {
  if (!g_haveCreds) return;
  const bool up = WiFi.status() == WL_CONNECTED;
  if (up != g_connected) {
    g_connected = up;
    if (up) {
      Con.printf("[NET] WiFi: %s  (%s.local)  RSSI %d dBm  consola: puerto %u  subida: puerto %u\n",
                 WiFi.localIP().toString().c_str(), HOSTNAME, WiFi.RSSI(), CONSOLE_PORT, OTA_PORT);
      if (!g_mdns) {
        g_mdns = MDNS.begin(HOSTNAME);
        if (g_mdns) {
          MDNS.addService("arduino", "tcp", OTA_PORT);
          MDNS.addService("telnet", "tcp", CONSOLE_PORT);
        }
      }
      if (!g_otaReady) ota_setup();
      g_server.begin();
      g_server.setNoDelay(true);
    } else {
      Con.println("[NET] WiFi perdida: reconectando");
    }
  }
  if (!up) return;
  ArduinoOTA.handle();

  // Un solo cliente de consola: el nuevo sustituye al anterior
  WiFiClient nc = g_server.accept();
  if (nc) {
    lock();
    if (g_client) g_client.stop();
    g_client = nc;
    g_client.setNoDelay(true);
    unlock();
    Con.printf("[NET] consola conectada desde %s\n", g_client.remoteIP().toString().c_str());
  }
}

bool net_connected() { return g_connected; }
bool net_ota_active() { return g_otaActive; }

void net_print_status() {
  if (!g_haveCreds) { Con.println("[NET] sin WiFi configurada ('W<red>|<clave>')"); return; }
  if (!g_connected) { Con.printf("[NET] conectando a \"%s\" (estado %d)\n", g_ssid.c_str(), (int)WiFi.status()); return; }
  Con.printf("[NET] \"%s\" %s (%s.local) RSSI %d dBm, consola %s\n", g_ssid.c_str(),
             WiFi.localIP().toString().c_str(), HOSTNAME, WiFi.RSSI(),
             (g_client && g_client.connected()) ? "conectada" : "libre");
}

void net_set_wifi(Preferences &prefs, const String &arg) {
  String a = arg;
  a.trim();
  if (a.length() == 0) {
    prefs.remove("wifi_ssid");
    prefs.remove("wifi_pass");
    Con.println("[NET] WiFi borrada: reiniciando");
  } else {
    const int bar = a.indexOf('|');
    const String ssid = bar < 0 ? a : a.substring(0, bar);
    const String pass = bar < 0 ? String() : a.substring(bar + 1);
    prefs.putString("wifi_ssid", ssid);
    prefs.putString("wifi_pass", pass);
    Con.printf("[NET] WiFi guardada (\"%s\", clave de %u caracteres): reiniciando\n", ssid.c_str(),
               (unsigned)pass.length());
  }
  delay(50);
  safe_restart();
}

void net_set_ota_pass(Preferences &prefs, const String &pass) {
  String p = pass;
  p.trim();
  if (p.length() < 4) { Con.println("[NET] clave de subida demasiado corta (minimo 4)"); return; }
  prefs.putString("ota_pass", p);
  Con.println("[NET] clave de subida guardada: reiniciando");
  delay(50);
  safe_restart();
}
