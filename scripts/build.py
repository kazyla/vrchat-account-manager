#!/usr/bin/env python3
"""Build VRC Account Manager: native engine (vamcore.dll), GUI, installer, uninstaller and portable zip.

Requirements: ``pip install ziglang`` (no Node.js, no Microsoft tool). Cross-compiles from any OS.
Usage: ``python3 scripts/build.py``  ->  dist/
"""

import os
import shutil
import struct
import subprocess
import sys
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SRC = os.path.join(ROOT, "src")
DIST = os.path.join(ROOT, "dist")
APP_NAME = "VRC-Account-Manager"
APP_EXE = "VRC Account Manager.exe"

CXX = ["-target", "x86_64-windows-gnu", "-std=c++17", "-O2", "-Wall", "-Wno-unused-function"]
GUI_FLAGS = ["-municode", "-Wl,--subsystem,windows", "-static"]
CORE_LIBS = ["-lbcrypt", "-lwinhttp", "-lole32", "-lwindowscodecs", "-luser32", "-lgdi32", "-lshell32"]
CORE_LIBS += ["-ladvapi32", "-luuid"]
GUI_LIBS = ["-lcomctl32", "-lshell32", "-luser32", "-lgdi32", "-ladvapi32", "-lcomdlg32", "-lole32"]
GUI_LIBS += ["-lmsimg32"]
INSTALLER_LIBS = ["-lcomctl32", "-lshell32", "-luser32", "-lgdi32", "-ladvapi32", "-lole32", "-luuid"]


def zig(args, cwd):
    """Run ``zig c++`` (from the ziglang pip package) in ``cwd``."""
    subprocess.check_call([sys.executable, "-m", "ziglang", "c++", *CXX, *args], cwd=cwd)


def clean_side_files(folder):
    """Remove debug databases and import libraries produced next to the binaries."""
    for name in os.listdir(folder):
        if name.endswith((".pdb", ".lib")):
            os.remove(os.path.join(folder, name))


def build_core(out_dir):
    """vamcore.dll: vault, accounts, TOTP, VRChat API, game automation, image recognition."""
    # NB: no -static here: with zig, -static + -shared produces a .a archive instead of a DLL.
    dll = os.path.join(out_dir, "vamcore.dll")
    zig(["-shared", "-s", "vamcore.cpp", "vamcore.rc", "-o", dll, *CORE_LIBS], os.path.join(SRC, "core"))
    return dll


def build_gui(out_dir):
    """The Win32 interface (unity build from main.cpp); loads vamcore.dll from its own folder."""
    exe = os.path.join(out_dir, APP_EXE)
    zig([*GUI_FLAGS, "-s", "main.cpp", "app.rc", "-o", exe, *GUI_LIBS], os.path.join(SRC, "gui"))
    return exe


def build_installer(app_dir, out_dir):
    """uninstall.exe, then Setup.exe = installer program + ZIP payload appended (read by zip.hpp)."""
    here = os.path.join(SRC, "installer")
    unin = os.path.join(out_dir, "uninstall.exe")
    setup = os.path.join(out_dir, f"{APP_NAME}-Setup.exe")
    zig([*GUI_FLAGS, "uninstall.cpp", "uninstall.rc", "-o", unin, *INSTALLER_LIBS], here)
    payload = os.path.join(out_dir, "payload.zip")
    with zipfile.ZipFile(payload, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name in sorted(os.listdir(app_dir)):
            z.write(os.path.join(app_dir, name), name)
        z.write(unin, "uninstall.exe")
    zig([*GUI_FLAGS, "setup.cpp", "setup.rc", "-o", setup, *INSTALLER_LIBS], here)
    with open(payload, "rb") as fh:
        data = fh.read()
    with open(setup, "ab") as fh:
        fh.write(data)
        fh.write(struct.pack("<Q", len(data)) + b"GVZIP001")
    os.remove(payload)
    clean_side_files(out_dir)
    return setup, unin


def build_portable(app_dir, out_dir):
    """Same files + portable.txt (data goes to data\\ next to the exe), zipped."""
    stage = os.path.join(out_dir, "portable", f"{APP_NAME}-Portable")
    shutil.rmtree(os.path.dirname(stage), ignore_errors=True)
    shutil.copytree(app_dir, stage)
    with open(os.path.join(stage, "portable.txt"), "w", encoding="utf-8") as fh:
        fh.write(
            "Mode portable : vos donnees (coffre chiffre, reglages, modeles) sont dans le dossier data\\.\n"
            "Portable mode: your data (encrypted vault, settings, templates) lives in the data\\ folder.\n"
            "Supprimez ce fichier pour utiliser %APPDATA%\\vrc-account-manager. / "
            "Delete this file to use %APPDATA%\\vrc-account-manager.\n"
        )
    base = os.path.join(out_dir, f"{APP_NAME}-Portable")
    archive = shutil.make_archive(base, "zip", os.path.dirname(stage), os.path.basename(stage))
    shutil.rmtree(os.path.dirname(stage))
    return archive


def main():
    subprocess.check_call([sys.executable, os.path.join(ROOT, "i18n", "gen.py")])
    shutil.rmtree(DIST, ignore_errors=True)
    app_dir = os.path.join(DIST, APP_NAME)
    os.makedirs(app_dir)
    build_core(app_dir)
    build_gui(app_dir)
    clean_side_files(app_dir)
    outputs = [*build_installer(app_dir, DIST), build_portable(app_dir, DIST)]
    for path in [os.path.join(app_dir, n) for n in sorted(os.listdir(app_dir))] + outputs:
        print(f"OK  {os.path.relpath(path, ROOT):55} {os.path.getsize(path) / 1024:8.0f} Ko")


if __name__ == "__main__":
    main()
