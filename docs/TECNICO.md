# Documentación técnica

Para quien quiera montar el panel, compilarlo o cambiarlo. El uso está en el [manual](../MANUAL.md). El diseño completo, las fases y las decisiones están en [`SPEC.md`](../SPEC.md).

El panel tiene **dos placas**:
- La **Waveshare ESP32-S3-Touch-LCD-7B** lleva la pantalla, el táctil y el BLE con la Dot, y hace de puente con la Wendougee.
- Una **ESP32-S3-DevKitC-1** hace de **coprocesador** por I2C: encoders, zumbador y sonda PT100. Más adelante llevará también el WiFi con Home Assistant y el historial.

La pantalla RGB de la 7B ocupa casi todos sus GPIO y su ancho de banda de PSRAM. Por eso todo lo demás va en la otra placa.

---

## 1. Hardware

### 1.1 Piezas

| Pieza | Para qué |
| :--- | :--- |
| Waveshare **ESP32-S3-Touch-LCD-7B** con táctil (N16R8, 1024×600, GT911) | Interfaz y BLE |
| **ESP32-S3-DevKitC-1 N8R8** v1.1 | Coprocesador |
| 2 × **encoder EC11 / KY-040** con pulsador | «Ajustes» (izquierdo) y «Acción» (derecho) |
| **Módulo zumbador** pasivo | Pitidos |
| **MAX31865** (Rref 430 Ω), puesto a 3 hilos | Lee la sonda |
| **Sonda PT100 de 3 hilos** (vaina de 2 × 100 mm) con un **GX16 de 3 pines** | Temperatura del líquido |
| **Módulo UPS JL-1P** con una 18650, interruptor y USB-C de carga | Alimentación |

