'use strict';
/**
 * Serveur local (127.0.0.1 uniquement) : interface web + API JSON + flux d'événements (SSE).
 * Protections : liaison loopback, contrôle des en-têtes Host/Origin (anti DNS-rebinding / CSRF),
 * jeton de session aléatoire généré au déverrouillage, en-têtes de sécurité stricts.
 */
const mini = require('./mini');
const crypto = require('crypto');
const path = require('path');
const { spawn } = require('child_process');

const config = require('./config');
const log = require('./logger');
const { vault, Vault } = require('./storage');
const accounts = require('./accounts');
const vrchat = require('./vrchatApi');
const automation = require('./automation');
const winutil = require('./winutil');
const presence = require('./presence');

const HOST = '127.0.0.1';
const cfg = config.get();
const PORT = cfg.port;
const app = mini.createApp();

// --- Garde-fous : Host / Origin ---
app.use((req, res, next) => {
  const host = (req.headers.host || '').toLowerCase();
  if (host !== `127.0.0.1:${PORT}` && host !== `localhost:${PORT}`) return res.status(403).send('Hôte refusé.');
  const origin = req.headers.origin;
  if (origin && origin !== `http://127.0.0.1:${PORT}` && origin !== `http://localhost:${PORT}`) {
    return res.status(403).send('Origine refusée.');
  }
  res.set({
    'Content-Security-Policy': "default-src 'self'; img-src 'self' data:; style-src 'self'; script-src 'self'; frame-ancestors 'none'",
    'X-Content-Type-Options': 'nosniff',
    'Referrer-Policy': 'no-referrer',
    'Cache-Control': 'no-store',
  });
  next();
});
app.use(mini.json({ limit: 100 * 1024 }));
app.use(mini.serveStatic(path.join(config.ROOT, 'public')));

const ah = (fn) => (req, res, next) => Promise.resolve(fn(req, res, next)).catch(next);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// --- Authentification de l'interface ---
// Plusieurs jetons possibles (onglets multiples, rechargement de page) ; la session se verrouille toute seule
// après `idleLockMinutes` minutes SANS action de l'utilisateur (2 h par défaut). Les recherches de statut
// (/state) et le flux d'événements (/events) ne comptent pas comme activité.
const tokens = new Set();
let lastActivity = Date.now();
let lockReason = null; // 'idle' | 'manual' | null
let failedUnlocks = 0;

const tokenOk = (candidate) => typeof candidate === 'string' && tokens.has(candidate);
const idleMs = () => Math.max(0, Number(config.get().idleLockMinutes) || 0) * 60000;

function lockNow(reason) {
  tokens.clear();
  lockReason = reason;
  if (vault.isUnlocked()) vault.lock();
}

setInterval(() => {
  const ms = idleMs();
  if (!ms || !vault.isUnlocked()) return;
  if (automation.status().busy) {
    lastActivity = Date.now(); // une séquence est en cours : on ne verrouille pas en plein milieu
    return;
  }
  if (Date.now() - lastActivity > ms) {
    log.info('Coffre verrouillé automatiquement après inactivité.');
    lockNow('idle');
  }
}, 20000).unref();

const api = new mini.Router();

api.get('/state', (req, res) => {
  const valid = vault.isUnlocked() && tokenOk(req.get('x-session-token'));
  const ms = idleMs();
  res.json({
    exists: vault.exists(),
    unlocked: valid,
    reason: valid ? null : lockReason,
    idleMinutes: ms / 60000,
    idleRemainingSec: valid && ms ? Math.max(0, Math.round((ms - (Date.now() - lastActivity)) / 1000)) : null,
  });
});

