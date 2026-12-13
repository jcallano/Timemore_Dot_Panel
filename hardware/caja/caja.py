# Caja v1 del Timemore Dot Panel — FreeCAD 1.1
#
# Cuña con el frente inclinado (encoders debajo de la pantalla), todas las aristas exteriores redondeadas.
# Dos piezas principales y cuatro pisadores:
#   - CUERPO: frente (ventana, cajeado del cristal, encoders, torretas de los pisadores), laterales, techo y
#     pared trasera (conectores). Abierto por abajo. Se imprime boca abajo, con el techo en la cama.
#   - BASE: bandeja con el redondeo inferior, labio de centrado (laterales y trasera), columnas de los
#     tornillos de cierre y los soportes de la electrónica: UPS JL-1P con su 18650, DevKitC, MAX31865,
#     NAU7802 y la placa perforada de rieles (3,3 V, 5 V, GND). Se imprime plana.
#   - PISADOR (x4): sujeta el borde del cristal de la 7B contra el frente (con espuma de 1 mm).
#
# Uso:
#   "C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe" caja.py     -> exporta los STL junto a este archivo
#   (render_caja.py lo carga para los renders, con los modelos reales de ref/).
#
# Coordenadas (como se ve desde delante): X hacia la DERECHA, Y hacia atrás, Z hacia arriba. Encimera en Z = 0.
# En el frente se usa un sistema local (x, u, w): u sube a lo largo del frente desde su arista inferior y
# w sale del frente hacia fuera (w < 0 es el interior).
#
# MEDIDAS (MEDIR): nominales o de un modelo típico; confirmarlas con la pieza recibida antes de imprimir.

import math
import os

import FreeCAD as App
import Part
import Mesh

# ---------------------------------------------------------------- parámetros generales
TILT = 20.0          # inclinación del frente respecto a la vertical [grados]
L = 180.0            # largo del frente a lo largo de la pendiente (alto total = L cos TILT = 169 mm)
D = 125.0            # fondo en la base (110 + 15 para la placa de rieles y cablear holgado)
W = 205.0            # ancho exterior
T = 2.6              # pared
R = 6.0              # redondeo de las aristas exteriores
HB = 8.0             # altura de la junta cuerpo/base (por encima del redondeo inferior)
LIP_H = 4.0          # labio de centrado de la base
LIP_T = 1.6
FITL = 0.25          # holgura del labio
SPLIT_N = 9.0        # el frente es una pieza aparte: corte paralelo a la cara vista, 9 mm por dentro
SLIDE = 4.5          # el frente se mete más bajo y se sube esto para enganchar los ganchos de arriba
HOOK_X = 60.0        # ganchos de arriba en x = ±60
TAB_T, TAB_GAP = 3.0, 0.2  # pestañas de abajo del frente (bajo las torretas delanteras)

# ---------------------------------------------------------------- frente: pantalla y encoders
GLASS_W, GLASS_H = 192.96, 110.76    # cristal de la 7B (plano de Waveshare 2025-10-25)
FIT = 0.4                            # holgura del cristal en su cajeado, por lado
GLASS_U0 = 54.0                      # arista inferior del cajeado (u)
VIEW_W, VIEW_H = 157.9, 89.7         # ventana: área visible 154.88 x 86.72 + 1.5 por lado
VIEW_DU = -1.02                      # el área visible está 1.02 mm por debajo del centro del cristal
VIEW_R = 2.0
RIM_T, RIM_H = 2.4, 3.0              # marco del cajeado (por dentro del frente)
LENS_T = 1.0                         # grosor del cristal en los bordes (STEP de Waveshare)
FOAM = 0.6                           # hueco para la espuma bajo el pie del pisador

ENC_U = 31.0                         # altura de los encoders en el frente
ENC_PITCH = 55.0
ENC_HOLE = 7.4                       # rosca M7 del EC11 (MEDIR)

CLAMP_X = 90.0                       # pisadores en x = ±90 (entre el marco del LCD y el borde del cristal)
CLAMP_BOSS_D = 7.0
CLAMP_BOSS_H = 8.0
INSERT_M3_D, INSERT_M3_L = 4.0, 6.0  # agujero para inserto M3 (ficha del kit; como en la caja OLED)
INSERT_M25_D, INSERT_M25_L = 3.4, 4.0  # inserto M2.5 x 3 x Ø3.5 (en la caja OLED, Ø3.2 no entraba)

# ---------------------------------------------------------------- base y cierre
POST_D = 9.0
POST_H = 12.0                        # torreta del cuerpo (inserto M3) sobre el labio
SCREW_D, SCREW_HEAD_D, SCREW_HEAD_H = 3.4, 6.5, 3.2
FOOT_D, FOOT_DEPTH = 10.5, 1.0       # cajeado de las patas de goma

# UPS JL-1P (STL de ref/): PCB 89.4 x 22, agujeros Ø3.2 en (±42, ±8.2), USB-C en el extremo -X,
# portapilas debajo del PCB (21.5 mm). Va a lo largo de Y con el USB-C en la pared trasera.
UPS_X = -78.0
UPS_LIFT = 23.0                      # torretas hasta la cara inferior del PCB
UPS_POST_D = 6.0                     # Ø6: el portapilas acaba a 3 mm de cada agujero (tornillo M2.5)
UPS_HOLES = [(-42.0, -8.2), (-42.0, 8.2), (42.0, -8.2), (42.0, 8.2)]
UPS_PORT_TIP = -46.0                 # punta del USB-C en X del módulo
UPS_PORT_ZC = 3.25                   # centro del USB-C sobre la cara inferior del PCB

# ESP32-S3-DevKitC-1 (69 x 25.4, sin agujeros): dupont por debajo, el USB-C en la pared trasera.
DK_X = 72.0
DK_LEN, DK_WID = 69.0, 25.4          # (MEDIR)
DK_LIFT = 36.0                       # cara inferior del PCB sobre el suelo: dupont hacia abajo y sitio para doblarlos
DK_PORT_ZC = 1.6 + 1.6               # centro de los USB-C sobre la cara inferior del PCB

# Módulos pequeños: cajeado con paredes bajas (pegar con cinta de doble cara o tornillo M2.5 rosca chapa)
# MAX31865 y NAU7802 de Adafruit (medidas de su .brd y de su STEP), sobre postes con M2.5 rosca chapa en sus
# agujeros de Ø2,5. Las borneras miran a la trasera (hacia sus GX16) con sitio para doblar los cables.
# MOD_AT es la esquina de la placa con x e y mínimas; la placa va sin girar (bornera hacia +Y).
MOD_LIFT = 10.0                          # cara inferior de las placas sobre el suelo
MOD_POST_D, MOD_PILOT_D, MOD_PILOT_L = 8.0, 2.1, 6.0
MOD_TIP_D, MOD_TIP_L = 5.5, 3.5             # punta fina: las patas de las borneras asoman hasta 3 mm por debajo
MAX_SIZE = (25.4, 27.94)
MAX_HOLES = [(2.54, 25.4), (22.86, 25.4)]          # solo dos, del lado de las borneras
MAX_LEDGE = (-2.0, 1.2)                  # nervio de apoyo bajo el borde de los pines (y desde el borde)
MAX_AT = (-58.0, 82.0)
NAU_SIZE = (25.4, 22.86)
NAU_HOLES = [(2.54, 2.54), (2.54, 20.32), (22.86, 2.54), (22.86, 20.32)]
NAU_AT = (-20.7, 87.0)                   # 12 mm libres a cada lado para los STEMMA QT