La lista completa, con precios y alternativas, está en [`SPEC.md`](../SPEC.md#22-lista-de-materiales). La caja impresa está en [`hardware/caja`](../hardware/caja/README.md).

### 1.2 Conexiones

**Placa de 7".** Los conectores del borde son de 2,0 mm con lengüeta (tipo HY2.0, no PH2.0), y la placa trae sus cables con dupont macho.

| Conector de la 7B | Uso |
| :--- | :--- |
| **I2C** (SDA 8, SCL 9) | Enlace con el coprocesador (esclavo en `0x42`). Comparte bus con el táctil (`0x5D`) y el expansor de E/S (`0x24`). **Su 3V3 no se conecta**: cada placa usa su regulador |
| **POWER** (5V, GND) | Entrada de 5 V del UPS |
| USB-C UART (CH343) | Programación y consola. Interruptor UART1/UART2 en **UART1** |

**Coprocesador.** Pines comprobados en la DevKitC v1.1. Faltan pines de 3V3 y GND en la placa, así que algunos GPIO hacen de alimentación (salidas fijas, con la fuerza al máximo):

| Módulo | Señal | GPIO de la DevKitC |
| :--- | :--- | :--- |
| Encoder «Ajustes» | CLK / DT / SW / + | **4 / 5 / 6 / 17** (el 17, alto, alimenta sus pull-ups) |
| Encoder «Acción» | CLK / DT / SW / + | **15 / 16 / 7 / 18** |
| MAX31865 (SPI) | SCK / SDI / SDO / CS | **12 / 11 / 13 / 10** |
| | VIN / GND | **14** (alto) / **1** (bajo) |
| Zumbador | S / + / − | **2** / 3V3 / GND |
| I2C al panel | SDA / SCL / GND | **41 / 40 / 42** (el 42, bajo, hace de GND del cable) |
| Alimentación | 5V / GND | Salida del interruptor del UPS |
| LED RGB de la placa | — | 38 (diagnóstico, apagable) |

- El `+` de los encoders va a su GPIO, **nunca a 5 V**: los pull-ups del módulo pondrían 5 V en las entradas.
- Sin alimentar el `+`, sus resistencias unen CLK, DT y SW, y el pulsador salta al girar.
- La medida del MAX31865 es **raciométrica** (la PT100 y la Rref llevan la misma corriente). Por eso, una caída de unas décimas de voltio en el GPIO que lo alimenta no cambia la temperatura.
- La PT100 entra por el GX16 a los bornes del MAX31865, con los puentes de soldadura de 3 hilos hechos.

### 1.3 Alimentación

El **UPS JL-1P** lleva la 18650 y da 5 V. El cableado es: salida del UPS → **interruptor** de la trasera → **POWER de la 7B** y **5V de la DevKitC**.
- Con el interruptor apagado, el UPS sigue cargando por su USB-C, que está soldado a un USB-C de panel de 2 hilos en la trasera.
- **Para programar por USB, apaga el interruptor.** Así el 5 V del PC no se encuentra con el del UPS.
- El panel aún no muestra la batería ni tiene ahorro de energía: ver [`SPEC.md`](../SPEC.md#46-energía).

---

## 2. Compilación

### 2.1 Versiones usadas

| Componente | Versión |
| :--- | :--- |
| Arduino IDE / `arduino-cli` con el core **esp32** de Espressif | **3.3.12** |
| **LVGL** | **8.4.0** (no la 9) |
| **NimBLE-Arduino** | 2.5.2 |
| **ESP32Encoder** (coprocesador) | 5.0.0 |
| **Adafruit MAX31865** (coprocesador) | 1.6.2, con Adafruit BusIO 1.17.4 |

No hace falta el paquete «esp32-XIP» de la wiki de Waveshare. Los drivers de la pantalla, el táctil y el expansor van dentro del sketch.

### 2.2 `lv_conf.h`

LVGL busca su configuración **junto a la carpeta de la biblioteca**. Copia [`firmware/lv_conf.h`](../firmware/lv_conf.h) en la carpeta `libraries` de Arduino, al lado de `lvgl` (por ejemplo, `Documentos/Arduino/libraries/lv_conf.h`).

Es el de los ejemplos de Waveshare con dos cambios:
- **`LV_MEM_SIZE` de 128 KB**;
- **el pool en PSRAM** (`LV_MEM_POOL_ALLOC` con `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`). Con el pool en la RAM interna, NimBLE no arranca por falta de memoria.

### 2.3 Placa de 7"

```text
esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB,CDCOnBoot=default,UploadSpeed=230400
```

```bash
arduino-cli compile --fqbn <FQBN> firmware/dot_panel
arduino-cli upload  --fqbn <FQBN> -p COM16 firmware/dot_panel
```

- **Sube a 230400 baudios:** a 921600 falla.
- Si no entra sola en modo de descarga: mantén **BOOT**, pulsa **RESET** y suelta BOOT.
- La consola del firmware va a **921600 baudios**.

### 2.4 Coprocesador

```text
esp32:esp32:esp32s3:USBMode=hwcdc,CDCOnBoot=cdc,FlashSize=8M,PSRAM=opi,PartitionScheme=default_8MB
```

Se programa por su USB-C nativo. La consola va a 115200 baudios.

### 2.5 Núcleo común y código compartido

- Las guías, los protocolos BLE, el caudal, la temperatura y el protocolo I2C están en **[Timemore_Dot_Core](https://github.com/jcallano/Timemore_Dot_Core)**, el núcleo que comparte con el OLED.
- Cada sketch lleva una copia en `src/core`, con la versión anotada en `src/core/CORE_VERSION`. **No se edita ahí:** los cambios se hacen en el núcleo y se traen con:

  ```powershell
  powershell -ExecutionPolicy Bypass -File tools\sync_core.ps1          # copia el núcleo y anota su versión
  powershell -ExecutionPolicy Bypass -File tools\sync_core.ps1 -Check   # solo dice qué cambiaría
  ```

- El mismo script copia `firmware/shared` (el servidor de actualización por BLE) en `src/shared` de los dos sketches.
- El autotest del núcleo se lanza con la orden `T` en las dos consolas.

### 2.6 Binario para la actualización por Bluetooth

Para la [actualización por BLE](BLE_OTA.md) se usa el `.bin` de la aplicación (`dot_panel.ino.bin` o `copro.ino.bin`), **no el `merged`**. Se saca con `arduino-cli compile --output-dir <carpeta>` o, en el IDE, con *Programa → Exportar binario compilado*.

Cada firmware lleva una marca (`@@DOTFW=PANEL@@`, `@@DOTFW=COPRO@@`) y solo acepta imágenes con la suya.

---

## 3. Arquitectura

### 3.1 Archivos de la placa de 7"

| Archivo | Contenido |
| :--- | :--- |
| `dot_panel.ino` | Interfaz (LVGL), modos, guías, recetas, ajustes, actualización por BLE y consola |
| `ble_bridge.cpp/.h` | Conexión con la Dot y puente BooKoo para la Wendougee. Viene del [puente original](https://github.com/jcallano/BLE-_Scale_Translator_Bridge__Wendougee_E-Bar); los cambios están marcados con `PANEL:` |
| `copro_link.cpp/.h` | Maestro I2C: lee el bloque de estado del coprocesador cada 20 ms y le manda órdenes |
| `ui_types.h` | Tipos de la interfaz (el IDE genera los prototipos antes que los `struct` del `.ino`) |
| `rgb_lcd_port`, `lvgl_port`, `gt911`, `touch`, `io_extension`, `i2c` | Drivers de Waveshare, con los cambios de rendimiento de 3.3 |
| `font_bebas_*.c` | Bebas Neue a 56, 96, 200 y 320 px, de 0x20 a 0xFF (con tildes, `º` y `·`) |
| `src/core`, `src/shared` | Copias del núcleo y del código compartido (2.5) |

**Tareas:**
- `bridge_tx` en el núcleo 0 y `scale_link` en el 1: las tareas del puente, sin cambios.
- La tarea de **LVGL** en el núcleo 1:
  - cada muestra de la Dot la despierta al momento (`bridge_set_sample_hook`);
  - un temporizador de 10 ms (`data_cb`) lee el coprocesador, atiende las guías y escribe los textos lentos (cada 250 ms).

### 3.2 Coprocesador

| Tarea | Qué hace |
| :--- | :--- |
| Encoders | El **PCNT** cuenta los pasos (ESP32Encoder). Los pulsadores van por interrupción a una tarea que distingue pulsación, clic, doble clic (ventana de 300 ms) y pulsación larga (600 ms) |
| Temperatura | `readRTD()` del MAX31865 en su propia tarea, ~10 lecturas por segundo. Aplica la calibración (3.5) |
| Zumbador | Patrones del núcleo (`copro::BEEP_*`) por el LEDC. El volumen es el ancho de pulso |
| Esclavo I2C | El bloque de estado está **siempre empaquetado** y la petición solo lo copia, así que el panel nunca espera |

**LED de la placa:**
- verde tenue: el panel lo está leyendo;
- ámbar: arrancado, pero nadie lo lee;
- rojo: fallo de la sonda;
- destello azul: un giro o un clic;
- magenta: modo actualización.

Montado en la caja no se ve: `l` en su consola lo apaga.

**El protocolo I2C** (bloque de 28 bytes con CRC, contadores que solo suben y órdenes) está en [`I2C_PROTOCOL.md`](I2C_PROTOCOL.md).

### 3.3 Rendimiento de la pantalla

**El límite del panel es el ancho de banda de la PSRAM.** La comparten el framebuffer y la lectura del bounce buffer que alimenta la pantalla RGB. Si se repinta de más, la imagen tiembla o salen rayas. Las reglas:

- **Dibujo:** LVGL dibuja en un buffer de 1024 × 30 px en SRAM interna y copia a **un solo framebuffer** en PSRAM. No se fuerza el refresco ni se copia desde otro núcleo.
- **Números grandes:** van por dígitos, y cada dígito es una imagen pre-renderizada al arrancar. Solo se copia la celda que cambia.
- **Gráfica:** es un `lv_canvas` de tamaño fijo que dibuja solo el segmento nuevo.
- **Avisos:** van en un **marco de 14 px**, no en el fondo entero.
- **Textos:** solo se escribe una etiqueta si su texto o su color cambian (`set_text` con caché). La lista de pasos de las guías usa **una etiqueta por línea**, para que un cambio de paso repinte solo las líneas que cambian.

**Medido con la Dot real:** 38 ms de mediana desde la trama BLE hasta los píxeles del número, y refrescos de 19–26 ms. El detalle está en [`SPEC.md`](../SPEC.md#35-estabilidad-y-rendimiento-de-la-pantalla-rgb) y la cola BLE de la Dot en [`DOT_COLA_BLE.md`](DOT_COLA_BLE.md).

**Comprobador de pantallas** (orden `C`): recorre todas las pantallas, en los dos diseños y en cada modo, con los textos del peor caso. Avisa de lo que se sale, no cabe en su etiqueta o botón, o se solapa con otra cosa. **Debe terminar en `fin: 0 problema(s)`** tras cualquier cambio de textos.

### 3.4 Qué se guarda

| Dónde | Clave | Qué |
| :--- | :--- | :--- |
| Panel, NVS `panel` | `cfg` | Ajustes y recetas en un `struct Cfg`. La **versión 3** añade la AeroPress; las versiones 1 y 2 (44 bytes) se migran solas. Se escribe solo al salir de una pantalla de ajustes, y solo si algo cambió |
| Panel, NVS `espg` | `v_dos`, `v_mol`, `v_taza`, `v_tazaA`, `e_ret`, `e_retn` | Vasos recordados (dosificador, vaso del molino y las tazas de espresso y AeroPress) y las 10 últimas retenciones del molino |
| Panel (puente) | — | La MAC de la Dot vinculada |
| Coprocesador, NVS `copro` | `vol`, `mute`, `bz_act`, `led`, `c0m` `c0r` `c1m` `c1r` | Volumen, silencio, tipo de zumbador, LED y la calibración de la sonda |

**Aún no hay historial:** los pour-overs, los shots y las AeroPress se numeran y se registran por la consola, pero solo en RAM. El historial irá al coprocesador, porque escribir en la flash de la 7B congela la PSRAM un instante y la imagen da un salto.

### 3.5 Calibración de la sonda

En la consola del coprocesador:
- **`C0`** con la sonda en agua con hielo;
- **`C<temp>`** con la sonda en agua hirviendo, poniendo la temperatura real de ebullición a tu altitud (por ejemplo, `C99.3`).

Cada punto promedia 3 s de lecturas y se rechaza si la lectura no está estable (más de 0,15 °C de variación).
- Con los dos puntos se corrigen la ganancia y el desfase; con uno, solo el desfase.
- Una corrección grande (ganancia fuera de 0,97–1,03 o desfase de más de 3 °C) se rechaza: casi siempre es una temperatura de referencia mal escrita.
- `Cs` muestra la calibración y `Cx` la borra.

---

## 4. Las guías por dentro

Las tres guías son las del núcleo, iguales que en el OLED:
- `core::PourGuide` para el pour-over;
- `core::EspGuide` para el espresso y la AeroPress.

Hacen los pasos, la tara en capas, los vasos recordados, la retención del molino y los puntos de no retorno. **No escriben textos**: dan el estado y códigos de aviso, y el panel los dibuja.

### 4.1 Los anfitriones

`PanelPourHost` y `PanelEspHost` dan a la guía lo que necesita:
- **Peso bruto y tara.** La tara de las guías es **del panel** (`g_tare`): la Dot nunca se tara. Una tara física de la Dot activa su bloqueo de cero y retrasa las lecturas.
- **Peso quieto:** cuánto lleva el bruto sin moverse más de 0,3 g. Al girar, la guía guarda el peso cuando lleva 0,7 s quieto.
- **Cronómetro y gráfica:** el temporizador del panel (`t_state`, `t_acc_ms`) y el canvas.
- **Avisos:** `flash()` suena dos pitidos (`BEEP_STEP`) por el coprocesador.
- **Guardado:** solo en RAM por ahora (3.4). `persist()` es falso con la báscula simulada, para que una prueba no cambie los vasos recordados.

**La pantalla de las guías:**
- Arriba, el paso (`3/8 VASO MOLINO`), el tiempo y el ratio.
- En la fila de abajo, lo que falta: `OBJ`, `FALTA`, la cuenta atrás de la infusión o un aviso corto en rojo.
- En los pasos de pesar (y en la receta, el puck y el resumen), una **lista** tapa la gráfica vacía: lo ya pesado en verde, el paso actual, y la pista o el aviso en rojo.
  - En el diseño A son 4 líneas.
  - En el diseño B son 2, algo más juntas para que las letras con cola no asomen bajo la lista.

### 4.2 El shot

El OLED tiene su motor del shot en `45_espresso.ino`. El panel lleva una versión reducida:

| Fase | Comportamiento |
| :--- | :--- |
| **Armado** | Lo arma la guía al guardar la taza (la tara pasa a ser la taza). Un peso de **4 g o más**, quieto 0,7 s, no es café: se tara y sigue armado |
| **Arranque** | Con **INICIO** o el clic del encoder (si hay más de 3 g quietos, antes tara). O solo, con la **primera gota sostenida**: más de 0,3 g y 0,2 g/s durante 1 s, con al menos 0,8 g. El inicio cuenta desde que empezó a caer |
| **En marcha** | Marco ámbar a 4 g del objetivo y verde cuando el peso más 0,5 s de caudal lo alcanza; rojo si se pasa en 0,5 g |
| **Fin** | Con **PARAR** o el clic. O solo: 4 s sin que el peso suba, tras la primera gota y con 3 g o más. Como máximo, 120 s |
| **Goteo** | 3 s midiendo lo que sigue cayendo (0,3 s si terminó solo). Después se guarda. **Menos de 3 s de shot se descarta** y se vuelve a armar |

El objetivo es la **dosis pesada** (el café molido o, si no, los granos) por el ratio de la receta.

**Diferencias con el OLED:**
- aún no detecta la taza fuera durante el shot;
- no aprende el punto de corte;
- no guarda el historial;
- no mide la preinfusión.

### 4.3 Controles por modo

| Control | Pour-over | Espresso y AeroPress | Wendougee |
| :--- | :--- | :--- | :--- |
| **TARA** (táctil) | Tara del paso. Durante el bloom, los vertidos y el drawdown pide confirmación (`TARA?`): un segundo toque en 3 s reinicia los vertidos | Tara del paso. En la receta, tara. En el shot parado, tara con la taza y vuelve a armar | Tara por software del puente: la cafetera ve 0,0 g al momento (la Dot tampoco se tara) |
| **SIGUE >** (táctil) | Guarda y avanza | Guarda y avanza. En el shot, **INICIO / PARAR** | INICIO / PARAR / CERO |
| **< ATRÁS / RECETA** (táctil) | Vuelve (en la receta, abre RECETA) | Igual | RECETA |
| Encoder «Acción»: girar | SIGUE / ATRÁS | Avanza / vuelve (en el shot, nada) | — |
| Encoder «Acción»: clic | TARA | Tara del paso; en el shot, arranca / corta | TARA |
| Encoder «Acción»: 2 clics | — | Tara del paso; en el resumen, vuelve a la receta | INICIO / PARAR |
| Encoder «Acción»: mantener | — | — | CERO |
| Encoder «Ajustes»: mantener | Abre el menú; en otra pantalla, vuelve a la principal | Igual | Igual |

Los clics del encoder suenan (`BEEP_CLICK`).

**El encoder aún no maneja los menús ni las recetas** (se hacen con el táctil). Su comportamiento está marcado como provisional en `SPEC.md` 4.3 hasta probarlo en la mano.

### 4.4 Wendougee

El modo WENDOUGEE activa el puente: el panel se anuncia como **`BOOKOO_SC_U XXXXXX`** y reenvía el peso de la Dot a la cafetera. Si la cafetera maneja el cronómetro, el panel lo sigue.

- La receta de este modo (dosis y ratio) solo sirve para el objetivo y el ratio de la pantalla.
- *Ajustes → Timer* (inicio y parada automáticos) solo afecta a este modo: las guías llevan su propio cronómetro. Además, **la parada automática no actúa en WENDOUGEE**, porque manda la cafetera. Ese ajuste está pendiente de revisar.

---

## 5. Consolas serie

### 5.1 Placa de 7" (921600 baudios)

Cada orden es un carácter. Las de la báscula simulada llevan un número detrás (`=250`, `+36`, `*2`).

| Orden | Qué hace |
| :--- | :--- |
| `=<g>` | **Báscula simulada:** pone el peso (`=-1` la apaga) |
| `+<g>` | Vierte esos gramos al caudal fijado |
| `*<g/s>` | Caudal de los vertidos (4 g/s por defecto) |
| `>` `<` `.` | Botones de la guía: **SIGUE**, **ATRÁS** y **TARA** |
| `:` `;` | Encoder en espresso y AeroPress: **clic** y **2 clics** |
| `v` | Vasos recordados y retención media del molino |
| `M` | Modo siguiente |
| `L` | Diseño A / B |
| `n` | Pantalla siguiente |
| `S` | Datos simulados automáticos (sin Dot), según el modo |
| `C` | **Comprobador de pantallas** (3.3) |
| `D` / `d` | Captura del framebuffer (entero o la franja de abajo), que recibe [`tools/fbdump.ps1`](../tools/fbdump.ps1) |
| `T` | Autotest del núcleo |
| `k` / `K` | Estado del enlace con el coprocesador / traza de los encoders |
| `b` | Prueba del zumbador |
| `x` | Liberar o reconectar la Dot |
| `w` / `q` | Volcado de muestras, toques y píxeles / sonda de la cola de la Dot ([`DOT_COLA_BLE.md`](DOT_COLA_BLE.md)) |
| `W` / `I` | Diagnóstico de rayas: volcar la caché del framebuffer / repintar toda la pantalla |
| `R` | Reinicio |
| `?` `l` `t` `r` `s` `p` | Del puente: estado, enlaces y latencia, tara (por software), olvidar la báscula, escanear y pausar |

**Probar una guía sin la Dot.** Con la báscula simulada y los botones por la consola se recorre cualquier guía, también con errores a propósito. Este ejemplo, en el modo ESPRESSO, hace un espresso con la taza de 250 g y el shot automático (si avisa de otro vaso, otro `>` lo confirma):

```text
=0  >  =30 >  =48.4 >  =0 =80 >  =98 >  >  =0 =250 >  *2 +36
```

Cada 5 s, la consola imprime `[PANEL]` con el tiempo de refresco, la latencia muestra → pantalla, la RAM libre y el modo.

**Capturas de pantalla:**

```powershell
powershell -File tools\fbdump.ps1 -Port COM16 -Cmd D -OutDir capturas
```

**Probar el modo WENDOUGEE sin la cafetera:** carga [`tools/fake_wendougee`](../tools/fake_wendougee/fake_wendougee.ino) en otra ESP32-S3. Busca `BOOKOO_SC_U`, se conecta e imprime las tramas.

### 5.2 Coprocesador (115200 baudios)

| Orden | Qué hace |
| :--- | :--- |
| `s` | Estado: encoders, sonda, enlace I2C |
| `b` | Prueba del zumbador |
| `p` | Zumbador pasivo / activo |
| `m` | Silencio |
| `V<n>` | Volumen, de 0 a 100 |
| `l` | LED de la placa |
| `C0`, `C<temp>`, `Cs`, `Cx` | Calibración de la sonda (3.5) |
| `U` | Modo actualización por BLE sin el panel (PIN aleatorio en la consola) |
| `T` | Autotest del núcleo |
| `v` | Traza de lo que pasa por el I2C |

---

## 6. Otros documentos

| Documento | Qué cuenta |
| :--- | :--- |
| [`SPEC.md`](../SPEC.md) | Especificación: objetivos, hardware, decisiones, fases y riesgos |
| [`I2C_PROTOCOL.md`](I2C_PROTOCOL.md) | Protocolo entre el panel y el coprocesador |
| [`BLE_OTA.md`](BLE_OTA.md) | Actualización por Bluetooth y su protocolo |
| [`DOT_COLA_BLE.md`](DOT_COLA_BLE.md) | Cómo se evita el retraso creciente de la Dot (cola BLE, MTU) |
| [`hardware/caja`](../hardware/caja/README.md) | Caja impresa en 3D |
