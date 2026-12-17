# Timemore Dot Panel — Especificación del proyecto

Panel de control físico, independiente y de código abierto para la báscula **Timemore Black Mirror Dot**, que no tiene pantalla. Muestra el **peso, el tiempo y el ratio en grande** (legibles sin gafas), junto con el caudal, la **temperatura del líquido** y la curva de extracción, en una pantalla táctil de 7". Se maneja con dos encoders giratorios y la pantalla táctil. Sirve para **espresso**, **filtrado (pour-over)** y **leche**, sin apps, registro ni login. Funciona con batería y se integra opcionalmente con **Home Assistant**.

| | |
| :--- | :--- |
| **Estado** | Especificación cerrada · **hardware pedido el 2026-11-08** (entrega prevista: 15–28 de noviembre) · fase 0 pendiente |
| **Fecha** | 2026-11-07 · **revisión mayor 2026-11-08**: pantalla de 7" (modelo **7B**) + coprocesador ESP32-S3-DevKitC-1 (ver "Decisiones tomadas") |
| **Proyecto relacionado** | [BLE Scale Translator Bridge](https://github.com/jcallano/BLE-_Scale_Translator_Bridge__Wendougee_E-Bar): de él se reutiliza el driver BLE de la Dot, ya validado en hardware |

---

## 1. Objetivos y alcance

**Objetivos**
1. Leer la Dot por BLE y mostrar el peso con la menor latencia posible.
2. **Legibilidad sin gafas** (requisito principal de la interfaz): el peso, el tiempo y el ratio tienen la misma importancia y se muestran en grande, legibles a 60–100 cm por una persona con presbicia (ver 4.1).
3. Guiar shots de espresso (dosis → ratio → objetivo), preparaciones de filtrado (bloom, etapas y ritmo de vertido) y el vaporizado de leche (temperatura objetivo).
4. Medir la **temperatura del líquido** con una sonda PT100 (sensor de platino) y unirla en una sola curva de peso, caudal y temperatura. Ningún proyecto abierto lo hace hoy (ver 4.7).
5. Funcionar con batería y cargarse por USB-C.
6. Integrarse opcionalmente con **Home Assistant** por WiFi (MQTT), sin afectar a la pantalla ni al BLE.
7. **Hardware sin PCB a medida:** solo módulos estándar conectados con cables y bibliotecas de código abierto.
8. **Devolver algo a la comunidad:** publicar la temperatura en formatos que Decaid y Beanconqueror ya entienden, documentar el perfil BLE y el protocolo, y publicar el hardware completo.

**Fuera de alcance (por ahora)**
- Funcionar **a la vez** que el puente o que Decaid sobre la misma Dot. La Dot acepta **una sola conexión BLE**. El panel tendrá una opción para **liberar la báscula**; la fase 8 lo resuelve integrando el puente en el propio panel.
- Controlar la máquina de espresso. El panel avisa, pero no corta la extracción.
- Historial en la nube o cuentas de usuario (el historial va a Home Assistant, en la red local).

---

## 2. Hardware

### 2.1. Arquitectura de hardware

```
 Timemore Dot ──BLE──┐
                     ▼
        ┌────────────────────────────────────┐
        │ Waveshare ESP32-S3-Touch-LCD-7B    │  · pantalla 7" IPS 1024×600 + táctil
        │ (ESP32-S3 N16R8)                   │  · LVGL: números grandes y gráficas
        │ radio SOLO para BLE                │  · driver BLE de la Dot (del puente)
        │                                    │  · cargador de batería CS8501 → 18650
        └─────────────────┬──────────────────┘
                 I2C (GPIO 8/9), maestro → esclavo en 0x42
        ┌─────────────────┴──────────────────┐   WiFi / MQTT
        │ ESP32-S3-DevKitC-1 N8R8            │ ─────────────► Home Assistant
        │ (coprocesador)                     │
        │ · núcleo 1: 2 encoders (PCNT),     │
        │   MAX31865 + PT100 (SPI),          │
        │   zumbador (PWM), esclavo I2C      │
        │ · núcleo 0: WiFi + MQTT, ajustes   │
        │   e historial en su flash          │
        └────────────────────────────────────┘
```

**Por qué dos microcontroladores:**
- La pantalla de 7" usa un bus paralelo RGB que **ocupa casi todos los GPIO** de su ESP32-S3. Solo quedan accesibles el I2C, el RS485, el CAN (detrás de sus transceptores) y los conectores de sensor y ADC.
- **Cada radio en un chip distinto:** la S3 de la pantalla hace solo BLE (latencia medida en el puente: ~0.35 ms) y la S3 del coprocesador hace el WiFi. Así no hay convivencia WiFi/BLE en la misma radio ni competencia por la PSRAM que haga parpadear la imagen.
- Los ajustes y el historial se guardan en la **flash del coprocesador**. Las escrituras en la flash de la S3 congelan la PSRAM un instante y provocan glitches en la pantalla.

### 2.2. Lista de materiales

| # | Componente | Uso | Estado / coste aprox. |
| :---: | :--- | :--- | :--- |
| 1 | **Waveshare ESP32-S3-Touch-LCD-7B**, versión **con táctil** (variante de tienda "Touch-LCD-7B-U"): ESP32-S3-WROOM-1 **N16R8**, IPS **1024×600**, 235 cd/m², ángulo de 170°, táctil capacitivo GT911, expansor de E/S con **brillo regulable** y **lectura de la tensión de la batería**, cargador CS8501, **salida de 5 V** (conector POWER). Incluye sus cables (HY2.0 a dupont macho) y tornillería. | Interfaz, BLE con la Dot y carga de la batería | ✅ **Pedido** (tienda oficial de Waveshare, OMR 15.93 + 6.81 de envío) |
| 2 | **Espressif ESP32-S3-DevKitC-1** (ESP32-S3-WROOM-1 **N8R8**, revisión v1.1) | Coprocesador: encoders, PT100, zumbador, WiFi/MQTT, almacenamiento | Disponible (la que había quedado libre) |
| 3 | **2× encoder KY-040 / EC11** con pulsador, y perillas | "Ajustes" y "Acción" | En la caja |
| 4 | **Módulo zumbador del kit Arduino** (serigrafía "5V"; **pasivo**, comprobado el 2026-12-07: da cada tono que se le pide) | Avisos sonoros | En la caja |
| 5 | **Módulo MAX31865 estándar** (resistencia de referencia de **430 Ω**, para PT100), configurado a **3 hilos** con sus puentes de soldadura | Convertidor de la sonda | ✅ Pedido (OMR 1.76) |
| 6 | **Sonda PT100 de 3 hilos, 2 × 100 mm** (vaina de acero inox 304/316 de 2 mm de diámetro y 100 mm de largo), cable de silicona o PTFE de 1–1.5 m | Temperatura del líquido. La vaina de 2 mm da la respuesta más rápida (~1–2 s en agua). Con 100 mm la unión con el cable queda fuera del líquido. | ✅ Pedidas **2** (una de repuesto) |
| 7 | **Conector GX16 de 3 pines** (hembra de panel + macho de cable) | Conectar y desconectar la sonda para lavarla; contactos fiables (importante en una PT100) | ✅ Pedido |
| 8 | **Batería 18650 Li-ion 2500 mAh** en una **caja empotrable con tapa para 1 × 18650**, con cable al conector **PH2.0** de la placa de 7" | Alimentación; se cambia abriendo la tapa | Batería disponible; ✅ cajas pedidas |
| 8b | **Segunda 18650 de repuesto** + **cargador externo** | Se carga fuera mientras la otra está en uso | Por comprar (cargador opcional si ya hay uno) |
| 8c | **Placa de protección 1S** (DW01 + MOSFET, ≥ 3 A), si las celdas no traen protección propia | Protección contra cortocircuito y sobredescarga de la celda | ~0.5 USD |
| 9 | **Interruptor basculante** de panel (≥ 3 A), en serie con el positivo de la batería | Corte total para almacenamiento. Los deslizantes pequeños (SS12D00, 0.5 A) no aguantan los ~0.7 A del sistema. | ✅ Disponible: basculante mini, cuerpo 10 × 15, marco 11 × 16 mm |
| 10 | **Kit de cables PH2.0** (2, 3, 4, 5 y 6 pines, 15 cm, 26 AWG) | **No encaja en la 7B** (sus conectores son HY2.0, 2026-12-12). Sirve dentro de la caja para los módulos (encoders, MAX31865, zumbador) | ✅ Pedido (OMR 3.52) |
| 11 | Caja impresa en **PETG** (Creality K1 Max) | Carcasa | Filamento |
| 12 | **Insertos roscados de latón M2 / M2.5 / M3** (kit surtido) + tornillos Allen M2.5 y M3 | Roscas metálicas en la caja impresa: placa de 7", MAX31865, tapa trasera | Por comprar (~6–10 USD) |
| 14 | **Módulo UPS JL-1P** de 5 V con portapilas 18650 (89,4 × 22 mm, 4 agujeros Ø3,2), placa **V2125** | Alimenta las dos placas y carga la 18650 por su USB-C (sección 2.4). Elevador de ~0,8–1 A estimado (sin ficha técnica) | Disponible |
| 15 | ~~Alargador USB-C de panel para la 7B~~ | Descartado (2026-12-13): la 7B se actualiza por BLE y, para recuperarla, se abre la caja | — |
| 15b | **USB-C hembra de panel, de 2 hilos, a presión** (cuerpo 14 × 6, brida 16 × 10 mm) | Entrada de carga en la trasera, soldada a la entrada del UPS | ✅ Disponible |
| 16 | **GX16 de 4 pines** (hembra de panel + macho de cable) | Célula de carga (fase 10): E+, E−, A+, A−. Mismo agujero de 16 mm. No usar la carcasa como cuarto hilo (contacto inestable en una señal de mV) | ⏳ **Pendiente de comprar** (2026-12-15: el que se compró resultó ser de 3 pines; mientras, el agujero queda tapado o con un GX16 de 3 pines) |
| 17 | **Patas de goma** adhesivas Ø10 × 1–3 mm (4) + tornillos M3 × 14 (cierre) y M2.5 × 6 (UPS) | Base de la caja | Por comprar |
| 13 | **Soldador Aneng SL108** con punta para insertos | Montaje de los insertos y soldaduras (pines del MAX31865, conector GX16) | ✅ Comprado |
| — | Cables dupont hembra-hembra, tubo termorretráctil | Cableado del coprocesador | En la caja |

**Coste total aproximado:** ~60–75 USD.

**⚠️ Polaridad del cable PH2.0 de la batería:** el orden rojo/negro de estos cables no es estándar. Comprobar contra la serigrafía +/− de la placa antes de conectar.

**Ya no forman parte del diseño** (decisiones del 2026-11-08): OLED de 2.42", 1.54" y 1.3", TFT de 1.47", módulo TP4056, diodo Schottky, divisor de batería y Raspberry Pi Pico 2 W.

### 2.3. Conexiones

**Placa de 7" ESP32-S3-Touch-LCD-7B** (comprobado con la placa el 2026-12-12):

Los conectores de la fila del borde son de **2,0 mm con lengüeta de cierre (tipo HY2.0), no PH2.0**: el kit PH2.0 no encaja. La placa trae sus cables, con **dupont macho** en el otro extremo. Rótulos, en el orden de la serigrafía: **UART2** 3V3 · GND · RX · TX — **I2C** 3V3 · GND · SDA · SCL — **GPIO** 3V3 · GND · GP6 — **CAN** L · H — **RS-485** A · B — **POWER** GND · 5V.

| Interfaz | Conector | GPIO | Uso en el panel |
| :--- | :--- | :--- | :--- |
| **I2C** | HY2.0, 4 pines | **SDA 8 / SCL 9** | Enlace con el coprocesador (esclavo en **0x42**). Compartido con el táctil (GT911, 0x5D) y el expansor de E/S. **Direcciones ocupadas: 0x24 y 0x5D.** Su 3V3 no se conecta. |
| **POWER (salida de 5 V)** | HY2.0, 2 pines | — | **Alimentación del coprocesador** (DevKitC, pin 5V) |
| **GPIO** | HY2.0, 3 pines | **6** | Opcional: línea de "datos listos" o de despertar desde el coprocesador |
| Batería | Conector aparte, más grande (por confirmar tipo y polaridad) | — | **Sin usar con el UPS** (2026-12-16): no conectar ahí la 18650 del UPS (ver 2.4) |
| USB-C (nativo) | — | 19 / 20 | Programación y alimentación |
| USB-C (USB-UART) | — | — | Programación, consola y carga de la batería |
| Ocupados por la pantalla | — | 0, 1, 2, 3, 5, 7, 10, 14, 17, 18, 21, 38–42, 45–48 | No disponibles |
| Ocupados por el táctil | — | 4 (IRQ), 8, 9 | El I2C es compartido |
| RS485 (15/16), CAN (19/20, compartido con el USB), tarjeta SD (11/12/13) | PH2.0 / ranura | — | Sin usar |

**Coprocesador ESP32-S3-DevKitC-1 N8R8 v1.1: tabla de conexiones** (2026-11-22; la usa `firmware/copro_test_01`)

Posiciones en las tiras de pines, con la placa mirada con los USB abajo y contando desde arriba (pin 1): **J1** es la tira izquierda y **J3** la derecha. Se tomaron del pinout oficial: **comprobarlas con la serigrafía** antes de conectar. Todo va con cables dupont, sin soldar.

*1. Encoders KY-040* (contados por hardware con el **PCNT**; los pulsadores SW, **por interrupción**):

| Módulo | Pin | → DevKitC | Posición |
| :--- | :--- | :--- | :--- |
| **Encoder "Ajustes"** | CLK / DT / SW | **GPIO 4 / 5 / 6** | J1-4 / J1-5 / J1-6 |
| | + / GND | **3V3** / GND | raíl 3V3 / raíl GND |
| **Encoder "Acción"** | CLK / DT / SW | **GPIO 15 / 16 / 7** | J1-8 / J1-9 / J1-7 |
| | + / GND | **3V3** / GND | raíl 3V3 / raíl GND |

Las seis señales quedan seguidas en J1 (pines 4 a 9). El `+` va a **3V3, nunca a 5V**: las resistencias pull-up del módulo pondrían 5 V en los GPIO.

*2. MAX31865 (SPI, modo 1) + PT100 a 3 hilos:*

| MAX31865 | → DevKitC | Posición |
| :--- | :--- | :--- |
| CS / SDI (MOSI) / CLK / SDO (MISO) | **GPIO 10 / 11 / 12 / 13** | J1-16 / J1-17 / J1-18 / J1-19 |
| VIN / GND | **3V3** / GND | raíl 3V3 / raíl GND |
| 3Vo, RDY | sin conectar | — |

Los 3 hilos de la PT100 llegan a los bornes del MAX31865 a través del GX16. Qué hilo va a cada borne y qué puentes de 3 hilos hay que soldar **se confirma con una foto del módulo**, porque los clones cambian la serigrafía.

*3. Zumbador:*

| Módulo | → DevKitC | Posición |
| :--- | :--- | :--- |
| S (señal) / + / − | **GPIO 2** / **3V3** / GND | J3-5 / raíl 3V3 / raíl GND |

Si el módulo lleva transistor (PNP tipo S8550), alimentarlo a **3V3**: a 5 V no llega a apagarse con la lógica de 3,3 V.

*4. Enlace con la placa de 7"* (fase 0, pasos 2 y 3):

| DevKitC | Posición | → Placa 7B |
| :--- | :--- | :--- |
| **GPIO 41** (SDA) / **GPIO 40** (SCL) / **GPIO 42** (GND, salida baja) | J3, juntos | Conector I2C (HY2.0): SDA / SCL / GND. Esclavo en **0x42** |
| **5V** | J1-21 | Conector POWER (HY2.0) de **5 V** de la 7B |
| GPIO libre ("datos listos", opcional; el 14 alimenta ahora el MAX31865) | — | Conector GPIO de la 7B: GP6 |

- **No conectar el pin 3V3 del conector I2C de la 7B:** cada placa usa su propio regulador.
- No conectar a la vez el **USB de la DevKitC** y el **5 V de la 7B** hasta comprobarlo en el paso 3.

*5. Alimentación:*
- La DevKitC tiene solo **2 pines 3V3** (J1-1, J1-2) y **4 GND** (J1-22, J3-1, J3-21, J3-22).
- Se usa una **mini protoboard** con un **raíl 3V3**, que sale de J1-1 y alimenta los encoders, el MAX31865 y el zumbador, y un **raíl GND**, desde J1-22.
- Consumo en 3V3: < 15 mA, frente a los 500 mA que da el regulador.

*Pines que no se deben usar:*

| GPIO | Motivo |
| :--- | :--- |
| 0, 3, 45, 46 | Strapping (arranque) |
| 19, 20 | USB nativo (consola y programación) |
| 35, 36, 37 | PSRAM octal (N8R8) |
| 38 | LED RGB de la placa |
| 43, 44 | Consola UART |

*6. Tensión de la batería* (2026-12-16):

| Señal | → DevKitC | Posición |
| :--- | :--- | :--- |
| Punto medio del divisor de la 18650 (ver 2.4) | **GPIO 9** (ADC1_CH8) | J1-15 (comprobar con la serigrafía) |

Tiene que ser un pin del **ADC1** (GPIO 1–10): el ADC2 no funciona con el WiFi activo. Del ADC1 solo quedaban el 8 y el 9 (el 3 es de arranque).

**Libres** (2026-12-16, tras mover el I2C a los 41/40 y alimentar el MAX31865 y los encoders desde GPIO): **8, 21, 39, 47 y 48**. Ocupados fuera de las tablas anteriores: 1 (GND del MAX31865), 14 (3,3 V del MAX31865), 17 y 18 (+ de los encoders), 42 (GND del I2C), 9 (batería). **Recomendado (2026-12-17):** pasar la GND del I2C del GPIO 42 a un pin GND físico de la DevKitC; durante cada reinicio, el GPIO queda flotando unos cientos de ms. El NAU7802 (`Wire1`, fase 10) puede ir en dos de los libres: no necesita ADC.

### 2.4. Alimentación

**Cambio (2026-12-12): módulo UPS JL-1P de 5 V con su 18650.** Va en la base de la caja y alimenta las dos placas; se carga por un USB-C hembra de panel, de 2 hilos, soldado a su entrada ("CARGA" en la trasera). Sustituye la caja empotrable y el conector de batería de la 7B, que queda sin usar. Lo de abajo sobre la batería en la 7B queda como alternativa.
- **Cableado:** salida de 5 V del UPS → **interruptor basculante** (ON/OFF en la trasera) → **conector POWER de la 7B** (5V y GND) y **pin 5V de la DevKitC**. Con el interruptor apagado el UPS sigue cargando.
- **Por comprobar antes de cerrar:** que la 7B arranca alimentada por su conector POWER (es su salida de 5 V; meter 5 V por ahí la alimenta si no hay un diodo en medio). Si no, entrar por su USB-C.
- **Programar por USB con el interruptor apagado:** así el PC no se encuentra con el UPS en la misma línea de 5 V.

- **La batería se conecta a la placa de 7"** (conector PH2.0). Su chip **CS8501** carga a **580 mA** por el USB-C y eleva la tensión a 5 V para todo el sistema.
- **Batería intercambiable:** una 18650 va en una **caja empotrable con tapa** y la otra se carga en un **cargador externo**. El cambio se hace abriendo la tapa, en segundos, así que la autonomía práctica es ilimitada. El cargador de la placa (USB-C) sigue disponible para cargar la celda instalada.
- **Al cambiar la batería, respetar la polaridad marcada en la caja (+/−):** una celda al revés puede dañar la placa. Usar celdas con protección propia o una placa de protección 1S.
- **Se descartó poner dos celdas en paralelo** (5000 mAh): exigía celdas emparejadas, igualar sus tensiones y añadir una placa de protección, y la carga a 580 mA tardaba ~9–10 h. El cambio manual es más simple y seguro.
- Waveshare **recomienda celdas de menos de 2000 mAh.** La 18650 de 2500 mAh carga igual con el cargador de la placa, en más tiempo (~5 h). Se verificará en la fase 0 que no se calienta ni corta.
- **Consumo estimado:** placa de 7" ~350 mA a 5 V (dato de Waveshare para la 7B); coprocesador (DevKitC) ~40–50 mA sin WiFi y ~70–100 mA de media con WiFi (menos en modem-sleep). Desde la batería, ~550–650 mA → **~3.5–4 h de uso activo por celda**, más con el brillo bajado.
- **El módulo JL-1P (placa V2125)**, visto en una foto el 2026-12-16 (las referencias de los chips no se leen):
  - **Elevador a 5 V:** chip SOT23-6 (U3) con bobina de 22 µH y diodo SS34, el montaje típico del MT3608. Con una 18650 da en la práctica **~0,8–1 A**, menos con la celda por debajo de ~3,5 V. El panel pide ~0,45–0,5 A de media y picos de ~0,7 A: **debería bastar, pero justo. Medirlo** (decisión 1): corriente en serie en la salida con el WiFi y el brillo al máximo, y que la tensión no baje de ~4,8 V con la celda a media carga.
  - **Cargador:** chip SOP-8 (U1), probablemente TP4056 o similar (~1 A).
  - Serigrafía: entrada DC 5 V; salida DC 5/9/12 V (este, el de 5 V); celda de litio de 4,2 V; protección contra sobrecarga, sobredescarga y cortocircuito.
  - **Pads:** "电池输出 +/−" (salida directa de la batería) a los lados de la bobina; "UPS输出开关" (interruptor de la salida del UPS), sin comprobar qué conmutan; "UPS输出 +/−" arriba; "输入 5V +/−" junto al USB-C.
  - **Comprobado con el multímetro:** el − de la batería, el − de la salida de 5 V y el − del UPS son el mismo nodo (sin MOSFET de protección en el negativo).
- **% de batería (cambio del 2026-12-16):** con el UPS, el conector de batería de la 7B queda sin usar y su expansor ya no ve la celda. **No conectar la 18650 del UPS a ese conector:** quedaría en paralelo con el cargador CS8501 de la 7B y saltándose el interruptor. Se mide con el **coprocesador**:
  ```
  Pad BAT+ (电池输出+) ──[R1 100 kΩ]──●──[R2 100 kΩ]── Pad BAT− (电池输出−)
                                      ├──[100 nF]────── Pad BAT−
                                      └──── cable ────► GPIO 9 de la DevKitC
  ```
  - El divisor entero va soldado en los pads del UPS, forrado con termorretráctil, y solo sale un cable. Como lleva como mucho ~2,1 V detrás de 50 kΩ, es seguro aunque se pele.
  - Divisor 1:2: 4,2 V → 2,1 V, dentro del ADC con atenuación de 11 dB. Consume ~21 µA, despreciable aunque quede conectado con el interruptor apagado.
  - El condensador de 100 nF estabiliza la lectura con la impedancia alta del divisor.
  - R2 puede ir a BAT− porque es el mismo nodo que el GND del sistema (comprobado).
  - **Antes de conectar el GPIO 9:** la tensión del punto medio debe ser la mitad de la de la celda.
  - **Firmware (pendiente):** `analogReadMilliVolts(9)` × 2 en el coprocesador, filtrado y convertido a %, enviado al panel en el bloque de estado I2C; el panel lo muestra en la esquina y da el aviso de batería baja.
- **% de batería (alternativa sin UPS):** la 7B lee la tensión de la batería por su expansor de E/S, sin cableado adicional.
- **Ahorro:**
  - atenuar y apagar la pantalla por inactividad;
  - WiFi en ahorro de energía (el coprocesador envía a Home Assistant por lotes);
  - reposo profundo de ambos micros tras 10 min sin uso.
  - Con eso la autonomía real es de varios días de uso doméstico.
- **Interruptor** en la línea de la batería para guardarlo sin consumo.
- **Por verificar en la fase 0:** cuánta corriente da la salida de 5 V (la DevKitC con WiFi pide ~100 mA, con picos de ~300 mA) y cómo despertar la S3 (interrupción del táctil en GPIO 4, o la línea del coprocesador).

### 2.5. Diseño exterior

- **Caja v1 (2026-12-12), en [`hardware/caja/`](hardware/caja/README.md):** cuña de **205 × 125 × 169 mm** con el frente inclinado **20°**, **encoders debajo** de la pantalla y todas las aristas redondeadas (R6). Dos piezas: el **cuerpo** (frente, laterales, techo y trasera) y la **base** con la electrónica, unidas con 4 tornillos M3 desde abajo; y 4 **pisadores** que sujetan el cristal de la 7B por el borde.
- **En la base:** UPS JL-1P con su 18650, DevKitC (USB-C a la trasera), MAX31865, NAU7802 y una placa perforada de 4 × 6 cm con los rieles de 3,3 V, 5 V y GND.
- **En la trasera:** USB-C de carga (de panel, al UPS), interruptor ON/OFF, GX16 de la PT100 y GX16 de la célula de carga, rejilla del zumbador, USB-C de la DevKitC. Etiquetas grabadas.
- Los USB-C de la 7B quedan dentro de la caja: se actualiza por BLE (fase 8b) y, para recuperarla por USB, se abre la caja.
- Medidas anteriores (maqueta): frente de ~256 × 128 mm con los encoders a la derecha o ~210 × 174 mm debajo; el usuario eligió debajo.
- **Material:** **PETG** en la **Creality K1 Max** (ABS como alternativa). No usar PLA: junto a la máquina hay calor y vapor, y el PLA se deforma a ~55 °C.
- **Fijaciones:**
  - **insertos roscados de latón** fundidos en el PETG con el soldador (Aneng SL108 con punta para insertos, ~220–240 °C) para la placa de 7", el MAX31865 y la tapa trasera (M3). Los agujeros se diseñan según la ficha del kit de insertos (p. ej. ~4.0 mm para un M3 de 4.2 mm de diámetro exterior);
  - los encoders, el GX16 y el interruptor se fijan con su propia tuerca o a presión, sin insertos.
- **Entregables:** fuentes editables (FreeCAD u OpenSCAD) y STL en el repo.

---

## 3. Arquitectura de software

### 3.1. Bibliotecas (todas de código abierto)

**Placa de 7" (ESP32-S3):**

| Biblioteca | Licencia | Uso |
| :--- | :--- | :--- |
| Arduino-ESP32 3.x | LGPL-2.1 | Plataforma. **Validada el 2026-11-22 con el core 3.3.12** (no hace falta el paquete "esp32-XIP-3.1.1" de la wiki): `esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB,CDCOnBoot=default,UploadSpeed=230400` |
| Drivers del ejemplo oficial de Waveshare (`rgb_lcd_port`, `gt911`, `io_extension`, `lvgl_port`) | Waveshare | Pantalla RGB, táctil GT911 y expansor de E/S (brillo y batería). ESP32_Display_Panel 1.0.4 no trae definición para la 7B, así que se usan los drivers autocontenidos de los ejemplos, con los cambios de rendimiento de la sección 3.5 |
| [LVGL](https://lvgl.io/) 8.4 | MIT | Interfaz: fuentes grandes, botones y gráfica (en un `lv_canvas` propio, no `lv_chart`: ver 3.5) |
| Fuente [Bebas Neue](https://fonts.google.com/specimen/Bebas+Neue), convertida con [lv_font_conv](https://github.com/lvgl/lv_font_conv) | OFL 1.1 / MIT | Números grandes: es condensada y tiene dígitos de ancho fijo. Tamaños de 320, 200, 96 y 56 px |
| [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) 2.x | Apache-2.0 | Cliente BLE de la Dot (y periférico en las fases 7 y 8) |

**Coprocesador (ESP32-S3-DevKitC-1):**

| Biblioteca | Licencia | Uso |
| :--- | :--- | :--- |
| Arduino-ESP32 3.x | LGPL-2.1 | Plataforma (la misma que la placa de 7"): WiFi, esclavo I2C (`Wire.begin(0x42)`, `onRequest`/`onReceive`, `slaveWrite`), FreeRTOS con dos núcleos |
| [ESP32Encoder](https://github.com/madhephaestus/ESP32Encoder) | Abierta | Encoders por el periférico **PCNT** (contador de cuadratura por hardware, sin pérdida de pasos) |
| [Adafruit MAX31865](https://github.com/adafruit/Adafruit_MAX31865) | Abierta (Adafruit) | Lectura de la PT100 (Callendar–Van Dusen) |
| Cliente MQTT (PubSubClient o arduino-mqtt) + autodescubrimiento de Home Assistant (p. ej. [ArduinoHA](https://github.com/dawidchyrzynski/arduino-home-assistant)) | MIT / abiertas | Integración con Home Assistant |
| NVS / LittleFS | — | Ajustes, recetas e historial en la flash del coprocesador |

**ESPHome no sirve para el coprocesador** (aunque es la vía habitual entre ESP32 y Home Assistant): no puede funcionar como esclavo I2C.

### 3.2. Tareas

**Placa de 7":**

| Núcleo | Tarea | Responsabilidad |
| :---: | :--- | :--- |
| 0 | `nimble_host` (stack) | Callbacks BLE: publica cada muestra de la Dot con su marca de tiempo. |
| 0/1 | `scale_link` | Escaneo, conexión, secuencia de inicio de la Dot, sondeo cada 10 s, tara física, liberar la báscula. |
| 1 | `ui` (LVGL) | Dibuja la pantalla, procesa el táctil y los eventos de los encoders, y lleva el estado de cada modo. |
| 1 | `link` | Maestro I2C: intercambia datos con el coprocesador cada 10–20 ms. |

**Coprocesador:**

| Núcleo | Tarea | Responsabilidad |
| :---: | :--- | :--- |
| 1 | Tiempo real | Lectura del PCNT de los encoders y detección de clic, doble clic y pulsación larga; lectura del MAX31865 a ~10 Hz; zumbador; **preparar el bloque de estado** del esclavo I2C. **Nunca lo bloquea el WiFi.** |
| 0 | Red y almacenamiento | WiFi (su pila corre en este núcleo), MQTT y autodescubrimiento de Home Assistant, envío del resumen de cada preparación; ajustes, recetas e historial en la flash. |

**Esclavo I2C en el ESP32:** el coprocesador mantiene el bloque de estado **ya cargado** en el búfer de transmisión (`slaveWrite`) y lo actualiza tras cada cambio. Así la placa de 7" lo lee en cuanto quiere, sin esperar a que el coprocesador procese la petición.

### 3.3. Protocolo I2C entre la placa de 7" y el coprocesador (borrador)

- **Esclavo:** el coprocesador en **0x42**, a 400 kHz. El maestro (la S3) lee y escribe cada 10–20 ms. Si se cablea la línea "datos listos", la S3 lee en cuanto hay eventos.
- **Lectura de estado** (~20 bytes, con CRC-8 al final):

  | Campo | Tipo | Contenido |
  | :--- | :--- | :--- |
  | `version` | uint8 | Versión del protocolo |
  | `flags` | uint8 | Sonda conectada, WiFi conectado, MQTT conectado, error de la sonda |
  | `encA_delta`, `encB_delta` | int8 cada uno | Pasos acumulados desde la última lectura (no se pierden aunque la lectura se retrase) |
  | `buttons` | uint8 | Clic, doble clic y pulsación larga de cada encoder; se mantienen hasta leerlos |
  | `temp_c_x100` | int16 | Temperatura de la PT100 × 100 |
  | `temp_seq` | uint16 | Número de muestra (para saber si es nueva) |
  | `settings_rev` | uint16 | Cambia cuando hay ajustes nuevos desde Home Assistant |

- **Escrituras de la S3 al coprocesador:**
  - **zumbador** (id de tono y duración);
  - **telemetría** para Home Assistant: peso × 10, caudal × 100, tiempo en ms, ratio × 100 y estado/modo;
  - **resumen de preparación** al terminar;
  - **lectura y escritura de ajustes y recetas.**
- El protocolo se documentará en el repo (`docs/I2C_PROTOCOL.md`) para que otros puedan reutilizar el coprocesador.
- **Byte 26 del bloque de estado (2026-12-16):** `batt20mV`, la tensión de la 18650 en pasos de 20 mV (0 = sin lectura). Antes estaba reservado; la versión del protocolo sigue siendo 1.
- **El coprocesador no puede grabar su flash con el esclavo activo (2026-12-17).** Mientras se graba la flash se desactiva la caché: el esclavo no puede contestar y estira SCL a mitad de una lectura del panel. El maestro I2C del panel se queda bloqueado, y con él el táctil y LVGL (la pantalla se congela), hasta reiniciar el panel. Ni limpiar el bus ni quitar el dispositivo lo arreglan desde el panel: esas funciones esperan el cerrojo del bus sin límite. Por eso, antes de grabar (subida por WiFi o por BLE), el coprocesador suelta el esclavo en el hueco entre dos lecturas del panel (`i2c_release()`: espera a que empiece una lectura, deja que acabe y llama a `Wire.end()`) y no lo vuelve a activar hasta reiniciarse. Durante la subida el panel lo ve ausente.
- **Reconexión:** tras 5 lecturas fallidas, el panel da el coprocesador por perdido y lo intenta solo cada 2 s, para no ocupar el bus del táctil. Al arrancar, si el core ve el bus ocupado, `Wire.begin` en modo esclavo falla sin avisar: el coprocesador lo reintenta hasta 25 veces y luego cada segundo.

### 3.4. Driver de la Dot (reutilizado del puente)

Validado en hardware el 2026-11-07. Se basa en las tramas de de1app, [PR #345](https://github.com/decentespresso/de1app/pull/345):
- Servicio `0xFFF0`: notificaciones en `0xFFF1`, comandos en `0xFFF2`.
- Peso: tipo `0x01` en el byte 2, `int16` big-endian en los bytes 8–9, en 0.1 g.
- **Trato de la cola de salida de la Dot (2026-11-23):** MTU 247 negociado tras suscribirse, lectura de varias tramas por notificación, sin secuencia de inicio, un sondeo de batería cada 25 s y tara solo por software. Ver [`docs/DOT_COLA_BLE.md`](docs/DOT_COLA_BLE.md).
- *Histórico:* el puente heredó de de1app la secuencia de inicio de la app oficial (dos pasadas), un sondeo cada 10 s y la tara `A55A030D000200000071`. Con MTU 23, eso llenaba la cola de la Dot y daba hasta ~2,4 s de retraso.
- Bonding Just-Works, MAC guardada y reconexión automática.
- Caudal: EMA calculado con la hora real de llegada de cada muestra.

### 3.5. Estabilidad y rendimiento de la pantalla RGB

**Medidas preventivas:**
- **Bounce buffers** en la RAM interna para el refresco RGB, evitando que el acceso a la PSRAM desplace la imagen.
- **Sin WiFi en la S3** (lo hace el coprocesador).
- **Sin escrituras en la flash de la S3 durante el uso:** los ajustes viven en el coprocesador.

**Configuración validada en hardware el 2026-11-22** (prueba `firmware/ui_test_01`, de la v0.1 a la v0.6; el detalle está en su README):

| Aspecto | Configuración | Por qué |
| :--- | :--- | :--- |
| Dibujo de LVGL | **Buffer de 1024 × 30 px en SRAM interna** (60 KB) y **un solo framebuffer** en PSRAM, sin el "modo antiparpadeo 3" del ejemplo de Waveshare | Dibujar directamente en la PSRAM iba a ~1,5 Mpx/s, porque compite con la lectura del bounce buffer (60 MB/s a 30 MHz): 75–120 ms por refresco. Dibujando en SRAM baja a ~30 ms, sin parpadeo ni tearing visibles |
| Interrupción del bounce buffer | En el **núcleo 1**, donde la deja el ejemplo | En el núcleo 0 producía **mucho parpadeo** |
| Números principales | **Por dígitos:** una celda por carácter; solo se redibuja la que cambia. Desde el 2026-11-23, cada celda es una **imagen RGB565 pre-renderizada** al arrancar (0–9 . : -, en las fuentes de 200 y 320 px, ~1 MB en PSRAM) | Un número entero son ~52.000 px; un dígito, ~11.500. Con imagen, pintar un dígito es copiar píxeles en vez de rasterizar un glifo suavizado |
| Llegada de la muestra | **Por evento:** `bridge_tx` avisa de cada muestra (`bridge_set_sample_hook`) y la tarea de LVGL se despierta y la procesa al instante; el refresco sigue con su temporizador | Antes se sondeaba cada 10 ms. **Forzar además el refresco** (`lv_refr_now`) producía **rayas en algunas filas**: el bounce buffer se quedaba sin datos al coincidir las escrituras en PSRAM con su lectura. Se descartó |
| Copia al framebuffer | **En serie**, en la tarea de LVGL. La **copia en paralelo** en el núcleo 0 (dos búferes de dibujo) está en el código **desactivada** (`LVGL_PORT_PARALLEL_FLUSH 0`) | La copia en paralelo bajaba el refresco de ~22 a ~17 ms, pero **producía parpadeo** al cambiar el peso: dos núcleos accediendo a la PSRAM a la vez dejan sin datos al bounce buffer |
| Gráfica | `lv_canvas` propio, de **tamaño fijo**, que dibuja solo el segmento nuevo | `lv_chart` se redibuja entero en cada punto. Sin tamaño fijo, el canvas crecía con sus hijos y `lv_img` repetía la imagen en mosaico: aparecía una gráfica fantasma |
| Avisos por color | **Marco** de 14 px en lugar del fondo completo | Repintar los 614.400 px de la pantalla costaba 200–250 ms |
| Secundarios (caudal, temperatura) | Se actualizan a ~3 Hz | A 10 Hz el ruido los hace ilegibles y cuestan redibujos |
| Temporización | Refresco de LVGL cada **10 ms** (antes 15; cambiado el 2026-12-17) y espera mínima de su tarea de 5 ms | Menos espera entre que llega el dato y se dibuja. A 10 ms no aparecen rayas (comprobado a la vista con la Dot real) |
| Caudal | **Por dígitos** desde el 2026-12-17, como los números grandes: imágenes de Bebas 96 px **recortadas a la altura de la tinta** (sin recortar, las celdas de 107 px pisaban el peso) y la unidad " G/S" en una etiqueta aparte; los textos que no son números (el bloom del pour over) vuelven a la etiqueta normal | El caudal como etiqueta se redibujaba entero en cada cambio: era el mayor coste del refresco tras el peso |
| Memoria de LVGL | Pool de 128 KB **en PSRAM** (`LV_MEM_POOL_ALLOC`); el buffer de dibujo sigue en SRAM | Deja la RAM interna al BLE: con la interfaz completa y el puente activo quedan ~105 KB libres |

**Resultado medido:**
- ~30 ms por refresco;
- CPU de LVGL al 25–40 %;
- **latencia del peso (dato nuevo → framebuffer) de ~30 ms**, más 0–30 ms hasta que el panel lo muestra;
- 10 actualizaciones por segundo sin perder ninguna;
- memoria libre: **92 KB de RAM interna** (para el BLE de la fase 1) y 6,4 MB de PSRAM.

**Medido en `dot_panel` con la Dot real (2026-11-23, 147 cambios de peso):**
- de la trama BLE a los píxeles del número, **38 ms de mediana** (p90 60 ms), frente a 66 ms (p90 91 ms) antes de la muestra por evento y los dígitos-imagen;
- refresco con el peso cambiando: 19–26 ms (~40–50 mil px, de los que 7–10 ms son la copia a la PSRAM);
- de la acción física a la pantalla, ~0,3 s en total, casi todo en la propia Dot (ver [`docs/DOT_COLA_BLE.md`](docs/DOT_COLA_BLE.md));
- sin rayas ni parpadeo; 103 KB de RAM interna libres con el BLE activo.

**Medido el 2026-12-17 con la Dot y la Wendougee conectadas (vertiendo agua):**
- La medida anterior tenía un fallo: contaba también las muestras que no cambiaban el número. Ahora se mide solo cuando cambia el peso grande.
- Con el refresco cada 15 ms: ~55 ms de media (picos de ~115 ms). Cada 10 ms: 33–39 ms (picos de 54–67 ms). Con el caudal por dígitos: **25–32 ms de media** (picos de 36–62 ms).
- Refresco de 13–20 ms y 19–29 mil px. Lo que queda son los dígitos del peso y del ratio (~14 mil px cada uno).
- Orden `Z` de la consola: lista las zonas que se redibujan en los 40 refrescos siguientes.
- Mejora posible, sin hacer: la unidad " G/S" se mueve cuando el caudal pasa de 1 a 2 cifras (~32 mil px ese refresco); con una posición fija no se movería.
- RAM interna libre con las dos básculas conectadas: **57–59 KB**, estable. Pasar los mempools de NimBLE a PSRAM (`CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL`) no ganó nada: el consumo del BLE es casi todo del controlador y de las pilas de sus tareas. Se quitó.

**Regla aprendida:** el límite del panel es el **ancho de banda de la PSRAM**, compartido con la lectura del bounce buffer. Cualquier cambio que concentre o duplique accesos a la PSRAM (forzar refrescos o copiar desde otro núcleo) produce rayas o parpadeo, aunque mejore los tiempos.

**Observado el 2026-12-12 (sin resolver):** tras cambios rápidos de paso en el pour-over (encoder), rayas cortas **fijas** en el panel a la izquierda y bajo algunos textos, que **no estaban en el framebuffer** (volcado limpio) y no se borraban repintando toda la pantalla (orden `I`). Con la siguiente compilación (solo órdenes de diagnóstico nuevas) dejó de ocurrir: intermitente, quizá sensible a la disposición en memoria o a la temporización. Si vuelve: no tocar nada y mandar `W` (vuelca la caché del framebuffer a la PSRAM). Si se borran, el dato viejo estaba en la PSRAM y hay que volcar la caché tras cada copia; si no, ampliar el bounce buffer y espaciar los redibujados.

**Herramienta:** el firmware vuelca el framebuffer por el puerto serie (comandos `d`/`D`) y [`tools/fbdump.ps1`](tools/fbdump.ps1) lo convierte a PNG. Sirve para distinguir los fallos de dibujo de los del panel. Sin cable, la orden `P` y [`tools/captura.ps1`](tools/captura.ps1) la sacan por WiFi (ver "Desarrollo inalámbrico").

---

## 4. Interfaz de usuario

### 4.1. Requisito de legibilidad sin gafas

El usuario tiene presbicia y debe poder leer la información **sin gafas a 60–100 cm**, de pie junto a la máquina. Reglas obligatorias:

| Regla | Valor |
| :--- | :--- |
| **Datos principales: peso, tiempo y ratio (misma importancia)** | Dígitos de **≥ 20–25 mm** de alto |
| Datos secundarios (caudal, temperatura, objetivo) | **≥ 8–10 mm** |
| Texto mínimo (ejes, menús, etiquetas) | **≥ 5 mm** |
| Contraste | Fondo negro; colores saturados. Nada de gris sobre negro. |
| Colores de las curvas | Peso: blanco · Caudal: cian · Temperatura: naranja. Trazos de ≥ 3 px. |
| Señales que no exigen leer | Pitido al llegar al objetivo; **marco de color** de 14 px alrededor de la pantalla (ámbar: acercándose; verde: objetivo; rojo: pasado), que sustituye al color de fondo por rendimiento (ver 3.5); barras de progreso gruesas |
| Menús | 3–4 opciones por pantalla, botones táctiles grandes (≥ 15 mm) |

En la pantalla de 7" de la 7B (~154 × 86 mm de área útil, 1024×600, ~0.15 mm por píxel), 25 mm equivalen a ~166 px de alto de dígito.

**Validado el 2026-11-22** con `firmware/ui_test_01`, en la que el usuario lo lee todo bien sin gafas.
- Con una fuente normal, **los tres números a 25 mm no caben en una fila**: harían falta ~1.900 px de ancho.
- La fuente condensada **Bebas Neue** lo resuelve:
  - a 200 px da dígitos de 140 px (**~21 mm**) y 80 px de ancho, así que los tres números caben en una fila (layout A);
  - a 320 px, dígitos de 224 px (**~34 mm**), para el layout B con el peso dominante.
- Secundarios a 96 px (dígitos de 67 px, ~10 mm). Rótulos y botones a 56 px (~6 mm).

### 4.2. Distribución de la pantalla

**Durante la preparación:**
```
┌──────────────────────────────────────────────────────┐
│    36.8 g          0:27           1:2.04             │  ← 3 números de ~25 mm
│  ─────────────────────────────────────────────────── │
│  caudal 1.8 g/s    93.4 °C        objetivo 36.0 g    │  ← secundarios, ~10 mm
│  ╭─── peso ─── caudal ─── temperatura ─────────╮     │  ← franja de gráfica
│  ╰─────────────────────────────────────────────╯     │
└──────────────────────────────────────────────────────┘
```

**Al terminar:** la gráfica pasa a pantalla completa con los ejes grandes y el resumen (dosis, rendimiento, tiempo, ratio final, temperatura media).

### 4.3. Controles

| Control | Girar | Clic | Doble clic | Pulsación larga (> 1 s) |
| :--- | :--- | :--- | :--- | :--- |
| **Encoder izquierdo "Ajustes"** | Cambia el modo (en el menú) o el valor del campo activo | Pasa al siguiente campo (dosis → ratio → objetivo) | — | Abre o cierra el menú de modos |
| **Encoder derecho "Acción"** | Ajuste fino del objetivo **durante** la preparación (±0.1 g) | **Tara** | Inicia o para el timer | Reinicia el timer |
| **Pantalla táctil** | — | Botones grandes del menú; tocar la gráfica para cambiar la escala | — | — |

Los encoders son el control principal durante la preparación, porque funcionan con las manos mojadas u ocupadas. El táctil sirve para menús y para revisar la gráfica.

### 4.4. Modos

> **Actualización del 2026-11-22.** A petición del usuario, la interfaz se organiza en **tres modos: ESPRESSO, POUR OVER y WENDOUGEE** (el puente integrado), más un menú de **AJUSTES**. Están implementados en `firmware/dot_panel` v0.1.0; ver su README.
> - El modo **Manual** queda cubierto por ESPRESSO y POUR OVER con el timer manual (`INICIO`/`PARAR`/`CERO`).
> - El modo **Leche** depende de la sonda (fase 4). Queda por decidir si se mantiene como cuarto modo.
>
> La descripción original de los modos sigue abajo como referencia de comportamiento.

**Manual**
- Peso, tiempo y ratio en grande; caudal y temperatura (si hay sonda); timer con el encoder derecho.

**Espresso**
- Ajustes: dosis (g), ratio (1:1.5–1:3) y peso objetivo calculado. Se pueden fijar a mano.
- El timer arranca **solo** con la primera gota (el peso sube más de 0.3 g tras la tara).
- **Ratio en vivo** (peso ÷ dosis) junto al objetivo.
- **Aviso al llegar al objetivo:** pitido y fondo verde. Usa una compensación configurable (por defecto 0.5 s × caudal actual) para avisar *antes* según lo que seguirá cayendo.
- El timer se detiene solo cuando el caudal baja de ~0.2 g/s.
- Temperatura final en la taza (dato informativo).

**Filtrado (pour-over)**
- Ajustes: dosis, ratio (1:15–1:17) → agua total. También agua y tiempo del bloom, y número de etapas.
- **Bloom:** objetivo de agua y cuenta atrás, con pitido al terminar.
- **Etapas:** objetivo acumulado de cada vertido y pitido al alcanzarlo.
- **Banda de caudal** (p. ej. 4–6 g/s) y **banda de temperatura** de la mezcla, con aviso si cae.
- Tiempo total y objetivo de tiempo final.

**Leche**
- Temperatura en grande, objetivo ajustable (55–65 °C) y **pitido anticipado** según la velocidad de subida (°C/s): la leche sube 2–3 °C más tras cortar el vapor.

**Liberar báscula** (en el menú)
- Desconecta el panel de la Dot para que el puente o Decaid puedan conectarse. Se reconecta con un toque.

### 4.5. Sonidos

| Evento | Sonido |
| :--- | :--- |
| Tara, clic de confirmación | Clic corto (2 kHz, 20 ms) |
| Fin del bloom / etapa alcanzada | Dos pitidos (2.5 kHz) |
| Objetivo de espresso o de leche alcanzado | Pitido largo (3 kHz, 300 ms) |
| Batería baja | Tres pitidos graves |
| Se puede silenciar desde el menú | — |

El zumbador del kit es **pasivo** (comprobado el 2026-12-07), así que cada evento tiene su tono. El coprocesador también admite uno activo (`p` en su consola): entonces todos los eventos usan su tono fijo con distintos patrones de duración.

### 4.6. Energía

- **Atenuado** a los 2 min sin cambios de peso ni uso de los controles, y **pantalla apagada** a los 5 min. El brillo es regulable en la 7B (expansor de E/S), con un ajuste de brillo en el menú.
- **Reposo profundo** a los 10 min: BLE y WiFi apagados; despertar con un clic de encoder (vía el coprocesador) o un toque en la pantalla. Se reconecta a la Dot en ~1–2 s.
- La batería (% y aviso) se muestra en la esquina de la pantalla.

### 4.7. Temperatura del líquido

**Valor por uso:**

| Uso | Valor | Motivo |
| :--- | :--- | :--- |
| **Filtrado: temperatura de la mezcla (slurry)** | Alto | Es la temperatura real de extracción. Explica diferencias entre preparaciones (precalentado, dripper, ritmo de vertido). |
| **Vaporizado de leche** | Alto | Pitido anticipado al llegar al objetivo (modo Leche). |
| Agua del hervidor | Medio | Confirma la temperatura de salida (92–96 °C). |
| Espresso en la taza | Bajo | Se mide después de extraer y depende de la taza; queda como registro. |

**Panorama de la comunidad** (revisado el 2026-11-08):
- Beanconqueror integra la Dot y 13 termómetros BLE comerciales, pero como dispositivos separados.
- Las básculas abiertas (CaffePeso, beeb/coffee-scale-app) no miden temperatura.
- Coffee Sensor (ESPROFILE) es comercial y mide el grupo E61, no el líquido.
- **Ningún proyecto abierto combina báscula, temperatura sumergida del líquido y una curva conjunta en un dispositivo autónomo.**

### 4.8. Home Assistant

- **MQTT con autodescubrimiento:** Home Assistant crea solo las entidades.
- **Entidades en vivo** (1 Hz, solo durante una preparación): peso, caudal, tiempo, ratio, temperatura, modo y estado de la conexión con la Dot.
- **Resumen de cada preparación:** modo, dosis, rendimiento, ratio final, tiempo, temperatura media y máxima, y caudal medio.
- **Ajustes desde Home Assistant** (opcional): recetas y objetivos.
- Todo lo hace el coprocesador; la placa de 7" solo le pasa los datos por I2C.

---

## 5. Desarrollo por fases

Cada fase termina con un firmware que funciona, probado con la Dot real, y con un commit.

### Fase 0 — Puesta en marcha del hardware
- **Placa de 7" (7B):** ejemplo de Waveshare con LVGL; táctil; regulación del brillo y lectura de la batería por el expansor; medir la corriente que da la salida de 5 V con la DevKitC conectada; identificar el GPIO del conector de sensor; confirmar que el conector de batería es PH2.0 (o HY2.0) y su polaridad.
  - **Avance del 2026-11-22:**
    - ✅ Hecho con `firmware/ui_test_01` v0.6:
      - ejemplo oficial flasheado (COM16, chip CH343, interruptor en UART1, subida a 230400);
      - pantalla, táctil y botones funcionando;
      - números legibles sin gafas;
      - rendimiento optimizado (ver 3.5);
      - regulación del brillo por el expansor (`BR -` y `BR +`) comprobada.
    - El ADC de la batería lee 4,3–4,5 V con el USB conectado y sin batería.
    - ⏳ Pendiente:
      - la lectura del ADC con una 18650;
      - la salida de 5 V;
      - el conector de sensor;
      - la polaridad del conector de batería.
- **Coprocesador (DevKitC):** encoders por PCNT; MAX31865 estándar (430 Ω) + PT100 a 3 hilos (puentes de soldadura configurados); zumbador (identificar si es pasivo o activo); esclavo I2C en 0x42 con el bloque de estado precargado, medido con el WiFi activo.
- **Enlace:** la placa de 7" lee el estado del coprocesador por I2C y lo muestra.
- **Energía:** 18650 en su caja empotrable; medir el consumo real, comprobar la carga de la celda de 2500 mAh con el cargador de la placa y el cambio de batería.
- **Criterio de aceptación:**
  - la pantalla muestra un número de 25 mm legible sin gafas a 80 cm;
  - los 2 encoders se leen sin saltos ni rebotes a través del enlace I2C;
  - la temperatura se lee con la sonda en agua;
  - el zumbador suena;
  - consumo medido y documentado.

### Fase 1 — Modo manual con la Dot
- Portar el driver de la Dot del puente a la placa de 7" (NimBLE, tareas `scale_link` y muestras con marca de tiempo).
- Pantalla de preparación con peso, tiempo y ratio en grande, caudal y gráfica de peso y caudal.
- Tara (encoder derecho, clic); timer (doble clic).
- **Criterio de aceptación:**
  - el peso coincide con objetos de peso conocido;
  - la pantalla refleja la muestra en menos de 50 ms desde que llega;
  - **sin desplazamientos ni parpadeos de la imagen** durante 30 min con la Dot transmitiendo;
  - la tara física funciona: tarar con un objeto y retirarlo da un peso negativo.

### Fase 2 — Modo espresso
- Menú de modos y ajustes (encoder izquierdo y táctil).
- Timer automático con la primera gota, ratio en vivo, aviso con pitido, fondo de color y compensación, y parada automática.
- **Criterio de aceptación:** en un shot real, el aviso llega a ±1 g del objetivo con la compensación por defecto.

### Fase 3 — Modo filtrado
- Bloom con cuenta atrás, etapas con objetivos acumulados, banda de caudal y avisos sonoros.
- **Criterio de aceptación:** una receta de 2 etapas se guía de principio a fin sin tocar nada salvo el inicio.

### Fase 4 — Temperatura del líquido y modo Leche
- Temperatura en pantalla y como tercera curva; banda de temperatura en filtrado; **modo Leche** con pitido anticipado.
- **Medición experimental:**
  - tiempo de respuesta de la sonda: pasar de agua a 20 °C a agua a 90 °C y medir el tiempo hasta el 63 % y el 90 % del salto;
  - precisión contra referencias: agua hirviendo corregida por altitud y agua con hielo.
- **Criterio de aceptación:**
  - error ≤ 0.5 °C contra las referencias;
  - tiempo de respuesta medido y documentado;
  - el aviso del modo Leche llega a ±2 °C del objetivo.

### Fase 5 — Home Assistant
- WiFi y MQTT en el coprocesador, autodescubrimiento, entidades en vivo y resumen de cada preparación.
- **Criterio de aceptación:**
  - las entidades aparecen solas en Home Assistant;
  - el resumen llega al terminar cada preparación;
  - **ni la latencia del BLE ni la estabilidad de la imagen cambian** con el WiFi activo (medido con la instrumentación de latencia).

### Fase 6 — Energía, persistencia y caja
- Atenuado, apagado y reposo profundo de ambos micros; despertar por encoder o táctil; avisos de batería baja.
- Ajustes, recetas e historial en la flash del coprocesador (NVS o LittleFS).
- Diseño de la caja en PETG (K1 Max): fuentes editables y STL en el repo.
- **Criterio de aceptación:**
  - el panel despierta y reconecta en menos de 3 s;
  - autonomía medida con uso típico documentada.

### Fase 7 — Compartir con la comunidad
- Publicar la temperatura como periférico BLE con el perfil **"Decent Temp"** de Decaid: servicio `0001c155-5f7c-ce0b-3342-a58cf0def2d9`, característica `0002c155-5f7c-ce0b-3342-a58cf0def2d9`, `int16` / 100 en °C.
- Publicarla en un perfil que Beanconqueror ya soporte, o aportar un driver nuevo (pull request).
- Documentar el perfil BLE del panel y el protocolo I2C; publicar el hardware completo.
- **Criterio de aceptación:** Decaid y Beanconqueror muestran la temperatura del panel en vivo.

### Fase 8 — Puente integrado (adelantada: modo WENDOUGEE)
- Añadir al panel la emulación BooKoo hacia Decaid (la función del puente). Así el panel muestra el peso **mientras** Decaid controla la parada por peso, y desaparece la limitación de una sola conexión a la Dot.
- **2026-11-22:** implementado como el modo WENDOUGEE de `firmware/dot_panel`, reutilizando el puente validado.
  - Probado con un cliente que imita a la Wendougee ([`tools/fake_wendougee`](tools/fake_wendougee/fake_wendougee.ino)): conecta, recibe tramas BooKoo válidas y el panel lo muestra como conectado.
  - **Pendiente:** probar con la Dot y la Wendougee reales.

### Fase 8b — Actualización OTA por BLE (decidida el 2026-11-22)
- **Hecho (2026-12-12), pendiente de probar con las placas:** AJUSTES → ACTUALIZAR → PANEL o COPROCESADOR. Mismo protocolo que el OLED (su página sirve), servidor común en `firmware/shared/ble_ota`, marca de firmware para no cruzar las imágenes y página propia en `docs/ota/`. Detalle en [`docs/BLE_OTA.md`](docs/BLE_OTA.md).
- **Placa de 7":** "modo actualización" en AJUSTES → ACTUALIZAR. Desconecta la Dot y la máquina y anuncia un servicio GATT de OTA. El firmware llega en bloques (escritura sin respuesta, MTU grande y PHY 2M) y se graba con `esp_ota_*` en la otra ranura de aplicación; al terminar se verifica y se reinicia.
- **Coprocesador:** el mismo servicio OTA con su propia radio BLE.
- **Cliente:** una página web con **Web Bluetooth** (Chrome en PC o Android) en el repo o en GitHub Pages, donde se elige el `.bin` y el dispositivo.
- **Criterio de aceptación:**
  - actualizar cada micro sin cables en menos de 1 minuto;
  - un corte a mitad de la carga deja el firmware anterior funcionando.
- **2026-12-17:** el coprocesador suelta su I2C justo antes de grabar, con el PIN ya comprobado (`BleOtaConfig::beforeFlash`; ver 3.3). Mientras graba, la pantalla del panel muestra "GRABANDO EL FIRMWARE..." en lugar de "SIN RESPUESTA". **Pendiente de probar** con el navegador.

### Desarrollo inalámbrico del coprocesador (2026-12-17)
Con la caja cerrada no hay USB accesible, y hasta el RC1 habrá muchas iteraciones. Para el desarrollo, el coprocesador usa **WiFi**: la placa de 7" no puede, porque no tiene RAM para WiFi y BLE a la vez.
- **Consola por TCP** en el puerto 23. Es la misma consola del USB (todo lo que imprime sale por los dos sitios y acepta órdenes de los dos). Un cliente a la vez. [`tools/consola.ps1`](tools/consola.ps1): interactiva, o con `-Orden s -Seg 2`.
- **Subida por WiFi** (ArduinoOTA, puerto 3232, nombre `dotcopro.local`). [`tools/subir_copro.ps1`](tools/subir_copro.ps1) compila y sube en ~15 s (`-SinCompilar` sube la última compilación; `-Dir <ip>` si mDNS no resuelve).
- **Credenciales:** solo en la NVS de la DevKitC, nunca en el repo. Se dan por el USB: `W<red>|<clave>` (`W` sola las borra). La clave de subida se cambia con `O<clave>` (por defecto `dotpanel`). La orden `n` muestra el estado de la red.
- **Probado (2026-12-17):** 5 subidas seguidas sin tocar el panel; en todas, el panel vuelve a ver el coprocesador solo, unos segundos después del reinicio.
- **Consola del panel a través del coprocesador (2026-12-17):** el panel manda su consola por I2C (orden `CMD_CON`) y el coprocesador la saca por el puerto **2323** (`tools/consola.ps1 -Panel`). Las órdenes del PC hacen el camino contrario. Probado por WiFi con `k` y con los autotests `T` (168 OK). La captura sin comprimir (`D`) sigue saliendo solo por el USB. Detalle en `docs/I2C_PROTOCOL.md`.
- **Captura de pantalla por WiFi (2026-12-17)**, para la documentación: [`tools/captura.ps1`](tools/captura.ps1) `-Nombre e06_shot` la guarda en `docs/img/pantallas/`.
  - El script manda la orden `P` por la consola del panel (puerto 2323).
  - El panel copia el framebuffer con LVGL parado (una imagen de un solo instante) y lo comprime en RLE: trozos de [n][píxel RGB565]. La interfaz es casi toda negra, así que la pantalla completa ocupa ~95 KB en vez de 1,2 MB.
  - El envío va por I2C a través del coprocesador. Mientras dura, la consola normal sale solo por el USB, para que no se mezcle con la imagen.
  - Con mucho pendiente, el enlace manda 16 trozos por ciclo en vez de 4 (~23 KB/s). El coprocesador vacía su buffer (16 KB) más deprisa y quita el modem-sleep de la WiFi mientras hay un PC en el puerto 2323.
  - **Probado:** la pantalla completa en 7,7 s, con la suma de control correcta y la Dot y la Wendougee conectadas. Mientras dura, el táctil va lento.
- **Cuelgue de la consola del coprocesador (arreglado el 2026-12-17):** con el USB enchufado a un PC que no lee el puerto, cada línea esperaba hasta 2 s (20 × 100 ms del USB nativo) con la consola bloqueada. El bucle dejaba de atender la WiFi y, a la segunda conexión, las dos consolas dejaban de contestar. Ahora el USB no espera (`Serial.setTxTimeoutMs(0)`, buffer de 4 KB): si nadie lee, el texto se descarta. Con la caja cerrada no ocurría, porque no hay USB.
- **Gracias a la consola (2026-12-17):** se vio que el panel se había conectado a una báscula de baño "MI SCALE2" de Xiaomi como si fuera la Dot, y había guardado su MAC. La detección aceptaba cualquier aparato con el servicio estándar de báscula de peso (0x181D). Ahora el 0x181D solo cuenta si el nombre anunciado contiene TIMEMORE. Nueva orden de consola `F`: olvidar la báscula, como AJUSTES → OLVIDAR.
- **Actualización del panel por WiFi (2026-12-17):** la 7B no puede llevar WiFi y BLE a la vez, por la RAM interna. Por eso tiene un **modo dedicado**, como el de la actualización por BLE.
  - La orden `U` de su consola lo reinicia sin BLE, con la WiFi encendida y la pantalla ACTUALIZAR PANEL / POR WIFI.
  - En ese modo recibe el firmware con ArduinoOTA (`dotpanel.local`, puerto 3232, clave `dotpanel`).
  - Al terminar se reinicia en modo normal. Si la subida se corta, sigue el firmware anterior. Sin subida en 5 minutos, o con CANCELAR, vuelve solo al modo normal.
  - [`tools/subir_panel.ps1`](tools/subir_panel.ps1) compila, manda la `U` a través del coprocesador (puerto 2323), espera a que el panel aparezca en la red y sube el firmware.
  - La WiFi del panel se guarda en su NVS (espacio `pnet`) con `N<red>|<clave>` por su consola, que también llega por WiFi. Nunca en el repo.
  - **Probado:** subida de 1,9 MB en 42 s; después vuelve al modo normal con el coprocesador presente.
  - **Coste:** enlazar la WiFi ocupa unos 28 KB de RAM interna fija (variables de lwIP y de la WiFi), también en el modo normal. El heap interno libre con BLE pasa de ~90 KB a ~60 KB.
  - **Comprobado (2026-12-17):** con la Dot y la Wendougee conectadas a la vez quedan 57–59 KB, estables. Basta.
  - **Observado:** durante la espera y la subida, la imagen tiembla y tiene artefactos. La WiFi y la escritura de la flash le quitan ancho de banda de PSRAM al bounce buffer. No afecta a la subida. Pendiente de suavizar, por ejemplo con una pantalla más sencilla en ese modo.

### Fase 9 (opcional) — Boya inalámbrica con supercondensador
- Segundo dispositivo del ecosistema, con su propio repo:
  - flotador sellado (electrónica y antena fuera del líquido) con un vástago de acero que lleva el sensor;
  - XIAO nRF52840 y sensor TMP117;
  - supercondensador de 1 F / 5.5 V y carga por contactos pogo magnéticos (o Qi).
- Coste estimado: 26–40 USD en componentes por unidad (50–80 USD contando prototipos). Autonomía estimada: 30–50 min por carga.
- **Condición para empezar:** que la fase 4 demuestre que la temperatura aporta en el uso diario.

### Fase 10 (mejora propuesta, 2026-12-12) — Dos básculas: vertido, goteo y agua en el lecho
- **Idea** (J. Gagné, *The Physics of Filter Coffee*, cap. 11.2 y 11.3): el V60 en un soporte sobre una báscula (A) y el server debajo, sobre otra (B):
  - agua total = A + B, y su derivada es el **caudal de la tetera**;
  - bebida = B, y su derivada es el **caudal de goteo**;
  - **agua retenida en el lecho** = A − tara del V60 con el café: sube con cada vertido y baja en el drawdown (molienda, finos, filtro).
  - Con la PT100 en el lecho (cap. 11.3), la temperatura del slurry en la misma gráfica.
- **Referencia revisada:** pakoquijano/Acaia_Scale_Web (web, varias básculas Acaia a la vez, CSV). Sirve como prueba de concepto; su caudal es la diferencia cruda de 1 s y no deriva goteo ni retención.
- **Báscula A (soporte, V60 Timemore Vector y base Delta: pesado):** la Dot y la BooKoo Mini no aguantan el conjunto. Propuesta: **célula de carga de 5 kg + conversor (NAU7802 o HX711 a 80 Hz) leída por el coprocesador**, bajo una plataforma impresa para el soporte. Mismo reloj que el resto (sin sincronizar dos básculas BLE), ~10–15 USD. La Dot queda bajo el server (B), que pesa poco.
- **Montaje preferido (2026-12-12): la célula en el brazo del aro.** Una célula de barra de **2 kg** hace de brazo (voladizo): un extremo en la abrazadera de la columna (adaptador impreso) y el aro impreso en el otro. Pesa solo el Vector + base Delta + filtro + café + agua del lecho (A, < 1 kg); la Dot bajo el server pesa la bebida (B). Agua total = A + B; retenida = A − tara del dripper con el café seco. Cuidar: aislar la célula del calor y del vapor (separador de plástico, barniz o funda), rigidez de la columna, empuje del chorro (~0,5–1 g al verter, corregible con el caudal), cable por la columna. **Solo para pour-over: descartado para AeroPress** (al prensar se rompe la célula o vuelca el soporte).
- **Alternativa:** el soporte (placa base metálica con alfombrilla, columna y aro; 864 g) entero sobre una **plataforma con la célula de carga**, y **la Dot sobre la alfombrilla del soporte**, bajo el aro, con el server encima. La célula pesa todo (agua total = célula − taras) y la Dot la bebida; lo retenido en el lecho = total − bebida. No hay que modificar el soporte. Carga estimada en la célula: soporte 0,86 kg + Dot + server + Vector con base Delta + ~0,5 kg de agua y café ≈ 2,5–3 kg: **la célula de 5 kg basta** (confirmar pesando el resto).
- **Conversor elegido (2026-12-12): NAU7802** (pedido): 24 bits, hasta 320 lecturas/s, I2C en 0x2A, a 3,3 V. En el coprocesador va en un **segundo bus I2C como maestro** (`Wire1`, en dos GPIO libres): el primero es el esclavo del panel. Descartado el HX711 verde genérico (RATE soldado a GND: 10 Hz).
- **Por resolver:** peso real del montaje (elegir la célula), deriva térmica y ruido de la célula, alinear en el tiempo la célula (copro) con la Dot (BLE, ~100 ms de retraso), un módulo del núcleo para los dos pesos con autotest simulado, y la pantalla (tres curvas + temperatura; drawdown real en el resumen).
- **Condición para empezar:** la unidad montada en su caja y los modos actuales probados con el coprocesador.

---

## 6. Decisiones pendientes

Todas se resuelven con pruebas físicas en la **fase 0**, salvo la 5.

| # | Pregunta | Cómo se resuelve | Afecta a |
| :---: | :--- | :--- | :--- |
| 1 | ¿Cuánta corriente da la salida de 5 V (PH2.0) de la 7B? ¿Basta para la DevKitC con WiFi (~100 mA, picos de ~300 mA)? **Con el UPS (2026-12-16) la pregunta pasa a ser:** ¿da el JL-1P los ~0,5 A de media y ~0,7 A de pico del panel sin bajar de ~4,8 V? (estimado ~0,8–1 A) | Medición en serie en la salida del UPS | Alimentación (2.4) |
| 2 | ~~¿Qué GPIO lleva el conector de sensor?~~ **Resuelta (2026-12-12):** el conector GPIO de la 7B lleva el **GP6** | Placa | Protocolo I2C (3.3) |
| 3 | ~~¿El zumbador es pasivo o activo?~~ **Resuelta (2026-12-07):** pasivo | Prueba | Sonidos (4.5) |
| 4 | ¿La 18650 de 2500 mAh carga bien con el CS8501 (Waveshare recomienda < 2000 mAh)? **Con el UPS (2026-12-16):** la carga la hace el cargador del JL-1P (U1, ~1 A estimado); comprobar que la celda no se calienta y que el cargador corta a 4,2 V | Carga completa vigilando la temperatura | Alimentación (2.4) |
| 5 | ¿Encoders a la derecha o debajo de la pantalla? | Maqueta impresa | Caja (2.5) |

### Decisiones tomadas

| Fecha | Decisión | Motivo |
| :--- | :--- | :--- |
| 2026-11-08 | **Pantalla principal: Waveshare ESP32-S3-Touch-LCD-7B, con táctil** (7" IPS 1024×600, ESP32-S3 N16R8), comprada en la tienda oficial de Waveshare | Requisito de **leer sin gafas**: peso, tiempo y ratio con la misma importancia y dígitos de ~25 mm, más una gráfica amplia. Frente al modelo sin "B": más resolución, **brillo regulable**, **lectura de la batería integrada**, **salida de 5 V** para el coprocesador, solo 0x24 y 0x5D ocupadas en el I2C y menos consumo (350 frente a 450 mA). Su brillo es menor (235 frente a 345 cd/m²), suficiente en interior. |
| 2026-11-08 | **Coprocesador: ESP32-S3-DevKitC-1 N8R8** (la que ya estaba disponible) por I2C, como esclavo en 0x42, para encoders, PT100, zumbador, WiFi/Home Assistant y almacenamiento | La pantalla RGB ocupa casi todos los GPIO de la S3 de la placa de 7". Un expansor I2C no da SPI para el MAX31865 ni lee bien los encoders sin línea de interrupción. La DevKitC tiene más de 30 GPIO, **PCNT** (encoders por hardware), dos núcleos, SPI y su propia radio: **el WiFi sale de la S3 de la pantalla**. Se monta sin soldar, ya está disponible y comparte ecosistema (Arduino-ESP32) con la placa de 7". El XIAO ESP32-S3 queda como alternativa compacta (requiere soldar los pads de detrás). El XIAO ESP32-C3 se descarta: 11 pines, sin PCNT y un solo núcleo. |
| 2026-11-08 | **Home Assistant por MQTT con autodescubrimiento**, desde el coprocesador | Integración estándar y local; aislada de la pantalla y del BLE. ESPHome no sirve porque no puede ser esclavo I2C. |
| 2026-11-08 | **Temperatura con sonda PT100 de 3 hilos, 2 × 100 mm, con cable + MAX31865 estándar (430 Ω)** | Barato (10–18 USD) y preciso (±0.5 °C según el módulo; mejor tras calibrar). La vaina de 2 mm da la respuesta más rápida (~1–2 s) y los 100 mm dejan la unión con el cable fuera del líquido. El MAX31865 que se encuentra habitualmente trae la resistencia de 430 Ω (PT100); a 3 hilos compensa el cable, así que la PT100 rinde igual que una PT1000. El infrarrojo mide solo la superficie y lo falsea el vapor; la boya inalámbrica queda como fase 9. |
| 2026-11-08 | **Publicar la temperatura en formatos que las apps ya entienden** ("Decent Temp" para Decaid; perfil compatible con Beanconqueror) | Devolver valor a la comunidad sin exigir cambios en esas apps. |
| 2026-11-22 | **Dibujo de LVGL en SRAM interna** (buffer de 1024 × 30 px y un solo framebuffer), en vez del modo antiparpadeo 3 de Waveshare | Medido en `ui_test_01`: dibujar en la PSRAM costaba 75–120 ms por refresco; en SRAM, ~30 ms, sin parpadeo ni tearing visibles. Crear el panel en el núcleo 0 se probó y se descartó porque producía mucho parpadeo. |
| 2026-11-22 | **Números grandes con Bebas Neue** (OFL), dibujados **dígito a dígito**; **avisos con un marco de color** en vez del fondo completo; **gráfica en un `lv_canvas` propio** | Con Bebas Neue, los tres números caben en una fila a ~21 mm (o el peso a ~34 mm en el layout B) y el usuario los lee sin gafas. Dibujar por dígitos, el marco y el canvas incremental reducen los píxeles por refresco de 150.000 a ~60.000, y la latencia del peso queda en ~30 ms. |
| 2026-11-22 | **Se confirma el coprocesador** (se valoró hacerlo todo con la placa de 7" y se descarta) | La CPU de la 7B aguantaría la PT100 y los mandos, pero solo deja libres el I2C y el GPIO 6: el MAX31865 (SPI) obligaría a un apaño con la ranura microSD o a cambiar a termopar. Además, el WiFi para Home Assistant no cabe con holgura junto al BLE en los 92 KB de RAM interna libres. El usuario quiere un panel completo y único para los amantes del café, con Home Assistant incluido. |
| 2026-11-22 | **Tres modos de uso: ESPRESSO, POUR OVER y WENDOUGEE, más AJUSTES** (menú con botones grandes) | Petición del usuario. WENDOUGEE es el puente integrado (adelanta la fase 8): el panel se anuncia como BooKoo y muestra la preparación mientras la máquina la controla. En ESPRESSO y POUR OVER el anuncio BooKoo se apaga. Implementado en `firmware/dot_panel` v0.1.0. |
| 2026-12-14 | **Cuatro modos: ESPRESSO, POUR OVER, AEROPRESS y WENDOUGEE**, con las guías del núcleo (`core::PourGuide` y `core::EspGuide`, las mismas del OLED). Al acabar un pour-over, la ratio grande es la de la receta (agua vertida / café) | Las guías ya estaban probadas en el OLED; el panel solo las dibuja. La ratio agua / café es la que se compara con la receta (1:18), no la de la bebida. Una preparación sin agua vertida (server quitado, tara a destiempo) no se guarda: se vio una con -267,5 g de agua. |
| 2026-12-16 | **Tensión de la batería medida por el coprocesador:** divisor 100 kΩ / 100 kΩ con 100 nF soldado en los pads "电池输出 +/−" del UPS JL-1P, al **GPIO 9** (ADC1) de la DevKitC (sustituye a la lectura por el expansor de la 7B) | Con el UPS, el conector de batería de la 7B queda sin usar y su expansor no ve la celda; conectarla ahí la pondría en paralelo con el cargador CS8501. El ADC2 no funciona con el WiFi, y del ADC1 solo quedaban libres el 8 y el 9. El − de la batería y el de la salida son el mismo nodo (medido), así que el divisor va entero en los pads del UPS y solo sale un cable. |
| 2026-12-17 | **Desarrollo inalámbrico del coprocesador por WiFi** (consola TCP y subida ArduinoOTA). **Antes de grabar su flash, el coprocesador suelta el esclavo I2C** hasta reiniciarse | Con la caja cerrada no hay USB, y hacen falta muchas iteraciones rápidas. Grabar la flash con el esclavo activo bloqueaba el maestro I2C del panel (táctil y pantalla incluidos) hasta reiniciarlo. Se descartó por pruebas: no era el reinicio en sí (sin subida, el panel se recupera), ni la WiFi al arrancar, ni la masa del I2C por GPIO (aunque conviene pasarla a un GND físico). |
| 2026-12-17 | **Refresco de LVGL cada 10 ms y caudal por dígitos** | Latencia del peso de ~55 a 25–32 ms de media, sin rayas ni parpadeo. |
| 2026-12-17 | **Captura de pantalla por WiFi a través del coprocesador** (orden `P`, RLE, `tools/captura.ps1`), en vez de guardarla en la flash del panel y bajarla en el modo de actualización, o de encender la WiFi del panel junto al BLE | Captura el estado real con las básculas conectadas y en un solo paso. Encender la WiFi con BLE necesitaría ~40–50 KB de RAM interna, con solo ~59 KB libres. |
| 2026-11-22 | **Actualización OTA por BLE para los dos micros**, desde una página web con Web Bluetooth (Chrome en PC o Android) | Petición del usuario. No requiere app ni credenciales WiFi. Ambos ESP32-S3 tienen radio BLE y tablas de particiones con dos ranuras de aplicación (OTA). En la placa de 7", un "modo actualización" corta la Dot y la máquina durante la carga. Pendiente de implementar. |
| 2026-11-23 | **Con la Dot: MTU 247 negociado tras suscribirse, lectura de varias tramas por notificación, sin secuencia de inicio, un sondeo de batería cada 25 s y tara solo por software** (sustituye al trato heredado de de1app: 12 comandos de inicio, sondeo cada 10 s y tara física) | La Dot envía una notificación cada 100 ms desde una cola; con MTU 23 cada respuesta o aviso de batería añadía 100 ms de retraso permanente, hasta ~2,4 s. Con MTU grande la Dot junta tramas y la vacía: retraso medido ~0,1 s estable. Detalle, mediciones y método en [`docs/DOT_COLA_BLE.md`](docs/DOT_COLA_BLE.md). |
| 2026-11-22 | **Pool de memoria de LVGL (128 KB) en PSRAM** (`LV_MEM_POOL_ALLOC` en `lv_conf.h`) | Con el pool en la RAM interna, NimBLE no arrancaba por falta de memoria. En PSRAM quedan ~105 KB internos libres con el BLE activo, y el refresco no empeora (12–30 ms). |
| 2026-11-08 | **Interfaz con LVGL** (sustituye a U8g2 + LovyanGFX) | Con 1024×600 y táctil, LVGL da fuentes grandes, gráficas y botones listos; es lo que usan los ejemplos oficiales de la placa. |
| 2026-11-08 | **Conector GX16 de 3 pines** para la sonda, **interruptor basculante** de ≥ 3 A y **kit de cables PH2.0** | GX16: robusto y con buenos contactos (en una PT100 unas décimas de ohmio ya se notan). Basculante: los deslizantes pequeños solo aguantan 0.5 A. PH2.0: el conector de batería, I2C, 5 V y sensor de la placa. |
| 2026-11-08 | **Insertos roscados de latón** en la caja impresa, colocados con el **soldador Aneng SL108** con punta para insertos | Roscas metálicas que aguantan abrir la caja muchas veces (para cambiar la batería o hacer ajustes). |
| 2026-11-07 | **Dos encoders**: "Ajustes" y "Acción" (ahora conectados al coprocesador) | La tara y el timer quedan a un clic durante la extracción, sin navegar por menús, incluso con las manos mojadas. |
| 2026-11-07 | **Zumbador: el módulo piezo del kit Arduino** (ahora en el coprocesador) | Ya está en la caja. |
| 2026-11-07 | **Caja impresa en 3D** en la **Creality K1 Max**, en **PETG** | Impresora cerrada: PETG sin problemas (y ABS si hiciera falta). |
| 2026-11-08 | **Batería 18650 de 2500 mAh intercambiable:** una en una caja empotrable con tapa para 1 × 18650 (conectada a la placa de 7") y otra de repuesto en un cargador externo | Autonomía práctica ilimitada cambiando la celda en segundos, sin los riesgos del paralelo (celdas emparejadas, igualar tensiones, carga de ~9–10 h). |

**Decisiones sustituidas** (se conservan como historial):

| Fecha | Decisión original | Sustituida el | Por qué |
| :--- | :--- | :--- | :--- |
| 2026-11-07 | Placa ESP32-S3-DevKitC-1 (WROOM-1 N8R8, v1.1) como **placa principal** con las pantallas | 2026-11-08 | La placa de 7" trae su propia ESP32-S3. La DevKitC se reutiliza como **coprocesador**. |
| 2026-11-08 | Coprocesador Raspberry Pi Pico 2 W (PIO para los encoders, WiFi propio) | 2026-11-08 | El usuario ya tiene placas ESP32. La DevKitC N8R8 hace lo mismo (PCNT en lugar de PIO), sin comprar nada, sin soldar y en el mismo ecosistema que la placa de 7". |
| 2026-11-07 | Cuatro pantallas: OLED 2.42" (peso), OLED 1.54" (tiempo y ratio), OLED 1.3" (modo), TFT 1.47" (curva) | 2026-11-08 | No cumplían el requisito de leer sin gafas: la 1.3", la 1.54" y la TFT de 1.47" dan textos de 2–6 mm, y tres datos principales en grande más una gráfica no cabían. |
| 2026-11-07 | TP4056 + Schottky + divisor para la batería | 2026-11-08 | La placa de 7" integra el cargador (CS8501) y el elevador a 5 V. |
| 2026-11-08 | Sonda PT1000 + MAX31865 en versión PT1000 (4.3 kΩ) | 2026-11-08 | El módulo MAX31865 disponible trae la resistencia de 430 Ω (PT100). La PT100 a 3 hilos rinde igual y evita cambiar resistencias SMD o buscar un módulo especial. |
| 2026-11-08 | Dos 18650 en paralelo (5000 mAh) | 2026-11-08 | Se prefirió una celda intercambiable con repuesto: más simple y seguro. |
| 2026-11-08 | Avisos por **color de fondo** de toda la pantalla | 2026-11-22 | Repintar la pantalla completa cuesta 200–250 ms y retrasa el peso justo cuando más importa (al acercarse al objetivo). Se sustituye por un marco de 14 px. |
| 2026-11-08 | Gráfica con `lv_chart` | 2026-11-22 | Se redibuja entera en cada punto. Se sustituye por un `lv_canvas` que dibuja solo el segmento nuevo. |
| 2026-11-08 | Placa Waveshare ESP32-S3-Touch-LCD-7 (sin "B", 800×480), de un revendedor | 2026-11-08 | Se compró la **7B** en la tienda oficial: más resolución, brillo regulable, medición de batería, salida de 5 V para el coprocesador, menos direcciones I2C ocupadas y menos consumo. |

---

## 7. Riesgos

| Riesgo | Mitigación |
| :--- | :--- |
| Desplazamiento o parpadeo de la imagen RGB por la competencia por la PSRAM | Bounce buffers; WiFi fuera de la S3; sin escrituras en la flash de la S3 durante el uso. Criterio explícito en la fase 1. |
| Choque de direcciones I2C con el táctil y el expansor | El coprocesador usa 0x42; en la 7B solo están ocupadas 0x24 y 0x5D. Se confirma con un escáner I2C en la fase 0. |
| Pérdida de pasos de los encoders | Conteo por hardware (PCNT) en el coprocesador; pasos acumulados hasta que la placa de 7" los lee. |
| Un esclavo I2C que se queda mudo a mitad de una lectura (grabando la flash, cuelgue) bloquea el maestro del panel, y con él el táctil y la pantalla | El coprocesador suelta el bus antes de cualquier grabación (3.3). Si un cuelgue lo provoca igualmente, solo lo arregla reiniciar el panel. Mejora posible: que el panel detecte el bloqueo y reinicie su periférico I2C a bajo nivel. |
| Respuesta lenta del esclavo I2C del ESP32 mientras el WiFi está activo | Bloque de estado precargado con `slaveWrite`; la tarea de tiempo real en el núcleo 1 y el WiFi en el 0. Se mide en la fase 0. |
| Corriente insuficiente para el coprocesador desde la salida de 5 V de la placa | Medir en la fase 0. Si no basta, alimentarlo desde el conector de batería con un pequeño elevador a 5 V, o reducir su consumo (WiFi en modem-sleep). |
| Autonomía corta (~3.5–4 h activas por celda) | Batería intercambiable con repuesto cargado; brillo regulable, atenuado, apagado y reposo profundo; envíos a Home Assistant por lotes. |
| Conector de batería HY2.0 en lugar de PH2.0 | Mismo paso de 2.0 mm, normalmente compatibles; la placa trae sus propios cables. Verificar el encaje y la **polaridad** antes de conectar. |
| Brillo de 235 cd/m² escaso con luz fuerte | Ubicar el panel sin luz solar directa; brillo al máximo durante la preparación. |
| La celda de 2500 mAh excede la recomendación de Waveshare (< 2000 mAh) | Verificar la carga en la fase 0; si da problemas, usar una celda de ≤ 2000 mAh. |
| La Dot solo acepta una conexión | Opción de liberar la báscula; la fase 8 lo resuelve integrando el puente. |
| Comprar una sonda PT1000 para un MAX31865 de 430 Ω (o al revés) | Sonda **PT100** de 3 hilos con el MAX31865 estándar (430 Ω); verificar ambos al recibirlos (fase 0). |
| Higiene de la sonda en contacto con alimentos | Vaina de acero inox 316, conector de quita y pon para lavarla, cable de silicona apto para alimentos. |
| El calor y el vapor de la máquina deforman la caja | PETG o ABS; ubicarla lejos de la salida de vapor. |
| Batería de litio junto a una fuente de calor | Portapilas ventilado, cargador con protección y nunca encima de la máquina. |
| Recibir la variante sin táctil | Verificar al recibirla que sea la versión con táctil (Touch-LCD-7B). |

---

## 8. Referencias

- Placa de 7" (7B): <https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-7B>
- ESP32-S3-DevKitC-1 (coprocesador): <https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-devkitc-1/> · ESP32Encoder (PCNT): <https://github.com/madhephaestus/ESP32Encoder>
- Driver de la Dot en de1app: <https://github.com/decentespresso/de1app/pull/345>
- Driver de la Dot en Beanconqueror: <https://github.com/graphefruit/Beanconqueror/blob/develop/src/classes/devices/timemoreDotScale.ts>
- Puente BLE (origen del driver reutilizado): <https://github.com/jcallano/BLE-_Scale_Translator_Bridge__Wendougee_E-Bar>
- LVGL: <https://lvgl.io/> · ESP32_Display_Panel: <https://github.com/esp-arduino-libs/ESP32_Display_Panel> · NimBLE-Arduino: <https://github.com/h2zero/NimBLE-Arduino>
- MAX31865 + PT1000/PT100 (tutorial DigiKey): <https://www.digikey.ca/fr/maker/tutorials/2021/getting-started-with-high-precision-temperature-sensing-using-a-max31865-and-pt1000> · Biblioteca: <https://github.com/adafruit/Adafruit_MAX31865>
- Home Assistant, MQTT Discovery: <https://www.home-assistant.io/integrations/mqtt/#mqtt-discovery> · ArduinoHA: <https://github.com/dawidchyrzynski/arduino-home-assistant>
- Termómetros BLE soportados por Beanconqueror: <https://github.com/graphefruit/Beanconqueror/tree/develop/src/classes/devices>
- Sensor "Decent Temp" en Decaid: <https://github.com/decentespresso/decaid/blob/main/lib/src/models/device/impl/decent_temp/temperature.dart>
- Básculas abiertas de referencia: CaffePeso <https://www.home-barista.com/repairs/caffepeso-open-source-espresso-scale-t103525.html> · beeb/coffee-scale-app <https://github.com/beeb/coffee-scale-app>