# Placa perforada de 4 x 6 cm con los rieles de 3,3 V, 5 V y GND: plana, sobre 4 postes, con hueco debajo para
# las soldaduras y espacio alrededor para cablear. Agujeros de esquina a 2 mm de los bordes (MEDIR).
RAILS = (-5.0, 55.0, 60.0, 40.0)        # centro x, centro y, largo (X), ancho (Y)
RAILS_LIFT = 8.0                         # cara inferior del PCB sobre el suelo
RAILS_HOLE_IN = 2.0                      # centro de los agujeros desde el borde
RAILS_POST_D, RAILS_PILOT_D, RAILS_PILOT_L = 8.0, 1.8, 6.0   # tornillo M2 rosca chapa
RAILS_TIP_D, RAILS_TIP_L = 5.0, 2.5

# ---------------------------------------------------------------- pared trasera (x, z de cada elemento)
DK_USB_CUT = (26.0, 8.0, 3.0)        # los dos USB-C de la DevKitC
# Basculante mini medido: cuerpo 10 x 15, marco 11 x 16, 17 mm de fondo con los terminales. En vertical.
SWITCH = (-78.0, 58.0, 10.2, 15.2)   # x, z, hueco ancho, hueco alto
SWITCH_FLANGE = (11.0, 16.0)
SWITCH_DEPTH = 17.0
# USB-C hembra de panel a presión, de 2 hilos (solo alimentación): va soldado a la entrada del UPS, cuyo
# propio USB-C queda dentro. Medido: cuerpo 14 x 6, brida 16 x 10, 15 mm de fondo.
CHARGE = (47.0, 64.0, 14.2, 6.2, 1.0)  # x, z, hueco ancho, hueco alto, radio
CHARGE_FLANGE = (16.0, 10.0)
CHARGE_DEPTH = 15.0
# Las pestañas a presión no agarran en 2,6 mm: la pared se rebaja por dentro alrededor de esos dos huecos.
CLIP_WALL = 1.6                      # grosor de la pared en el rebaje (MEDIR el panel que admiten)
CLIP_MARGIN = 3.0                    # rebaje: margen alrededor del hueco
GX16_D = 16.2
GX16_PT100 = (-42.0, 42.0)
GX16_CELDA = (-12.0, 42.0)
BUZZER = (20.0, 42.0, 12.4, 6.0)     # zumbador Ø12: aro de centrado por dentro y rejilla
# Módulo Keyes de zumbador activo (medido): placa 21 x 29,5, zumbador de Ø12 con 12 mm de alto contando la
# placa, su centro a 23 mm del extremo del conector. Va en vertical con el conector arriba y el zumbador
# apoyado en la pared: dos postes a los agujeros de Ø3 (16 mm entre centros) con M2.5 rosca chapa.
BUZ_PCB_W, BUZ_PCB_L, BUZ_PCB_T = 21.0, 29.5, 1.6
BUZ_STACK = 12.0                      # cara del zumbador a cara trasera de la placa
BUZ_TO_TOP = 23.0                     # centro del zumbador al borde del conector
BUZ_HOLE_PITCH = 16.0
BUZ_HOLE_IN = 3.5                     # centro de los agujeros desde el borde del conector (MEDIR)
BUZ_POST_D, BUZ_PILOT_D, BUZ_PILOT_L = 7.0, 2.1, 6.0
BUZ_TIP_D, BUZ_TIP_L = 5.0, 6.6          # Ø5 junto a la placa: entre las puntas cabe el conector
LABELS = True
FONT = "C:/Windows/Fonts/arialbd.ttf"

HERE = os.path.dirname(os.path.abspath(__file__)) if "__file__" in globals() else os.getcwd()
S, C = math.sin(math.radians(TILT)), math.cos(math.radians(TILT))
H = L * C                            # alto exterior
GLASS_PW, GLASS_PH = GLASS_W + 2 * FIT, GLASS_H + 2 * FIT
GLASS_UC = GLASS_U0 + GLASS_PH / 2.0  # centro del cristal (u)


# ---------------------------------------------------------------- utilidades
def box(x0, y0, z0, dx, dy, dz):
    return Part.makeBox(dx, dy, dz, App.Vector(x0, y0, z0))


def cyl(r, h, p, d=App.Vector(0, 0, 1)):
    return Part.makeCylinder(r, h, p, d)


def tower(p, d, h, body_d, tip_d=None, tip_l=0.0, flare=2.5):
    """Torre robusta desde p en la dirección d (unitaria), de largo h: cono de refuerzo en la raíz
    (body_d + 2*flare -> body_d en 'flare' mm), cuerpo de Ø body_d y, si se pide, una punta de Ø tip_d
    en los últimos tip_l mm. Empieza 0.5 mm por dentro de la pared o el suelo para fundirse con ellos."""
    d = App.Vector(d)
    body_l = h - (tip_l if tip_d else 0.0)
    t = cyl(body_d / 2.0, body_l + 0.5, p - d * 0.5, d)
    if flare > 0:
        t = t.fuse(Part.makeCone(body_d / 2.0 + flare, body_d / 2.0, flare, p - d * 0.01, d))
    if tip_d:
        t = t.fuse(cyl(tip_d / 2.0, tip_l + 0.01, p + d * (body_l - 0.01), d))
    return t


def rrect(w, h, r):
    """Rectángulo de esquinas redondeadas centrado en el origen, en el plano XY."""
    r = min(r, w / 2.0 - 0.01, h / 2.0 - 0.01)
    f = Part.Face(Part.makePolygon([App.Vector(-w / 2, -h / 2, 0), App.Vector(w / 2, -h / 2, 0),
                                    App.Vector(w / 2, h / 2, 0), App.Vector(-w / 2, h / 2, 0),
                                    App.Vector(-w / 2, -h / 2, 0)]))
    return f.makeOffset2D(-r).makeOffset2D(r) if r > 0 else f


def face_matrix():
    """Local del frente (x, u, w) -> mundo. w sale del frente hacia fuera."""
    return App.Matrix(1, 0, 0, 0,
                      0, S, -C, 0,
                      0, C, S, 0,
                      0, 0, 0, 1)


def on_face(shape):
    s = shape.copy()
    s.transformShape(face_matrix())
    return s


