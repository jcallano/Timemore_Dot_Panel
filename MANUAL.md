# Manual de uso

Panel de 7" para la báscula **Timemore Black Mirror Dot**. Muestra en grande el peso, el tiempo y el ratio, con el caudal, la temperatura del líquido y la curva de la preparación. Guía cada preparación paso a paso, y permite usar la Dot como báscula de una cafetera **Wendougee**.

Tiene cuatro modos: **espresso**, **pour-over**, **AeroPress** y **Wendougee**. Se eligen en el **MENÚ**, y el panel recuerda el último al apagarlo.

> **En desarrollo.** Este manual describe lo que ya funciona. Lo que falta está en la sección 7.
>
> Las capturas se hicieron con la báscula simulada y sin sonda: por eso marcan `SIM` y `--.-°C`.

---

## 1. Primeros pasos

1. Enciende la **Dot**.
2. Enciende el panel con el interruptor de la caja.
3. Abajo a la derecha aparece `DOT` en **ámbar**: el panel está buscando la báscula. La primera vez se vincula a la primera Dot que encuentra y la recuerda.
4. Cuando conecta, `DOT` pasa a **verde** y aparece el peso.

Si la báscula se apaga o se aleja, el panel la vuelve a buscar solo.

**La Dot solo admite una conexión a la vez.** Si el display OLED o el móvil están conectados a ella, el panel no la ve. Para dejarla libre para otro aparato sin apagar el panel, usa *Ajustes → Báscula → LIBERAR* (5.2).

---

## 2. Controles

El panel se maneja con la **pantalla táctil** y con **dos perillas** (encoders) bajo la pantalla:
- la izquierda es **Ajustes**;
- la derecha es **Acción**.

En la pantalla principal siempre hay cuatro botones grandes. Su texto cambia según el paso:

| Botón | Qué hace |
| :--- | :--- |
| **TARA** | Pone a cero el peso del paso. En el pour-over, mientras se vierte, pide confirmación (`TARA?`): un segundo toque en 3 s empieza los vertidos de nuevo |
| **SIGUE >** | Guarda lo que marca la báscula y pasa al paso siguiente. Cambia de nombre según el paso: `INICIO`, `PARAR`, `VERTER`, `FIN >`, `LISTO >`, `OTRO >`… |
| **ATRÁS** / **RECETA** | Vuelve al paso anterior. En la primera pantalla de la guía abre la receta |
| **MENÚ** | Abre el menú |

Las perillas:

| Control | Espresso y AeroPress | Pour-over | Wendougee |
| :--- | :--- | :--- | :--- |
| **Acción: girar** | Paso siguiente / anterior | Paso siguiente / anterior | — |
| **Acción: 1 clic** | TARA. En el shot, **empieza / corta** | TARA | TARA |
| **Acción: 2 clics** | TARA. En el resumen, vuelve a la receta | — | Inicio / parada del tiempo |
| **Acción: mantener** | — | — | Tiempo a cero |
| **Ajustes: mantener** | Abre el menú. En otra pantalla, vuelve a la principal | Igual | Igual |

Las perillas suenan al usarlas, si el coprocesador está conectado. **Los menús y las recetas aún se manejan solo con el táctil.**

---

## 3. La pantalla principal

<table>
<tr>
<td><img src="docs/img/pantallas/e06_shot.png" width="340" alt="Diseño A: peso, tiempo y ratio en fila"></td>
<td><img src="docs/img/pantallas/b01_disenoB.png" width="340" alt="Diseño B: peso grande a la izquierda"></td>
</tr>
<tr><td>Diseño A: tres en fila</td><td>Diseño B: peso grande</td></tr>
</table>

### 3.1 Qué hay en ella

| Zona | Qué muestra |
| :--- | :--- |
| **Arriba** | El **peso**, el **tiempo** y el **ratio** (agua o bebida por gramo de café). En una guía, encima del peso va el paso (`5/8 PUCK`) |
| **Fila del medio** | El **caudal** en g/s (azul); la **temperatura** (naranja); y lo que falta: `OBJ`, `FALTA`, la cuenta atrás de la infusión o un aviso corto en rojo |
| **Abajo** | La **gráfica** del peso (blanco) y del caudal (azul). En los pasos de pesar la tapa una **lista**: lo ya pesado en verde, lo que hay que hacer ahora y una pista o un aviso en rojo |
| **Abajo a la derecha** | El estado (`DOT`, `WEN`, `SIM`) y los cuatro botones |

**La temperatura** es la de la sonda PT100:
- `--.-°C` es que no hay sonda o no hay coprocesador;
- `SONDA?` en rojo es que la sonda está mal conectada o marca algo imposible.

**El estado:**

