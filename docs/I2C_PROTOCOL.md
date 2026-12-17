# Protocolo I2C entre el panel y el coprocesador (v1)

El panel de 7" es el **maestro** y el coprocesador (ESP32-S3-DevKitC-1) el **esclavo en `0x42`**, a 400 kHz. Comparten el bus del táctil (GT911 en `0x5D`) y del expansor de E/S (`0x24`). En el panel el bus va por sus GPIO 8 y 9 (conector I2C). En la DevKitC entra por los **GPIO 41 (SDA) y 40 (SCL)**, con el **42 como GND** del cable (salida a nivel bajo; por él solo vuelve la corriente de los pull-ups). El 3V3 del conector no se conecta.

El código es el mismo en las dos placas: `copro_protocol.h/.cpp` del núcleo común (Timemore_Dot_Core), copiado con `tools/sync_core.ps1` en `firmware/dot_panel/src/core` y `firmware/copro/src/core`. El autotest del núcleo (orden `T` en las dos placas) lo prueba.

## Lectura: el bloque de estado

El panel lee **28 bytes** cada 20 ms, sin escribir antes ningún registro. Los campos de 16 bits van en little-endian. El último byte es un **CRC-8** de los 27 anteriores (polinomio `0x31`, valor inicial `0xFF`; `"123456789"` da `0xF7`).

| Byte | Campo | Contenido |
| :---: | :--- | :--- |
| 0 | `version` | `1`. Si no coincide, el panel descarta la trama |
| 1 | `flags` | `0x01` el MAX31865 responde · `0x02` lectura válida · `0x04` WiFi · `0x08` MQTT · `0x10` almacenamiento · `0x20` zumbador silenciado |
| 2 | `session` | Número aleatorio de cada arranque del coprocesador (nunca 0) |
| 3 | `beat` | Sube con cada bloque nuevo |
| 4 | `probeFault` | Registro de fallos del MAX31865 (0 = bien) |
| 5 | `down` | Pulsadores apretados ahora: `0x01` Ajustes, `0x02` Acción |
| 6–11 | Encoder "Ajustes" | `pos` (int16), `press`, `click`, `dbl`, `hold` (uint8) |
| 12–17 | Encoder "Acción" | Igual |
| 18–19 | `tempCx100` | Temperatura de la PT100 × 100, sin filtrar (int16) |
| 20–21 | `tempSeq` | Número de lectura de temperatura |
| 22–23 | `settingsRev` | Cambia con ajustes nuevos (Home Assistant). Aún sin uso |
| 24–25 | `rtdRaw` | Código RTD de 15 bits del MAX31865 (diagnóstico) |
| 26 | `batt20mV` | Tensión de la 18650 en pasos de 20 mV (`205` = 4,10 V; 0 = sin lectura). Antes reservado: los coprocesadores viejos envían 0 |
| 27 | `crc` | CRC-8 |

**Los encoders van como contadores que solo suben**, no como sucesos que haya que confirmar:
- `pos` son los clics mecánicos acumulados (a la derecha suma);
- `press` cuenta las pulsaciones en cuanto se confirman, sin esperar a soltar;
- `click` cuenta los clics simples, que se dan por buenos tras la ventana del doble clic (300 ms);
- `dbl` cuenta los dobles clics;
- `hold` cuenta las pulsaciones largas (600 ms).

El panel resta la lectura anterior, contando con la vuelta de los contadores (`core: copro::InputTracker`). Así, una lectura perdida o repetida no pierde ni duplica nada. Cuando `session` cambia, el coprocesador ha reiniciado: el panel se resincroniza sin inventar giros ni clics.

**Temperatura:** el panel la filtra con `core::TempTracker`, igual que hará el OLED. Solo usa una lectura cuando `tempSeq` cambia y el bit `0x01` está puesto, y la da por válida con el bit `0x02`.

Un bus sin coprocesador devuelve NACK, o todo `0xFF` o `0x00`, y el CRC lo rechaza.

## Escritura: órdenes

Cada transacción de escritura es una orden: `[orden][longitud][datos...][CRC-8 de lo anterior]`, de 32 bytes como mucho.

| Orden | Datos | Qué hace |
| :--- | :--- | :--- |
| `0x01` PING | — | Nada (prueba) |
| `0x02` BEEP | patrón | Toca un patrón del núcleo (`copro::beepPattern`) |
| `0x03` TONE | Hz (uint16), ms (uint16) | Un tono suelto (2 s como mucho) |
| `0x04` SET | clave, valor | `1` silencio (0/1) · `2` zumbador activo (0 = pasivo, tono por PWM; 1 = activo, tono fijo) · `3` LED de diagnóstico (0/1) · `4` volumen (0-100 %) |
| `0x05` OTA | PIN (6 cifras ASCII) o nada | Entra en modo actualización por BLE con ese PIN; sin datos, sale (reinicia) |
| `0x06` CON | salida de la consola del panel (0–29 bytes) | La pasa al PC conectado al puerto 2323 del coprocesador. **La lectura siguiente devuelve un bloque de consola** en vez del de estado (ver abajo) |
| `0x10–0x1F` | | Reservado: almacenamiento (historial, ajustes, trazas) |
| `0x20–0x2F` | | Reservado: telemetría para Home Assistant |

**Patrones** (SPEC 4.5):

| Patrón | Uso | Sonido |
| :--- | :--- | :--- |
| 1 CLICK | Tara, confirmación | 2 kHz, 20 ms |
| 2 STEP | Aviso de la guía (fin del bloom, etapa) | 2 × 2,5 kHz, 80 ms |
| 3 GOAL | Objetivo de espresso o de leche | 3 kHz, 300 ms |
| 4 LOW | Batería baja | 3 × 800 Hz |
| 5 ERROR | No se puede | 2 × 600 Hz |
| 6 TEST | Prueba | 500, 1000, 2000 y 4000 Hz |