def wedge(o):
    """La cuña redondeada, desplazada o mm hacia dentro (o = 0 es la cara exterior)."""
    prof = Part.Face(Part.makePolygon([App.Vector(0, 0, 0), App.Vector(0, L * S, H),
                                       App.Vector(0, D, H), App.Vector(0, D, 0), App.Vector(0, 0, 0)]))
    if o > 0:
        prof = prof.makeOffset2D(-o, join=2)
    prof.translate(App.Vector(-W / 2.0 + o, 0, 0))
    solid = prof.extrude(App.Vector(W - 2 * o, 0, 0))
    r = max(R - o, 0.6)
    return solid.makeFillet(r, solid.Edges)


def back_cut(x, z, face2d, depth=T + 2.0):
    """Recorte que atraviesa la pared trasera en (x, z); face2d en XY, se coloca en el plano XZ."""
    f = face2d.copy()
    f.rotate(App.Vector(0, 0, 0), App.Vector(1, 0, 0), 90)     # XY -> XZ
    f.translate(App.Vector(x, D - T - 1.0, z))
    return f.extrude(App.Vector(0, depth, 0))


def front_inner_y(z):
    """Y de la cara interior del frente a la altura z."""
    return T / C + z * S / C


# ---------------------------------------------------------------- frente y cuerpo
# La cáscara se parte con un plano paralelo al frente, SPLIT_N mm por dentro de la cara vista:
#   FRENTE: la cara con la ventana, el cajeado del cristal, los encoders y los pisadores. Se monta en la mesa,
#           boca abajo, con la 7B, los pisadores y los encoders.
#   CUERPO: laterales, techo y trasera.
# Montaje del frente en el cuerpo (con el cuerpo boca abajo, sin la base): se mete el frente SLIDE mm más bajo
# a lo largo de la pendiente, se empuja hacia dentro y se sube SLIDE mm: sus dos ganchos entran en las
# ranuras del techo. Abajo, sus dos pestañas quedan bajo las torretas delanteras y las atrapan los tornillos
# de la base.
def u_top_inner(n):
    """u (a lo largo del frente) donde la cara interior del techo corta el plano que está n mm por dentro."""
    return (H - T + n * S) / C


def hook_u0():
    return u_top_inner(SPLIT_N) - 9.0


def make_shell():
    outer, inner = wedge(0.0), wedge(T)
    shell = outer.cut(inner).common(box(-W, -10, HB, 2 * W, D + 20, H + 10))
    front_half = on_face(box(-W, -60, -SPLIT_N, 2 * W, L + 120, 80))
    bezel = front_features(shell.common(front_half), outer)
    body = body_features(shell.cut(front_half), outer)
    return bezel.removeSplitter(), body.removeSplitter()


def front_features(bezel, outer):
    rim = box(-GLASS_PW / 2 - RIM_T, GLASS_U0 - RIM_T, -T - RIM_H, GLASS_PW + 2 * RIM_T, GLASS_PH + 2 * RIM_T, RIM_H + 0.5)
    bezel = bezel.fuse(on_face(rim).common(outer))
    pocket = box(-GLASS_PW / 2, GLASS_U0, -T - RIM_H - 1, GLASS_PW, GLASS_PH, RIM_H + 1)
    bezel = bezel.cut(on_face(pocket))
    # la ventana, después del marco (el marco rellena el frente)
    win = rrect(VIEW_W, VIEW_H, VIEW_R).extrude(App.Vector(0, 0, T + 2))
    win.translate(App.Vector(0, GLASS_UC + VIEW_DU, -T - 1))
    bezel = bezel.cut(on_face(win))

    for ex in (-ENC_PITCH / 2.0, ENC_PITCH / 2.0):
        bezel = bezel.cut(on_face(cyl(ENC_HOLE / 2.0, T + 2, App.Vector(ex, ENC_U, -T - 1))))

    for (cx, cu) in clamp_spots():
        boss = cyl(CLAMP_BOSS_D / 2.0, CLAMP_BOSS_H + 0.5, App.Vector(cx, cu, -T - CLAMP_BOSS_H))
        hole = cyl(INSERT_M3_D / 2.0, INSERT_M3_L + 0.1, App.Vector(cx, cu, -T - CLAMP_BOSS_H - 0.1))
        bezel = bezel.fuse(on_face(boss).common(outer)).cut(on_face(hole))

    # ganchos de arriba: brazo perpendicular al frente y dedo que sube a la ranura del techo
    u0 = hook_u0()
    for hx in (-HOOK_X, HOOK_X):
        arm = box(hx - 9.0, u0 - 3.3, -(SPLIT_N + 7.0), 18.0, 3.0, SPLIT_N + 7.0 - (T - 0.5))
        finger = box(hx - 9.0, u0 - 0.3, -(SPLIT_N + 7.0), 18.0, SLIDE - 0.5, 3.0)
        bezel = bezel.fuse(on_face(arm.fuse(finger)))

    # pestañas de abajo: bajo las torretas delanteras del cuerpo, con el paso del tornillo de la base
    z0 = HB + LIP_H + TAB_GAP
    for (px, py) in post_spots()[:2]:
        sx = 1.0 if px > 0 else -1.0
        xin = W / 2.0 - T - 0.3
        x0 = xin - 9.5 if sx > 0 else -xin           # 9,5 de ancho: la izquierda pasa junto a la torreta del UPS
        tab = box(x0, 0.0, z0, 9.5, py + 6.0, TAB_T).common(outer)
        tab = tab.cut(cyl(SCREW_D / 2.0, TAB_T + 2, App.Vector(px, py, z0 - 1)))
        bezel = bezel.fuse(tab)

    # labios de centrado en los laterales, por dentro del cuerpo
    lip = wedge(T + FITL).cut(wedge(T + FITL + LIP_T))
    lip = lip.common(on_face(box(-W, -60, -(SPLIT_N + 5.0), 2 * W, L + 120, 5.5)))
    lip = lip.common(box(-W, -10, 34.0, 2 * W, D + 20, H - T - 14.0 - 34.0))
    xs = W / 2.0 - T - FITL - LIP_T - 0.5
    lip = lip.common(box(xs, -10, 0, 10, D + 20, H)).fuse(lip.common(box(-xs - 10, -10, 0, 10, D + 20, H)))
    bezel = bezel.fuse(lip)
    return bezel


