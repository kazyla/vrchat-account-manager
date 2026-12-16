'use strict';
/**
 * État de connexion RÉEL de chaque compte, confirmé par l'API VRChat (champ « state » de GET /auth/user) :
 *   never        : pas encore connecté (rien vu depuis le lancement) ;
 *   connecting   : séquence de connexion dans le jeu en cours ;
 *   screen       : le jeu affiche la connexion, pas (encore) confirmée par l'API ;
 *   connected    : confirmé par l'API (state = « online ») ;
 *   disconnected : plus connecté (compte remplacé par un autre, échec, ou jeu fermé).
 * Quand un autre compte se connecte, l'ancien passe tout de suite à « disconnected ».
 * Les vérifications sont espacées (file d'attente de l'API) et n'effectuent jamais de nouvelle tentative en boucle.
 */
const log = require('./logger');
const accounts = require('./accounts');
const vrchat = require('./vrchatApi');
const { vault } = require('./storage');
const automation = require('./automation');

const states = new Map(); // id -> { state, detail, at, userState }
let previousId = null; // compte qui était connecté avant la séquence en cours
let token = 0; // invalide les vérifications devenues obsolètes
const misses = new Map(); // id -> nombre de contrôles « hors ligne » consécutifs
const CONFIRM_DELAYS_MS = [3000, 6000, 10000];
const MONITOR_MS = 180000; // 1 requête GET par compte « connecté » toutes les 3 min (session existante, jamais de reconnexion)

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const live = (s) => s === 'connected' || s === 'screen' || s === 'connecting';

function set(id, state, detail = '', extra = {}) {
  states.set(id, { state, detail, at: Date.now(), ...extra });
  if (state === 'connected') misses.delete(id);
  log.emitEvent('presence', { accountId: id });
}

function view(id) {
  return states.get(id) || { state: 'never', detail: '', at: null };
}

function exists(id) {
  try {
    accounts.find(id);
    return true;
  } catch {
    return false;
  }
}

function begin(id) {
  previousId = null;
  for (const [other, s] of states) {
    if (other !== id && live(s.state)) {
      if (s.state !== 'connecting') previousId = other;
      set(other, 'disconnected', 'Remplacé par un autre compte dans le jeu.');
    }
  }
  token++;
  set(id, 'connecting', 'Connexion dans le jeu en cours…');
}

function userStateText(u) {
  return { online: 'en ligne dans le jeu', active: 'actif sur le site/l\'API seulement', offline: 'hors ligne' }[u] || u || 'inconnu';
}

/** Après une séquence réussie à l'écran : confirme par l'API que le compte est bien « online » (3 contrôles espacés). */
async function confirm(id) {
  const my = ++token;
  set(id, 'screen', 'Connexion vue à l\'écran, confirmation par l\'API VRChat en cours…');
  let last = null;
  for (let i = 0; i < CONFIRM_DELAYS_MS.length; i++) {
    await sleep(CONFIRM_DELAYS_MS[i]);
    if (my !== token || !exists(id)) return;
    try {
      const r = await vrchat.status(id, { allowLogin: i === 0 });
      last = r;
      if (r.api === 'needEmailCode') {
        set(id, 'screen', 'Connexion vue à l\'écran. Confirmation API impossible sans code e-mail : bouton « Connexion API ».');
        return;
      }
      if (r.api === 'ok' && r.userState === 'online') {
        set(id, 'connected', `Confirmé par l'API VRChat${r.displayName ? ` (${r.displayName})` : ''} : en ligne dans le jeu.`, { userState: 'online' });
        return;
      }
    } catch (e) {
      last = { api: 'error', message: e.message };
      if (e.status === 429) break; // limite de débit : on n'insiste pas
    }
  }
  if (my !== token || !exists(id)) return;
  if (last && last.api === 'ok') {
    set(id, 'screen', `Connexion vue à l'écran, mais l'API indique : ${userStateText(last.userState)}.`, { userState: last.userState });
  } else {
    set(id, 'screen', `Connexion vue à l'écran, non confirmée par l'API${last && last.message ? ` (${last.message})` : ''}.`);
  }
}

