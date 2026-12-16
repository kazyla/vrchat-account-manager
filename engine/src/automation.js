'use strict';
/**
 * Automatisation du client VRChat (mode bureau, Windows) :
 *   Échap → engrenage → agrandir → « Changer de compte » → « E-mail et mot de passe »
 *   → identifiant / mot de passe → « Se connecter » → code 2FA → vérification.
 *
 * Repérage : reconnaissance d'image (templates/*.png) en priorité, coordonnées de secours en % de la fenêtre sinon.
 * Saisie   : presse-papiers + Ctrl+V (vidé aussitôt), repli sur la frappe caractère par caractère.
 * Sécurité : arrêt d'urgence (bouton, souris déplacée, Échap maintenue) ; secrets déchiffrés au dernier moment
 *            et masqués dans le journal.
 */
const fs = require('fs');
const path = require('path');
const jimp = () => require('jimp'); // chargé à la demande (≈ 10 Mo)
const cfgMod = require('./config');
const log = require('./logger');
const vision = require('./vision');
const winutil = require('./winutil');
const hotkeys = require('./hotkeys');
const totp = require('./totp');
const accounts = require('./accounts');

const { TEMPLATES_DIR, ROOT } = cfgMod;
// Modèles intégrés (capturés en 1920×1080, interface en français) : la reconnaissance de l'écran
// fonctionne sans calibration. Un modèle calibré par l'utilisateur (templates/) a toujours la priorité.
const DEFAULTS_DIR = process.env.VRCAM_DEFAULTS_DIR || path.join(ROOT, 'defaults');

/**
 * Éléments à repérer.
 *  box      : taille (px) de la capture à 1920 px de large, mise à l'échelle selon la fenêtre
 *  fallback : position de secours (% de la fenêtre) relevée sur vos captures d'écran
 *  wait     : attente (ms) quand aucun modèle n'existe (le temps que l'écran apparaisse)
 *  animated : l'élément apparaît dans un panneau qui glisse ou zoome : on attend que sa position soit stable avant de cliquer
 *  transparent : l'élément est posé sur un fond translucide (change selon le monde / la scène) :
 *             on ne compare que sa silhouette (masque), pas le fond
 *  maxDrift : écart maximal (px à 1920 de large) toléré entre la position repérée et la position attendue ;
 *             évite de confondre deux boutons voisins et semblables (OUI / NON)
 */
const STEPS = [
  { id: 'gear', label: 'Engrenage ⚙ (barre du bas du menu rapide)', hint: 'Ouvrez le menu rapide (Échap) : l\'engrenage est tout à droite de la barre du bas.', box: [44, 44], fallback: [60.3, 86.1], wait: 700, transparent: true, animated: true },
  { id: 'expand', label: 'Icône « agrandir » (panneau Paramètres)', hint: 'Dans le panneau « Paramètres » du menu rapide, en haut à droite.', box: [48, 48], fallback: [61.4, 27.4], wait: 700, transparent: true, animated: true },
  { id: 'switchAccount', label: 'Bouton « Changer de compte »', hint: 'Grand menu, colonne PARAMÈTRES, premier bouton. Visez le centre du bouton.', box: [230, 44], fallback: [25.3, 20.7], wait: 700, animated: true },
  { id: 'confirmLogout', label: 'Bouton « OUI » (confirmation « Êtes-vous sûr de vouloir vous déconnecter ? »)', hint: 'Après le clic sur « Changer de compte », une fenêtre de confirmation apparaît. Visez le centre du texte « OUI » (pas « NON »).', box: [130, 46], fallback: [42.0, 56.8], wait: 1000, maxDrift: 150, animated: true },
  { id: 'emailPassword', label: 'Bouton « E-mail et mot de passe »', hint: 'Écran « Bienvenue sur VRChat ».', box: [340, 40], fallback: [49.9, 59.7], wait: 8000, animated: true },
  { id: 'usernameField', label: 'Champ « Nom d\'utilisateur » (vide)', hint: 'Écran « Se connecter avec VRChat », champ vide (texte grisé visible).', box: [340, 40], fallback: [49.9, 44.8], wait: 1200 },
  { id: 'passwordField', label: 'Champ « Mot de passe » (vide)', hint: 'Même écran, champ vide. Visez la partie gauche du champ, pas l\'œil.', box: [280, 40], fallback: [48.9, 53.7], wait: 600 },
  { id: 'loginButton', label: 'Bouton vert « Se connecter » (grisé)', hint: 'Même écran, champs vides : le bouton est vert foncé (grisé). C\'est normal.', box: [340, 40], fallback: [49.9, 62.5], wait: 600 },
  { id: 'codeField', label: 'Champ du code de double authentification (vide)', hint: 'Écran du code (TOTP ou e-mail), champ vide avec « 123456 » grisé.', box: [340, 40], fallback: [49.9, 51.6], wait: 5000, animated: true },
  { id: 'codeSubmit', label: 'Bouton de validation 2FA (grisé)', hint: 'Même écran, bouton « Vérifier » encore grisé.', box: [340, 40], fallback: [49.9, 60.4], wait: 600 },
  { id: 'formLabel', label: 'Libellé « Nom d\'utilisateur » (optionnel, reconnaît le formulaire même rempli)', hint: 'Écran « Se connecter avec VRChat » : visez le texte « Nom d\'utilisateur » au-dessus du champ.', box: [162, 20], optional: true, fallback: [44.4, 41.4], transparent: true, animated: true },
  { id: 'emailResend', label: 'Lien « Renvoyer l\'e-mail » (optionnel, identifie l\'écran du code par e-mail)', hint: 'Écran du code reçu par e-mail : visez le lien vert « Renvoyer l\'e-mail » en bas du panneau. Il n\'existe que sur cet écran, ce qui évite de le confondre avec l\'écran du code TOTP.', box: [164, 22], optional: true, fallback: [55.7, 66.5], transparent: true },
  { id: 'codeFieldFocused', label: 'Champ du code ACTIF et vide (optionnel, écran du code TOTP)', hint: 'Écran du code TOTP : le champ est déjà actif (bordure verte, curseur, compteur « 0 / 6 »). Visez le centre du champ.', box: [368, 44], optional: true, fallback: [49.9, 51.6], animated: true },
  { id: 'totpOtherMethod', label: 'Lien « Utiliser une autre méthode » (optionnel, identifie l\'écran du code TOTP)', hint: 'Écran du code TOTP : lien gris en bas à gauche du panneau. N\'existe pas sur l\'écran du code par e-mail.', box: [226, 22], optional: true, fallback: [46.0, 66.6], animated: true },
  { id: 'inGameMarker', label: 'Repère « en jeu » (optionnel)', hint: 'Une fois connecté, un élément fixe du HUD (ex. icône micro en bas à gauche). Sert à confirmer la réussite.', box: [50, 50], optional: true },
];

/**
 * Écrans reconnus au démarrage : la séquence reprend là où le jeu se trouve déjà
 * (menu déjà ouvert, déjà sur l'écran de connexion, etc.).
 */
const PHASES = [
  'en jeu, aucun menu reconnu',
  'menu rapide ouvert',
  'panneau « Paramètres » du menu rapide déjà ouvert',
  'grand menu « Paramètres » déjà ouvert',
  'confirmation « Êtes-vous sûr de vouloir vous déconnecter ? » déjà affichée',
  'écran « Bienvenue sur VRChat » déjà affiché',
  'formulaire de connexion déjà affiché',
  'écran du code de double authentification déjà affiché',
];
const PHASE_IDS = [[], ['gear'], ['expand'], ['switchAccount'], ['confirmLogout'], ['emailPassword'], ['formLabel', 'usernameField', 'loginButton'], ['emailResend', 'totpOtherMethod', 'codeFieldFocused', 'codeField']];
const MENU_PHASE = { gear: 1, expand: 2, switchAccount: 3 };