def body_features(body, outer):
    # torretas del cierre (inserto M3 desde abajo). Las delanteras, más altas: debajo va la pestaña del frente
    for i, (px, py) in enumerate(post_spots()):
        z0 = HB + LIP_H + ((TAB_GAP + TAB_T) if i < 2 else 0.0)
        post = cyl(POST_D / 2.0, POST_H, App.Vector(px, py, z0))
        hole = cyl(INSERT_M3_D / 2.0, INSERT_M3_L + 1.0, App.Vector(px, py, z0 - 0.1))
        body = body.fuse(post.common(outer)).cut(hole)

    # ranuras de los ganchos del frente, en dos bloques colgados del techo
    u0 = hook_u0()
    for hx in (-HOOK_X, HOOK_X):
        block = on_face(box(hx - 12.0, u0, -(SPLIT_N + 10.0), 24.0, 25.0, 9.7)).common(outer)
        slot = on_face(box(hx - 9.5, u0 - 1.0, -(SPLIT_N + 7.3), 19.0, SLIDE + 1.5, 3.6))
        body = body.fuse(block).cut(slot)

    # pared trasera
    body = body.cut(back_cut(DK_X, dk_port_z(), rrect(*DK_USB_CUT)))
    # interruptor y USB-C de carga, a presión: hueco pasante y rebaje por dentro para las pestañas
    sx, sz, sw, sh = SWITCH
    cx, cz, cw, ch, cr = CHARGE
    recess = 1.0 + T - CLIP_WALL
    for (x, z, w, h, r) in ((sx, sz, sw, sh, 0.6), (cx, cz, cw, ch, cr)):
        body = body.cut(back_cut(x, z, rrect(w, h, r)))
        body = body.cut(back_cut(x, z, rrect(w + 2 * CLIP_MARGIN, h + 2 * CLIP_MARGIN, 2.0), depth=recess))
    for (gx, gz) in (GX16_PT100, GX16_CELDA):
        body = body.cut(back_cut(gx, gz, Part.Face(Part.Wire(Part.makeCircle(GX16_D / 2.0)))))
    # zumbador: alojamiento por dentro (aro) y rejilla de 7 agujeros
    bx, bz, bd, bdepth = BUZZER
    ring = Part.Face(Part.Wire(Part.makeCircle(bd / 2.0 + 1.6))).cut(Part.Face(Part.Wire(Part.makeCircle(bd / 2.0))))
    ring.rotate(App.Vector(0, 0, 0), App.Vector(1, 0, 0), 90)
    ring.translate(App.Vector(bx, D - T + 0.01, bz))
    body = body.fuse(ring.extrude(App.Vector(0, -bdepth, 0)))
    # postes del módulo: llegan a la cara de la placa del lado del zumbador
    post_l = BUZ_STACK - BUZ_PCB_T
    for (hx, hz) in buzzer_holes():
        body = body.fuse(tower(App.Vector(hx, D - T, hz), App.Vector(0, -1, 0), post_l, BUZ_POST_D,
                               BUZ_TIP_D, BUZ_TIP_L, flare=2.0))
        body = body.cut(cyl(BUZ_PILOT_D / 2.0, BUZ_PILOT_L + 0.1,
                            App.Vector(hx, D - T - post_l - 0.1, hz), App.Vector(0, 1, 0)))
    for (gx, gz) in [(0, 0)] + [(3.6 * math.cos(a * math.pi / 3), 3.6 * math.sin(a * math.pi / 3)) for a in range(6)]:
        body = body.cut(back_cut(bx + gx, bz + gz, Part.Face(Part.Wire(Part.makeCircle(0.9)))))

    if LABELS and os.path.exists(FONT):
        for (txt, x, z) in label_spots():
            body = body.cut(engrave(txt, x, z))
    return body


def clamp_spots():
    """Centros (x, u) de las torretas de los pisadores: dos bajo el cristal y dos encima."""
    ub = GLASS_U0 - 4.5
    ut = GLASS_U0 + GLASS_PH + 4.5
    return [(-CLAMP_X, ub), (CLAMP_X, ub), (-CLAMP_X, ut), (CLAMP_X, ut)]


def post_spots():
    xi = W / 2.0 - T - POST_D / 2.0 + 1.0
    # las delanteras, detrás del corte del frente (2,5 mm de margen a media altura)
    zf = HB + LIP_H + TAB_GAP + TAB_T + POST_H / 2.0
    yf = (SPLIT_N + 2.5 + POST_D / 2.0 + zf * S) / C
    yb = D - T - POST_D / 2.0 + 1.0
    return [(-xi, yf), (xi, yf), (-xi, yb), (xi, yb)]


def ups_port_z():
    return T + UPS_LIFT + UPS_PORT_ZC


def dk_port_z():
    return T + DK_LIFT + DK_PORT_ZC


def label_spots():
    cx, cz = CHARGE[0], CHARGE[1]
    return [("CARGA", cx, cz - CHARGE_FLANGE[1] / 2.0 - 4.5),
            ("ON/OFF", SWITCH[0], SWITCH[1] + SWITCH_FLANGE[1] / 2.0 + 4.5),
            ("PT100", GX16_PT100[0], GX16_PT100[1] - 13.0),
            ("CELDA", GX16_CELDA[0], GX16_CELDA[1] - 13.0),
            ("COPRO", DK_X, dk_port_z() - 9.0)]


def engrave(txt, x, z, size=4.2, depth=0.6):
    """Texto grabado en la cara exterior de la pared trasera, legible desde detrás."""
    chars = Part.makeWireString(txt, FONT, size, 0)
    faces = []
    for wires in chars:
        if wires:
            faces.append(Part.makeFace(wires, "Part::FaceMakerBullseye"))
    comp = Part.makeCompound(faces)
    bb = comp.BoundBox
    comp.translate(App.Vector(-bb.Center.x, -bb.Center.y, 0))
    solid = comp.extrude(App.Vector(0, 0, depth + 1.0))
    # local (x, y, z) -> mundo (-x, z, y): visto desde detrás, la x del texto va hacia -X
    m = App.Matrix(-1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1)
    solid.transformShape(m)
    solid.translate(App.Vector(x, D - depth, z))
    return solid


