# Caja v1 del Timemore Dot Panel

| Frente | Trasera |
| :---: | :---: |
| <img src="renders/caja_frente.png" width="400" alt="Caja de frente: pantalla de 7 pulgadas y dos perillas debajo"> | <img src="renders/caja_trasera.png" width="400" alt="Trasera: USB-C de carga, interruptor, dos GX16, zumbador y USB-C del coprocesador"> |
| **Interior (cuerpo transparente)** | **Explosionada** |
| <img src="renders/caja_interior.png" width="400" alt="Interior: 7B con sus pisadores, encoders, UPS, DevKitC, MAX31865 y NAU7802 en la base"> | <img src="renders/caja_explosionada.png" width="400" alt="Cuerpo levantado sobre la base con la electrónica"> |

## Archivos

| Archivo | Qué es |
| :--- | :--- |
| `caja.py` | Generador paramétrico. Todas las medidas están arriba, en variables |
| `caja_frente.stl` | Frente: ventana, cristal, encoders y pisadores |
| `caja_cuerpo.stl` | Cuerpo: laterales, techo y trasera |
| `caja_base.stl` | Base con la electrónica |
| `caja_pisador.stl` | Pisador del cristal (se imprimen 4) |
| `render_caja.py` | Renders `renders/caja_*.png` |
| `ref/` | Modelos de los componentes, fuera del repo: STEP de la 7B (Waveshare), EC11 y STL del UPS JL-1P (del repo del OLED); en `ref/adafruit/`, el STEP del NAU7802 Rev C (repo Adafruit_CAD_Parts) y el `.brd` del MAX31865 (repo Adafruit-MAX31865-PCB), del que salen sus medidas |

Comandos:

- **Generar los STL:** `"C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe" caja.py` (unos 5 minutos). Al terminar comprueba los choques con los modelos de los componentes y que el frente, con la 7B y los encoders, entra en el cuerpo sin tocarlo (`peor: 0.x mm3`).
- **Documentos de FreeCAD:** `"C:\Program Files\FreeCAD 1.1\bin\freecad.exe" documento_caja.py` guarda `caja.FCStd` (las piezas que se imprimen, con colores) y `caja_ensamble.FCStd` (las piezas con los componentes en su sitio, en grupos; 26 MB por el STEP de la 7B, fuera del repo). Son sólidos fijos: las medidas se cambian en `caja.py`.
- **Renders:** `"C:\Program Files\FreeCAD 1.1\bin\freecad.exe" render_caja.py`, con la interfaz gráfica.

La maqueta del frente (`maqueta_frente.py`) queda como referencia.

## Diseño

- **Forma:** cuña de 205 × 125 × 169 mm (15 mm más de fondo que la primera versión, para la placa de rieles y para cablear con holgura).
  - El frente va inclinado 20° y mide 180 mm a lo largo de la pendiente.
  - Las aristas exteriores van redondeadas con R6 y las paredes miden 2,6 mm.
- **Frente** (pieza propia, cortada 9 mm por detrás de la cara vista): la ventana del área visible, el cajeado del cristal (holgura de 0,4 mm por lado), los agujeros M7 de los encoders y 4 torretas con inserto M3 para los pisadores. La 7B, los pisadores y los encoders se montan en él en la mesa, boca abajo.
  - Arriba, dos **ganchos** que suben a dos ranuras colgadas del techo del cuerpo.
  - Abajo, dos **pestañas** que quedan bajo las torretas delanteras del cuerpo: las atrapan los tornillos de la base.
  - Labios de centrado en los laterales.
- **Cuerpo:** laterales, techo y trasera, con todos los conectores y etiquetas grabadas.
- **Base:** bandeja de 8 mm con el redondeo inferior.
  - Labio de centrado en los laterales y la trasera.
  - 4 columnas con tornillo desde abajo a insertos M3 del cuerpo: M3 × 16 delante (pasan por la pestaña del frente) y M3 × 14 detrás.
  - Cajeados para las patas de goma.
  - **UPS JL-1P:** 4 torretas de 23 mm con inserto M2.5. Su USB-C queda dentro: se carga por el USB-C de panel de la trasera, soldado a su entrada.
  - **DevKitC:** sobre un nervio central de 36 mm (los dupont van por debajo y tienen sitio para doblarse hacia arriba), con un tope con ranura delante y paso de brida. Sus USB-C quedan en la trasera.
  - **MAX31865 y NAU7802** (los de Adafruit): sobre torres de 10 mm (Ø8 con cono de refuerzo en la raíz y punta de Ø5,5) con M2.5 rosca chapa en sus agujeros de Ø2,5, con las borneras hacia la trasera y sitio delante de ellas para doblar los cables.
    - El MAX31865 solo tiene dos agujeros, del lado de las borneras: por el lado de los pines apoya en un nervio continuo con reborde y dos cartelas.
    - Entre los dos quedan 12 mm para el cable STEMMA QT del NAU7802.
  - **Placa de rieles** (perforada de 4 × 6 cm con 3,3 V, 5 V y GND): plana en el centro de la base, sobre 4 postes de 8 mm con agujero piloto para M2 rosca chapa. Debajo caben las soldaduras y alrededor queda sitio para meter los dupont.