| Marca | Color | Significado |
| :--- | :--- | :--- |
| `DOT` | verde | Dot conectada |
| `DOT` | ámbar | Buscando la Dot |
| `DOT` | rojo | Dot liberada a propósito (5.2) |
| `WEN` | verde / ámbar | Solo en el modo Wendougee: cafetera conectada / esperándola |
| `SIM` | azul claro | Báscula simulada (pruebas por la consola) |

### 3.2 El marco de color

Al acercarse al objetivo, un marco de color rodea la pantalla:
- **ámbar:** ya queda poco;
- **verde:** objetivo alcanzado (cuenta el caudal, para avisar justo a tiempo de cortar);
- **rojo:** te has pasado.

En el bloom del pour-over, el verde significa que ya has echado el agua del bloom.

### 3.3 Los dos diseños

Se cambia en *Ajustes → Pantalla*:
- **A: tres en fila.** Peso, tiempo y ratio del mismo tamaño. Debajo, una lista de 4 líneas o la gráfica.
- **B: peso grande.** El peso ocupa media pantalla; el tiempo y el ratio van a la derecha. La lista se queda en 2 líneas.

---

## 4. Modos

<img src="docs/img/pantallas/m01_menu.png" width="340" alt="Menú: espresso, pour over, AeroPress, Wendougee y ajustes">

Las tres guías (espresso, pour-over y AeroPress) funcionan igual:
- en cada paso, pon lo que pide sobre la báscula y pulsa **SIGUE >**: el panel guarda el peso cuando lleva quieto un momento;
- **ATRÁS** vuelve al paso anterior, salvo que ya no tenga sentido (con el café en el filtro, no se vuelve a pesar el vaso);
- el panel **recuerda los recipientes** (dosificador, vaso del molino, tazas) y la **retención del molino**, y avisa si algo no cuadra.

### 4.1 Espresso

<table>
<tr>
<td><img src="docs/img/pantallas/e01_inicio.png" width="260" alt="Inicio del espresso con la receta"></td>
<td><img src="docs/img/pantallas/e02_granos.png" width="260" alt="Paso de los granos"></td>
<td><img src="docs/img/pantallas/e03_dosis_rara.png" width="260" alt="Aviso de dosis rara"></td>
</tr>
<tr><td>Inicio: la receta</td><td>Echa los granos</td><td>Una dosis rara pide confirmación</td></tr>
<tr>
<td><img src="docs/img/pantallas/e04_cafe_molido.png" width="260" alt="Paso del café molido"></td>
<td><img src="docs/img/pantallas/e05_puck.png" width="260" alt="Paso del puck"></td>
<td><img src="docs/img/pantallas/e07_resumen.png" width="260" alt="Resumen del shot"></td>
</tr>
<tr><td>Café molido y retención</td><td>Prepara el puck</td><td>Resumen</td></tr>
</table>

**Los pasos:**
1. **Dosificador:** pon el vaso dosificador vacío.
2. **Granos:** echa los granos. Si el peso se aleja mucho de la receta, sale `¿DOSIS RARA?`: pulsa **SIGUE >** otra vez para confirmarla.
3. **Vaso del molino:** pon el vaso del molino vacío.
4. **Café molido:** echa el café molido en el vaso. El panel calcula la **retención del molino**: los gramos que se han quedado dentro.
5. **Puck:** prepara el puck y el portafiltro.
6. **Taza:** pon la taza sobre la báscula. El panel la tara y queda listo para el shot.
7. **Shot:** el shot empieza solo con la **primera gota** (o con **INICIO** o un clic de la perilla) y termina solo cuando deja de caer café (o con **PARAR** o un clic). Al terminar mide 3 s el **goteo**.
8. **Resumen:** bebida, tiempo, ratio, goteo, dosis y retención. **OTRO >** empieza otro shot con la misma receta.

El objetivo del shot es la **dosis pesada** por el ratio de la receta. Un shot de menos de 3 s se descarta.

### 4.2 Pour-over

<table>
<tr>
<td><img src="docs/img/pantallas/p01_inicio.png" width="260" alt="Inicio del pour-over con la receta"></td>
<td><img src="docs/img/pantallas/p02_granos.png" width="260" alt="Paso de los granos"></td>
<td><img src="docs/img/pantallas/p03_bloom.png" width="260" alt="Bloom con el marco verde"></td>
</tr>
<tr><td>Inicio: la receta</td><td>Echa los granos</td><td>Bloom: agua echada, marco verde</td></tr>
<tr>
<td><img src="docs/img/pantallas/p04_vertido.png" width="260" alt="Vertidos con la gráfica"></td>
<td><img src="docs/img/pantallas/p05_resumen.png" width="260" alt="Resumen del pour-over"></td>
<td></td>
</tr>
<tr><td>Vertidos</td><td>Resumen</td><td></td></tr>
</table>