El silencio, el tipo de zumbador, el volumen y el LED se guardan en la NVS del coprocesador.

**Volumen:** el LEDC genera la onda del zumbador pasivo sin usar la CPU, y su ancho de pulso da el volumen: el 100 % es el 50 % de ciclo útil, y la curva es cuadrática porque el oído no es lineal. Lo manda el panel (AJUSTES → SONIDO, guardado en sus ajustes), que lo repite cada vez que el coprocesador se conecta o reinicia.

**LED RGB de la DevKitC** (GPIO 38), para la mesa de pruebas:

| Color | Significado |
| :--- | :--- |
| Verde tenue | El panel lo ha leído en el último medio segundo |
| Ámbar | Arrancado, pero el panel no lo lee (cable o panel apagado) |
| Rojo | El MAX31865 responde con un fallo de la sonda |
| Destello azul | Un giro o un clic de un encoder |

Ya montado detrás de la pantalla no se ve: se apaga con `l` en su consola o con la orden `SET 3 0`.

## Temporización

- **Coprocesador:**
  - responde a la lectura desde la función de petición del esclavo, mientras la S3 estira el reloj, copiando un bloque **ya empaquetado**: no calcula nada al contestar;
  - los encoders se cuentan por hardware (PCNT) y los pulsadores por interrupción;
  - la PT100 se lee en su propia tarea (~10 lecturas/s; cada conversión bloquea ~75 ms) y el zumbador se toca en otra.
- **Panel:**
  - una tarea en el núcleo 0 (el 1 es de LVGL) lee cada 20 ms y manda las órdenes pendientes, con un límite de 10 ms por transacción;
  - la interfaz recoge los sucesos y la temperatura en su temporizador de 10 ms y nunca espera al bus;
  - sin coprocesador, lo busca cada 2 s con un sondeo de dirección. Tras 5 lecturas fallidas seguidas lo da por perdido.

## Diagnóstico por la consola

| Placa | Orden | Qué hace |
| :--- | :--- | :--- |
| Panel | `k` | Estado del enlace: presente, lecturas, CRC mal, NACK, la lectura más lenta y la sonda |
| Panel | `K` | Traza de los encoders (una línea por suceso) |
| Panel | `b` | Prueba del zumbador |
| Coprocesador | `s` | Estado: contadores, sonda, zumbador y lecturas del I2C |
| Coprocesador | `v` | El estado cada segundo |
| Coprocesador | `b` | Prueba del zumbador |
| Coprocesador | `p` | Cambia entre zumbador pasivo y activo |
| Coprocesador | `m` | Silencio |
| Coprocesador | `V<n>` | Volumen de 0 a 100 (p. ej. `V40`) |
| Coprocesador | `l` | Enciende o apaga el LED de diagnóstico |
| Coprocesador | `C0` / `C<temp>` | Calibración de la sonda: punto de hielo / punto caliente a esa temperatura (p. ej. `C99.3`) |
| Coprocesador | `Cs` / `Cx` | Muestra / borra la calibración |
| Coprocesador | `T` | Autotest del núcleo |

## El coprocesador no puede grabar su flash con el esclavo activo

Mientras graba la flash (subida de firmware por WiFi o por BLE), el ESP32-S3 desactiva la caché y el esclavo no puede contestar. Si en ese momento el maestro está leyendo, el esclavo estira SCL y el maestro del panel (ESP-IDF `i2c_master`) se queda bloqueado. Con él se bloquean el táctil, que va por el mismo bus, y la pantalla, y solo se recupera reiniciando el panel.

Por eso, antes de grabar, el coprocesador **suelta el esclavo** (`i2c_release()` en `copro.ino`): espera a que empiece una lectura, deja que termine y llama a `Wire.end()` en el hueco hasta la siguiente. Ya no lo vuelve a activar hasta reiniciarse. El panel lo ve ausente durante la subida: tras 5 lecturas fallidas lo intenta solo cada 2 s y lo recupera cuando el coprocesador vuelve.

## Consola del panel por el coprocesador

Con la caja cerrada, la consola del panel llega al PC por WiFi a través del coprocesador, en el puerto TCP **2323** (`tools/consola.ps1 -Panel`). El panel manda su salida con la orden `0x06` CON y justo después lee un **bloque de consola** de 28 bytes:

| Byte | Contenido |
| :---: | :--- |
| 0 | `0xC1`: marca de bloque de consola (el de estado empieza por la versión, `1`) |
| 1 | Flags: `0x01` = hay un PC conectado |
| 2 | Longitud (0–24) |
| 3–26 | Lo tecleado en el PC para el panel, relleno con 0 |
| 27 | CRC-8 de los 27 bytes anteriores |

- Sin PC conectado, el panel pregunta solo cada 250 ms (una orden CON vacía y una lectura) y no guarda su salida.
- Con PC conectado, en cada ciclo de 20 ms manda hasta 4 trozos de 29 bytes (~5,8 KB/s). Si se llena su anillo de 16 KB en PSRAM, lo que no cabe se pierde.
- Un coprocesador con firmware antiguo no entiende la orden: el panel recibe el bloque de estado, no reconoce la marca y no hace nada.
- Código:
  - núcleo: `copro::packCon` y `copro::unpackCon`;
  - panel: `panel_console.*` y `console_exchange()` en `copro_link.cpp`;
  - coprocesador: las funciones `panelcon_*` de `net_console.cpp`.