/** Repères des écrans de connexion : s'il en reste un à l'écran, la connexion n'est pas terminée. */
const LOGIN_MARKERS = ['totpOtherMethod', 'codeFieldFocused', 'codeField', 'emailResend', 'formLabel', 'loginButton', 'emailPassword'];

class AbortError extends Error {}

const delay = (ms) => new Promise((r) => setTimeout(r, ms));
const tplPath = (id) => path.join(TEMPLATES_DIR, `${id}.png`); // modèle calibré par l'utilisateur
const defaultPath = (id) => path.join(DEFAULTS_DIR, `${id}.png`);
/** Modèle à utiliser : calibré (prioritaire) ou intégré. */
function resolveTemplate(id) {
  if (!stepById(id)) return null;
  if (fs.existsSync(tplPath(id))) return { file: tplPath(id), builtin: false };
  if (fs.existsSync(defaultPath(id))) return { file: defaultPath(id), builtin: true };
  return null;
}
const hasTemplate = (id) => Boolean(resolveTemplate(id));
const stepById = (id) => STEPS.find((s) => s.id === id);

let nut = null;
function nutjs() {
  if (!nut) {
    try {
      nut = require('./native').load('@nut-tree-fork/nut-js');
    } catch (e) {
      throw new Error(`nut-js indisponible (${e.message}). Relancez « npm install » sous Windows.`);
    }
    nut.mouse.config.autoDelayMs = 0;
    nut.keyboard.config.autoDelayMs = 0; // défaut nut-js : 300 ms après chaque touche
  }
  return nut;
}

let current = null; // une seule opération à la fois (séquence, calibration ou test)

function status() {
  return current ? { busy: true, kind: current.kind, accountId: current.accountId || null } : { busy: false };
}
function emitStatus() {
  log.emitEvent('status', status());
}

class Run {
  constructor(kind, accountId = null) {
    this.kind = kind;
    this.accountId = accountId;
    this.cfg = cfgMod.get();
    this.aborted = false;
    this.abortReason = '';
    this.waiters = new Set();
    this.mouseQueue = Promise.resolve(); // mouvements de souris sérialisés
    this.parkTimer = null; // rangement différé du curseur
    this.lastRelease = 0; // instant du dernier relâchement de clic
    this.lastPos = null; // dernière position lue (surveillance de la souris)
    this.moves = []; // mouvements récents { t, d } détectés entre deux lectures
    this.turbo = this.cfg.turbo !== false; // enchaînement sans pause : clic dès la détection
    this.speed = Math.min(10, Math.max(0.25, Number(this.cfg.speed) || 1)); // multiplicateur de vitesse
    if (this.turbo) this.speed = Math.max(this.speed, 6);
    this.suspended = true;
    this.busy = false;
    this.ticking = false;
    this.ref = null;
    this.shift = { dx: 0, dy: 0, n: 0 }; // décalage appris entre positions attendues (en %) et positions réellement vues
    this.density = 1; // pixels physiques / pixels logiques (échelle d'affichage Windows)
    this.pendingCode = null;
    this.wd = null;
    this.stopEsc = null;
    this.lastScore = {};
  }

  // ---------- Contrôle ----------
  abort(reason) {
    if (this.aborted) return;
    this.aborted = true;
    this.abortReason = reason || 'Arrêté.';
    for (const w of [...this.waiters]) w();
  }

  check() {
    if (this.aborted) throw new AbortError(this.abortReason);
  }

  /**
   * Attente interruptible. Les durées sont divisées par le réglage de vitesse,
   * sauf avec { raw: true } (attentes liées au jeu ou au temps réel, ex. code TOTP).
   */
  sleep(ms, { raw = false } = {}) {
    const real = raw ? ms : Math.max(20, Math.round(ms / this.speed));
    return new Promise((resolve) => {
      let timer;
      const done = () => {
        clearTimeout(timer);
        this.waiters.delete(done);
        resolve();
      };
      timer = setTimeout(done, real);
      this.waiters.add(done);
    }).then(() => this.check());
  }

  pause() {
    if (this.turbo) {
      this.check();
      return Promise.resolve(); // turbo : aucune pause entre les actions
    }
    return this.sleep(this.cfg.actionDelayMs);
  }

  /** Intervalle entre deux recherches d'image : quasi nul en turbo (chaque recherche prend déjà quelques ms). */
  poll() {
    return this.turbo ? this.sleep(12, { raw: true }) : this.sleep(this.cfg.retryIntervalMs);
  }

  startGuards() {
    const c = this.cfg;
    if (c.stopOnMouseMove) this.wd = setInterval(() => this.watchTick().catch(() => {}), 150);
    this.stopEsc = hotkeys.watchEscapeLongPress(c.escLongPressMs, (why) => this.abort(`Arrêt d'urgence (${why}).`));
    if (!this.stopEsc) log.warn('Hook clavier indisponible : l\'arrêt par Échap maintenue / F9 est désactivé (bouton « Arrêter » ou souris toujours actifs).');
  }

  cleanup() {
    clearInterval(this.wd);
    clearTimeout(this.parkTimer);
    if (this.stopEsc) this.stopEsc();
    winutil.closeClipboardHelper();
  }

  /**
   * Détecte un mouvement HUMAIN : plusieurs déplacements successifs (au moins 3 lectures différentes
   * en ~1,2 s) dont le total dépasse le seuil. Un « saut » unique du curseur provoqué par le jeu
   * (recentrage après Échap, changement d'écran…) n'arrête donc plus la séquence.
   */
  async watchTick() {
    if (this.aborted || this.suspended || this.busy || this.ticking) return;
    this.ticking = true;
    try {
      const pos = await nutjs().mouse.getPosition();
      if (this.busy || this.suspended) return;
      const prev = this.lastPos;
      this.lastPos = pos;
      if (!prev) return;
      const step = Math.hypot(pos.x - prev.x, pos.y - prev.y);
      const now = Date.now();
      if (step > 3) this.moves.push({ t: now, d: step });
      this.moves = this.moves.filter((m) => now - m.t < 1200);
      const total = this.moves.reduce((sum, m) => sum + m.d, 0);
      if (this.moves.length >= 3 && total > this.cfg.mouseMoveThresholdPx) {
        this.abort('Arrêt d\'urgence : souris déplacée manuellement.');
      }
    } finally {
      this.ticking = false;
    }
  }

  /** Repart de la position actuelle (après une action du programme). */
  async rebase() {
    this.lastPos = await nutjs().mouse.getPosition();
    this.moves = [];
  }

  suspend() {
    this.suspended = true;
  }

  async resume() {
    if (!this.turbo) await this.fast(150);
    await this.rebase();
    this.suspended = false;
  }

  /** Petite pause technique, accélérée par le réglage de vitesse. */
  fast(ms) {
    return delay(Math.max(this.turbo ? 2 : 10, Math.round(ms / this.speed)));
  }

  // ---------- Fenêtre et zone de référence ----------
  async focusVrchat() {
    const n = nutjs();
    const title = this.cfg.windowTitle;
    let target = null;
    for (const w of await n.getWindows()) {
      try {
        const t = await w.title;
        if (t && t.trim() === title) {
          target = w;
          break;
        }
      } catch {
        /* fenêtre inaccessible */
      }
    }
    if (!target) throw new Error(`Fenêtre « ${title} » introuvable : lancez VRChat en mode bureau (et vérifiez le titre exact dans les réglages).`);

    const isFocused = async () => {
      try {
        const active = await n.getActiveWindow();
        return ((await active.title) || '').trim() === title;
      } catch {
        return false;
      }
    };
    const waitFocus = async () => {
      for (let i = 0; i < 20; i++) {
        if (await isFocused()) return true;
        await this.sleep(40, { raw: true });
      }
      return false;
    };

    if (await isFocused()) return target; // déjà au premier plan : rien à attendre
    try {
      if (target.restore) await target.restore();
    } catch {
      /* ignoré */
    }
    try {
      await target.focus();
    } catch {
      /* repli ci-dessous */
    }
    if (await waitFocus()) return target;
    try {
      await winutil.activateWindow(title);
    } catch {
      /* ignoré */
    }
    if (!(await waitFocus())) log.warn('Impossible de garantir le focus de VRChat : cliquez dans la fenêtre si la séquence échoue.');
    return target;
  }