- **Pisadores:** aprietan el borde del cristal de la 7B (1 mm de grueso, fuera del marco del LCD) con una espuma de 1 mm.
- **Trasera, vista desde detrás, de izquierda a derecha:**
  - USB-C de la DevKitC ("COPRO");
  - USB-C de carga ("CARGA"): hembra de panel a presión, de 2 hilos, soldada a la entrada del UPS;
  - rejilla del zumbador. Por dentro, el módulo Keyes (21 × 29,5 mm) va en vertical con el conector arriba: el zumbador entra en un aro de Ø12,4 apoyado en la pared y la placa se atornilla a dos postes con M2.5 rosca chapa;
  - GX16 de la célula ("CELDA");
  - GX16 de la PT100 ("PT100");
  - interruptor ON/OFF, basculante mini a presión.

El interruptor y el USB-C de carga van a presión: la pared se rebaja por dentro a 1,6 mm alrededor de sus huecos para que agarren las pestañas. La 7B no tiene USB por fuera: se actualiza por BLE y, para recuperarla, se abre la caja.

## Antes de imprimir: medir con las piezas reales

Las variables están arriba en `caja.py`.

| Pieza | Variable | Valor puesto |
| :--- | :--- | :--- |
| Interruptor basculante | `SWITCH`, `SWITCH_FLANGE` | Medido: cuerpo 10 × 15, marco 11 × 16, 17 mm de fondo; hueco 10,2 × 15,2 |
| USB-C de carga de panel | `CHARGE`, `CHARGE_FLANGE` | Medido: cuerpo 14 × 6, brida 16 × 10, 15 mm de fondo; hueco 14,2 × 6,2 |
| Grosor de panel que admiten sus pestañas | `CLIP_WALL` | 1,6 mm |
| DevKitC (largo, ancho, posición de los USB-C) | `DK_LEN`, `DK_WID`, `DK_USB_CUT` | 69 × 25,4 mm, hueco de 26 × 8 mm |
| MAX31865 y NAU7802 (si no son los de Adafruit) | `MAX_SIZE`, `MAX_HOLES`, `NAU_SIZE`, `NAU_HOLES` | 25,4 × 27,94 con 2 agujeros y 25,4 × 22,86 con 4 |
| Placa de rieles (tamaño y agujeros) | `RAILS`, `RAILS_HOLE_IN` | 60 × 40 mm, agujeros a 2 mm de los bordes |
| Rosca de los EC11 | `ENC_HOLE` | Ø7,4 |
| Módulo del zumbador (agujeros desde el borde del conector) | `BUZ_HOLE_IN` | 3,5 mm (placa, agujeros y alto ya medidos) |

**Orientación de la 7B:** se ha supuesto que, vista de frente, sus USB-C quedan a la derecha y la fila de conectores HY2.0 a la izquierda (como en el STEP). Comprobarlo con la placa.

## Impresión (PETG o ABS)

**ABS en la K1 Max:** en `laminado/` están el perfil de filamento `CR-ABS caja Dot` y el de proceso `caja Dot ABS`. Se cargan en Creality Print con Archivo → Importar → Importar configuraciones. El filamento compensa la contracción con 99,4 % (si no, el cristal no entra en su cajeado). Si una pieza de prueba sale grande o pequeña, ajústalo en Filamento → Contracción. El proceso usa 6 perímetros, para que las paredes de 2,6 mm salgan macizas, 30 % de giroide y brim de 8 mm. Hay que imprimir con la tapa cerrada y el ventilador trasero apagado.

- **Frente:** **boca abajo**, con la cara vista sobre la cama: la ventana sale lisa y sin soportes. Los dedos de los ganchos vuelan 4 mm (sin soporte).
- **Cuerpo:** con el **techo sobre la cama**, sin soportes.
- **Base:** plana, con el suelo sobre la cama. El redondeo de R6 del borde inferior empieza en la cama: si las primeras capas se descuelgan, usa un brim.
- **Pisadores:** planos.

## Montaje

1. **Insertos con el soldador:**
   - M3 × 5 × Ø4,2 en las 4 torretas de los pisadores y en las 4 del cierre;
   - M2.5 × 3 × Ø3,5 en las 4 del UPS.
2. **Frente (en la mesa, boca abajo):**
   - la 7B en su cajeado, con el cristal hacia la ventana;
   - los 4 pisadores con una tira de espuma de 1 mm bajo el pie, con M3 × 8;
   - los encoders con su tuerca.
3. **Trasera:** los GX16, el interruptor, el módulo del zumbador (2 × M2.5 × 6 rosca chapa) y el USB-C de carga, con sus cables soldados a la entrada del UPS.
4. **Base:**
   - el UPS (M2.5 × 6);
   - la DevKitC en su tope y su nervio, con una brida;
   - el MAX31865 (2 × M2.5 × 6 rosca chapa) y el NAU7802 (4 × M2.5 × 6 rosca chapa);
   - la placa de rieles con 4 tornillos M2 × 6 rosca chapa.
5. **Frente al cuerpo** (el cuerpo boca abajo, sin la base): conecta los cables de la 7B y los encoders, mete el frente desplazado unos 4,5 mm hacia la base, empújalo hacia dentro y deslízalo 4,5 mm hacia el techo, paralelo a la cara, hasta que los ganchos entren en las ranuras.
6. **Base:** deja coca suficiente en los cables para abrir la caja con la base al lado. Pon la base y atorníllala desde abajo: los dos tornillos delanteros pasan por las pestañas del frente y lo dejan fijo.