**Los pasos:**
1. **Vaso:** pon el vaso vacío.
2. **Granos:** echa los granos.
3. **Server:** pon la jarra (server).
4. **V60:** pon el V60 con el filtro sobre el server.
5. **Café molido:** echa el café en el filtro. A partir de aquí no se vuelve atrás.
6. **Bloom:** vierte el agua del bloom. **El tiempo arranca solo con el primer chorro.** Arriba a la derecha (`BL`) va la cuenta del bloom.
7. **Vertidos:** vierte el resto del agua. `FALTA` dice cuánta queda.
8. **Drawdown:** espera a que el filtro se vacíe y pulsa **SECO >**.
9. **Yield:** quita el V60. El panel pesa la **bebida** del server.
10. **Resumen:** bebida, tiempo total, ratio de la receta (agua / café), tiempo del bloom (`BL`) y del drawdown (`DD`), con la curva entera.

Si se quita el server o se tara a destiempo y no queda agua vertida, la preparación no se guarda.

### 4.3 AeroPress

<table>
<tr>
<td><img src="docs/img/pantallas/a02_agua.png" width="260" alt="Paso del agua"></td>
<td><img src="docs/img/pantallas/a03_infusion.png" width="260" alt="Infusión con la cuenta atrás"></td>
<td><img src="docs/img/pantallas/a04_prensado.png" width="260" alt="Prensado"></td>
</tr>
<tr><td>Agua</td><td>Infusión: cuenta atrás</td><td>Prensado</td></tr>
<tr>
<td><img src="docs/img/pantallas/a05_bebida.png" width="260" alt="Bebida pesada"></td>
<td><img src="docs/img/pantallas/a06_resumen.png" width="260" alt="Resumen de la AeroPress"></td>
<td></td>
</tr>
<tr><td>Bebida</td><td>Resumen</td><td></td></tr>
</table>

**Los pasos:**
1. Los cuatro primeros pasos son los mismos que en el espresso: **dosificador, granos, vaso del molino y café molido**.
2. **Tu taza:** pon la taza vacía.
3. **AeroPress:** pon la AeroPress con el café.
   - Método **estándar:** encima de la taza.
   - Método **invertido:** sola, sin la taza.
4. **Agua:** vierte el agua; el tiempo arranca solo con el primer chorro. Al terminar, pulsa **LISTO >**.
5. **Infusión:** cuenta atrás del tiempo de la receta (`INF`). Al acabar, avisa: pulsa **SIGUE >** para prensar (también antes, si quieres acortarla).
6. **Prensado:** prensa despacio. Al terminar, pulsa **FIN >**.
7. **Bebida:** quita la AeroPress; el panel pesa la bebida que queda en la taza. Pulsa **LISTO >**.
8. **Resumen:** bebida, tiempo total, ratio, agua, infusión y prensado.

### 4.4 Wendougee

<img src="docs/img/pantallas/w01_wendougee.png" width="340" alt="Modo Wendougee: la cafetera ve la Dot">

En este modo, el panel hace de **puente**: la cafetera Wendougee (Lita, Lita BA o Data-S, con E-Bar o GeeFlow) ve la Dot como si fuera una báscula BooKoo.
1. Elige **WENDOUGEE** en el menú.
2. En la cafetera, busca la báscula: aparece como **`BOOKOO_SC_U`** seguido de unas letras.
3. Cuando conecta, `WEN` pasa a verde.

- El tiempo lo manda la cafetera: el panel lo sigue.
- **TARA** pone a cero el peso que ve la cafetera.
- La receta de este modo (dosis y ratio) solo sirve para el objetivo y el ratio de la pantalla.

### 4.5 Recetas

<table>
<tr>
<td><img src="docs/img/pantallas/r01_receta_pour.png" width="260" alt="Receta de pour-over"></td>
<td><img src="docs/img/pantallas/r02_receta_esp.png" width="260" alt="Receta de espresso"></td>
<td><img src="docs/img/pantallas/r03_receta_aero.png" width="260" alt="Receta de AeroPress"></td>
</tr>
<tr><td>Pour-over</td><td>Espresso</td><td>AeroPress</td></tr>
</table>

La receta se abre con **RECETA** en la primera pantalla de la guía. Cada valor tiene cuatro botones: `--` y `++` cambian a saltos grandes, y `-` y `+` a saltos pequeños. La línea de abajo calcula el agua o la bebida que saldrá.