  async computeRef(win) {
    const n = nutjs();
    const c = this.cfg;
    if (c.screen !== 'auto') {
      const screens = await winutil.listScreens();
      const s = screens.find((x) => String(x.index) === String(c.screen));
      if (s) return { left: s.x, top: s.y, width: s.w, height: s.h };
      log.warn(`Écran ${c.screen} introuvable, utilisation de la fenêtre VRChat.`);
    }
    try {
      const r = await win.region;
      if (r.width >= 400 && r.height >= 300 && r.left > -10000) return { left: r.left, top: r.top, width: r.width, height: r.height };
    } catch {
      /* repli sur l'écran principal */
    }
    return { left: 0, top: 0, width: await n.screen.width(), height: await n.screen.height() };
  }

  async prepare() {
    if (this.speed !== 1) log.info(`Vitesse : ×${this.speed}.`);
    if (this.kind === 'login') winutil.warmClipboardHelper(); // prêt avant le premier collage
    log.info('Mise au premier plan de la fenêtre VRChat…');
    const win = await this.focusVrchat();
    this.ref = await this.computeRef(win);
    try {
      const probe = await nutjs().screen.grabRegion(new (nutjs().Region)(Math.max(0, this.ref.left), Math.max(0, this.ref.top), 32, 32));
      this.density = probe.width / 32 || 1;
    } catch {
      this.density = 1;
    }
    const r = this.ref;
    log.info(`Zone de référence : ${r.width}×${r.height} en (${r.left}, ${r.top}).`);
    if (Math.abs(r.width / r.height - 16 / 9) > 0.05) log.warn('Format différent de 16:9 : les coordonnées de secours seront moins fiables.');
  }

  // ---------- Souris / clavier ----------
  /**
   * File d'attente des mouvements de souris : un rangement du curseur ne peut jamais s'intercaler entre le
   * déplacement, l'appui et le relâchement d'un clic.
   */
  exclusive(fn) {
    const run = this.mouseQueue.then(fn);
    this.mouseQueue = run.catch(() => {});
    return run;
  }

  /**
   * Le jeu lit la position de la souris à l'image SUIVANTE (≈ 12-33 ms), pas à l'instant du relâchement :
   * il faut donc laisser le curseur en place un moment avant de bouger.
   */
  async holdAfterRelease() {
    const wait = Math.max(0, Number(this.cfg.holdMs) || 0) - (Date.now() - this.lastRelease);
    if (wait > 0) await delay(wait);
  }

  async moveTo(p) {
    const n = nutjs();
    clearTimeout(this.parkTimer);
    await this.exclusive(async () => {
      await this.holdAfterRelease();
      this.busy = true;
      try {
        await n.mouse.setPosition(new n.Point(Math.round(p.x), Math.round(p.y)));
      } finally {
        this.busy = false;
      }
    });
  }

  /** Zone neutre (haut gauche de la fenêtre, à l'intérieur) où le curseur ne masque ni ne survole aucun élément. */
  parkPoint() {
    return { x: this.ref.left + this.ref.width * 0.015, y: this.ref.top + this.ref.height * 0.04 };
  }

  async park() {
    await this.moveTo(this.parkPoint());
    if (!this.turbo) await this.fast(150);
  }

  /**
   * Range le curseur APRÈS un délai (réglage « parkDelayMs », 100 ms) et sans bloquer la séquence : le jeu a le
   * temps de traiter le clic à la bonne position, puis le curseur (que le jeu dessine) ne masque plus l'écran suivant.
   * Annulé si une autre action de souris commence avant.
   */
  schedulePark() {
    clearTimeout(this.parkTimer);
    const go = () => {
      this.parkTimer = null;
      if (this.aborted || !this.ref) return;
      const n = nutjs();
      this.exclusive(async () => {
        await this.holdAfterRelease();
        const q = this.parkPoint();
        this.busy = true;
        try {
          await n.mouse.setPosition(new n.Point(Math.round(q.x), Math.round(q.y)));
        } finally {
          this.busy = false;
        }
        if (!this.suspended) {
          this.lastPos = { x: q.x, y: q.y };
          this.moves = [];
        }
      }).catch(() => {});
    };
    const ms = Number(this.cfg.parkDelayMs);
    if (ms > 0) this.parkTimer = setTimeout(go, ms);
    else go();
  }

  async click(p, { park = true } = {}) {
    const n = nutjs();
    this.check();
    clearTimeout(this.parkTimer);
    // Turbo : 5 ms (réglable) entre déplacement, appui et relâchement. Sinon : pauses plus longues, plus prudentes.
    const gap = this.turbo ? this.cfg.clickDelayMs : Math.max(10, Math.round(90 / this.speed));
    await this.exclusive(async () => {
      await this.holdAfterRelease(); // le clic précédent doit avoir été traité par le jeu avant de bouger
      this.busy = true;
      try {
        await n.mouse.setPosition(new n.Point(Math.round(p.x), Math.round(p.y)));
        await delay(gap);
        await n.mouse.pressButton(n.Button.LEFT);
        await delay(gap);
        await n.mouse.releaseButton(n.Button.LEFT);
        this.lastRelease = Date.now();
      } finally {
        this.busy = false;
      }
    });
    if (park && this.ref) this.schedulePark();
    if (!this.suspended) {
      if (!this.turbo) await this.fast(150);
      await this.rebase();
    }
    this.check();
  }

  async tapKey(key) {
    await nutjs().keyboard.type(key);
  }

  async hotkey(...keys) {
    const n = nutjs();
    await n.keyboard.pressKey(...keys);
    await delay(this.turbo ? 5 : Math.max(10, Math.round(40 / this.speed)));
    await n.keyboard.releaseKey(...keys);
  }

  // ---------- Vision ----------
  async grab(rect) {
    const n = nutjs();
    const sw = await n.screen.width();
    const sh = await n.screen.height();
    const left = Math.max(0, Math.round(rect.left));
    const top = Math.max(0, Math.round(rect.top));
    const width = Math.max(1, Math.min(Math.round(rect.width), sw - left));
    const height = Math.max(1, Math.min(Math.round(rect.height), sh - top));
    const img = await n.screen.grabRegion(new n.Region(left, top, width, height));
    const bgr = img.colorMode !== (n.ColorMode ? n.ColorMode.RGB : 1);
    return {
      gray: vision.grayFromRaw(img.data, img.width, img.height, img.channels || 4, bgr),
      density: (img.pixelDensity && img.pixelDensity.scaleX) || 1,
      left,
      top,
      img,
      bgr,
    };
  }

  /** Charge le modèle (calibré ou intégré, ce dernier étant adapté à la taille réelle de la fenêtre). */
  async loadTpl(id) {
    const r = resolveTemplate(id);
    if (!r) return null;
    const scale = r.builtin ? (this.ref.width * this.density) / 1920 : 1;
    return vision.loadTemplate(r.file, scale, { mask: Boolean(stepById(id).transparent) });
  }

  /**
   * Seuil de reconnaissance. Un modèle intégré redimensionné (fenêtre ≠ 1920×1080) est un peu moins
   * net qu'un modèle calibré : on tolère 0,05 de moins (les confusions entre écrans restent < 0,72).
   */
  thresholdFor(id) {
    const r = resolveTemplate(id);
    const scaled = r && r.builtin && Math.abs((this.ref.width * this.density) / 1920 - 1) > 0.01;
    return scaled ? Math.max(0.6, this.cfg.confidence - 0.05) : this.cfg.confidence;
  }

