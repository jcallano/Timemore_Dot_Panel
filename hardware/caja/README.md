# Caja v1 del Timemore Dot Panel

| Frente | Trasera |
| :---: | :---: |
| <img src="renders/caja_frente.png" width="400" alt="Caja de frente: pantalla de 7 pulgadas y dos perillas debajo"> | <img src="renders/caja_trasera.png" width="400" alt="Trasera: USB-C de carga, interruptor, dos GX16, zumbador y dos USB-C de programación"> |
| **Interior (cuerpo transparente)** | **Explosionada** |
| <img src="renders/caja_interior.png" width="400" alt="Interior: 7B con sus pisadores, encoders, UPS, DevKitC, MAX31865 y NAU7802 en la base"> | <img src="renders/caja_explosionada.png" width="400" alt="Cuerpo levantado sobre la base con la electrónica"> |

## Archivos

| Archivo | Qué es |
| :--- | :--- |
| `caja.py` | Generador paramétrico. Todas las medidas están arriba, en variables |
| `caja_cuerpo.stl` | Cuerpo de la caja |
| `caja_base.stl` | Base con la electrónica |
| `caja_pisador.stl` | Pisador del cristal (se imprimen 4) |
| `render_caja.py` | Renders `renders/caja_*.png` |
| `ref/` | Modelos de los componentes, fuera del repo: STEP de la 7B (Waveshare), EC11 y STL del UPS JL-1P (del repo del OLED) |

Comandos:

- **Generar los STL:** `"C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe" caja.py` (unos 5 minutos). Al terminar comprueba los choques con los modelos de los componentes (`peor: 0.4 mm3`).
- **Documentos de FreeCAD:** `"C:\Program Files\FreeCAD 1.1\bin\freecad.exe" documento_caja.py` guarda `caja.FCStd` (las piezas que se imprimen, con colores) y `caja_ensamble.FCStd` (las piezas con los componentes en su sitio, en grupos; 26 MB por el STEP de la 7B, fuera del repo). Son sólidos fijos: las medidas se cambian en `caja.py`.
- **Renders:** `"C:\Program Files\FreeCAD 1.1\bin\freecad.exe" render_caja.py`, con la interfaz gráfica.

La maqueta del frente (`maqueta_frente.py`) queda como referencia.

## Diseño

- **Forma:** cuña de 205 × 110 × 169 mm.
  - El frente va inclinado 20° y mide 180 mm a lo largo de la pendiente.
  - Las aristas exteriores van redondeadas con R6 y las paredes miden 2,6 mm.
- **Cuerpo:** frente, laterales, techo y trasera.
  - En el frente: la ventana del área visible, el cajeado del cristal (holgura de 0,4 mm por lado), los agujeros M7 de los encoders y 4 torretas con inserto M3 para los pisadores.
  - En la trasera, todos los conectores, con etiquetas grabadas.
- **Base:** bandeja de 8 mm con el redondeo inferior.
  - Labio de centrado en los laterales y la trasera.
  - 4 columnas con tornillo M3 × 14 desde abajo a insertos M3 del cuerpo.
  - Cajeados para las patas de goma.
  - **UPS JL-1P:** 4 torretas de 23 mm con inserto M2.5. Su USB-C de carga queda en la trasera.
  - **DevKitC:** sobre un nervio central de 22 mm (los dupont van por debajo), con un tope con ranura delante y paso de brida. Sus USB-C quedan en la trasera.
  - **MAX31865 y NAU7802:** cajeados con paredes bajas, para cinta de doble cara.
- **Pisadores:** aprietan el borde del cristal de la 7B (1 mm de grueso, fuera del marco del LCD) con una espuma de 1 mm.
- **Trasera, vista desde detrás, de izquierda a derecha:**
  - USB-C de la DevKitC ("COPRO");
  - alargador USB-C de la 7B ("PANTALLA");
  - rejilla del zumbador (alojamiento de Ø12,4 por dentro);
  - GX16 de la célula ("CELDA");
  - GX16 de la PT100 ("PT100");
  - USB-C de carga del UPS ("CARGA"), con el interruptor ON/OFF encima.

## Antes de imprimir: medir con las piezas reales

Las variables están arriba en `caja.py`.

| Pieza | Variable | Valor puesto |
| :--- | :--- | :--- |
| Interruptor basculante (hueco) | `SWITCH` | 13,2 × 19,4 mm (KCD1 típico) |
| Alargador USB-C de panel (hueco y entre tornillos) | `USBX` | 12,6 × 6,8 mm, tornillos a 24 mm |
| DevKitC (largo, ancho, posición de los USB-C) | `DK_LEN`, `DK_WID`, `DK_USB_CUT` | 69 × 25,4 mm, hueco de 26 × 8 mm |
| MAX31865 y NAU7802 (placa) | `MAX_POCKET`, `NAU_POCKET` | 28,5 × 25,5 y 26 × 22 mm |
| Rosca de los EC11 | `ENC_HOLE` | Ø7,4 |
| Zumbador | `BUZZER` | Ø12 |

**Orientación de la 7B:** se ha supuesto que, vista de frente, sus USB-C quedan a la derecha y la fila de conectores HY2.0 a la izquierda (como en el STEP). Comprobarlo con la placa.

## Impresión (PETG)

- **Cuerpo:** con el **techo sobre la cama**.
  - El frente queda inclinado 20° y sale sin soportes.
  - El borde de la ventana más alejado de la cama queda como un puente de 158 mm: pon soportes de árbol solo ahí.
- **Base:** plana, con el suelo sobre la cama. El redondeo de R6 del borde inferior empieza en la cama: si las primeras capas se descuelgan, usa un brim.
- **Pisadores:** planos.

## Montaje

1. **Insertos con el soldador:**
   - M3 × 5 × Ø4,2 en las 4 torretas de los pisadores y en las 4 del cierre;
   - M2.5 × 3 × Ø3,5 en las 4 del UPS.
2. **Frente:**
   - la 7B en su cajeado, con el cristal hacia la ventana;
   - los 4 pisadores con una tira de espuma de 1 mm bajo el pie, con M3 × 8;
   - los encoders con su tuerca.
3. **Trasera:** los GX16, el interruptor, el zumbador y el alargador USB-C.
4. **Base:**
   - el UPS (M2.5 × 6);
   - la DevKitC en su tope y su nervio, con una brida;
   - el MAX31865 y el NAU7802 con cinta de doble cara.
5. **Cables:** deja coca suficiente para abrir la caja con la base al lado. Luego baja el cuerpo sobre la base y atorníllalo desde abajo.
