import sys, os
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here)
from itable import T
out = os.path.join(here, '..', 'installer', 'i18n_inst_table.inc')
with open(out, 'w', encoding='utf-8') as f:
    f.write('// Généré par i18n/gen_installer.py — ne pas modifier à la main.\nstruct TrRow { const wchar_t* fr; const wchar_t* en; const wchar_t* zh; };\nstatic const TrRow kTr[] = {\n')
    for fr, en, zh in T: f.write('  {L"%s", L"%s", L"%s"},\n' % (fr, en, zh))
    f.write('};\n')
print(len(T))