  /**
   * Position « théorique » (calibration ou % de secours dans la zone de référence), corrigée du décalage appris.
   * Fenêtre avec barre de titre, bordures invisibles… : les éléments repérés par image révèlent le décalage réel,
   * qui est ensuite appliqué aux éléments qu'on ne peut pas repérer (positions de secours).
   */
  expectedCenter(id) {
    const c = this.rawCenter(id);
    return c ? { x: c.x + this.shift.dx, y: c.y + this.shift.dy } : null;
  }

  /** Mémorise l'écart entre la position vue d'un élément et sa position théorique (moyenne glissante, borné). */
  learnShift(id, point) {
    const raw = this.rawCenter(id);
    if (!raw || !point) return;
    const dx = point.x - raw.x;
    const dy = point.y - raw.y;
    if (Math.hypot(dx, dy) > 90) return; // trop loin : probablement une fausse détection
    const k = Math.min(this.shift.n, 4);
    this.shift = { dx: (this.shift.dx * k + dx) / (k + 1), dy: (this.shift.dy * k + dy) / (k + 1), n: this.shift.n + 1 };
  }

  rawCenter(id) {
    const cal = this.cfg.calibration[id];
    const step = stepById(id);
    const pct = cal ? [cal.xPct, cal.yPct] : step && step.fallback;
    if (!pct) return null;
    return { x: this.ref.left + (pct[0] / 100) * this.ref.width, y: this.ref.top + (pct[1] / 100) * this.ref.height };
  }

  /**
   * Position d'un élément déduite d'un élément voisin déjà repéré : les éléments d'un même panneau
   * (formulaire, écran du code…) gardent leurs écarts. Évite une recherche d'image par élément.
   */
  derive(id, anchorId, anchorPoint) {
    const e = this.expectedCenter(id);
    const a = this.expectedCenter(anchorId);
    if (!e || !a || !anchorPoint) return null;
    return { x: anchorPoint.x + (e.x - a.x), y: anchorPoint.y + (e.y - a.y), via: 'derived' };
  }

  fallbackPoint(id) {
    return this.expectedCenter(id);
  }

  /**
   * Une recherche d'image : d'abord autour de la position attendue (rapide), puis dans toute la zone.
   * Retourne { score, point } si le score dépasse le seuil, sinon null.
   */
  async findOnce(id, { near = null, threshold = null, radius = null, full = true } = {}) {
    if (radius === null) radius = this.turbo ? 110 : 260; // éléments à position quasi fixe : zone de recherche réduite (la recherche large reste périodique)
    const tpl = await this.loadTpl(id);
    if (!tpl) return null;
    if (threshold === null) threshold = this.thresholdFor(id);
    const regions = [];
    const center = near || this.expectedCenter(id);
    if (center) {
      const hw = tpl.w / this.density / 2 + radius;
      const hh = tpl.h / this.density / 2 + radius;
      const left = Math.max(this.ref.left, center.x - hw);
      const top = Math.max(this.ref.top, center.y - hh);
      const right = Math.min(this.ref.left + this.ref.width, center.x + hw);
      const bottom = Math.min(this.ref.top + this.ref.height, center.y + hh);
      regions.push({ left, top, width: right - left, height: bottom - top });
    }
    if (!near && (full || !regions.length)) regions.push(this.ref);

    let bestScore = -1;
    for (const r of regions) {
      this.check();
      const g = await this.grab(r);
      if (g.gray.w < tpl.w || g.gray.h < tpl.h) continue;
      const m = vision.find(g.gray, tpl);
      if (m && m.score > bestScore) bestScore = m.score;
      if (m && m.score >= threshold) {
        const step = stepById(id);
        const exp = step && step.maxDrift ? this.expectedCenter(id) : null;
        if (exp) {
          const px = { x: g.left + (m.x + tpl.w / 2) / g.density, y: g.top + (m.y + tpl.h / 2) / g.density };
          if (Math.hypot(px.x - exp.x, px.y - exp.y) > step.maxDrift * (this.ref.width / 1920)) continue; // trop loin : probablement un bouton voisin
        }
        return {
          score: m.score,
          point: { x: g.left + (m.x + tpl.w / 2) / g.density, y: g.top + (m.y + tpl.h / 2) / g.density },
        };
      }
    }
    this.lastScore[id] = bestScore;
    return null;
  }

  /**
   * Éléments animés (menu qui glisse, fenêtre qui zoome) : la position vue à la première détection n'est
   * pas la position finale. On relit la position à intervalles courts et on ne la valide que lorsqu'elle est
   * identique (±2 px) sur deux lectures successives (800 ms maximum).
   */
  async settle(id, point) {
    const step = stepById(id);
    const gap = this.cfg.settleMs;
    if (!step || !step.animated || !gap || !hasTemplate(id)) return point;
    let last = point;
    let lost = 0;
    const t0 = Date.now();
    while (Date.now() - t0 < 800) {
      await this.sleep(gap, { raw: true });
      const m = await this.findOnce(id, { near: last, radius: 90 });
      if (!m) {
        if (++lost > 8) break; // élément perdu (zoom en cours) : on garde la dernière position
        continue;
      }
      const d = Math.hypot(m.point.x - last.x, m.point.y - last.y);
      last = m.point;
      if (d <= 2) return last; // stable
    }
    return last;
  }

  /**
   * Attend qu'un élément apparaisse (nouvelles tentatives jusqu'au timeout), puis retourne le point à cliquer.
   * Sans modèle ou en cas d'échec : coordonnées de secours (si fallback = true).
   */
  async locate(id, { timeout = this.cfg.stepTimeoutMs, fallback = true } = {}) {
    const step = stepById(id);
    const tplInfo = resolveTemplate(id);
    if (tplInfo && tplInfo.builtin) timeout = Math.min(timeout, 5000); // modèle intégré : on n'attend pas 15 s avant le plan B
    if (tplInfo) {
      const t0 = Date.now();
      let attempt = 0;
      for (;;) {
        this.check();
        const m = await this.findOnce(id, { full: attempt++ % 3 === 0 }); // recherche plein écran : 1 fois sur 3
        if (m) {
          log.info(`« ${id} » repéré à l'écran (confiance ${m.score.toFixed(2)}).`);
          const settled = await this.settle(id, m.point);
          this.learnShift(id, settled);
          return { ...settled, via: 'image' };
        }
        if (Date.now() - t0 >= timeout) break;
        await this.poll();
      }
      const best = this.lastScore[id];
      log.warn(`« ${id} » introuvable par image après ${Math.round(timeout / 1000)} s${best > 0 ? ` (meilleur score ${best.toFixed(2)})` : ''}.`);
    } else if (step && !step.optional) {
      const w = step.wait || 600;
      await this.sleep(w, { raw: w >= 3000 }); // les longues attentes de transition ne sont pas accélérées
    }
    if (!fallback) return null;
    const fb = this.fallbackPoint(id);
    if (!fb) throw new Error(`Élément « ${id} » introuvable et aucune coordonnée de secours.`);
    log.warn(`Coordonnées de secours utilisées pour « ${id} » (${hasTemplate(id) ? 'image non trouvée' : 'aucun modèle calibré'}).`);
    return { ...fb, via: 'fallback' };
  }

  /** Attend l'apparition de l'un des éléments (parmi ceux qui ont un modèle). */
  async waitForAny(ids, timeout) {
    const usable = ids.filter(hasTemplate);
    if (!usable.length) return null;
    const t0 = Date.now();
    let attempt = 0;
    for (;;) {
      for (const id of usable) {
        this.check();
        // Attente d'un écran qui va apparaître : recherches locales très rapides, large seulement de temps en temps.
        const m = await this.findOnce(id, { full: attempt > 0 && attempt % 6 === 0 });
        if (m) {
          const point = await this.settle(id, m.point);
          this.learnShift(id, point);
          return { id, point, score: m.score };
        }
      }
      attempt++;
      if (Date.now() - t0 >= timeout) return null;
      await this.poll();
    }
  }

