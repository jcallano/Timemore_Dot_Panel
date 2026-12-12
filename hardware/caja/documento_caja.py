# Guarda la caja v1 como documentos de FreeCAD, con colores (hace falta la interfaz gráfica para los colores):
#   "C:\Program Files\FreeCAD 1.1\bin\freecad.exe" documento_caja.py
#
#   caja.FCStd           solo las piezas que se imprimen: Frente, Cuerpo, Base y los 4 pisadores (en el repo)
#   caja_ensamble.FCStd  las piezas y los componentes (7B, EC11, perillas, UPS, DevKitC, módulos, GX16,
#                        interruptor, zumbador, alargador USB) en su sitio, en grupos. Pesa por el STEP de
#                        la 7B: queda fuera del repo, como ref/ (se regenera con este script).
# Las piezas son sólidos fijos (no paramétricos): para cambiar medidas, edita caja.py y vuelve a ejecutar esto.
# Al terminar escribe renders/LISTO.txt y se cierra sola.

import os
import traceback

import FreeCAD as App
import FreeCADGui as Gui
import Mesh

HERE = os.path.dirname(os.path.abspath(__file__))
LOG = os.path.join(HERE, "renders", "LISTO.txt")


def main():
    ns = {"__file__": os.path.join(HERE, "caja.py"), "__name__": "caja", "CAJA_NO_RUN": True}
    exec(open(ns["__file__"], encoding="utf-8").read(), ns)
    bezel, body, base, clamps = ns["build"]()
    rns = {"__file__": os.path.join(HERE, "render_caja.py"), "__name__": "render_caja_colores"}
    src = open(rns["__file__"], encoding="utf-8").read()
    exec(src.split("def pump")[0], rns)      # solo los colores de render_caja.py

    def feature(doc, name, shape, color, group=None, lines=True):
        o = doc.addObject("Part::Feature", name)
        o.Shape = shape
        o.ViewObject.ShapeColor = color
        o.ViewObject.DisplayMode = "Flat Lines" if lines else "Shaded"
        if group is not None:
            group.addObject(o)
        return o

    for full in (False, True):
        name = "caja_ensamble" if full else "caja"
        doc = App.newDocument(name)
        Gui.updateGui()
        g_print = doc.addObject("App::DocumentObjectGroup", "Piezas_impresas")
        feature(doc, "Frente", bezel, rns["C_FRONT"], g_print)
        feature(doc, "Cuerpo", body, rns["C_BODY"], g_print)
        feature(doc, "Base", base, rns["C_BASE"], g_print)
        for i, c in enumerate(clamps):
            feature(doc, "Pisador%d" % (i + 1), c, rns["C_CLAMP"], g_print)
        if full:
            g = doc.addObject("App::DocumentObjectGroup", "Componentes")
            d = ns["display_shape"]()
            if d is not None:
                feature(doc, "Pantalla_7B", d, rns["C_DISPLAY"], g, lines=False)
            for i, e in enumerate(ns["encoder_shapes"]()):
                feature(doc, "Encoder%d" % (i + 1), e, rns["C_EC11"], g, lines=False)
            for i, k in enumerate(ns["knob_shapes"]()):
                feature(doc, "Perilla%d" % (i + 1), k, rns["C_KNOB"], g)
            stl = os.path.join(HERE, "ref", "JL-1P-with-18650-battery-holder.stl")
            if os.path.exists(stl):
                m = doc.addObject("Mesh::Feature", "UPS")
                m.Mesh = Mesh.Mesh(stl)
                m.Placement = ns["ups_mesh_placement"]()
                m.ViewObject.ShapeColor = rns["C_UPS"]
                g.addObject(m)
            else:
                feature(doc, "UPS", ns["ups_shape"](), rns["C_UPS"], g)
            feature(doc, "DevKitC", ns["devkit_shape"](), rns["C_DK"], g)
            mods = ns["small_modules"]()
            for m in ("MAX31865", "NAU7802"):
                gm = doc.addObject("App::DocumentObjectGroup", m)
                g.addObject(gm)
                for n, s, col in ns["module_parts"](m):
                    feature(doc, m + "_" + n, s, col, gm)
            feature(doc, "Placa_rieles", mods["Rieles"], rns["C_RAILS"], g)
            for i, s in enumerate(mods["GX16"]):
                feature(doc, ("GX16_PT100", "GX16_celda")[i], s, rns["C_METAL"], g)
            feature(doc, "Interruptor", mods["Interruptor"], rns["C_BLACK"], g)
            gz = doc.addObject("App::DocumentObjectGroup", "Modulo_zumbador")
            g.addObject(gz)
            for n, s, col in ns["buzzer_module_parts"]():
                feature(doc, "Zumbador_" + n, s, col, gz)
            feature(doc, "Alargador_USB", mods["USB_panel"], rns["C_BLACK"], g)
        doc.recompute()
        Gui.updateGui()
        v = Gui.ActiveDocument.ActiveView
        v.viewIsometric()
        v.fitAll()
        doc.saveAs(os.path.join(HERE, name + ".FCStd"))


try:
    main()
    open(LOG, "w").write("ok\n")
except Exception:
    open(LOG, "w").write(traceback.format_exc())
os._exit(0)
