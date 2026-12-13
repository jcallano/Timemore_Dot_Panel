# Renders de la caja v1 con el visor de FreeCAD (modelos reales de ref/ donde los hay).
#
# Con la interfaz gráfica (no con freecadcmd):
#   "C:\Program Files\FreeCAD 1.1\bin\freecad.exe" render_caja.py
# Abre FreeCAD, deja en renders/ las vistas caja_*.png y se cierra sola (renders/LISTO.txt al terminar).

import os
import re
import traceback

import FreeCAD as App
import FreeCADGui as Gui
import Mesh

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "renders")
os.makedirs(OUT, exist_ok=True)
LOG = os.path.join(OUT, "LISTO.txt")
IMG_W, IMG_H = 1600, 1200
EXPLODE = 120.0      # subida del cuerpo en la vista explosionada

# Colores
C_BODY = (0.93, 0.92, 0.89)
C_FRONT = (0.90, 0.89, 0.86)
C_BASE = (0.33, 0.34, 0.36)
C_CLAMP = (0.85, 0.55, 0.20)
C_DISPLAY = (0.10, 0.10, 0.12)
C_EC11 = (0.15, 0.35, 0.75)
C_KNOB = (0.22, 0.22, 0.24)
C_UPS = (0.12, 0.45, 0.28)
C_DK = (0.08, 0.20, 0.12)
C_MAX = (0.45, 0.22, 0.62)
C_NAU = (0.78, 0.16, 0.16)
C_RAILS = (0.20, 0.45, 0.70)
C_METAL = (0.75, 0.75, 0.78)
C_BLACK = (0.12, 0.12, 0.13)


def pump():
    Gui.updateGui()


def main():
    ns = {"__file__": os.path.join(HERE, "caja.py"), "__name__": "caja", "CAJA_NO_RUN": True}
    exec(open(ns["__file__"], encoding="utf-8").read(), ns)
    bezel, body, base, clamps = ns["build"]()

    doc = App.newDocument("render_caja")
    Gui.activateWorkbench("PartWorkbench")
    pump()

    top = []     # piezas que suben con el cuerpo en la vista explosionada
    front = []   # piezas que salen hacia delante con el frente

    def add(name, shape, color, with_body=False, lines=True, with_front=False):
        o = doc.addObject("Part::Feature", name)
        o.Shape = shape
        vo = o.ViewObject
        vo.ShapeColor = color
        vo.DisplayMode = "Flat Lines" if lines else "Shaded"
        vo.LineColor = (0.30, 0.30, 0.33)
        vo.LineWidth = 1.0
        if with_body:
            top.append(o)
        if with_front:
            front.append(o)
        return o

    o_body = add("Cuerpo", body, C_BODY, True)
    o_front = add("Frente", bezel, C_FRONT, with_front=True)
    add("Base", base, C_BASE)
    for i, c in enumerate(clamps):
        add("Pisador%d" % (i + 1), c, C_CLAMP, with_front=True)
    d = ns["display_shape"]()
    if d is not None:
        add("Pantalla_7B", d, C_DISPLAY, lines=False, with_front=True)
    for i, e in enumerate(ns["encoder_shapes"]()):
        add("Encoder%d" % (i + 1), e, C_EC11, lines=False, with_front=True)
    for i, k in enumerate(ns["knob_shapes"]()):
        add("Perilla%d" % (i + 1), k, C_KNOB, with_front=True)

    ups_stl = os.path.join(HERE, "ref", "JL-1P-with-18650-battery-holder.stl")
    if os.path.exists(ups_stl):
        m = doc.addObject("Mesh::Feature", "UPS")
        m.Mesh = Mesh.Mesh(ups_stl)
        m.Placement = ns["ups_mesh_placement"]()
        m.ViewObject.ShapeColor = C_UPS
    else:
        add("UPS", ns["ups_shape"](), C_UPS)
    add("DevKitC", ns["devkit_shape"](), C_DK)
    mods = ns["small_modules"]()
    for m in ("MAX31865", "NAU7802"):
        for n, s, col in ns["module_parts"](m):
            add(m + "_" + n, s, col)
    add("Rieles", mods["Rieles"], C_RAILS)
    for i, g in enumerate(mods["GX16"]):
        add("GX16_%d" % (i + 1), g, C_METAL, True)
    add("Interruptor", mods["Interruptor"], C_BLACK, True)
    for n, s, col in ns["buzzer_module_parts"]():
        add("Zumbador_" + n, s, col, True)
    add("USB_carga", mods["USB_carga"], C_BLACK, True)
    doc.recompute()
    pump()

    view = Gui.ActiveDocument.ActiveView
    view.setCameraType("Perspective")
    pump()

    def camera(az, elev):
        r = App.Rotation(App.Vector(0, 0, 1), az).multiply(App.Rotation(App.Vector(1, 0, 0), 90 - elev))
        view.setCameraOrientation(r.Q)
        pump()

    def fit(margin=1.08):
        view.fitAll()
        pump()
        cam = view.getCamera()
        mm = re.search(r"heightAngle\s+([0-9.eE+-]+)", cam)
        if mm:
            view.setCamera(cam[:mm.start(1)] + repr(float(mm.group(1)) * margin) + cam[mm.end(1):])
        pump()

    def shot(name):
        pump()
        view.saveImage(os.path.join(OUT, name), IMG_W, IMG_H, "White")

    camera(-28, 16); fit(); shot("caja_frente.png")
    camera(152, 18); fit(); shot("caja_trasera.png")
    view.setCameraType("Orthographic")
    camera(90, 0); fit(); shot("caja_lateral.png")
    view.setCameraType("Perspective")

    o_body.ViewObject.Transparency = 78
    o_front.ViewObject.Transparency = 78
    camera(140, 32); fit(); shot("caja_interior.png")
    o_body.ViewObject.Transparency = 0
    o_front.ViewObject.Transparency = 0

    for o in top:
        o.Placement = App.Placement(App.Vector(0, 0, EXPLODE), App.Rotation()).multiply(o.Placement)
    out = ns["face_move"](0.0, 110.0)
    for o in front:
        o.Placement = App.Placement(out, App.Rotation()).multiply(o.Placement)
    camera(-35, 22); fit(); shot("caja_explosionada.png")
    camera(145, 28); fit(); shot("caja_explosionada_trasera.png")


try:
    main()
    open(LOG, "w").write("ok\n")
except Exception:
    open(LOG, "w").write(traceback.format_exc())
os._exit(0)
