'use strict';
/**
 * Réglages non secrets (data/config.json, en clair) : délais, timeouts, calibration…
 * Aucun mot de passe, clé OTP ou cookie ici : tout cela vit dans le coffre chiffré.
 */
const fs = require('fs');
const path = require('path');

const ROOT = require('./runtime').appDir;
// Application de bureau (.exe) : le dossier de l'application est en lecture seule, les données vivent dans %APPDATA%.
const DATA_DIR = process.env.VRCAM_DATA_DIR || path.join(ROOT, 'data');
const TEMPLATES_DIR = process.env.VRCAM_TEMPLATES_DIR || path.join(ROOT, 'templates');
const CONFIG_FILE = path.join(DATA_DIR, 'config.json');

const DEFAULTS = {
  configVersion: 4,
  port: 3210,
  openBrowser: true,
  // VRChat exige un User-Agent identifiable avec un moyen de contact : MODIFIEZ-LE.
  userAgent: 'VRCAccountManager/3.0 votre.email@exemple.com',
  turbo: true, // enchaîne les actions sans pause : clic dès que l'élément est détecté
  clickDelayMs: 5, // mode turbo : délai entre déplacement, appui et relâchement du clic
  parkDelayMs: 100, // le curseur reste en place ce temps après un clic (le jeu lit la souris à l'image suivante), puis est rangé
  holdMs: 25, // pause minimale entre un relâchement de clic et le mouvement suivant (le jeu lit la souris à l'image suivante) ; baissez pour aller plus vite, remontez si des clics sont manqués
  settleMs: 25, // attente de stabilité des éléments animés (menus qui glissent) avant de cliquer ; 0 = désactivé
  idleLockMinutes: 120, // verrouillage automatique du coffre après inactivité ; 0 = jamais
  speed: 1.5, // multiplicateur : 1 = normal, 2 = deux fois plus rapide (le mode turbo l'impose à 6 minimum)
  actionDelayMs: 300,
  stepTimeoutMs: 15000,
  retryIntervalMs: 400,
  confidence: 0.85, // seuil de corrélation (0..1) pour la reconnaissance d'image
  inputMode: 'paste', // 'paste' (presse-papiers + Ctrl+V) ou 'type' (frappe)
  typingDelayMs: 30,
  windowTitle: 'VRChat',
  screen: 'auto', // 'auto' = fenêtre VRChat, ou index d'écran
  stopOnMouseMove: true,
  mouseMoveThresholdPx: 150,
  escLongPressMs: 1000,
  totpMinRemainingSec: 3,
  apiMinIntervalMs: 1500,
  calibration: {},
};

const RANGES = {
  port: [1024, 65535],
  speed: [0.5, 10],
  clickDelayMs: [1, 200],
  parkDelayMs: [0, 1000],
  holdMs: [0, 200],
  settleMs: [0, 300],
  idleLockMinutes: [0, 1440],
  actionDelayMs: [50, 5000],
  stepTimeoutMs: [2000, 120000],
  retryIntervalMs: [100, 5000],
  confidence: [0.5, 0.99],
  typingDelayMs: [0, 500],
  mouseMoveThresholdPx: [20, 1000],
  escLongPressMs: [300, 5000],
  totpMinRemainingSec: [1, 15],
  apiMinIntervalMs: [1000, 30000],
};

let cfg = null;

function load() {
  fs.mkdirSync(DATA_DIR, { recursive: true });
  fs.mkdirSync(TEMPLATES_DIR, { recursive: true });
  let stored = {};
  try {
    stored = JSON.parse(fs.readFileSync(CONFIG_FILE, 'utf8'));
  } catch {
    /* premier lancement ou fichier absent */
  }
  // Migration v2 : ancien seuil de souris (60 px) jugé trop sensible → valeur par défaut actuelle.
  if ((stored.configVersion || 1) < 2) delete stored.mouseMoveThresholdPx;
  // Migration v4 : la fenêtre ne se masque plus toute seule pendant une connexion (ancienne valeur par défaut : oui).
  if ((stored.configVersion || 1) < 4) delete stored.desktopHideDuringLogin;
  // Migration v3 : nouveaux délais plus rapides (anciennes valeurs par défaut : settleMs 40).
  if ((stored.configVersion || 1) < 3 && stored.settleMs === 40) delete stored.settleMs;
  cfg = { ...DEFAULTS, ...stored, configVersion: DEFAULTS.configVersion, calibration: { ...(stored.calibration || {}) } };
  return cfg;
}

function save() {
  const tmp = CONFIG_FILE + '.tmp';
  fs.writeFileSync(tmp, JSON.stringify(cfg, null, 2));
  fs.renameSync(tmp, CONFIG_FILE);
}

function get() {
  return cfg || load();
}

/** Met à jour les réglages (valeurs validées ; la calibration passe par setCalibration). */
function update(patch) {
  get();
  for (const [key, raw] of Object.entries(patch || {})) {
    if (key === 'calibration' || key === 'configVersion' || !(key in DEFAULTS)) continue;
    const def = DEFAULTS[key];
    let value = raw;
    if (typeof def === 'number') {
      value = Number(raw);
      if (!Number.isFinite(value)) throw new Error(`Valeur numérique invalide pour « ${key} ».`);
      const [min, max] = RANGES[key] || [-Infinity, Infinity];
      value = Math.min(max, Math.max(min, value));
    } else if (typeof def === 'boolean') {
      value = Boolean(raw);
    } else {
      value = String(raw).trim();
      if (key === 'inputMode' && !['paste', 'type'].includes(value)) throw new Error('Mode de saisie invalide.');
      if (key === 'screen' && value !== 'auto' && !/^\d+$/.test(value)) throw new Error('Écran invalide.');
      if (key === 'userAgent' && !/^[\x20-\x7E]{5,200}$/.test(value)) {
        throw new Error('User-Agent invalide (ASCII, 5 à 200 caractères).');
      }
      if (key === 'windowTitle' && !value) throw new Error('Titre de fenêtre vide.');
    }
    cfg[key] = value;
  }
  save();
  return cfg;
}

function setCalibration(stepId, data) {
  get().calibration[stepId] = data;
  save();
}

function clearCalibration(stepId) {
  delete get().calibration[stepId];
  save();
}

module.exports = { ROOT, DATA_DIR, TEMPLATES_DIR, get, update, setCalibration, clearCalibration };