  // ---------- Saisie de texte ----------
  /** Image (niveaux de gris) de la zone d'un champ, pour comparer son aspect avant / après la saisie. */
  async snapshot(point, w = 340, h = 40) {
    try {
      const g = await this.grab({ left: point.x - w / 2, top: point.y - h / 2, width: w, height: h });
      return g.gray;
    } catch {
      return null;
    }
  }

  /**
   * Attend que le champ change d'aspect par rapport à `before` (texte apparu). Comparer « avant / après » marche
   * quel que soit l'état du champ (actif ou inactif, vide ou non) : un modèle de champ vide ne le permettrait pas.
   * Un curseur clignotant ou un survol ne modifient que quelques pixels et restent sous le seuil.
   */
  async waitFieldChanged(before, point, maxMs = 400) {
    if (!before) {
      await this.fast(60);
      return true; // impossible de vérifier
    }
    const t0 = Date.now();
    for (;;) {
      this.check();
      const after = await this.snapshot(point, before.w / this.density, before.h / this.density);
      if (!after || after.w !== before.w || after.h !== before.h) return true; // zone illisible : on ne bloque pas
      let sum = 0;
      for (let i = 0; i < before.data.length; i++) sum += Math.abs(before.data[i] - after.data[i]);
      if (sum / before.data.length > 2) return true; // mesuré : 6 chiffres ≈ 8, curseur clignotant ≈ 0
      if (Date.now() - t0 >= maxMs) return false;
      await delay(15);
    }
  }

  /**
   * Remplit un champ. `focused: true` = le champ est déjà actif (ex. écran du code juste affiché) : on colle sans
   * cliquer ; si rien n'apparaît, un clic est fait puis la saisie recommence.
   */
  async fillField(stepId, point, value, label, { focused = false } = {}) {
    const n = nutjs();
    log.info(`Saisie : ${label}${focused ? ' (champ déjà actif)' : ''}…`);
    let mode = this.cfg.inputMode;
    let needClick = !focused; // champ déjà actif : collage direct ; si rien n'apparaît (vérifié avant / après), clic puis nouvel essai

    if (mode === 'paste') {
      for (let attempt = 0; attempt < 2; attempt++) {
        if (needClick) {
          const pre = await this.snapshot(point);
          await this.click(point);
          await this.pause();
          // Le clic active le champ (bordure verte, compteur…) à l'image suivante du jeu. On attend ce changement d'aspect
          // AVANT de prendre la référence : sinon il serait pris pour le texte collé et la saisie jugée terminée trop tôt.
          if (pre) await this.waitFieldChanged(pre, point, 120);
        }
        if (attempt === 1) {
          // 2e essai (rien n'a changé : texte identique déjà présent, ou saisie ratée) : on vide le champ et on laisse
          // au jeu le temps de le rafraîchir (quelques images) pour que le collage produise un changement visible.
          await this.hotkey(n.Key.LeftControl, n.Key.A);
          await n.keyboard.type(n.Key.Backspace);
          await delay(this.turbo ? 150 : 250);
        }
        const before = await this.snapshot(point); // aspect du champ juste avant le collage (le curseur est rangé)
        try {
          await winutil.setClipboardSecret(value);
          if (attempt === 0) await this.hotkey(n.Key.LeftControl, n.Key.A); // remplace un texte déjà présent
          await this.hotkey(n.Key.LeftControl, n.Key.V);
        } catch (e) {
          if (e instanceof AbortError) throw e;
          log.warn(`Presse-papiers indisponible (${e.message}) : frappe caractère par caractère.`);
          mode = 'type';
          needClick = true;
          break;
        } finally {
          winutil.clearClipboardSoon(1500); // filet de sécurité ; vidé dès que le collage est constaté (ci-dessous)
        }
        if (await this.waitFieldChanged(before, point, attempt === 0 ? 400 : 600)) {
          winutil.clearClipboardSoon(150); // le jeu a lu le presse-papiers : vidé juste après (annulé si la valeur suivante arrive avant)
          await this.pause();
          return;
        }
        if (attempt === 0) {
          log.warn('Rien n\'a changé à l\'écran : champ pas encore actif ou texte identique déjà présent, nouvel essai avec vidage du champ.');
          needClick = true;
          continue;
        }
        log.warn('Le collage semble n\'avoir rien saisi : repli sur la frappe.');
        mode = 'type';
        break;
      }
    }

    // Frappe caractère par caractère (repli, ou mode choisi dans les réglages)
    n.keyboard.config.autoDelayMs = Math.round(this.cfg.typingDelayMs / this.speed);
    try {
      await this.click(point);
      await this.hotkey(n.Key.LeftControl, n.Key.A);
      await n.keyboard.type(n.Key.Backspace);
      await n.keyboard.type(value);
    } finally {
      n.keyboard.config.autoDelayMs = 0;
    }
    await this.pause();
  }

  // ---------- Code saisi par l'utilisateur dans l'interface ----------
  /**
   * Demande un code à l'utilisateur : uniquement si VRChat attend un code reçu par e-mail, ou un code TOTP
   * alors qu'aucune clé OTP n'est enregistrée. Résout avec le code (6 chiffres) ou avec null si l'utilisateur
   * choisit d'utiliser la clé TOTP enregistrée à la place.
   */
  askCode(kind, hasTotp) {
    this.suspend();
    this.canUseTotp = hasTotp;
    log.warn(kind === 'email'
      ? 'VRChat attend un code reçu par e-mail : saisissez-le dans l\'interface.'
      : 'VRChat attend un code de double authentification mais aucune clé OTP n\'est enregistrée : saisissez le code dans l\'interface.');
    log.emitEvent('need-code', { kind, hasTotp, accountId: this.accountId });
    return new Promise((resolve, reject) => {
      const onAbort = () => reject(new AbortError(this.abortReason));
      const timer = setTimeout(() => {
        this.waiters.delete(onAbort);
        reject(new Error('Aucun code saisi après 10 minutes.'));
      }, 10 * 60 * 1000);
      this.waiters.add(onAbort);
      this.pendingCode = (code) => {
        clearTimeout(timer);
        this.waiters.delete(onAbort);
        this.pendingCode = null;
        resolve(code);
      };
    });
  }

  // ---------- Séquence de connexion ----------

  /** Cherche un modèle dans une capture déjà prise, autour de sa position habituelle. */
  async matchInGrab(g, id, radius = 160) {
    const tpl = await this.loadTpl(id);
    if (!tpl) return null;
    let sub = g.gray;
    let offX = 0;
    let offY = 0;
    const center = this.expectedCenter(id);
    if (center) {
      const d = g.density;
      const cx = (center.x - g.left) * d;
      const cy = (center.y - g.top) * d;
      const hw = tpl.w / 2 + radius * d;
      const hh = tpl.h / 2 + radius * d;
      const x0 = Math.max(0, Math.floor(cx - hw));
      const y0 = Math.max(0, Math.floor(cy - hh));
      const x1 = Math.min(g.gray.w, Math.ceil(cx + hw));
      const y1 = Math.min(g.gray.h, Math.ceil(cy + hh));
      if (x1 - x0 < tpl.w || y1 - y0 < tpl.h) return null;
      sub = vision.crop(g.gray, x0, y0, x1 - x0, y1 - y0);
      offX = x0;
      offY = y0;
    }
    const m = vision.find(sub, tpl);
    if (!m || m.score < this.thresholdFor(id)) return null;
    return { score: m.score, point: { x: g.left + (offX + m.x + tpl.w / 2) / g.density, y: g.top + (offY + m.y + tpl.h / 2) / g.density } };
  }

  /**
   * Reconnaît l'écran affiché (une seule capture pour tous les tests).
   * On teste de l'étape la plus avancée à la moins avancée.
   */
  async detectPhase() {
    if (!PHASE_IDS.flat().some(hasTemplate)) return { phase: 0, blind: true };
    const g = await this.grab(this.ref);
    for (let phase = PHASE_IDS.length - 1; phase >= 1; phase--) {
      for (const id of PHASE_IDS[phase]) {
        if (!hasTemplate(id)) continue;
        this.check();
        const m = await this.matchInGrab(g, id);
        if (m) {
          this.learnShift(id, m.point);
          return { phase, id, point: m.point, score: m.score };
        }
      }
    }
    return { phase: 0 };
  }

