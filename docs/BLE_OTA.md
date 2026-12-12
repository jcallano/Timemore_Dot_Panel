# Actualización por Bluetooth (BLE OTA)

El panel de 7" y el coprocesador se actualizan sin cables desde Chrome o Edge (en un PC o en Android), con Web Bluetooth.

## Cómo se usa

1. En el panel: **AJUSTES → ACTUALIZAR**.
   - **PANEL:** el panel se reinicia en modo actualización. No conecta con la Dot ni con el coprocesador, y muestra un PIN, el estado y una barra de progreso. Para salir sin actualizar, pulsa **CANCELAR**. Si no pasa nada en 5 minutos, sale solo.
   - **COPROCESADOR:** el panel le manda un PIN por I2C. El coprocesador se anuncia con su propia radio (su LED se pone magenta). El panel muestra el PIN y el estado. **< VOLVER** saca al coprocesador del modo actualización.
2. Abre la página de actualización:
   - la de este repo, [`docs/ota/index.html`](ota/index.html);
   - o la del Timemore Dot OLED, que usa el mismo protocolo.

   Escribe el PIN, elige el `.bin` y pulsa **Actualizar**. En la lista de Chrome elige **DotPanel-OTA** o **DotCopro-OTA**.
3. Al terminar, el aparato comprueba la imagen, la marca como arranque y se reinicia.

El `.bin` es el de la aplicación, `dot_panel.ino.bin` o `copro.ino.bin`, no el `merged`. Para sacarlo: Arduino IDE → Programa → Exportar binario compilado, o `arduino-cli compile --output-dir`.

**Sin el panel:** la orden `U` por la consola del coprocesador (115200 baudios) lo pone en modo actualización con un PIN aleatorio, que se muestra en la consola.

## Seguridad y errores

- **PIN de 6 cifras, nuevo en cada sesión.** Con 5 PIN incorrectos el modo se cierra.
- **Cada firmware lleva una marca** (`@@DOTFW=PANEL@@`, `@@DOTFW=COPRO@@`) y solo acepta imágenes que la contengan. Así no se graba el firmware del coprocesador en el panel ni al revés, ni el del OLED en ninguno. Una imagen sin la marca se rechaza al terminar de recibirla, sin tocar el firmware que funciona.
- **El firmware nuevo va a la otra ranura de aplicación** (las dos placas tienen dos). Si la subida se corta, sigue arrancando el anterior.
- **Pantalla:** mientras se escribe la flash, la pantalla RGB del panel puede parpadear. Después se reinicia.

## Protocolo (versión 1, el del Timemore Dot OLED)

Servicio `c0de0001-7d2e-4b5a-9c1e-0a7e5d0f0a01`. Enteros en little-endian.

| Característica | Sentido | Contenido |
| :--- | :--- | :--- |
| Control `c0de0002-…` (write + notify) | → | `01` START `[tamaño u32][PIN 6 ASCII]` · `03` END · `04` ABORT |
| | ← | `81 [estado][mtu u16][versión]` · `82 [escritos u32]` (cada 4 KB) · `83 [estado]` · `84 00` · `EE [código][recibidos u32]` |
| Datos `c0de0003-…` (write sin respuesta) | → | `[offset u32][bytes]`, con 8 KB como máximo sin confirmar |

**Estados de START:**

| Código | Significado |
| :--- | :--- |
| 0 | Bien |
| 1 | PIN incorrecto |
| 2 | Tamaño no válido |
| 3 | No cabe |

**Errores `EE`:**

| Código | Significado |
| :--- | :--- |
| 1 | Desfase |
| 2 | Fallo de escritura |
| 3 | Búfer lleno |
| 4 | No es un firmware, o es de otro aparato |
| 5 | Tiempo agotado |
| 6 | Recibido de más |

Las órdenes `05` SET y `06` TIME del OLED (WiFi y hora) contestan con el estado 2 (no válido): aquí el WiFi y la hora irán por el coprocesador.

## Código

| Archivo | Qué hace |
| :--- | :--- |
| `firmware/shared/ble_ota.{h,cpp}` | Servidor NimBLE común. `tools/sync_core.ps1` lo copia en `src/shared` de cada sketch |
| Núcleo `ota_image` | Cabecera de aplicación ESP32 y búsqueda de la marca en el flujo (KMP), con su autotest |
| Núcleo `copro_protocol` | Orden `CMD_OTA` (`[PIN]` para entrar, sin datos para salir) y banderas `F_OTA` y `F_OTA_LINK` |
| `dot_panel.ino` | Pantalla ACTUALIZAR, reinicio en modo actualización (marca en RTC_NOINIT) y pantalla del coprocesador |
| `copro.ino` | `run_ota()`, la orden `CMD_OTA` y la consola `U` |