| Modo | Valores |
| :--- | :--- |
| **Espresso** | Dosis y ratio |
| **Pour-over** | Dosis, ratio, agua del bloom y tiempo del bloom |
| **AeroPress** | Dosis, ratio, tiempo de infusión y método (invertida sí / no) |
| **Wendougee** | Dosis y ratio |

---

## 5. Ajustes

<img src="docs/img/pantallas/s01_ajustes.png" width="340" alt="Menú de ajustes">

Cada pantalla de ajustes tiene **< VOLVER** arriba a la derecha. Los cambios se guardan al salir.

### 5.1 Pantalla

<img src="docs/img/pantallas/s02_pantalla.png" width="340" alt="Ajustes de pantalla">

- **Brillo.**
- **Diseño:** A o B (3.3).
- **Depuración:** añade una línea con datos técnicos de la pantalla. Normalmente, `NO`.

### 5.2 Báscula

<img src="docs/img/pantallas/s03_bascula.png" width="340" alt="Ajustes de báscula">

Muestra el estado de la Dot y su dirección, el del puente y el de la cafetera.
- **LIBERAR** suelta la Dot para que la use otro aparato (el OLED o la app del móvil). El panel deja de buscarla y `DOT` se pone en rojo. **RECONECTAR** la vuelve a buscar.
- **OLVIDAR BÁSCULA** borra la Dot recordada. Pide confirmación con un segundo toque. Después, el panel se vincula a la primera Dot que encuentre.

### 5.3 Sonido

<img src="docs/img/pantallas/s06_sonido.png" width="340" alt="Ajustes de sonido">

**Volumen** del zumbador y **PROBAR**. El zumbador está en el coprocesador: sin él, no suena (lo avisa en rojo).

### 5.4 Timer

<img src="docs/img/pantallas/s04_timer.png" width="340" alt="Ajustes del timer">

- **Inicio automático:** el tiempo arranca con la primera gota.
- **Parada automática:** el tiempo se para cuando deja de caer.

Solo afectan al modo Wendougee: las guías llevan su propio cronómetro. **La parada automática todavía no actúa** (7).

### 5.5 Actualizar

<img src="docs/img/pantallas/s05_actualizar.png" width="340" alt="Actualizar por Bluetooth">

El panel y el coprocesador se actualizan por Bluetooth, desde Chrome o Edge en un PC o en Android:
1. Descarga el `.bin` nuevo.
2. Pulsa **PANEL** o **COPROCESADOR**. Aparece un **PIN** de 6 cifras.
3. Abre la página de actualización: [`docs/ota/index.html`](docs/ota/index.html), o la del [Timemore Dot OLED](https://jcallano.github.io/Timemore_Dot_OLED/ota/), que es la misma.
4. Escribe el PIN, elige el `.bin` y pulsa **Actualizar**. En la lista de Chrome elige **DotPanel-OTA** o **DotCopro-OTA**.

Al terminar, se reinicia solo. Los detalles están en [`docs/BLE_OTA.md`](docs/BLE_OTA.md).

---

## 6. Problemas frecuentes

| Problema | Solución |
| :--- | :--- |
| `DOT` se queda en ámbar | La Dot está apagada, lejos o conectada a otro aparato (el OLED o el móvil). Libérala allí o apágalo |
| `DOT` en rojo | La liberaste. *Ajustes → Báscula → RECONECTAR* |
| Conecta a otra Dot | *Ajustes → Báscula → OLVIDAR BÁSCULA* con solo tu Dot encendida |
| `--.-°C` | Sin sonda o sin coprocesador. Revisa el cable de la sonda y el del coprocesador |
| `SONDA?` en rojo | La sonda está desconectada o mal conectada |
| No suena | Sin coprocesador no hay zumbador. Mira también el volumen en *Ajustes → Sonido* |
| La perilla no hace nada | La perilla necesita el coprocesador. Los menús y las recetas aún no se manejan con ella |
| La cafetera no ve la báscula | El modo tiene que ser **WENDOUGEE**, y la Dot tiene que estar conectada (`DOT` en verde) |
| El peso de la guía no cuadra | Pulsa **TARA** en el paso, o vuelve con **ATRÁS** y repítelo |

---

## 7. Lo que falta

- **Historial:** las preparaciones se numeran pero no se guardan al apagar. Irán al coprocesador.
- **Batería:** no se muestra el nivel ni hay ahorro de energía.
- **Perillas en los menús:** los menús y las recetas solo se manejan con el táctil.
- **Parada automática del timer** en el modo Wendougee.
- **BooKoo Mini:** de momento, el panel solo se conecta a la Dot.
- **WiFi y Home Assistant.**

La documentación técnica (montaje, compilación y consolas) está en [`docs/TECNICO.md`](docs/TECNICO.md).