  /** Ouvre le menu rapide avec Échap, en tenant compte d'un menu déjà ouvert (Échap le fermerait). */
  async openQuickMenu(known) {
    const n = nutjs();
    const watch = ['switchAccount', 'expand', 'gear'];
    const canDetect = watch.some(hasTemplate);
    for (let attempt = 1; attempt <= 2; attempt++) {
      log.info(attempt === 1 ? 'Ouverture du menu rapide (Échap)…' : 'Nouvel appui sur Échap…');
      await this.tapKey(n.Key.Escape);
      await this.sleep(800);
      if (!canDetect) return 0; // aucun modèle : on continue à l'aveugle
      const found = await this.waitForAny(watch, 3500);
      if (found) {
        known[found.id] = found.point;
        log.info(`Menu reconnu : ${PHASES[MENU_PHASE[found.id]]}.`);
        return MENU_PHASE[found.id];
      }
      if (!hasTemplate('gear')) {
        log.warn('Menu rapide non reconnaissable (modèle « engrenage » non calibré) : poursuite avec les coordonnées de secours.');
        return 0; // un 2e Échap risquerait de refermer un menu bien ouvert
      }
      if (attempt === 1) log.warn('Aucun menu reconnu (peut-être était-il déjà ouvert et Échap l\'a fermé, ou sur un autre onglet) : nouvel essai.');
    }
    log.warn('Menu non reconnu : poursuite avec les coordonnées de secours.');
    return 0;
  }

  /**
   * Clique sur `stepId` puis vérifie que l'écran suivant apparaît ; sinon reclique (si l'élément est
   * toujours là, donc que le clic a été manqué), jusqu'à `tries` fois. Retourne { id, point } de l'élément
   * suivant reconnu, ou null (aucun modèle pour vérifier, ou écran suivant non reconnu).
   */
  async advance(label, stepId, nextIds, { point = null, settle = 3000, tries = 3, suspendAfter = false } = {}) {
    if (label) log.info(label);
    let p = point || (await this.locate(stepId));
    const watch = nextIds.filter(hasTemplate);
    for (let attempt = 1; attempt <= tries; attempt++) {
      if (suspendAfter) this.suspend(); // l'écran va changer : le jeu peut déplacer le curseur
      await this.click(p);
      if (!watch.length) {
        await this.pause();
        return null; // pas de modèle pour vérifier la suite
      }
      const found = await this.waitForAny(watch, settle);
      if (found) {
        await this.fast(120);
        return found;
      }
      const still = hasTemplate(stepId) ? await this.findOnce(stepId) : null;
      if (!still) return null; // l'écran a changé mais la suite n'est pas reconnue : l'étape suivante s'en charge
      if (attempt < tries) {
        log.warn(`Pas de réaction au clic sur « ${stepId} » (essai ${attempt}/${tries}) : nouveau clic.`);
        p = still.point;
      }
    }
    return null;
  }