# ---------------------------------------------------------------- base
def make_base():
    outer, inner = wedge(0.0), wedge(T)
    slab = box(-W, -10, -1, 2 * W, D + 20, HB + 1)
    base = outer.common(slab).cut(inner.common(box(-W, -10, T, 2 * W, D + 20, HB + 1)))

    # labio de centrado: solo laterales y trasera (el frente inclinado barrería un labio al bajar el cuerpo)
    lip = wedge(T + FITL).cut(wedge(T + FITL + LIP_T)).common(box(-W, 22.0, HB - 0.5, 2 * W, D, LIP_H + 0.5))
    base = base.fuse(lip)

    # columnas de los tornillos de cierre (atornillado desde abajo)
    inside = wedge(T + FITL)          # por encima de la junta, la columna no entra en la pared del cuerpo
    for (px, py) in post_spots():
        col = cyl(POST_D / 2.0, HB, App.Vector(px, py, 0)).common(outer)
        col = col.fuse(cyl(POST_D / 2.0, LIP_H, App.Vector(px, py, HB - 0.01)).common(inside))
        base = base.fuse(col)
        base = base.cut(cyl(SCREW_D / 2.0, HB + LIP_H + 2, App.Vector(px, py, -1)))
        base = base.cut(cyl(SCREW_HEAD_D / 2.0, SCREW_HEAD_H + 1, App.Vector(px, py, -1)))

    # patas de goma
    for fx in (-W / 2.0 + 18, W / 2.0 - 18):
        for fy in (18.0, D - 18.0):
            base = base.cut(cyl(FOOT_D / 2.0, FOOT_DEPTH + 1, App.Vector(fx, fy, -1)))

    # UPS: 4 torretas con inserto M2.5
    yc = ups_center_y()
    for (hx, hy) in UPS_HOLES:
        px, py = UPS_X + hy, yc - hx
        base = base.fuse(cyl(UPS_POST_D / 2.0, UPS_LIFT + 0.5, App.Vector(px, py, T - 0.5)))
        # el portapilas no deja engordarla: nervio de 2.4 mm hacia fuera (lejos del portapilas), de 6 mm
        # o hasta la pared trasera (por dentro del cuerpo)
        if hx > 0:                                   # torretas delanteras: el nervio va hacia -Y
            rl = 6.0
            base = base.fuse(box(px - 1.2, py - rl, T - 0.5, 2.4, rl, UPS_LIFT + 0.5))
        else:                                        # traseras: hacia +Y, sin pasar del labio
            rl = min(6.0, D - T - FITL - 0.15 - py)
            base = base.fuse(box(px - 1.2, py, T - 0.5, 2.4, rl, UPS_LIFT + 0.5))
        base = base.cut(cyl(INSERT_M25_D / 2.0, INSERT_M25_L + 0.1, App.Vector(px, py, T + UPS_LIFT - INSERT_M25_L)))

    # DevKitC: nervio central bajo el PCB (entre las dos filas de dupont), tope delantero con ranura y
    # paso para una brida cerca del USB
    y0 = dk_y0()
    rib = box(DK_X - 5.0, y0 + 4.0, T - 0.5, 10.0, DK_LEN - 8.0, DK_LIFT + 0.5)
    base = base.fuse(rib)
    fork = box(DK_X - 8.0, y0 - 3.0, T - 0.5, 16.0, 3.0 + 4.0, DK_LIFT + 1.6 + 3.0 + 0.5)
    fork = fork.cut(box(DK_X - 9.0, y0 - 0.01, T + DK_LIFT - 0.1, 18.0, 5.0, 1.6 + 0.3))
    fork = fork.cut(box(DK_X - 9.0, y0, T + DK_LIFT - 0.1, 18.0, 5.0, 10.0))   # libre por encima del PCB
    base = base.fuse(fork)
    base = base.cut(box(DK_X - 6.0, y0 + DK_LEN - 16.0, T + DK_LIFT - 6.0, 12.0, 4.0, 3.0))  # brida

    # MAX31865 y NAU7802: postes con agujero piloto (M2.5 rosca chapa) y los topes del MAX31865
    for (px, py) in module_posts():
        base = base.fuse(tower(App.Vector(px, py, T), App.Vector(0, 0, 1), MOD_LIFT, MOD_POST_D, MOD_TIP_D, MOD_TIP_L))
    # MAX31865: nervio de apoyo a lo largo del borde de los pines, con un reborde que lo retiene
    y0l, y1l = MAX_AT[1] + MAX_LEDGE[0], MAX_AT[1] + MAX_LEDGE[1]
    base = base.fuse(box(MAX_AT[0], y0l, T - 0.5, MAX_SIZE[0], y1l - y0l, MOD_LIFT + 0.5))
    base = base.fuse(box(MAX_AT[0], y0l, T + MOD_LIFT - 0.01, MAX_SIZE[0], -MAX_LEDGE[0] - 0.3, 1.6 + 1.0))
    for gx in (MAX_AT[0] + 4.0, MAX_AT[0] + MAX_SIZE[0] - 6.4):          # dos cartelas por delante
        base = base.fuse(box(gx, y0l - 2.5, T - 0.5, 2.4, 2.5, 6.0))
    for (px, py) in module_posts():
        base = base.cut(cyl(MOD_PILOT_D / 2.0, MOD_PILOT_L + 0.1, App.Vector(px, py, T + MOD_LIFT - MOD_PILOT_L)))

    # placa de rieles: 4 postes con agujero piloto para M2 rosca chapa
    for (px, py) in rails_holes():
        base = base.fuse(tower(App.Vector(px, py, T), App.Vector(0, 0, 1), RAILS_LIFT, RAILS_POST_D,
                               RAILS_TIP_D, RAILS_TIP_L))
        base = base.cut(cyl(RAILS_PILOT_D / 2.0, RAILS_PILOT_L + 0.1,
                            App.Vector(px, py, T + RAILS_LIFT - RAILS_PILOT_L)))
    return base.removeSplitter()


def buzzer_module_local():
    """Módulo Keyes del zumbador, detallado, en su sistema propio: placa en el plano XZ con la cara de los
    componentes en y = 0 (ellos en y > 0), x = 0 en el eje, z = 0 en el borde del lado del zumbador y el
    conector en z = BUZ_PCB_L. Devuelve [(nombre, sólido, color)]."""
    w, l, t = BUZ_PCB_W, BUZ_PCB_L, BUZ_PCB_T
    zc = l - BUZ_TO_TOP                                   # centro del zumbador
    can_h = BUZ_STACK - t
    hz = l - BUZ_HOLE_IN
    # placa con las esquinas redondeadas (r 1) y los dos agujeros de Ø3
    f = rrect(w, l, 1.0)
    f.rotate(App.Vector(0, 0, 0), App.Vector(1, 0, 0), 90)          # XY -> XZ (la normal queda en -Y)
    f.translate(App.Vector(0, 0, l / 2.0))
    pcb = f.extrude(App.Vector(0, -t, 0))
    for sx in (-1, 1):
        pcb = pcb.cut(cyl(1.5, t + 2, App.Vector(sx * BUZ_HOLE_PITCH / 2.0, 1.0, hz), App.Vector(0, -1, 0)))
        ring = cyl(2.4, 0.05, App.Vector(sx * BUZ_HOLE_PITCH / 2.0, 0, hz), App.Vector(0, 1, 0)).cut(
            cyl(1.5, 1, App.Vector(sx * BUZ_HOLE_PITCH / 2.0, -0.5, hz), App.Vector(0, 1, 0)))
        pcb = pcb.fuse(ring)
    # zumbador: cuerpo negro con el borde superior achaflanado, pegatina blanca y agujero de sonido
    can = cyl(6.0, can_h, App.Vector(0, 0, zc), App.Vector(0, 1, 0))
    top_edges = [e for e in can.Edges if abs(e.BoundBox.YMin - can_h) < 1e-6 and abs(e.BoundBox.YMax - can_h) < 1e-6]
    can = can.makeChamfer(0.6, top_edges)
    can = can.cut(cyl(1.0, 2.0, App.Vector(0, can_h - 1.5, zc), App.Vector(0, 1, 0)))
    seal = cyl(5.0, 0.15, App.Vector(0, can_h, zc), App.Vector(0, 1, 0))
    # conector acodado de 3 pines (paso 2,54), boca hacia el borde
    housing = box(-4.95, 0, l - 6.0, 9.9, 5.8, 6.4)
    housing = housing.cut(box(-4.2, 0.8, l - 4.5, 8.4, 4.2, 5.0))          # boca
    pins = []
    for i in (-1, 0, 1):
        x = i * 2.54
        pins.append(box(x - 0.32, -2.5, l - 8.6, 0.64, 2.5 + 3.1, 0.64))        # baja a la placa
        pins.append(box(x - 0.32, 2.5, l - 8.6, 0.64, 0.64, 7.5))               # entra en la carcasa
        pins.append(cyl(0.9, 0.05, App.Vector(x, 0, l - 8.3), App.Vector(0, 1, 0)))  # pad
    # transistor SOT-23 y la serigrafía no: solo el encapsulado
    sot = box(7.0, 0, zc - 2.5, 1.3, 1.0, 2.9)                   # a la derecha del zumbador
    return [("Placa", pcb.removeSplitter(), (0.80, 0.10, 0.10)),
            ("Cuerpo_zumbador", can, (0.08, 0.08, 0.09)),
            ("Pegatina", seal, (0.92, 0.92, 0.90)),
            ("Conector", housing, (0.95, 0.94, 0.90)),
            ("Pines", Part.makeCompound(pins), (0.85, 0.70, 0.30)),
            ("Transistor", sot, (0.10, 0.10, 0.10))]


