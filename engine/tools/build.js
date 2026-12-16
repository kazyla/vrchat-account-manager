'use strict';
/**
 * Construit la version légère.  node tools/build.js win     -> dist/engine/ (Windows)
 *                               node tools/build.js linux   -> dist/linux-test/   (test local)
 * Prérequis : `npm install` ici, puis `npm install` dans tools/sea (avec --force --os=win32 hors Windows) et dans tools/nat. Il faut utiliser Node 22.23.5 (même version que node-win-x64).
 */
const fs = require('fs');
const path = require('path');
const { execFileSync } = require('child_process');

const root = path.resolve(__dirname, '..');
const target = process.argv[2] || 'win';
const sea = process.env.SEA_TOOLS || path.resolve(root, 'tools', 'sea');
const nat = process.env.NATIVE_SRC || path.resolve(root, 'tools', 'nat');
const run = (cmd, args, opt = {}) => execFileSync(cmd, args, { cwd: root, stdio: 'inherit', ...opt });
const rm = (p) => fs.rmSync(p, { recursive: true, force: true });
const cp = (a, b) => fs.cpSync(a, b, { recursive: true });

// 1. Un seul fichier JS, minifié (tout le code + otpauth + jimp ; les modules natifs restent externes).
rm(path.join(root, 'dist'));
run(path.join(root, 'node_modules', 'esbuild', 'bin', 'esbuild'), ['main.js', '--bundle', '--platform=node', '--target=node22', '--minify', '--legal-comments=none', '--external:node:sea', '--outfile=dist/app.js', '--log-level=warning']);

// 2. Blob « single executable » généré par CE Node (même version que le node.exe cible).
run(process.execPath, ['--experimental-sea-config', 'tools/sea-config.json']);

const out = path.join(root, 'dist', target === 'win' ? 'engine' : 'linux-test');
fs.mkdirSync(out, { recursive: true });
const exe = path.join(out, target === 'win' ? 'engine.exe' : 'engine');
fs.copyFileSync(target === 'win' ? path.join(sea, 'node_modules', 'node-win-x64', 'bin', 'node.exe') : process.execPath, exe);
if (target !== 'win') fs.chmodSync(exe, 0o755);

// 3. Injection du blob dans l'exécutable.
run(process.execPath, [path.join(sea, 'node_modules', 'postject', 'dist', 'cli.js'), exe, 'NODE_SEA_BLOB', 'dist/sea.blob', '--sentinel-fuse', 'NODE_SEA_FUSE_fce680ab2cc467b6e072b8b5df1996b2']);
if (target === 'win') run(process.execPath, ['tools/patch-pe.js', exe]);

// 4. Fichiers à côté de l'exe : interface, modèles d'images, icône.
cp(path.join(root, 'public'), path.join(out, 'public'));
cp(path.join(root, 'defaults'), path.join(out, 'defaults'));
fs.mkdirSync(path.join(out, 'build'), { recursive: true });
fs.copyFileSync(path.join(root, 'build', 'icon.ico'), path.join(out, 'build', 'icon.ico'));

// 5. Modules natifs (chargés seulement quand on s'en sert), allégés pour la plateforme visée.
const nm = path.join(out, 'native', 'node_modules');
cp(path.join(nat, 'node_modules'), nm);
const drop = (p) => rm(path.join(nm, p));
if (target === 'win') {
  for (const d of ['libnut-linux', 'libnut-darwin']) drop(path.join('@nut-tree-fork', d));
  const pre = path.join(nm, 'uiohook-napi', 'prebuilds');
  if (fs.existsSync(pre)) for (const d of fs.readdirSync(pre)) if (d !== 'win32-x64') rm(path.join(pre, d));
  const bin = path.join(nm, 'systray2', 'traybin');
  for (const f of fs.readdirSync(bin)) if (!f.endsWith('.exe')) rm(path.join(bin, f));
}
for (const junk of ['.package-lock.json']) rm(path.join(nm, junk));
console.log(`Construit : ${out}`);
