#!/usr/bin/env python3
"""Build and run the automated tests (Windows): engine API, old-vault compatibility, image recognition, ZIP reader.

Usage: ``python3 scripts/test.py``. Uses temporary data folders only: never touches your real vault.
No mouse / keyboard input is simulated (the game window targeted by the tests does not exist).
"""

import filecmp
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from build import CORE_LIBS, ROOT, SRC, build_core, clean_side_files, zig  # noqa: E402

TESTS = os.path.join(ROOT, "tests")
OUT = os.path.join(ROOT, "build", "tests")


def run(title, cmd):
    print(f"\n=== {title}", flush=True)
    return subprocess.call(cmd) == 0


def zip_case(tmp, exe):
    """Archive with stored + deflated entries, subfolders, UTF-8 names and a path-traversal name."""
    src = os.path.join(tmp, "zip-src")
    os.makedirs(os.path.join(src, "sous dossier", "é"))
    files = {
        "a.txt": b"bonjour\n" * 100,
        "sous dossier/b.bin": os.urandom(200_000),
        "sous dossier/é/vide.txt": b"",
    }
    archive = os.path.join(tmp, "test.zip")
    with zipfile.ZipFile(archive, "w") as z:
        for i, (name, data) in enumerate(files.items()):
            with open(os.path.join(src, name), "wb") as fh:
                fh.write(data)
            z.writestr(name, data, zipfile.ZIP_DEFLATED if i % 2 == 0 else zipfile.ZIP_STORED)
        z.writestr("../dehors.txt", b"refuse")
    dst = os.path.join(tmp, "zip-dst")
    os.makedirs(dst)
    if not run("Lecteur ZIP de l'installeur", [exe, archive, dst]):
        return False
    same = all(
        os.path.isfile(os.path.join(dst, n))
        and filecmp.cmp(os.path.join(src, n), os.path.join(dst, n), shallow=False)
        for n in files
    )
    outside = os.path.exists(os.path.join(tmp, "dehors.txt"))
    print("ok    contenu identique" if same else "ECHEC: contenu différent")
    print("ok    nom dangereux ignoré" if not outside else "ECHEC: fichier écrit hors du dossier")
    return same and not outside


def main():
    os.makedirs(OUT, exist_ok=True)
    build_core(OUT)
    gui = os.path.join(SRC, "gui")
    zig(["-static", os.path.join(TESTS, "api_test.cpp"), "-o", os.path.join(OUT, "api_test.exe")], gui)
    core = os.path.join(SRC, "core")
    zig([os.path.join(TESTS, "vision_test.cpp"), "vamcore.rc", "-o", os.path.join(OUT, "vision_test.exe")]
        + CORE_LIBS, core)
    zig(["-static", os.path.join(TESTS, "zip_test.cpp"), "-o", os.path.join(OUT, "zip_test.exe")], TESTS)
    clean_side_files(OUT)

    results = {}
    with tempfile.TemporaryDirectory(prefix="vam-tests-") as tmp:
        api = os.path.join(OUT, "api_test.exe")
        results["API du moteur"] = run("API du moteur (vamcore.dll)", [api, os.path.join(tmp, "neuf")])
        legacy = os.path.join(tmp, "ancien", "data")
        os.makedirs(legacy)
        shutil.copy(os.path.join(TESTS, "fixtures", "node-vault", "vault.enc"), legacy)
        results["Coffre de l'ancienne version"] = run(
            "Coffre créé par l'ancienne version (Node)", [api, "--node-vault", os.path.dirname(legacy)]
        )
        results["Reconnaissance d'image"] = run("Reconnaissance d'image", [os.path.join(OUT, "vision_test.exe")])
        results["Lecteur ZIP"] = zip_case(tmp, os.path.join(OUT, "zip_test.exe"))

    print("\n=== Résumé")
    for name, ok in results.items():
        print(f"{'ok   ' if ok else 'ECHEC'} {name}")
    sys.exit(0 if all(results.values()) else 1)


if __name__ == "__main__":
    main()