api.post(
  '/unlock',
  ah(async (req, res) => {
    if (failedUnlocks > 0) await sleep(Math.min(failedUnlocks, 6) * 800); // freine les essais répétés
    const password = req.body.password || '';
    try {
      if (vault.isUnlocked()) {
        // Coffre déjà ouvert (autre onglet, rechargement) : on vérifie le mot de passe sur une copie,
        // sans jamais toucher à la session en cours (un mauvais mot de passe ne doit pas la fermer).
        const probe = new Vault(vault.file);
        await probe.unlock(password);
        probe.lock();
      } else {
        await vault.unlock(password, { create: Boolean(req.body.create) });
      }
    } catch (e) {
      failedUnlocks++;
      return res.status(401).json({ error: e.message });
    }
    failedUnlocks = 0;
    const token = crypto.randomBytes(32).toString('hex');
    tokens.add(token);
    lockReason = null;
    lastActivity = Date.now();
    res.json({ token });
    presence.onUnlock().catch(() => {}); // repère les comptes déjà en ligne (lecture seule, espacée)
  })
);

// Ouverture de l'interface depuis l'icône de la barre d'état : un code à usage unique (30 s), créé par le processus
// lui-même, évite de ressaisir le mot de passe maître quand le coffre est déjà ouvert. Jamais accepté si le coffre est verrouillé.
const launchCodes = new Map();
function newLaunchCode() {
  const code = crypto.randomBytes(16).toString('hex');
  launchCodes.set(code, Date.now() + 30000);
  return code;
}
api.post('/launch', (req, res) => {
  if (req.get('x-requested-with') !== 'gestionnaire') return res.status(403).json({ error: 'Requête refusée.' });
  const code = String((req.body && req.body.code) || '');
  const expires = launchCodes.get(code);
  launchCodes.delete(code);
  if (!expires || expires < Date.now() || !vault.isUnlocked()) return res.status(401).json({ error: 'Lien expiré.' });
  const token = crypto.randomBytes(32).toString('hex');
  tokens.add(token);
  lastActivity = Date.now();
  res.json({ token });
});

// Tout ce qui suit exige le jeton (en-tête, ou paramètre pour SSE et <img>).
api.use((req, res, next) => {
  const t = req.get('x-session-token') || req.query.token;
  if (!vault.isUnlocked() || !tokenOk(t)) return res.status(401).json({ error: lockReason === 'idle' ? 'Verrouillé après inactivité.' : 'Coffre verrouillé.' });
  if (req.method !== 'GET' && req.get('x-requested-with') !== 'gestionnaire') return res.status(403).json({ error: 'Requête refusée.' });
  if (req.path !== '/events') lastActivity = Date.now();
  next();
});

api.post('/lock', (req, res) => {
  automation.stop();
  lockNow('manual');
  res.json({ ok: true });
});

// --- Comptes ---
api.get('/accounts', (req, res) => res.json(accounts.publicList().map((a) => ({ ...a, presence: presence.view(a.id) }))));
api.post('/accounts', (req, res) => res.json(accounts.create(req.body || {})));
api.put('/accounts/:id', (req, res) => res.json(accounts.update(req.params.id, req.body || {})));
api.delete('/accounts/:id', (req, res) => {
  accounts.remove(req.params.id);
  res.json({ ok: true });
});
api.post('/accounts/:id/reveal', (req, res) => res.json({ value: accounts.revealField(req.params.id, req.body.field) }));
api.get('/accounts/:id/totp', (req, res) => res.json(accounts.totpNow(req.params.id)));

// --- Connexion dans le client ---
api.post('/accounts/:id/game-login', (req, res) => {
  automation.startGameLogin(req.params.id);
  res.status(202).json({ started: true });
});
api.post('/automation/stop', (req, res) => {
  automation.stop();
  res.json({ ok: true });
});
api.post('/automation/code', (req, res) => {
  automation.submitCode(req.body.code, { useTotp: Boolean(req.body.useTotp) });
  res.json({ ok: true });
});
api.get('/automation/status', (req, res) => res.json(automation.status()));

