#!/usr/bin/env python3
"""Construit VRC-Account-Manager-Setup.exe (installeur) et uninstall.exe.
Prérequis : pip install ziglang. Dossier de l'application : ../pkg/VRC-Account-Manager (ou argument 1)."""
import os, struct, subprocess, sys, zipfile

here = os.path.dirname(os.path.abspath(__file__))
app = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(here, '..', 'dist', 'VRC-Account-Manager')
out = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 else os.path.join(here, 'out')
os.makedirs(out, exist_ok=True)

def zig(src, rc, exe, libs):
    cmd = [sys.executable, '-m', 'ziglang', 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O2', '-municode', '-Wall',
           '-Wl,--subsystem,windows', '-static', os.path.join(here, src), os.path.join(here, rc), '-o', exe] + libs
    subprocess.check_call(cmd, cwd=here)

libs = ['-lcomctl32', '-lshell32', '-luser32', '-lgdi32', '-ladvapi32', '-lole32', '-luuid']
unin = os.path.join(out, 'uninstall.exe')
setup = os.path.join(out, 'VRC-Account-Manager-Setup.exe')
zig('uninstall.cpp', 'uninstall.rc', unin, libs)

# archive : contenu de l'application + uninstall.exe (liens symboliques et dossiers .bin exclus)
zpath = os.path.join(out, 'payload.zip')
with zipfile.ZipFile(zpath, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for root, dirs, files in os.walk(app):
        dirs[:] = [d for d in dirs if d != '.bin']
        for f in files:
            p = os.path.join(root, f)
            if os.path.islink(p) or not os.path.isfile(p):
                continue
            z.write(p, os.path.relpath(p, app).replace(os.sep, '/'))
    z.write(unin, 'uninstall.exe')

zig('setup.cpp', 'setup.rc', setup, libs)
data = open(zpath, 'rb').read()
with open(setup, 'ab') as f:
    f.write(data)
    f.write(struct.pack('<Q', len(data)) + b'GVZIP001')
os.remove(zpath)
print('OK', setup, os.path.getsize(setup), unin, os.path.getsize(unin))
