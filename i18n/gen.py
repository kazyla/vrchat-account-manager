# -*- coding: utf-8 -*-
"""Génère i18n_table.inc à partir de table.py (clé = texte français tel qu'écrit dans le code C++)."""
import sys, os
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here)
from table import T
out = os.path.join(here, '..', 'gui', 'i18n_table.inc')
with open(out, 'w', encoding='utf-8') as f:
    f.write('// Fichier généré par i18n/gen.py à partir de i18n/table.py — ne pas modifier à la main.\n')
    f.write('struct TrRow { const wchar_t* fr; const wchar_t* en; const wchar_t* zh; };\nstatic const TrRow kTr[] = {\n')
    for fr, en, zh in T:
        f.write('  {L"%s", L"%s", L"%s"},\n' % (fr, en, zh))
    f.write('};\n')
print(len(T), 'entrées ->', out)
