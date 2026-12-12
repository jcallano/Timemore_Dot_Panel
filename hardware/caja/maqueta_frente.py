# Maqueta v0 del frente de la caja (Timemore Dot Panel) — FreeCAD 1.1
#
# Dos frentes planos para decidir dónde van los encoders (SPEC 6, decisión 5):
#   - "derecha": encoders a la derecha de la pantalla;
#   - "debajo":  encoders debajo de la pantalla.
# Cada frente lleva un marco trasero donde encaja el cristal de la 7B y dos patas que lo dejan
# inclinado TILT grados respecto a la vertical, para probarlo en la encimera junto a la báscula.
#
# Uso:
#   - En FreeCAD: Macro > Macros... > ejecutar este archivo (crea los dos sólidos en un documento).
#   - Por consola (exporta los STL junto a este archivo):
#       "C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe" maqueta_frente.py
#
# MEDIDAS: las marcadas con (MEDIR) son nominales; hay que confirmarlas con la placa real.

import math
import os

import FreeCAD as App
import Part
import Mesh

# ---------------------------------------------------------------- parámetros
GLASS_W, GLASS_H = 193.0, 111.0   # cristal táctil de la 7B (MEDIR)
GLASS_T = 6.0                     # grosor del cristal + panel hasta la placa (MEDIR); fondo del marco trasero
VIEW_W, VIEW_H = 156.0, 92.0      # ventana visible: área activa 1024×600 (~154×90) + 1 mm (MEDIR)
VIEW_DX, VIEW_DY = 0.0, 0.0       # desplazamiento del área activa respecto al centro del cristal (MEDIR)
FIT = 0.4                         # holgura del cristal en su marco, por lado

PLATE_T = 3.0                     # grosor del frente
BORDER = 8.0                      # frente alrededor del cristal
RIM_T = 2.4                       # pared del marco trasero

ENC_HOLE = 7.4                    # agujero del eje roscado M7 del EC11 (MEDIR)
ENC_ZONE = 46.0                   # franja para los encoders (perilla de ~30-35 mm + margen)
ENC_PITCH = 55.0                  # distancia entre los dos encoders

TILT = 20.0                       # inclinación del frente respecto a la vertical [grados]
LEG_T = 4.0                       # grosor de cada pata
LEG_FRAC = 0.55                   # altura de la pata, en fracción de la altura del frente

HERE = os.path.dirname(os.path.abspath(__file__)) if "__file__" in globals() else os.getcwd()


# ---------------------------------------------------------------- piezas
# Coordenadas: X a lo ancho, Y hacia arriba (a lo largo del frente), Z hacia atrás (normal al frente).
# El frente se imprime boca abajo: su cara vista apoyada en la cama (Z = 0).

def box(x, y, z, w, h, d):
    return Part.makeBox(w, h, d, App.Vector(x, y, z))


def leg(x, plate_h):
    """Pata triangular en el plano YZ: un lado sobre el frente y otro sobre la encimera."""
    a = math.radians(90.0 - TILT)              # ángulo entre el frente y la encimera
    up = plate_h * LEG_FRAC
    foot = up * 0.9
    pts = [App.Vector(x, 0, PLATE_T),
           App.Vector(x, up, PLATE_T),
           App.Vector(x, foot * math.cos(a), PLATE_T + foot * math.sin(a)),
           App.Vector(x, 0, PLATE_T)]
    face = Part.Face(Part.makePolygon(pts))
    return face.extrude(App.Vector(LEG_T, 0, 0))


def front(variant):
    gw, gh = GLASS_W + 2 * FIT, GLASS_H + 2 * FIT
    if variant == "derecha":
        pw, ph = gw + 2 * BORDER + ENC_ZONE, gh + 2 * BORDER
        gx, gy = BORDER, BORDER
        cx = gx + gw + ENC_ZONE / 2.0
        encs = [(cx, ph / 2.0 + ENC_PITCH / 2.0), (cx, ph / 2.0 - ENC_PITCH / 2.0)]
    else:  # debajo
        pw, ph = gw + 2 * BORDER, gh + 2 * BORDER + ENC_ZONE
        gx, gy = BORDER, BORDER + ENC_ZONE
        cy = BORDER + ENC_ZONE / 2.0
        encs = [(pw / 2.0 - ENC_PITCH / 2.0, cy), (pw / 2.0 + ENC_PITCH / 2.0, cy)]

    plate = box(0, 0, 0, pw, ph, PLATE_T)
    # Ventana del área activa
    vx = gx + (gw - VIEW_W) / 2.0 + VIEW_DX
    vy = gy + (gh - VIEW_H) / 2.0 + VIEW_DY
    plate = plate.cut(box(vx, vy, -1, VIEW_W, VIEW_H, PLATE_T + 2))
    # Marco trasero donde encaja el cristal
    rim = box(gx - RIM_T, gy - RIM_T, PLATE_T, gw + 2 * RIM_T, gh + 2 * RIM_T, GLASS_T)
    rim = rim.cut(box(gx, gy, PLATE_T - 0.01, gw, gh, GLASS_T + 1))
    # Escotaduras en el marco para los cables de la fila de conectores (abajo) y el USB-C (lateral)
    rim = rim.cut(box(gx + 20, gy - RIM_T - 1, PLATE_T, gw - 40, RIM_T + 2, GLASS_T + 1))
    rim = rim.cut(box(gx + gw - 1, gy + 15, PLATE_T, RIM_T + 2, gh - 30, GLASS_T + 1))
    body = plate.fuse(rim)
    # Agujeros de los encoders
    for (ex, ey) in encs:
        hole = Part.makeCylinder(ENC_HOLE / 2.0, PLATE_T + 2, App.Vector(ex, ey, -1))
        body = body.cut(hole)
    # Patas en los dos extremos
    body = body.fuse(leg(6.0, ph)).fuse(leg(pw - 6.0 - LEG_T, ph))
    return body.removeSplitter(), (pw, ph)


# ---------------------------------------------------------------- salida
doc = App.newDocument("maqueta_frente")
for v in ("derecha", "debajo"):
    shape, (w, h) = front(v)
    obj = doc.addObject("Part::Feature", "frente_" + v)
    obj.Shape = shape
    out = os.path.join(HERE, "maqueta_frente_%s.stl" % v)
    Mesh.export([obj], out)
    print("frente %-8s %.0f x %.0f mm, volumen %.0f cm3 -> %s" % (v, w, h, shape.Volume / 1000.0, out))
doc.recompute()
