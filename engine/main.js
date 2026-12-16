'use strict';
/**
 * Point d'entrée de la version « légère » (sans Electron) : un seul petit processus Node.
 *   - serveur local 127.0.0.1 (le même coffre chiffré, la même automatisation) ;
 *   - icône dans la barre d'état ; l'interface s'ouvre à la demande dans une fenêtre Edge/Chrome « application » ;
 *   - --background : démarre sans ouvrir l'interface (lancement avec Windows).
 */
const path = require('path');
const os = require('os');
const fs = require('fs');
const http = require('http');
const { spawn } = require('child_process');

const base = process.env.APPDATA ? path.join(process.env.APPDATA, 'vrc-account-manager') : path.join(os.homedir(), '.vrc-account-manager');
// Migration : l'ancien dossier (versions « Gestionnaire VRChat ») est renommé une seule fois.
try {
  const old = process.env.APPDATA ? path.join(process.env.APPDATA, 'gestionnaire-comptes-vrchat') : path.join(os.homedir(), '.gestionnaire-comptes-vrchat');
  if (fs.existsSync(old) && !fs.existsSync(base)) fs.renameSync(old, base);
} catch { /* sans gravité : l'application créera un nouveau dossier */ }
process.env.VRCAM_DESKTOP = '1';
process.env.VRCAM_DATA_DIR = process.env.VRCAM_DATA_DIR || path.join(base, 'data');
process.env.VRCAM_TEMPLATES_DIR = process.env.VRCAM_TEMPLATES_DIR || path.join(base, 'templates');

const background = process.argv.includes('--background');
const noTray = process.argv.includes('--no-tray');

function fatal(e) {
  const msg = `${new Date().toISOString()} ${(e && e.stack) || e}\n`;
  try {
    fs.mkdirSync(base, { recursive: true });
    const f = path.join(base, 'erreur.log');
    fs.appendFileSync(f, msg);
    if (process.platform === 'win32') spawn('notepad', [f], { detached: true, stdio: 'ignore' }).unref();
  } catch {
    /* rien de plus à faire */
  }
  process.exit(1);
}
process.on('uncaughtException', fatal);

/** --diagnostic : vérifie que tout ce dont l'exe a besoin est présent et écrit le rapport dans diagnostic.txt. */
async function diagnostic() {
  const lines = [];
  const test = async (name, fn) => {
    try {
      const r = await fn();
      lines.push(`OK    ${name}${typeof r === 'string' && r ? ` : ${r}` : ''}`);
    } catch (e) {
      lines.push(`ECHEC ${name} : ${String(e.message).split('\n')[0]}`);
    }
  };
  const native = require('./src/native');
  const config = require('./src/config');
  await test('Dossier de l\'interface (public)', () => {
    if (!fs.existsSync(path.join(config.ROOT, 'public', 'index.html'))) throw new Error('introuvable');
  });
  await test('Modèles d\'images intégrés (defaults)', () => fs.readdirSync(path.join(config.ROOT, 'defaults')).length + ' fichiers');
  await test('Décodage d\'image (jimp)', async () => {
    const vision = require('./src/vision');
    const t = await vision.loadTemplate(path.join(config.ROOT, 'defaults', fs.readdirSync(path.join(config.ROOT, 'defaults'))[0]), 1);
    return `${t.w}x${t.h} px`;
  });
  await test('Souris/clavier (nut-js, dossier native)', () => (native.load('@nut-tree-fork/nut-js') ? 'chargé' : ''));
  await test('Touches globales F8/F9 (uiohook-napi)', () => (native.load('uiohook-napi') ? 'chargé' : ''));
  await test('Icône de la barre d\'état (systray2)', () => {
    const SysTray = native.load('systray2').default;
    return SysTray ? 'chargé' : '';
  });
  lines.push(`Mémoire du processus : ${Math.round(process.memoryUsage.rss() / 1048576)} Mo`);
  const out = lines.join('\n');
  try {
    fs.mkdirSync(base, { recursive: true });
    fs.writeFileSync(path.join(base, 'diagnostic.txt'), out + '\n');
    if (process.platform === 'win32') spawn('notepad', [path.join(base, 'diagnostic.txt')], { detached: true, stdio: 'ignore' }).unref();
  } catch {
    /* écriture impossible : la sortie console suffit */
  }
  console.log(out);
  process.exit(lines.some((l) => l.startsWith('ECHEC')) ? 1 : 0);
}
if (process.argv.includes('--diagnostic')) diagnostic();

const config = require('./src/config');
const ui = require('./src/uiwindow');
const profileDir = path.join(base, 'ui-profile');
const port = config.get().port;
const urlOf = (code) => `http://127.0.0.1:${port}/${code ? `?launch=${code}` : ''}`;

function portBusy() {
  return new Promise((resolve) => {
    const req = http.get({ host: '127.0.0.1', port, path: '/api/state', timeout: 1500 }, (res) => {
      res.resume();
      resolve(true);
    });
    req.on('error', () => resolve(false));
    req.on('timeout', () => {
      req.destroy();
      resolve(false);
    });
  });
}

async function main() {
  // Déjà lancé : on se contente d'ouvrir (ou ramener) la fenêtre de l'instance existante.
  if (await portBusy()) {
    ui.open(urlOf(), profileDir);
    return setTimeout(() => process.exit(0), 300);
  }

  const server = require('./src/server');
  const log = require('./src/logger');
  const automation = require('./src/automation');
  const autostart = require('./src/autostart');

  const openUi = () => ui.open(urlOf(server.isUnlocked() ? server.newLaunchCode() : null), profileDir);
  let tray = null;
  const quit = () => {
    try {
      automation.stop();
    } catch {
      /* rien à arrêter */
    }
    ui.close();
    if (tray) tray.kill();
    setTimeout(() => process.exit(0), 150);
  };

  if (!noTray) {
    try {
      tray = await require('./src/tray').start({
        onOpen: openUi,
        onStop: () => automation.stop(),
        onQuit: quit,
        onAutostart: (on) => autostart.set(on),
        autostartOn: await autostart.isEnabled(),
      });
    } catch (e) {
      return fatal(new Error(`Icône de la barre d'état indisponible (dossier « native » manquant ?) : ${e.message}`));
    }
    log.bus.on('event', (ev) => {
      if (ev.type !== 'status') return;
      const busy = Boolean(ev.busy);
      tray.set({ busy, tip: busy ? 'VRC Account Manager : connexion en cours (F9 = arrêt)' : 'VRC Account Manager : actif en arrière-plan' });
    });
  }
  if (!background) setTimeout(openUi, 300);
}

if (!process.argv.includes('--diagnostic')) main().catch(fatal);
