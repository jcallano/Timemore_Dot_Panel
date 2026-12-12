# Render de la maqueta v0 con el visor de FreeCAD (la 7B y los EC11 reales de ref/).
#
# Con la interfaz gráfica (no con freecadcmd):
#   "C:\Program Files\FreeCAD 1.1\bin\freecad.exe" render_maqueta.py
# Abre FreeCAD, deja en renders/ las vistas y se cierra sola (renders/LISTO.txt al terminar).

import math
import os
import re
import traceback

import FreeCAD as App
import FreeCADGui as Gui
import Part

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "renders")
os.makedirs(OUT, exist_ok=True)
LOG = os.path.join(OUT, "LISTO.txt")
W, H = 1600, 1000

KNOB_D, KNOB_H, KNOB_GAP = 30.0, 18.0, 2.0   # perilla de muestra: diámetro, alto y separación del frente
EC11_BODY_H = 6.5                             # STEP ec11 v2: cuerpo sobre la cara del PCB (z = 0), eje en +z


def pump():
    Gui.updateGui()


def main():
    ns = {"__file__": os.path.join(HERE, "maqueta_frente.py"), "__name__": "maqueta"}
    exec(open(ns["__file__"], encoding="utf-8").read(), ns)
    front, PLATE_T, TILT = ns["front"], ns["PLATE_T"], ns["TILT"]
    DISPLAY, ZC, FRONT_Y = ns["DISPLAY"], ns["DISPLAY_ZC"], ns["DISPLAY_FRONT"]
    ec11_path = os.path.join(HERE, "ref", "ec11_v2.step")
    EC11 = Part.read(ec11_path) if os.path.exists(ec11_path) else None

    doc = App.newDocument("render_maqueta")
    Gui.activateWorkbench("PartWorkbench")
    pump()

    # Del sistema de la maqueta (X ancho, Y arriba a lo largo del frente, Z hacia atrás) al mundo (Z arriba):
    # de pie con la espalda hacia +Y y la cara vista hacia -Y, inclinado TILT hacia atrás.
    stand = App.Rotation(App.Vector(1, 0, 0), -TILT).multiply(
        App.Rotation(App.Vector(0, 0, 1), 180).multiply(App.Rotation(App.Vector(1, 0, 0), 90)))

    def add(name, shape, color, x_off, pw):
        s = shape.copy()
        # Tras el giro de 180° en Z, X queda invertido: se recoloca para que el frente vaya de x_off a x_off + pw
        s.Placement = App.Placement(App.Vector(x_off + pw, 0, 0), stand).multiply(s.Placement)
        o = doc.addObject("Part::Feature", name)
        o.Shape = s
        vo = o.ViewObject
        vo.ShapeColor = color
        vo.DisplayMode = "Flat Lines"
        vo.LineColor = (0.30, 0.30, 0.33)
        vo.LineWidth = 1.0
        return o

    x = 0.0
    for v, col in (("derecha", (0.92, 0.92, 0.90)), ("debajo", (0.80, 0.86, 0.93))):
        shape, (pw, ph), gc, encs = front(v)
        add("frente_" + v, shape, col, x, pw)
        if DISPLAY is not None:
            d = DISPLAY.copy()
            d.rotate(App.Vector(0, 0, 0), App.Vector(1, 0, 0), -90)
            d.translate(App.Vector(gc[0], gc[1] - ZC, PLATE_T + FRONT_Y))
            add("pantalla_" + v, d, (0.10, 0.10, 0.12), x, pw)
        for i, (ex, ey) in enumerate(encs):
            if EC11 is not None:
                e = EC11.copy()
                e.rotate(App.Vector(0, 0, 0), App.Vector(1, 0, 0), 180)   # el eje hacia la cara vista (-Z)
                e.translate(App.Vector(ex, ey, PLATE_T + EC11_BODY_H))
                add("encoder_%s_%d" % (v, i), e, (0.15, 0.35, 0.75), x, pw)
            knob = Part.makeCylinder(KNOB_D / 2.0, KNOB_H, App.Vector(ex, ey, -KNOB_GAP - KNOB_H))
            add("perilla_%s_%d" % (v, i), knob, (0.22, 0.22, 0.24), x, pw)
        x += pw + 60.0
    doc.recompute()
    pump()

    view = Gui.ActiveDocument.ActiveView
    view.setCameraType("Perspective")
    pump()

    def camera(az, elev):
        r = App.Rotation(App.Vector(0, 0, 1), az).multiply(App.Rotation(App.Vector(1, 0, 0), 90 - elev))
        view.setCameraOrientation(r.Q)
        pump()

    def fit(margin=1.06):
        view.fitAll()
        pump()
        cam = view.getCamera()
        m = re.search(r"heightAngle\s+([0-9.eE+-]+)", cam)
        if m:
            view.setCamera(cam[:m.start(1)] + repr(float(m.group(1)) * margin) + cam[m.end(1):])
        pump()

    def shot(name):
        pump()
        view.saveImage(os.path.join(OUT, name), W, H, "White")

    camera(-20, 18); fit(); shot("maqueta_frente.png")
    camera(160, 22); fit(); shot("maqueta_trasera.png")
    # Cada frente por separado, de cerca
    for v in ("derecha", "debajo"):
        for o in doc.Objects:
            o.ViewObject.Visibility = o.Name.endswith(v) or ("_%s_" % v) in o.Name
        camera(-15, 15); fit(1.04); shot("maqueta_%s.png" % v)


try:
    main()
    open(LOG, "w").write("ok\n")
except Exception:
    open(LOG, "w").write(traceback.format_exc())
os._exit(0)
