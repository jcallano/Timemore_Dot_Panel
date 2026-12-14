# dot_panel: firmware de la placa de 7"

Firmware de la Waveshare ESP32-S3-Touch-LCD-7B:
- interfaz con LVGL 8.4;
- conexión BLE con la Timemore Dot;
- puente BooKoo para la Wendougee.

Habla por I2C con el [coprocesador](../copro), que lleva los encoders, el zumbador y la sonda PT100.

**Versión 0.1.0, en desarrollo.** Probado en hardware con la Dot real, con la báscula simulada y con una ESP32 que imita a la Wendougee. Falta la prueba con la Wendougee real.

| Modo | Qué hace |
| :--- | :--- |
| **ESPRESSO** | Guiado: dosificador, granos, vaso del molino, café molido, puck, taza, shot y resumen |
| **POUR OVER** | Guiado: vaso, granos, server, V60, café molido, bloom, vertidos, drawdown, yield y resumen |
| **AEROPRESS** | Guiado: igual que el espresso hasta el café molido; después, tu taza, AeroPress, agua, infusión, prensado, bebida y resumen |
| **WENDOUGEE** | Puente: el panel se anuncia como `BOOKOO_SC_U XXXXXX` y pasa el peso de la Dot a la cafetera |

Las guías son las del [núcleo común](https://github.com/jcallano/Timemore_Dot_Core), las mismas que usa el [Timemore Dot OLED](https://github.com/jcallano/Timemore_Dot_OLED).

- **Uso:** [manual](../../MANUAL.md).
- **Compilación, conexiones, arquitectura y consola serie:** [documentación técnica](../../docs/TECNICO.md).

**Para compilar:**
- core esp32 3.3.12;
- LVGL 8.4.0, con [`firmware/lv_conf.h`](../lv_conf.h) copiado junto a la carpeta de la biblioteca;
- NimBLE-Arduino 2.5.2;
- FQBN `esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB,CDCOnBoot=default,UploadSpeed=230400`.

La consola va a 921600 baudios.