  async loginSequence(acc) {
    const c = this.cfg;
    this.startGuards();

    await this.prepare();
    await this.park();
    await this.resume();

    // 0. Où en est le jeu ? On reprend à l'étape correspondante.
    const known = {}; // points déjà repérés (évite de rechercher deux fois)
    const det = await this.detectPhase();
    let phase = det.phase;
    if (det.id) known[det.id] = det.point;
    if (det.blind) log.warn('Aucun modèle calibré : séquence complète avec les coordonnées de secours (calibrez pour une séquence plus fiable).');
    else log.info(`État détecté : ${PHASES[phase]}.`);

    // 1. Menu rapide
    if (phase === 0) phase = await this.openQuickMenu(known);

    // 2-4. Engrenage → agrandir → Changer de compte
    if (phase <= 1) {
      const f = await this.advance('Clic sur l\'engrenage (Paramètres)…', 'gear', ['expand'], { point: known.gear });
      if (f) known[f.id] = f.point;
    }
    if (phase <= 2) {
      const f = await this.advance('Clic sur « Agrandir »…', 'expand', ['switchAccount'], { point: known.expand });
      if (f) known[f.id] = f.point;
    }
    if (phase <= 3) {
      const f = await this.advance('Clic sur « Changer de compte »…', 'switchAccount', hasTemplate('confirmLogout') ? ['confirmLogout', 'emailPassword'] : [], {
        point: known.switchAccount,
        settle: 1500, // la fenêtre de confirmation apparaît en une image
        // Sans modèle de la confirmation, un 2e clic (ailleurs que sur la fenêtre) risquerait de la fermer.
        tries: hasTemplate('confirmLogout') ? 2 : 1,
      });
      if (f) known[f.id] = f.point;
    }

    // 4b. Confirmation « Êtes-vous sûr de vouloir vous déconnecter ? » → OUI
    if (phase <= 4 && !known.emailPassword) {
      const p = known.confirmLogout || (await this.locate('confirmLogout', { timeout: phase <= 3 ? 4000 : c.stepTimeoutMs }));
      const f = await this.advance('Confirmation de la déconnexion : clic sur « OUI »…', 'confirmLogout', ['emailPassword'], {
        point: p,
        settle: Math.max(c.stepTimeoutMs, 45000), // chargement de l'écran de connexion
        tries: 1,
        suspendAfter: true,
      });
      if (f) known[f.id] = f.point;
    }

    // 5. Écran « Bienvenue sur VRChat »
    if (phase <= 5) {
      log.info('Écran « Bienvenue sur VRChat » : choix « E-mail et mot de passe »…');
      const p = known.emailPassword || (await this.locate('emailPassword', { timeout: phase <= 4 ? 3000 : c.stepTimeoutMs }));
      const f = await this.advance(null, 'emailPassword', ['formLabel', 'usernameField'], { point: p, settle: 4000 });
      if (f) known[f.id] = f.point;
      await this.park();
      await this.resume();
    }

    // 6. Formulaire identifiant / mot de passe
    if (phase <= 6) {
      log.info('Formulaire « Se connecter avec VRChat »…');
      // Formulaire déjà reconnu (libellé) : un seul coup d'œil par élément, puis coordonnées de secours
      // (champs préremplis ou bouton déjà actif ne correspondent plus aux modèles « vides »).
      const onForm = phase === 6 || Boolean(known.formLabel);
      const anchorId = ['usernameField', 'formLabel', 'loginButton'].find((id) => known[id]);
      let userP;
      let passP;
      let loginP;
      if (this.turbo && anchorId) {
        // Turbo : le formulaire est reconnu, ses éléments en sont déduits (aucune recherche supplémentaire).
        userP = known.usernameField || this.derive('usernameField', anchorId, known[anchorId]);
        passP = this.derive('passwordField', anchorId, known[anchorId]);
        loginP = this.derive('loginButton', anchorId, known[anchorId]);
      } else {
        userP = known.usernameField || (await this.locate('usernameField', onForm ? { timeout: 0 } : {}));
        passP = await this.locate('passwordField', { timeout: onForm ? 0 : 5000 });
        loginP = await this.locate('loginButton', { timeout: onForm ? 0 : 1500 }); // repéré tant qu'il est grisé
      }

      await this.fillField('usernameField', userP, acc.username, 'identifiant');
      let password = accounts.getPassword(acc.id); // déchiffré uniquement ici
      log.addSecret(password);
      await this.fillField('passwordField', passP, password, 'mot de passe');
      password = null;

      log.info('Clic sur « Se connecter »…');
      await this.click(loginP);
      this.suspend();
    }

    // 7. Double authentification (ou connexion directe)
    let stage;
    let codeP = null;
    let emailScreen = null; // null = pas encore vérifié
    const CODE_IDS = ['codeFieldFocused', 'totpOtherMethod', 'codeField']; // champ actif, lien « autre méthode », champ inactif
    const fromCodeScreen = (id, point) => {
      if (id === 'emailResend') {
        emailScreen = true;
        return this.derive('codeField', 'emailResend', point);
      }
      if (id === 'totpOtherMethod') {
        emailScreen = false; // ce lien n'existe que sur l'écran du code TOTP
        return this.derive('codeField', 'totpOtherMethod', point);
      }
      return point; // champ du code (actif ou non) : son centre
    };
    if (phase === 7) {
      log.warn('L\'écran du code est déjà affiché : on suppose qu\'il correspond à ce compte (sinon, revenez en arrière avec la flèche du panneau et relancez).');
      stage = 'code';
      codeP = fromCodeScreen(det.id, det.point);
    } else if ([...CODE_IDS, 'inGameMarker'].some(hasTemplate)) {
      log.info('Attente de l\'écran de double authentification…');
      let found = await this.waitForAny([...CODE_IDS, 'inGameMarker'], 8000);
      const onLoginForm = async () => Boolean((hasTemplate('formLabel') && (await this.findOnce('formLabel', { full: false }))) || (hasTemplate('loginButton') && (await this.findOnce('loginButton', { full: false }))));
      if (!found && (await onLoginForm())) found = await this.waitForAny([...CODE_IDS, 'inGameMarker'], 27000); // réseau lent : on attend encore
      if (found) {
        if (found.id === 'inGameMarker') stage = 'ingame';
        else {
          stage = 'code';
          codeP = fromCodeScreen(found.id, found.point); // l'écran e-mail est vérifié plus bas, dans une petite zone si besoin
        }
      } else if (await onLoginForm()) {
        throw new Error('Toujours sur l\'écran de connexion : identifiant ou mot de passe refusé, ou erreur affichée par VRChat.');
      } else {
        // Le formulaire a disparu mais l'écran suivant n'est reconnu par aucun modèle (autre langue, autre thème…).
        const method = acc.twoFactor && acc.twoFactor.method;
        if (method === 'none') {
          stage = 'ingame';
        } else if (acc.hasTotp || method === 'totp' || method === 'emailOtp') {
          log.warn('Écran du code non reconnu par image : coordonnées de secours (calibrez « champ du code » pour plus de fiabilité).');
          stage = 'code';
          codeP = this.fallbackPoint('codeField');
        } else {
          log.warn('Écran suivant non reconnu et type de double authentification inconnu : connexion non vérifiable.');
          stage = 'unknown';
        }
      }
    } else {
      await this.sleep(5000, { raw: true });
      stage = acc.hasTotp ? 'code' : 'unknown';
      if (stage === 'unknown') log.warn('Aucun modèle de repérage 2FA / en jeu : connexion non vérifiable.');
    }

    if (stage === 'code') {
      if (!codeP) codeP = (await this.locate('codeFieldFocused', { timeout: 0, fallback: false })) || (await this.locate('codeField', { timeout: 6000 }));
      const submitP = (this.turbo && this.derive('codeSubmit', 'codeField', codeP)) || (await this.locate('codeSubmit', { timeout: 1500 }));
      await this.resume();

      // Quel code VRChat attend-il ? On le lit sur l'ÉCRAN (le lien « Renvoyer l'e-mail » n'existe que sur
      // l'écran du code par e-mail), jamais d'après le libellé « Code de vérification », commun aux deux écrans.
      if (emailScreen === null) emailScreen = hasTemplate('emailResend') && Boolean(await this.findOnce('emailResend', { full: false, radius: 60 }));
      const method = emailScreen ? 'email' : acc.hasTotp ? 'totp' : 'manual';
      if (method === 'totp') log.info('Écran du code TOTP : le code est généré automatiquement, aucune saisie de votre part.');
      else if (acc.hasTotp) log.warn('VRChat demande un code envoyé par e-mail (et non le TOTP) pour ce compte.');

      let code = null;
      let focused = true; // en passant au code, le champ est déjà en mode écriture
      if (method !== 'totp') {
        focused = false; // retour du navigateur : le focus du champ n'est plus garanti
        code = await this.askCode(method === 'email' ? 'email' : 'totp-missing', acc.hasTotp);
        log.emitEvent('code-received', {});
        log.info('Retour sur la fenêtre VRChat…');
        await this.focusVrchat();
        await this.park(); // le curseur est resté là où vous l'avez laissé : on le range
        await this.resume();
      }
      if (code === null) {
        // Code TOTP généré au dernier moment (attente du suivant s'il reste trop peu de temps).
        const params = accounts.getTotpParams(acc.id);
        if (!params) throw new Error('Aucune clé OTP enregistrée pour ce compte : ajoutez-la (bouton « Modifier »).');
        const t = await totp.fresh(params, c.totpMinRemainingSec, {
          onWait: (r) => log.info(`Le code TOTP expire dans ${r} s : attente du suivant…`),
          sleepFn: (ms) => this.sleep(ms, { raw: true }), // temps réel : jamais accéléré
        });
        code = t.code;
      }
      log.addSecret(code);
      await this.fillField('codeField', codeP, code, 'code de double authentification', { focused });
      log.info('Validation du code…');
      await this.click(submitP);
      this.suspend();
      code = null;
    }

    // 8. Vérification
    return this.verifyLogin(stage === 'unknown');
  }

  async verifyLogin(unverifiable) {
    if (unverifiable || !['codeField', 'loginButton', 'inGameMarker'].some(hasTemplate)) {
      await this.sleep(6000, { raw: true });
      return { ok: true, verified: false, message: 'Séquence terminée (réussite non vérifiable : calibrez « Repère en jeu »).' };
    }
    log.info('Vérification de la connexion…');
    const t0 = Date.now();
    let gone = 0;
    while (Date.now() - t0 < 60000) {
      await this.sleep(1200);
      if (hasTemplate('inGameMarker') && (await this.findOnce('inGameMarker', { full: false }))) {
        return { ok: true, verified: true, message: 'Connexion réussie : retour en jeu.' };
      }
      // Encore sur l'un des écrans de connexion ? (tous les états : champ du code actif ou inactif, écran TOTP ou e-mail…)
      const markers = LOGIN_MARKERS.filter(hasTemplate);
      const stillOnLogin = markers.length > 0 && (await Promise.all(markers.map((id) => this.findOnce(id, { full: false })))).some(Boolean);
      if (stillOnLogin) {
        gone = 0;
        if (Date.now() - t0 > 9000) {
          throw new Error('L\'écran de connexion est toujours affiché : code refusé ou connexion échouée.');
        }
      } else if (!hasTemplate('inGameMarker') && ++gone >= 4) {
        return { ok: true, verified: true, message: 'Connexion réussie : les écrans de connexion ont disparu.' };
      }
    }
    throw new Error('Délai dépassé : retour en jeu non confirmé.');
  }

