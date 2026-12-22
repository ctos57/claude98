#!/usr/bin/env python3
"""traducciones.py -> app/idioma_tabla.h"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from traducciones import T
vistos = set()
lin = ["/* Generado por herramientas/generar_idioma.py: no tocar a mano */",
       "static const char *const g_tabla[][3] = {"]
for es, en, fr in T:
    assert es not in vistos, es
    vistos.add(es)
    lin.append('    {"%s",\n     "%s",\n     "%s"},' % (es, en, fr))
lin.append("};")
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "app", "idioma_tabla.h")
open(out, "w", encoding="utf-8").write("\n".join(lin) + "\n")
print(len(T), "textos")
