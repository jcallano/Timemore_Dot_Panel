# Timemore Dot Panel

Panel de control de código abierto para la báscula **Timemore Black Mirror Dot**, que no tiene pantalla. En una pantalla táctil de 7" muestra **peso, tiempo y ratio en grande** (legibles sin gafas), junto con el caudal, la **temperatura del líquido** (sonda PT100) y la curva de la preparación. Se maneja con dos encoders y la pantalla táctil, funciona con batería y no necesita app ni cuenta.

<img src="hardware/caja/renders/caja_frente.png" width="420" alt="Caja del panel: pantalla de 7 pulgadas inclinada y dos perillas debajo">

**Estado: en desarrollo.** Es el hermano grande de [Timemore_Dot_OLED](https://github.com/jcallano/Timemore_Dot_OLED), que ya está terminado: hace lo mismo y añade temperatura y mejor visualización. El estado de cada fase está en [`SPEC.md`](SPEC.md).

## Familia de proyectos

| Repo | Qué es |
| :--- | :--- |
| [Timemore_Dot_OLED](https://github.com/jcallano/Timemore_Dot_OLED) | Display con OLED de 2,42" y un encoder. Terminado y documentado |
| **Timemore_Dot_Panel** (este) | Pantalla táctil de 7", dos encoders, coprocesador con PT100, WiFi y almacenamiento |
| [Timemore_Dot_Core](https://github.com/jcallano/Timemore_Dot_Core) | Núcleo común de los dos: protocolos BLE (Dot, BooKoo, DiFluid R2), caudal, guías de pour-over, espresso y AeroPress, batería y temperatura |
| [BLE Scale Translator Bridge](https://github.com/jcallano/BLE-_Scale_Translator_Bridge__Wendougee_E-Bar) | El puente original: la Dot vista como una BooKoo por las cafeteras Wendougee |

El panel y el OLED llevan una copia del núcleo en `firmware/*/src/core`, que se actualiza con `tools/sync_core.ps1`. Los cambios del núcleo se hacen en su propio repo.

## Hardware

- **Waveshare ESP32-S3-Touch-LCD-7B** (1024×600, táctil): interfaz y BLE con la báscula.
- **ESP32-S3-DevKitC-1** como coprocesador por I2C: encoders, zumbador, LED, PT100 (MAX31865), WiFi y Home Assistant, y almacenamiento.
- **Módulo UPS JL-1P** con una 18650, interruptor y USB-C de carga.
- Sin PCB a medida: solo módulos estándar y cables.

La lista de materiales y las conexiones están en [`SPEC.md`](SPEC.md) (sección 2).

## Documentación

| Documento | Para qué |
| :--- | :--- |
| [`MANUAL.md`](MANUAL.md) | **Manual de uso**, con capturas: controles, pantalla, modos guiados, recetas y ajustes |
| [`docs/TECNICO.md`](docs/TECNICO.md) | Montaje, conexiones, compilación, arquitectura y consolas serie |
| [`SPEC.md`](SPEC.md) | Especificación, fases y decisiones tomadas |

<table>
<tr>
<td><img src="docs/img/pantallas/e06_shot.png" width="260" alt="Shot de espresso en marcha"></td>
<td><img src="docs/img/pantallas/p05_resumen.png" width="260" alt="Resumen de un pour-over"></td>
<td><img src="docs/img/pantallas/a03_infusion.png" width="260" alt="AeroPress en infusión"></td>
</tr>
</table>

## Contenido

| Carpeta | Qué hay |
| :--- | :--- |
| [`firmware/dot_panel`](firmware/dot_panel/README.md) | Firmware de la pantalla de 7" (LVGL 8.4) |
| `firmware/copro` | Firmware del coprocesador |
| `firmware/lv_conf.h` | Configuración de LVGL con la que se compila (ver [`docs/TECNICO.md`](docs/TECNICO.md) 2.2) |
| [`hardware/caja`](hardware/caja/README.md) | Caja para imprimir en 3D: generador de FreeCAD, STL, renders y perfiles de Creality Print |
| [`docs`](docs) | Documentación técnica, protocolo I2C entre las dos placas, actualización por BLE, cola BLE de la Dot y capturas de pantalla |
| `tools` | Scripts de apoyo: sincronizar el núcleo, volcar la pantalla y simular una cafetera |

## In English

An open-source 7" touch display for the **Timemore Black Mirror Dot** scale: large weight, time and ratio readable without glasses, flow rate, liquid temperature (PT100 probe) and the brew curve, with two rotary knobs, battery powered and no app or account. It is the big sibling of [Timemore_Dot_OLED](https://github.com/jcallano/Timemore_Dot_OLED) and shares its core logic through [Timemore_Dot_Core](https://github.com/jcallano/Timemore_Dot_Core). Work in progress; the documentation is in Spanish.

## Licencia

[Creative Commons Reconocimiento 3.0 (CC BY 3.0)](https://creativecommons.org/licenses/by/3.0/): puedes usarlo, modificarlo y compartirlo, incluso para venderlo, siempre que **cites la fuente**:

> Basado en "Timemore_Dot_Panel" de jcallano (https://github.com/jcallano/Timemore_Dot_Panel), licencia CC BY 3.0.

El código de terceros (drivers de Waveshare y Espressif, fuente Bebas Neue) conserva su licencia. Detalles en [`LICENSE`](./LICENSE).

Proyecto personal e independiente, sin relación con Timemore, BooKoo, DiFluid, Waveshare ni Wendougee. Sus nombres se usan solo para indicar con qué equipos es compatible.