def buzzer_module_parts():
    """El módulo colocado en la caja: componentes hacia la pared trasera, zumbador en la rejilla."""
    bx, bz = BUZZER[0], BUZZER[1]
    yp = D - T - 0.01 - (BUZ_STACK - BUZ_PCB_T)
    out = []
    for name, s, col in buzzer_module_local():
        s = s.copy()
        s.translate(App.Vector(bx, yp, bz - (BUZ_PCB_L - BUZ_TO_TOP)))
        out.append((name, s, col))
    return out


def buzzer_holes():
    bx, bz = BUZZER[0], BUZZER[1]
    hz = bz + BUZ_TO_TOP - BUZ_HOLE_IN
    return [(bx - BUZ_HOLE_PITCH / 2.0, hz), (bx + BUZ_HOLE_PITCH / 2.0, hz)]


def module_posts():
    """(x, y) de los postes con tornillo del MAX31865 y del NAU7802 en el mundo."""
    out = [(MAX_AT[0] + hx, MAX_AT[1] + hy) for (hx, hy) in MAX_HOLES]
    out += [(NAU_AT[0] + hx, NAU_AT[1] + hy) for (hx, hy) in NAU_HOLES]
    return out


def max31865_local():
    """MAX31865 de Adafruit (3328) desde su .brd: placa 25,4 x 27,94 con la cara inferior en z = 0."""
    w, l, t = MAX_SIZE[0], MAX_SIZE[1], 1.6
    f = rrect(w, l, 2.54)
    f.translate(App.Vector(w / 2.0, l / 2.0, 0))
    pcb = f.extrude(App.Vector(0, 0, t))
    for (hx, hy) in MAX_HOLES:
        pcb = pcb.cut(cyl(1.25, t + 2, App.Vector(hx, hy, -1)))
    blocks, metal = [], []
    for cx in (9.271, 16.256):                      # borneras de 2 vías, paso 3,5, la entrada hacia +Y
        b = box(cx - 3.5, 24.257 - 3.6, t, 7.0, 7.0, 8.5)
        for px in (cx - 1.75, cx + 1.75):
            b = b.cut(box(px - 1.3, 24.257 + 1.0, t + 1.0, 2.6, 3.0, 3.6))          # boca del cable
            b = b.cut(cyl(1.2, 3.0, App.Vector(px, 24.257 - 0.6, t + 6.0)))        # tornillo
            metal.append(cyl(1.1, 0.6, App.Vector(px, 24.257 - 0.6, t + 6.8)))
            metal.append(box(px - 0.5, 24.257 - 0.5, -3.0, 1.0, 1.0, 3.0))          # patas
        blocks.append(b)
    chip = box(12.192 - 2.0, 11.811 - 2.0, t, 4.0, 4.0, 0.9)
    smd = [box(x - 1.0, y - 0.65, t, 2.0, 1.3, 0.6) for (x, y) in
           ((4.572, 17.0), (4.572, 14.5), (17.272, 16.5), (17.526, 11.5), (12.7, 16.8), (4.572, 6.6))]
    smd.append(box(4.572 - 1.5, 9.0, t, 3.0, 1.7, 1.1))                             # regulador SOT23-5
    header = box(12.7 - 10.16, 2.667 - 1.27, t, 20.32, 2.54, 2.5)                   # tira de 8 pines hacia arriba
    for i in range(8):
        x = 12.7 - 8.89 + i * 2.54
        metal.append(box(x - 0.32, 2.667 - 0.32, -3.0, 0.64, 0.64, t + 3.0 + 2.5 + 6.0))
    return [("Placa", pcb.removeSplitter(), (0.10, 0.25, 0.65)),
            ("Borneras", Part.makeCompound(blocks), (0.15, 0.45, 0.85)),
            ("Componentes", Part.makeCompound([chip] + smd), (0.10, 0.10, 0.10)),
            ("Tira_pines", header, (0.08, 0.08, 0.08)),
            ("Metal", Part.makeCompound(metal), (0.80, 0.68, 0.35))]


def nau7802_local():
    """NAU7802 de Adafruit (4538 Rev C) desde su STEP (ref/adafruit/); sin él, una aproximación."""
    p = os.path.join(REF, "adafruit", "NAU7802_RevC.step")
    if not os.path.exists(p):
        w, l = NAU_SIZE
        return [("NAU7802", box(0, 0, 0, w, l, 1.6).fuse(box(4.86, 16.46, 1.6, 15.7, 6.2, 8.5)), (0.12, 0.12, 0.12))]
    s = Part.read(p)
    groups = {"Placa": [], "Bornera": [], "Metal": [], "STEMMA_QT": [], "Componentes": []}
    pcb = max(s.Solids, key=lambda so: so.BoundBox.XLength * so.BoundBox.YLength)
    for so in s.Solids:
        b = so.BoundBox
        if so.isSame(pcb):
            groups["Placa"].append(so)
        elif b.ZMax > 9.5 and so.Volume > 100:
            groups["Bornera"].append(so)
        elif b.YMin > 16.0:
            groups["Metal"].append(so)
        elif 30 < so.Volume < 60:
            groups["STEMMA_QT"].append(so)
        else:
            groups["Componentes"].append(so)
    colors = {"Placa": (0.10, 0.10, 0.11), "Bornera": (0.30, 0.72, 0.35), "Metal": (0.80, 0.80, 0.82),
              "STEMMA_QT": (0.45, 0.45, 0.47), "Componentes": (0.85, 0.75, 0.45)}
    return [(k, Part.makeCompound(v), colors[k]) for k, v in groups.items() if v]