/** Vérification à la demande (ou en surveillance) : sans connexion complète, avec la session déjà enregistrée. */
async function refresh(id, { allowLogin = false } = {}) {
  const r = await vrchat.status(id, { allowLogin });
  if (r.api === 'ok') {
    if (r.userState === 'online') {
      set(id, 'connected', `Confirmé par l'API VRChat${r.displayName ? ` (${r.displayName})` : ''} : en ligne dans le jeu.`, { userState: 'online' });
    } else if (live(view(id).state) && view(id).state !== 'connecting') {
      set(id, 'disconnected', `Plus connecté dans le jeu (API : ${userStateText(r.userState)}).`, { userState: r.userState });
    } else {
      states.set(id, { ...view(id), userState: r.userState, apiAt: Date.now() });
      log.emitEvent('presence', { accountId: id });
    }
  }
  return { ...r, presence: view(id) };
}

function onDone(ev) {
  const id = ev.accountId;
  if (!id || !exists(id)) return;
  if (ev.ok) {
    confirm(id).catch(() => {});
    return;
  }
  token++;
  set(id, 'disconnected', ev.aborted ? 'Séquence arrêtée avant la fin.' : `Échec de la connexion : ${String(ev.message || '').slice(0, 160)}`);
  // La séquence a pu échouer avant la déconnexion de l'ancien compte : l'API dit ce qu'il en est vraiment.
  const prev = previousId;
  previousId = null;
  if (prev && exists(prev)) {
    refresh(prev).then(() => {
      if (view(prev).state === 'disconnected' && view(prev).userState === 'online') set(prev, 'connected', 'Toujours connecté (confirmé par l\'API).');
    }).catch(() => {});
  }
}

/** Au déverrouillage : repère les comptes déjà en ligne (session API enregistrée), un par un. */
async function onUnlock() {
  for (const a of accounts.publicList()) {
    if (!vault.isUnlocked()) return;
    if (!a.hasSession || states.has(a.id)) continue;
    try {
      const r = await vrchat.status(a.id);
      if (r.api === 'ok' && r.userState === 'online') {
        set(a.id, 'connected', `Déjà en ligne dans le jeu (confirmé par l'API${r.displayName ? `, ${r.displayName}` : ''}).`, { userState: 'online' });
      }
    } catch {
      /* hors ligne ou limite de débit : sans importance ici */
    }
  }
}

/** Surveillance : un compte « connecté » repasse à « déconnecté » dès que l'API le voit hors ligne (2 contrôles de suite). */
function startMonitor() {
  setInterval(async () => {
    if (!vault.isUnlocked() || automation.status().busy) return;
    for (const [id, s] of [...states]) {
      if (s.state !== 'connected' || !exists(id)) continue;
      try {
        const r = await vrchat.status(id);
        if (r.api !== 'ok') continue;
        if (r.userState === 'online') {
          misses.delete(id);
        } else if ((misses.get(id) || 0) + 1 >= 2) {
          set(id, 'disconnected', `Le jeu n'est plus connecté à ce compte (API : ${userStateText(r.userState)}).`, { userState: r.userState });
        } else {
          misses.set(id, (misses.get(id) || 0) + 1);
        }
      } catch (e) {
        if (e && e.status === 429) break; // limité par VRChat : on arrête ce tour, aucune insistance
        /* réseau indisponible : on garde l'état */
      }
    }
  }, MONITOR_MS).unref();
}

function init() {
  log.bus.on('event', (ev) => {
    if (ev.type === 'status' && ev.busy && ev.kind === 'login' && ev.accountId) {
      if (view(ev.accountId).state !== 'connecting') begin(ev.accountId);
    } else if (ev.type === 'automation-done' && ev.kind === 'login') {
      onDone(ev);
    }
  });
  startMonitor();
}

module.exports = { init, view, refresh, onUnlock };
