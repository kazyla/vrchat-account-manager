'use strict';
/**
 * Ouvre l'interface dans une fenêtre « application » du navigateur déjà présent sur Windows (Edge, sinon Chrome),
 * avec un profil dédié et sans extensions. Aucun navigateur embarqué : quand la fenêtre est fermée, sa mémoire
 * est rendue ; il ne reste que le petit processus du gestionnaire (arrière-plan).
 */
const fs = require('fs');
const path = require('path');
const { spawn } = require('child_process');

let child = null;

function findBrowser() {
  const e = process.env;
  const roots = [e['ProgramFiles(x86)'], e.ProgramFiles, e.LOCALAPPDATA].filter(Boolean);
  const rel = [
    ['Microsoft', 'Edge', 'Application', 'msedge.exe'],
    ['Google', 'Chrome', 'Application', 'chrome.exe'],
  ];
  for (const r of rel) {
    for (const root of roots) {
      const f = path.join(root, ...r);
      if (fs.existsSync(f)) return f;
    }
  }
  return null;
}

/** Ouvre (ou ne rouvre pas) la fenêtre de l'interface. `url` peut contenir le code de lancement à usage unique. */
function open(url, profileDir) {
  if (process.platform !== 'win32') {
    console.log(`Interface : ${url}`);
    return false;
  }
  if (child && child.exitCode === null && !child.killed) return false; // déjà ouverte
  const browser = findBrowser();
  if (!browser) {
    spawn('cmd', ['/c', 'start', '', url], { detached: true, stdio: 'ignore', windowsHide: true }).unref();
    return true;
  }
  fs.mkdirSync(profileDir, { recursive: true });
  child = spawn(
    browser,
    [
      `--app=${url}`,
      `--user-data-dir=${profileDir}`,
      '--window-size=1180,780',
      '--no-first-run',
      '--no-default-browser-check',
      '--disable-extensions',
      '--disable-sync',
      '--disable-background-mode',
      '--disable-background-networking',
      '--disable-component-update',
      '--disable-features=Translate,MediaRouter,OptimizationHints,msEdgeShopping,EdgeCollections',
    ],
    { detached: true, stdio: 'ignore' }
  );
  child.on('error', () => {
    child = null;
  });
  child.unref();
  return true;
}

function close() {
  try {
    if (child && child.exitCode === null) child.kill();
  } catch {
    /* déjà fermée */
  }
  child = null;
}

module.exports = { open, close };
