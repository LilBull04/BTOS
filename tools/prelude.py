#!/usr/bin/env python3
"""Range kernel/prelude.js dans un tableau C (kernel/js_prelude.h). Les commentaires de ligne sont retirés."""
import os

ici = os.path.dirname(os.path.abspath(__file__))
lignes = open(os.path.join(ici, "..", "kernel", "prelude.js"), encoding="utf-8").read().splitlines()
sortie = ["/* Fichier fabriqué par tools/prelude.py à partir de kernel/prelude.js : ne pas modifier ici. */",
          "static const char PRELUDE[] ="]
for l in lignes:
    l = l.rstrip()
    if not l or l.lstrip().startswith("//"):
        continue
    octets = l.encode("utf-8")
    texte = "".join(chr(c) if 32 <= c < 127 and c not in (34, 92, 63) else "\\" + format(c, "03o") for c in octets)
    sortie.append('"' + texte + '\\n"')
sortie.append(";")
open(os.path.join(ici, "..", "kernel", "js_prelude.h"), "w", encoding="utf-8", newline="\n").write("\n".join(sortie) + "\n")