  // ---------- Calibration ----------
  async calibrateStep(step) {
    const n = nutjs();
    await this.prepare();
    log.info(`Calibration de « ${step.label} ». ${step.hint}`);
    log.warn('Placez la souris AU CENTRE de l\'élément dans VRChat, puis appuyez sur F8 (bouton « Arrêter » pour annuler).');

    if (hotkeys.available()) {
      const w = hotkeys.waitForKey(['F8'], 180000);
      this.waiters.add(w.cancel);
      const key = await w.promise;
      this.waiters.delete(w.cancel);
      this.check();
      if (key === 'timeout') throw new Error('Aucune touche F8 détectée (délai de 3 minutes).');
    } else {
      log.warn('Hook clavier indisponible : enregistrement automatique dans 8 secondes.');
      for (let i = 8; i > 0; i--) await this.sleep(1000, { raw: true });
    }

    const pos = await n.mouse.getPosition();
    const ref = this.ref;
    const scale = ref.width / 1920;
    const w = Math.round(step.box[0] * scale);
    const h = Math.round(step.box[1] * scale);
    const left = Math.min(Math.max(ref.left, Math.round(pos.x - w / 2)), ref.left + ref.width - w);
    const top = Math.min(Math.max(ref.top, Math.round(pos.y - h / 2)), ref.top + ref.height - h);

    // Le curseur dessiné par VRChat ne doit pas apparaître dans le modèle : on l'écarte avant la capture.
    await this.moveTo({ x: ref.left + 8, y: ref.top + 8 });
    await this.sleep(500);
    const g = await this.grab({ left, top, width: w, height: h });
    const rgba = Buffer.alloc(g.img.width * g.img.height * 4);
    const ch = g.img.channels || 4;
    for (let i = 0, s = 0, d = 0; i < g.img.width * g.img.height; i++, s += ch, d += 4) {
      rgba[d] = g.img.data[s + (g.bgr ? 2 : 0)];
      rgba[d + 1] = g.img.data[s + 1];
      rgba[d + 2] = g.img.data[s + (g.bgr ? 0 : 2)];
      rgba[d + 3] = 255;
    }
    fs.mkdirSync(TEMPLATES_DIR, { recursive: true });
    await new (jimp())({ data: rgba, width: g.img.width, height: g.img.height }).writeAsync(tplPath(step.id));
    await this.moveTo(pos);

    cfgMod.setCalibration(step.id, {
      xPct: Math.round(((pos.x - ref.left) / ref.width) * 1e4) / 100,
      yPct: Math.round(((pos.y - ref.top) / ref.height) * 1e4) / 100,
      density: g.density,
      refW: ref.width,
      refH: ref.height,
      capturedAt: Date.now(),
    });
    log.ok(`« ${step.label} » calibré (position ${Math.round(pos.x - ref.left)}, ${Math.round(pos.y - ref.top)} dans la fenêtre ; image ${g.img.width}×${g.img.height}).`);
  }

  async testStep(step) {
    await this.prepare();
    if (!hasTemplate(step.id)) throw new Error('Aucun modèle calibré pour cet élément.');
    await this.sleep(600);
    const m = await this.findOnce(step.id);
    if (m) log.ok(`Test « ${step.id} » : trouvé en (${Math.round(m.point.x)}, ${Math.round(m.point.y)}), confiance ${m.score.toFixed(2)}.`);
    else log.warn(`Test « ${step.id} » : non trouvé (meilleur score ${(this.lastScore[step.id] ?? 0).toFixed(2)}, seuil ${this.cfg.confidence}). L'élément doit être visible à l'écran.`);
    return Boolean(m);
  }
}

// ---------- API du module ----------
function launch(run, work, { doneEvent, extra = {} }) {
  current = run;
  emitStatus();
  (async () => {
    let result;
    try {
      result = await work();
    } catch (e) {
      const aborted = e instanceof AbortError;
      if (aborted) log.warn(`Arrêté : ${e.message}`);
      else log.error(e.message || String(e));
      result = { ok: false, message: e.message || String(e), aborted };
    } finally {
      run.cleanup();
      current = null;
      log.clearSecrets();
      emitStatus();
    }
    if (result.ok) log.ok(result.message || 'Terminé.');
    log.emitEvent(doneEvent, { ...extra, ...result });
  })();
}

function ensureFree() {
  if (current) throw new Error('Une automatisation est déjà en cours : arrêtez-la d\'abord.');
}

/** Lance la connexion dans le jeu (asynchrone : suivre le journal / les événements). */
function startGameLogin(accountId) {
  ensureFree();
  nutjs(); // échoue tout de suite si nut-js est absent
  const a = accounts.find(accountId);
  const view = accounts.view(a);
  // Pré-contrôle (méthode de 2FA connue grâce à une vérification ou une connexion API précédente) :
  // on échoue tout de suite plutôt que de bloquer la séquence au milieu.
  const known2fa = a.twoFactor && a.twoFactor.method;
  if (known2fa === 'totp' && !view.hasTotp) {
    throw new Error('VRChat demande un code TOTP pour ce compte, mais aucune clé OTP n\'est enregistrée : ajoutez-la (bouton « Modifier ») avant de lancer la connexion.');
  }
  const run = new Run('login', accountId);
  log.info(`=== Connexion dans le jeu : « ${a.nickname} » ===`);
  if (known2fa === 'totp') log.info('Double authentification connue : TOTP, code généré automatiquement.');
  else if (known2fa === 'emailOtp') log.info('Double authentification connue : code reçu par e-mail (une fenêtre vous le demandera).');
  else if (view.hasTotp) log.info('Clé OTP enregistrée : elle sera utilisée si VRChat demande un code TOTP.');
  launch(
    run,
    async () => {
      try {
        const res = await run.loginSequence(view);
        accounts.setMeta(accountId, { lastGameLogin: { at: Date.now(), ok: true, message: res.message } });
        return res;
      } catch (e) {
        try {
          accounts.setMeta(accountId, { lastGameLogin: { at: Date.now(), ok: false, message: e.message } });
        } catch {
          /* compte supprimé entre-temps */
        }
        throw e;
      }
    },
    { doneEvent: 'automation-done', extra: { accountId, kind: 'login' } }
  );
}

function startCalibration(stepId) {
  ensureFree();
  nutjs();
  const step = stepById(stepId);
  if (!step) throw new Error('Étape inconnue.');
  const run = new Run('calibration');
  launch(
    run,
    async () => {
      await run.calibrateStep(step);
      return { ok: true, message: 'Calibration enregistrée.' };
    },
    { doneEvent: 'calibration-done', extra: { stepId } }
  );
}

function startTest(stepId) {
  ensureFree();
  nutjs();
  const step = stepById(stepId);
  if (!step) throw new Error('Étape inconnue.');
  const run = new Run('test');
  launch(
    run,
    async () => {
      const found = await run.testStep(step);
      return { ok: found, message: found ? 'Élément repéré.' : 'Élément non repéré.' };
    },
    { doneEvent: 'calibration-done', extra: { stepId, test: true } }
  );
}

function stop() {
  if (current) current.abort('Arrêt demandé depuis l\'interface.');
}

/** Fournit à la séquence en attente soit le code saisi (6 chiffres), soit l'ordre d'utiliser la clé TOTP enregistrée. */
function submitCode(code, { useTotp = false } = {}) {
  if (!current || !current.pendingCode) throw new Error('Aucun code n\'est attendu pour le moment.');
  if (useTotp) {
    if (!current.canUseTotp) throw new Error('Aucune clé OTP n\'est enregistrée pour ce compte.');
    current.pendingCode(null);
    return;
  }
  const clean = String(code || '').replace(/\s/g, '');
  if (!/^\d{6}$/.test(clean)) throw new Error('Le code doit contenir 6 chiffres.');
  current.pendingCode(clean);
}

/** Liste des étapes avec l'état de calibration (pour l'interface). */
function calibrationInfo() {
  const cal = cfgMod.get().calibration;
  return STEPS.map((s) => ({
    id: s.id,
    label: s.label,
    hint: s.hint,
    optional: Boolean(s.optional),
    hasTemplate: hasTemplate(s.id),
    source: resolveTemplate(s.id) ? (resolveTemplate(s.id).builtin ? 'default' : 'user') : null,
    calibratedAt: cal[s.id] ? cal[s.id].capturedAt : null,
    fallback: cal[s.id] ? [cal[s.id].xPct, cal[s.id].yPct] : s.fallback || null,
  }));
}

function deleteTemplate(stepId) {
  if (!stepById(stepId)) throw new Error('Étape inconnue.');
  try {
    fs.unlinkSync(tplPath(stepId));
  } catch {
    /* déjà absent */
  }
  cfgMod.clearCalibration(stepId);
}

function templateFile(stepId) {
  const r = resolveTemplate(stepId);
  return r ? r.file : null;
}

module.exports = {
  status,
  startGameLogin,
  startCalibration,
  startTest,
  stop,
  submitCode,
  calibrationInfo,
  deleteTemplate,
  templateFile,
};