def module_parts(which):
    """[(nombre, sólido, color)] del MAX31865 o del NAU7802 en su sitio."""
    at, parts = (MAX_AT, max31865_local()) if which == "MAX31865" else (NAU_AT, nau7802_local())
    out = []
    for n, s, c in parts:
        s = s.copy()
        s.translate(App.Vector(at[0], at[1], T + MOD_LIFT))
        out.append((n, s, c))
    return out


def rails_holes():
    cx, cy, lx, ly = RAILS
    dx, dy = lx / 2.0 - RAILS_HOLE_IN, ly / 2.0 - RAILS_HOLE_IN
    return [(cx + sx * dx, cy + sy * dy) for sx in (-1, 1) for sy in (-1, 1)]


def ups_center_y():
    """Centro del UPS en Y: la punta del USB-C queda 0.3 mm por dentro de la pared trasera."""
    return (D - T - 0.3) + UPS_PORT_TIP


def dk_y0():
    return D - T - 0.3 - DK_LEN


# ---------------------------------------------------------------- pisador
def make_clamp():
    """Pisador en coordenadas locales del frente para la torreta (0, 0); el pie mira hacia +u."""
    t = 3.0
    reach = 4.5 + FIT + 8.0                      # de la torreta a la punta del pie
    strip = box(-5.0, -5.0, -T - CLAMP_BOSS_H - t, 10.0, reach + 5.0, t)
    foot = box(-4.0, reach - 6.0, -T - CLAMP_BOSS_H, 8.0, 6.0, CLAMP_BOSS_H - LENS_T - FOAM)
    c = strip.fuse(foot)
    c = c.cut(cyl(SCREW_D / 2.0, t + 2, App.Vector(0, 0, -T - CLAMP_BOSS_H - t - 1)))
    return c.removeSplitter()


def clamp_on_face(cx, cu):
    c = make_clamp()
    if cu > GLASS_UC:                            # los de arriba miran hacia abajo
        c.rotate(App.Vector(0, 0, 0), App.Vector(0, 0, 1), 180)
    c.translate(App.Vector(cx, cu, 0))
    return on_face(c)


# ---------------------------------------------------------------- modelos de referencia (comprobaciones)
REF = os.path.join(HERE, "ref")


def display_shape():
    p = os.path.join(REF, "ESP32-S3-Touch-LCD-7B.stp")
    if not os.path.exists(p):
        return None
    d = Part.read(p)
    # STEP: X a lo largo (+X a la izquierda vista de frente), Y fondo (cristal delante en +0.8), Z alto (centro 1.02)
    # -> local del frente: x = -X, u = Z, w = Y
    m = App.Matrix(-1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1)
    d.transformShape(m)
    d.translate(App.Vector(0, GLASS_UC - 1.02, -T - 0.8))
    return on_face(d)


def encoder_shapes():
    p = os.path.join(REF, "ec11_v2.step")
    if not os.path.exists(p):
        return []
    e0 = Part.read(p)
    out = []
    for ex in (-ENC_PITCH / 2.0, ENC_PITCH / 2.0):
        e = e0.copy()
        e.translate(App.Vector(ex, ENC_U, -T - 6.5))       # eje del STEP en +z = hacia fuera
        out.append(on_face(e))
    return out


def knob_shapes():
    return [on_face(cyl(15.0, 18.0, App.Vector(ex, ENC_U, 2.0))) for ex in (-ENC_PITCH / 2.0, ENC_PITCH / 2.0)]


def ups_shape():
    """UPS simplificado para comprobar choques (el render usa el STL)."""
    yc, zb = ups_center_y(), T + UPS_LIFT
    pcb = box(UPS_X - 11.0, yc - 44.7, zb, 22.0, 89.4, 1.6)
    port = box(UPS_X - 4.43, yc + 39.0, zb + 1.6, 8.86, 7.0, 3.3)
    holder = box(UPS_X - 10.4, yc - 39.0, zb - 21.5, 20.8, 78.0, 21.5)
    keys = box(UPS_X - 3.4, yc - 29.3, zb + 1.6, 6.8, 50.5, 5.6)
    return pcb.fuse([port, holder, keys])


def ups_mesh_placement():
    """Colocación del STL del UPS: X del módulo -> -Y del mundo, Y -> X, Z -> Z."""
    rot = App.Rotation(App.Vector(0, 0, 1), -90)
    return App.Placement(App.Vector(UPS_X, ups_center_y(), T + UPS_LIFT), rot)


def devkit_shape():
    y0, zb = dk_y0(), T + DK_LIFT
    pcb = box(DK_X - DK_WID / 2, y0, zb, DK_WID, DK_LEN, 1.6)
    module = box(DK_X - 9.0, y0 + 2.0, zb + 1.6, 18.0, 25.5, 3.2)
    usb = box(DK_X - 10.5, y0 + DK_LEN - 7.3, zb + 1.6, 8.9, 7.6, 3.2).fuse(
        box(DK_X + 1.6, y0 + DK_LEN - 7.3, zb + 1.6, 8.9, 7.6, 3.2))
    pins = []
    for sx in (-1, 1):
        x = DK_X + sx * (DK_WID / 2 - 1.27)
        pins.append(box(x - 1.27, y0 + 4.0, zb - 2.5, 2.54, 56.0, 2.5))           # plástico del header
        pins.append(box(x - 1.27, y0 + 4.0, zb - 2.5 - 14.0, 2.54, 56.0, 14.0))   # dupont hembra
    return pcb.fuse([module, usb] + pins)


