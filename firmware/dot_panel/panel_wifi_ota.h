// Actualización del panel por WiFi (modo dedicado, sin BLE).
//
// El panel no puede llevar WiFi y BLE a la vez (no hay RAM interna). Para actualizarlo sin cable, la orden
// 'U' de su consola (también por WiFi, a través del coprocesador) lo reinicia en un modo que no arranca el BLE:
// enciende la WiFi y espera el firmware con ArduinoOTA (puerto 3232, nombre dotpanel.local), como el
// coprocesador. Desde el PC: tools/subir_panel.ps1. Al terminar se reinicia normal; si la subida se corta, el
// firmware anterior sigue en su ranura. Sin subida en 5 minutos (o con CANCELAR), vuelve al modo normal.
//
// La red y las claves viven en la NVS del panel (nunca en el repo): orden 'N<red>|<clave>' por su consola.
#pragma once

#include <Arduino.h>

void wota_set_creds(const String &arg);   // "red|clave" (vacío: borra)
bool wota_has_creds();
void wota_print();

// Estado para la pantalla: texto (con colores #RRGGBB ...# de LVGL) y % (-1 si no hay barra)
typedef void (*WotaStatusFn)(const char *txt, int pct);
// Bucle del modo: no vuelve (reinicia al acabar, al cancelar o a los 5 minutos sin subida)
void wota_run(WotaStatusFn status, volatile bool *cancel);