// --- API VRChat ---
api.post(
  '/accounts/:id/api-login',
  ah(async (req, res) => res.json(await vrchat.login(req.params.id)))
);
// Connexion API explicite + état réel de présence (« online » = connecté dans le jeu).
api.post(
  '/accounts/:id/api-status',
  ah(async (req, res) => res.json(await presence.refresh(req.params.id, { allowLogin: Boolean(req.body && req.body.connect) })))
);
api.post(
  '/accounts/:id/check-2fa',
  ah(async (req, res) => res.json(await vrchat.probe2fa(req.params.id)))
);
api.post(
  '/accounts/:id/api-email-code',
  ah(async (req, res) => res.json(await vrchat.submitEmailCode(req.params.id, req.body.code)))
);
api.post(
  '/accounts/:id/display-name',
  ah(async (req, res) => res.json(await vrchat.changeDisplayName(req.params.id, req.body.displayName)))
);

// --- Réglages et calibration ---
api.get('/settings', (req, res) => {
  const { calibration, ...rest } = config.get();
  res.json(rest);
});
api.put('/settings', (req, res) => {
  const { calibration, ...rest } = config.update(req.body || {});
  res.json(rest);
});
api.get('/screens', ah(async (req, res) => res.json(await winutil.listScreens())));
api.get('/calibration', (req, res) => res.json(automation.calibrationInfo()));
api.post('/calibration/:step/start', (req, res) => {
  automation.startCalibration(req.params.step);
  res.status(202).json({ started: true });
});
api.post('/calibration/:step/test', (req, res) => {
  automation.startTest(req.params.step);
  res.status(202).json({ started: true });
});
api.delete('/calibration/:step', (req, res) => {
  automation.deleteTemplate(req.params.step);
  res.json({ ok: true });
});
api.get('/calibration/:step/image', (req, res) => {
  const file = automation.templateFile(req.params.step);
  if (!file) return res.status(404).end();
  res.sendFile(file);
});

// --- Flux d'événements (journal en direct) ---
api.get('/events', (req, res) => {
  res.set({ 'Content-Type': 'text/event-stream', 'Cache-Control': 'no-cache', Connection: 'keep-alive' });
  res.flushHeaders();
  const send = (obj) => res.write(`data: ${JSON.stringify(obj)}\n\n`);
  for (const e of log.history) send({ type: 'log', ...e });
  send({ type: 'status', ...automation.status() });
  const onLog = (e) => send({ type: 'log', ...e });
  const onEvent = (e) => send(e);
  log.bus.on('log', onLog);
  log.bus.on('event', onEvent);
  const beat = setInterval(() => res.write(': ping\n\n'), 25000);
  req.on('close', () => {
    clearInterval(beat);
    log.bus.removeListener('log', onLog);
    log.bus.removeListener('event', onEvent);
  });
});

app.use('/api', api);

// Gestion d'erreurs : message lisible, jamais de trace ni de secret.
app.use((err, req, res, next) => {
  if (res.headersSent) return next(err);
  const status = err.name === 'ApiError' ? 422 : 400;
  res.status(status).json({ error: err.message || 'Erreur inconnue.' });
});

presence.init();

process.on('unhandledRejection', (e) => log.error(`Erreur non gérée : ${e && e.message ? e.message : e}`));

const server = app.listen(PORT, HOST, () => {
  const url = `http://127.0.0.1:${PORT}/`;
  console.log(`Gestionnaire de comptes VRChat prêt : ${url}`);
  if (/example|exemple/i.test(cfg.userAgent)) {
    console.log('⚠ Pensez à renseigner votre e-mail dans le User-Agent (Réglages) : VRChat l\'exige pour l\'API.');
  }
  if (cfg.openBrowser && process.platform === 'win32' && !process.env.VRCAM_DESKTOP) {
    spawn('cmd', ['/c', 'start', '', url], { detached: true, stdio: 'ignore', windowsHide: true }).unref();
  }
});
server.on('error', (e) => {
  console.error(e.code === 'EADDRINUSE' ? `Le port ${PORT} est déjà utilisé (changez-le dans data/config.json).` : e.message);
  process.exit(1);
});

module.exports = { newLaunchCode, port: PORT, isUnlocked: () => vault.isUnlocked() };
