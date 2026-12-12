# Módulo Keyes del zumbador activo, solo, como documento de FreeCAD y una imagen para compararlo con la foto:
#   "C:\Program Files\FreeCAD 1.1\bin\freecad.exe" modulo_zumbador.py
# -> modulo_zumbador.FCStd y renders/modulo_zumbador.png. Las medidas están en caja.py (BUZ_*).
# Al terminar escribe renders/LISTO.txt y se cierra sola.

import os
import traceback

import FreeCAD as App
import FreeCADGui as Gui

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "renders")
LOG = os.path.join(OUT, "LISTO.txt")


def pump(n=6):
    for _ in range(n):
        Gui.updateGui()


def main():
    ns = {"__file__": os.path.join(HERE, "caja.py"), "__name__": "caja", "CAJA_NO_RUN": True}
    exec(open(ns["__file__"], encoding="utf-8").read(), ns)
    doc = App.newDocument("modulo_zumbador")
    pump()
    for name, shape, color in ns["buzzer_module_local"]():
        o = doc.addObject("Part::Feature", name)
        o.Shape = shape
        o.ViewObject.ShapeColor = color
        o.ViewObject.DisplayMode = "Flat Lines"
        o.ViewObject.LineColor = (0.30, 0.30, 0.33)
    doc.recompute()
    pump()
    view = Gui.ActiveDocument.ActiveView
    view.setCameraType("Perspective")
    # como la foto: mirando la cara de los componentes, con el conector arriba a la derecha
    view.setCameraOrientation(App.Rotation(App.Vector(0, 0, 1), 200).multiply(
        App.Rotation(App.Vector(1, 0, 0), 125)).Q)
    pump()
    view.fitAll()
    pump()
    view.saveImage(os.path.join(OUT, "modulo_zumbador.png"), 1200, 900, "White")
    view.viewIsometric()
    view.fitAll()
    doc.saveAs(os.path.join(HERE, "modulo_zumbador.FCStd"))


try:
    main()
    open(LOG, "w").write("ok\n")
except Exception:
    open(LOG, "w").write(traceback.format_exc())
os._exit(0)
