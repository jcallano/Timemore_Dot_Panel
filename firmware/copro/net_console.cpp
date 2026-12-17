#include "net_console.h"

#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <freertos/stream_buffer.h>

Console Con;

namespace {

constexpr const char *HOSTNAME   = "dotcopro";
constexpr uint16_t CONSOLE_PORT  = 23;
constexpr uint16_t PANEL_PORT    = 2323;   // consola del panel, que llega por I2C (CMD_CON)
constexpr uint16_t OTA_PORT      = 3232;
constexpr const char *OTA_PASS_DEFAULT = "dotpanel";   // cámbiala con 'O<clave>' (se guarda en la NVS)

SemaphoreHandle_t g_lock = nullptr;   // la consola se escribe desde varias tareas (bucle, I2C, OTA)
WiFiServer g_server(CONSOLE_PORT);
WiFiClient g_client;
bool g_haveCreds = false, g_connected = false, g_mdns = false, g_otaReady = false;
volatile bool g_otaActive = false;
String g_ssid;
String g_otaPass;

// Consola del panel: el PC (puerto 2323) <-> esta placa <-> el panel por I2C. Cada buffer tiene un solo
// escritor y un solo lector (la tarea del esclavo I2C y loop()), como piden los stream buffers de FreeRTOS.
WiFiServer g_pserver(PANEL_PORT);
WiFiClient g_pclient;
StreamBufferHandle_t g_pOut = nullptr;   // panel -> PC (lo llena el I2C, lo vacÃ­a net_loop)
StreamBufferHandle_t g_pIn  = nullptr;   // PC -> panel (lo llena net_loop, lo vacÃ­a el I2C)
volatile bool g_pOn = false;             // hay un PC conectado a la consola del panel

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
  if (!g_pOut) g_pOut = xStreamBufferCreate(16384, 1);   // la captura de pantalla llega a ~23 KB/s
  if (!g_pIn)  g_pIn  = xStreamBufferCreate(512, 1);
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

// ---------------------------------------------------------------- consola del panel (puerto 2323)
static void panel_console_loop() {
  WiFiClient nc = g_pserver.accept();
  if (nc) {
    if (g_pclient) g_pclient.stop();
    g_pclient = nc;
    g_pclient.setNoDelay(true);
    xStreamBufferReset(g_pOut);
    xStreamBufferReset(g_pIn);
    Con.printf("[NET] consola del panel conectada desde %s\n", g_pclient.remoteIP().toString().c_str());
    g_pclient.print("[NET] consola del panel (via coprocesador). Las ordenes van al panel: 'k', 'T', 'C'...\n");
  }
  const bool on = g_pclient && g_pclient.connected();
  if (on != g_pOn) {
    g_pOn = on;
    // Sin modem-sleep mientras hay PC: con él, el envío por TCP va a saltos y la captura de pantalla
    // (orden P del panel) desborda el buffer.
    WiFi.setSleep(!on);
    if (!on) Con.println("[NET] consola del panel desconectada");
  }
  if (!on) return;
  uint8_t b[1024];
  int n = g_pclient.available();
  if (n > 0) {
    const size_t room = xStreamBufferSpacesAvailable(g_pIn);
    n = g_pclient.read(b, min((size_t)n, min(room, sizeof(b))));
    if (n > 0) xStreamBufferSend(g_pIn, b, n, 0);
  }
  for (int i = 0; i < 16; i++) {   // hasta 16 KB por vuelta: vacía el buffer aunque loop() vaya lento
    const size_t out = xStreamBufferReceive(g_pOut, b, sizeof(b), 0);
    if (!out) break;
    if (g_pclient.write(b, out) != out) { g_pclient.stop(); break; }   // un PC que no lee no frena nada
  }
}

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
      Con.printf("[NET] WiFi: %s  (%s.local)  RSSI %d dBm  consola: puerto %u (panel: %u)  subida: puerto %u\n",
                 WiFi.localIP().toString().c_str(), HOSTNAME, WiFi.RSSI(), CONSOLE_PORT, PANEL_PORT, OTA_PORT);
      if (!g_mdns) {
        g_mdns = MDNS.begin(HOSTNAME);
        if (g_mdns) {
          MDNS.addService("arduino", "tcp", OTA_PORT);
          MDNS.addService("telnet", "tcp", CONSOLE_PORT);
        }
      }
      if (!g_otaReady) ota_setup();
      g_server.begin();
      g_pserver.begin();
      g_pserver.setNoDelay(true);
      g_server.setNoDelay(true);
    } else {
      Con.println("[NET] WiFi perdida: reconectando");
    }
  }
  if (!up) { g_pOn = false; return; }
  ArduinoOTA.handle();

  panel_console_loop();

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

// ---------------------------------------------------------------- consola del panel
void panelcon_from_panel(const uint8_t *d, size_t n) {
  if (g_pOn && g_pOut && n) xStreamBufferSend(g_pOut, d, n, 0);   // lleno: se pierde (no se espera)
}

size_t panelcon_to_panel(uint8_t *d, size_t max) {
  return (g_pOn && g_pIn) ? xStreamBufferReceive(g_pIn, d, max, 0) : 0;
}

bool panelcon_client() { return g_pOn; }

bool net_connected() { return g_connected; }
bool net_ota_active() { return g_otaActive; }

void net_print_status() {
  if (!g_haveCreds) { Con.println("[NET] sin WiFi configurada ('W<red>|<clave>')"); return; }
  if (!g_connected) { Con.printf("[NET] conectando a \"%s\" (estado %d)\n", g_ssid.c_str(), (int)WiFi.status()); return; }
  Con.printf("[NET] \"%s\" %s (%s.local) RSSI %d dBm, consola %s, consola del panel %s\n", g_ssid.c_str(),
             WiFi.localIP().toString().c_str(), HOSTNAME, WiFi.RSSI(),
             (g_client && g_client.connected()) ? "conectada" : "libre", g_pOn ? "conectada" : "libre");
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
