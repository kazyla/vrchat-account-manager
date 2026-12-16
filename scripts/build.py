#!/usr/bin/env python3
"""Compile VRC Account Manager (GUI + installer). Requirements: pip install ziglang.
The engine (Node SEA) is built separately:  cd engine && npm install && node tools/build.js win
(see README). If engine/dist/engine exists it is bundled into the package and the installer.
Usage: python3 scripts/build.py"""
import os, shutil, subprocess, sys
root = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
dist = os.path.join(root, 'dist', 'VRC-Account-Manager')
os.makedirs(dist, exist_ok=True)
subprocess.check_call([sys.executable, os.path.join(root, 'i18n', 'gen.py')])
subprocess.check_call([sys.executable, os.path.join(root, 'i18n', 'gen_installer.py')])
shutil.copyfile(os.path.join(root, 'gui', 'i18n.inc'), os.path.join(root, 'installer', 'i18n.inc'))
gui = os.path.join(root, 'gui')
exe = os.path.join(dist, 'VRC Account Manager.exe')
subprocess.check_call([sys.executable, '-m', 'ziglang', 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O2', '-municode', '-Wall',
    '-Wno-unused-function', '-Wl,--subsystem,windows', '-static', 'main.cpp', 'transport_win.cpp', 'app.rc', '-o', exe,
    '-lcomctl32', '-lwinhttp', '-lshell32', '-luser32', '-lgdi32', '-ladvapi32', '-lcomdlg32', '-lole32', '-lmsimg32'], cwd=gui)
for f in os.listdir(dist):
    if f.endswith('.pdb'): os.remove(os.path.join(dist, f))
eng = os.path.join(root, 'engine', 'dist', 'engine')
if os.path.isdir(eng):
    # NB : ne jamais exclure les dossiers « build » : libnut.node est dans build/Release
    dst = os.path.join(dist, 'engine')
    shutil.rmtree(dst, ignore_errors=True)
    shutil.copytree(eng, dst, ignore=shutil.ignore_patterns('systray2', '.bin'))
    for junk in ('app.js', 'style.css'):
        p = os.path.join(dst, 'public', junk)
        if os.path.exists(p): os.remove(p)
else:
    print('WARNING: engine/dist/engine not found - build the engine first.')
subprocess.check_call([sys.executable, os.path.join(root, 'installer', 'build-installer.py'), dist, os.path.join(root, 'dist')])

for f in os.listdir(os.path.join(root, 'dist')):
    if f.endswith('.pdb'): os.remove(os.path.join(root, 'dist', f))