def small_modules():
    """MAX31865 y NAU7802 como cajas (PCB + componentes), y los GX16, interruptor y zumbador por dentro."""
    out = {}
    for name in ("MAX31865", "NAU7802"):
        out[name] = Part.makeCompound([s for (_, s, _) in module_parts(name)])
    # sitio para los cables: delante de las borneras y a los lados del NAU7802 (los STEMMA QT)
    out["Cables_MAX31865"] = box(MAX_AT[0] + 4.0, MAX_AT[1] + MAX_SIZE[1], T + MOD_LIFT + 1.6, 18.0, 8.0, 8.0)
    out["Cables_NAU7802"] = box(NAU_AT[0] + 5.0, NAU_AT[1] + NAU_SIZE[1], T + MOD_LIFT + 1.6, 15.0, 8.0, 8.0).fuse(
        [box(NAU_AT[0] - 10.0, NAU_AT[1] + 8.4, T + MOD_LIFT + 1.6, 10.0, 6.0, 3.0),
         box(NAU_AT[0] + NAU_SIZE[0], NAU_AT[1] + 8.4, T + MOD_LIFT + 1.6, 10.0, 6.0, 3.0)])
    cx, cy, lx, ly = RAILS
    zb = T + RAILS_LIFT
    out["Rieles"] = box(cx - lx / 2, cy - ly / 2, zb, lx, ly, 1.6).fuse([
        box(cx - lx / 2 + 5, cy - ly / 2 + 5, zb - 2.5, lx - 10, ly - 10, 2.5),    # soldaduras debajo
        box(cx - lx / 2 + 5, cy - ly / 2 + 5, zb + 1.6, lx - 10, ly - 10, 11.0)])  # tiras de pines y dupont
    gx = []
    for (x, z) in (GX16_PT100, GX16_CELDA):
        inside = cyl(8.0, 22.0, App.Vector(x, D - T, z), App.Vector(0, -1, 0))
        flange = cyl(9.5, 3.0, App.Vector(x, D, z), App.Vector(0, 1, 0))
        nut = cyl(10.0, 2.0, App.Vector(x, D - T, z), App.Vector(0, -1, 0))
        gx.append(inside.fuse([flange, nut]))
    out["GX16"] = gx
    sx, sz, sw, sh = SWITCH
    fw, fh = SWITCH_FLANGE
    yi = D - CLIP_WALL                                  # cara interior en el rebaje
    out["Interruptor"] = box(sx - sw / 2 + 0.2, yi - SWITCH_DEPTH - 6.0, sz - sh / 2 + 0.2, sw - 0.4,
                             SWITCH_DEPTH + 6.0 + CLIP_WALL, sh - 0.4).fuse(   # cuerpo, terminales y faston
        box(sx - fw / 2, D, sz - fh / 2, fw, 2.5, fh))                         # marco y tecla por fuera
    bx, bz, bd, bdepth = BUZZER
    yw = D - T - 0.01                                   # cara interior de la pared
    yp = yw - (BUZ_STACK - BUZ_PCB_T)                   # cara de la placa del lado del zumbador
    ztop = bz + BUZ_TO_TOP
    pcb = box(bx - BUZ_PCB_W / 2, yp - BUZ_PCB_T, ztop - BUZ_PCB_L, BUZ_PCB_W, BUZ_PCB_T, BUZ_PCB_L)
    for (hx, hz) in buzzer_holes():
        pcb = pcb.cut(cyl(1.5, 5.0, App.Vector(hx, yp + 1.0, hz), App.Vector(0, -1, 0)))
    can = cyl(bd / 2.0 - 0.2, yw - yp, App.Vector(bx, yp, bz), App.Vector(0, 1, 0))
    conn = box(bx - 5.0, yp, ztop - 7.0, 10.0, 6.0, 6.5)            # conector acodado (3 pines)
    plug = box(bx - 6.0, yp - 3.0, ztop - 0.5, 12.0, 9.5, 16.0)     # clavija y cables hacia arriba
    out["Zumbador"] = pcb.fuse([can, conn, plug])
    cx, cz, cw, ch, cr = CHARGE
    fw, fh = CHARGE_FLANGE
    out["USB_carga"] = box(cx - cw / 2 + 0.2, yi - CHARGE_DEPTH, cz - ch / 2 + 0.2, cw - 0.4,
                           CHARGE_DEPTH + CLIP_WALL, ch - 0.4).fuse([
        box(cx - 3.0, yi - CHARGE_DEPTH - 10.0, cz - 2.5, 6.0, 10.0, 5.0),         # salida de los dos cables
        box(cx - fw / 2, D, cz - fh / 2, fw, 1.6, fh)])                            # brida por fuera
    return out


# ---------------------------------------------------------------- ejecución
def build():
    bezel, body = make_shell()
    base = make_base()
    clamps = [clamp_on_face(cx, cu) for (cx, cu) in clamp_spots()]
    return bezel, body, base, clamps


def face_move(du, dw):
    """Desplazamiento en el mundo de du a lo largo del frente y dw hacia fuera (normal al frente)."""
    return App.Vector(0, du * S - dw * C, du * C + dw * S)


def check(bezel, body, base, clamps):
    """Choques entre las piezas impresas y los modelos de los componentes (mm3), y el montaje del frente."""
    printed = {"frente": bezel, "cuerpo": body, "base": base}
    for i, c in enumerate(clamps):
        printed["pisador%d" % (i + 1)] = c
    parts = {}
    d = display_shape()
    if d is not None:
        parts["7B"] = d
    for i, e in enumerate(encoder_shapes()):
        parts["EC11_%d" % (i + 1)] = e
    parts["UPS"] = ups_shape()
    parts["DevKitC"] = devkit_shape()
    for k, v in small_modules().items():
        if isinstance(v, list):
            for i, s in enumerate(v):
                parts["%s_%d" % (k, i + 1)] = s
        else:
            parts[k] = v
    print("Comprobación de choques (mm3):")
    worst = 0.0

    def report(name, v):
        nonlocal worst
        if v > 0.5:
            print("  %-34s %.1f" % (name, v))
        worst = max(worst, v)

    for pn, ps in printed.items():
        for cn, cs in parts.items():
            if ps.BoundBox.intersect(cs.BoundBox):
                report("%s x %s" % (pn, cn), ps.common(cs).Volume)
    if "7B" in parts:
        for cn in (("UPS", "DevKitC", "MAX31865", "NAU7802", "Rieles")):
            report("7B x %s" % cn, parts["7B"].common(parts[cn]).Volume)
    report("cuerpo x base", body.common(base).Volume)
    report("frente x cuerpo", bezel.common(body).Volume)
    report("frente x base", bezel.common(base).Volume)

    # Montaje: el frente con todo lo que lleva (7B, encoders, pisadores) entra SLIDE mm más bajo, empujado
    # hacia dentro desde 30 mm, y luego sube SLIDE mm. En ningún punto debe tocar el cuerpo (aún sin la base).
    group = [("frente", bezel)] + [("pisador%d" % (i + 1), c) for i, c in enumerate(clamps)]
    group += [(k, v) for k, v in parts.items() if k == "7B" or k.startswith("EC11")]
    for (du, dw) in ((-SLIDE, 30.0), (-SLIDE, 15.0), (-SLIDE, 6.0), (-SLIDE, 2.0), (-SLIDE, 0.0),
                     (-SLIDE * 0.5, 0.0), (-1.0, 0.0)):
        mv = face_move(du, dw)
        for n, s in group:
            m = s.copy()
            m.translate(mv)
            if m.BoundBox.intersect(body.BoundBox):
                report("montaje (u %.1f, fuera %.0f): %s x cuerpo" % (du, dw, n), m.common(body).Volume)
    print("  peor: %.1f mm3" % worst)
    return worst


if __name__ == "__main__" or not App.GuiUp:
    if not globals().get("CAJA_NO_RUN"):
        bezel, body, base, clamps = build()
        doc = App.newDocument("caja")
        for name, shape in (("Frente", bezel), ("Cuerpo", body), ("Base", base), ("Pisador", make_clamp())):
            o = doc.addObject("Part::Feature", name)
            o.Shape = shape
            out = os.path.join(HERE, "caja_%s.stl" % name.lower())
            Mesh.export([o], out)
            bb = shape.BoundBox
            print("%-8s %.0f x %.0f x %.0f mm, %.0f cm3 -> %s" % (name, bb.XLength, bb.YLength, bb.ZLength,
                                                                shape.Volume / 1000.0, os.path.basename(out)))
        doc.recompute()
        check(bezel, body, base, clamps)
