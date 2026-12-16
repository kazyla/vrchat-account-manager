'use strict';
/**
 * Client minimal de l'API VRChat (https://api.vrchat.cloud/api/1).
 * - User-Agent identifiable (réglable dans l'interface), exigé par VRChat.
 * - Cookies `auth` / `twoFactorAuth` conservés par compte (tough-cookie), puis chiffrés dans le coffre.
 * - Toutes les requêtes passent par une file qui impose un délai minimal entre deux appels.
 * - AUCUNE boucle de nouvelle tentative : une connexion échouée n'est jamais rejouée automatiquement,
 *   et deux tentatives de connexion complète sont espacées d'au moins 30 s par compte.
 */
const { CookieJar } = require('./cookiejar');
const config = require('./config');
const accounts = require('./accounts');
const totp = require('./totp');
const log = require('./logger');

const BASE = 'https://api.vrchat.cloud/api/1';
const LOGIN_COOLDOWN_MS = 30000;

class ApiError extends Error {
  constructor(message, status = 0) {
    super(message);
    this.name = 'ApiError';
    this.status = status;
  }
}

// --- File d'attente : délai minimal entre deux requêtes ---
let chain = Promise.resolve();
let lastRequestAt = 0;
function throttle() {
  const p = chain.then(async () => {
    const wait = lastRequestAt + config.get().apiMinIntervalMs - Date.now();
    if (wait > 0) await new Promise((r) => setTimeout(r, wait));
    lastRequestAt = Date.now();
  });
  chain = p.catch(() => {});
  return p;
}

/** Message d'erreur lisible (en français quand c'est possible) à partir de la réponse VRChat. */
function explain(status, json, text) {
  let raw = json && json.error && json.error.message;
  if (typeof raw !== 'string') raw = typeof json === 'string' ? json : '';
  raw = raw.replace(/^"+|"+$/g, '').trim();
  const low = raw.toLowerCase();
  let fr = null;
  if (status === 429) fr = 'Trop de requêtes (429) : VRChat limite le débit. Patientez quelques minutes avant de réessayer.';
  else if (low.includes('invalid username/email or password')) fr = 'Identifiant ou mot de passe refusé par VRChat.';
  else if (low.includes('already') && (low.includes('name') || low.includes('display'))) fr = 'Ce pseudo est déjà pris.';
  else if (low.includes('too soon') || low.includes('cooldown') || low.includes('days') || low.includes('can only change'))
    fr = 'Délai minimum non écoulé depuis le dernier changement de pseudo.';
  else if (status === 401) fr = 'Session refusée (401) : reconnexion nécessaire.';
  else if (status === 403) fr = 'Action refusée par VRChat (403).';
  const base = fr || raw || (text ? text.slice(0, 200) : `Erreur HTTP ${status}`);
  return raw && fr && raw !== fr ? `${base} (VRChat : « ${raw} »)` : base;
}

/**
 * User-Agent identifiable exigé par VRChat : si l'identifiant du compte est une adresse e-mail, on la reprend automatiquement
 * comme contact (plus rien à renseigner à la main) ; sinon on utilise le User-Agent des réglages.
 */
function userAgentFor(accountId) {
  let a = null;
  try {
    a = accountId ? accounts.find(accountId) : null;
  } catch {
    /* compte supprimé ou coffre verrouillé : User-Agent des réglages */
  }
  const user = a && typeof a.username === 'string' ? a.username.trim() : '';
  if (/^[\x21-\x7E]+@[\x21-\x7E]+\.[\x21-\x7E]+$/.test(user) && user.length <= 120) return `VRCAccountManager/3.0 (${user})`;
  return config.get().userAgent;
}

async function request(jar, method, path, { basic, body } = {}) {
  await throttle();
  const url = BASE + path;
  const headers = { 'User-Agent': userAgentFor(jar.accountId), Accept: 'application/json' };
  const cookie = await jar.getCookieString(url);
  if (cookie) headers.Cookie = cookie;
  if (basic) {
    // Identifiant et mot de passe encodés en URL, puis le tout en base64.
    const token = `${encodeURIComponent(basic.username)}:${encodeURIComponent(basic.password)}`;
    headers.Authorization = 'Basic ' + Buffer.from(token).toString('base64');
  }
  if (body !== undefined) headers['Content-Type'] = 'application/json';

  let res;
  try {
    res = await fetch(url, {
      method,
      headers,
      body: body !== undefined ? JSON.stringify(body) : undefined,
      redirect: 'manual',
      signal: AbortSignal.timeout(20000),
    });
  } catch (e) {
    throw new ApiError(`Impossible de joindre l'API VRChat : ${e.cause?.code || e.message}`);
  }

  for (const c of res.headers.getSetCookie?.() || []) {
    try {
      await jar.setCookie(c, url);
    } catch {
      /* cookie invalide ignoré */
    }
  }

  const text = await res.text();
  let json = null;
  try {
    json = JSON.parse(text);
  } catch {
    /* réponse non JSON */
  }
  if (!res.ok) throw new ApiError(explain(res.status, json, text), res.status);
  return json;
}

// --- Sessions par compte ---
const pending = new Map(); // accountId -> { jar } (en attente du code e-mail)
const lastLoginAttempt = new Map();

async function loadJar(id) {
  const json = accounts.getSession(id);
  if (!json) return null;
  try {
    const j = await CookieJar.deserialize(json);
    j.accountId = id;
    return j;
  } catch {
    return null;
  }
}

async function saveJar(id, jar) {
  accounts.setSession(id, JSON.stringify(await jar.serialize()));
  accounts.setMeta(id, { sessionAt: Date.now() });
}

async function finalize(id, jar) {
  const user = await request(jar, 'GET', '/auth/user');
  if (!user || !user.id || user.requiresTwoFactorAuth) throw new ApiError('Connexion incomplète : double authentification non validée.');
  await saveJar(id, jar);
  accounts.setMeta(id, { userId: user.id, displayName: user.displayName });
  pending.delete(id);
  return { status: 'ok', user: { id: user.id, displayName: user.displayName } };
}

/** Méthode de double authentification exigée, d'après la réponse de VRChat. */
function methodOf(need) {
  if (!Array.isArray(need)) return 'none';
  if (need.includes('totp')) return 'totp'; // application d'authentification (« otp » = codes de secours)
  if (need.includes('emailOtp')) return 'emailOtp';
  return 'other';
}

/**
 * Vérifie quelle double authentification VRChat exige pour ce compte, SANS terminer la connexion.
 * Attention : pour un compte à code par e-mail, VRChat envoie un e-mail à cette occasion.
 * Même cadence que la connexion : une seule requête, 30 s minimum entre deux essais.
 */
async function probe2fa(id) {
  const since = Date.now() - (lastLoginAttempt.get(id) || 0);
  if (since < LOGIN_COOLDOWN_MS) {
    throw new ApiError(`Patientez ${Math.ceil((LOGIN_COOLDOWN_MS - since) / 1000)} s avant une nouvelle vérification.`);
  }
  lastLoginAttempt.set(id, Date.now());
  const acc = accounts.find(id);
  const jar = new CookieJar();
  jar.accountId = id;
  const first = await request(jar, 'GET', '/auth/user', {
    basic: { username: acc.username, password: accounts.getPassword(id) },
  });
  const need = first && first.requiresTwoFactorAuth;
  const method = methodOf(need);
  accounts.setMeta(id, { twoFactor: { method, at: Date.now() } });
  if (method === 'none' && first && first.id) {
    // Pas de 2FA : la connexion est déjà complète, on en profite pour enregistrer la session.
    await saveJar(id, jar);
    accounts.setMeta(id, { userId: first.id, displayName: first.displayName });
  }
  return { method, hasKey: Boolean(acc.totp) };
}

/**
 * Connexion à l'API. Réutilise la session enregistrée si elle est encore valide ;
 * sinon connexion complète (une seule tentative).
 * Retourne { status: 'ok', user } ou { status: 'needEmailCode' }.
 */
async function login(id) {
  // 1. Session existante ?
  const stored = await loadJar(id);
  if (stored) {
    try {
      const u = await request(stored, 'GET', '/auth/user');
      if (u && u.id && !u.requiresTwoFactorAuth) {
        await saveJar(id, stored);
        accounts.setMeta(id, { userId: u.id, displayName: u.displayName });
        return { status: 'ok', user: { id: u.id, displayName: u.displayName }, reused: true };
      }
    } catch (e) {
      if (e.status !== 401) throw e; // 401 = session expirée → connexion complète ci-dessous
    }
  }

  // 2. Connexion complète (anti-martelage)
  const since = Date.now() - (lastLoginAttempt.get(id) || 0);
  if (since < LOGIN_COOLDOWN_MS) {
    throw new ApiError(`Patientez ${Math.ceil((LOGIN_COOLDOWN_MS - since) / 1000)} s avant une nouvelle tentative de connexion.`);
  }
  lastLoginAttempt.set(id, Date.now());

  const acc = accounts.find(id);
  const jar = new CookieJar();
  jar.accountId = id;
  log.info(`API : connexion du compte « ${acc.nickname} »…`);
  const first = await request(jar, 'GET', '/auth/user', {
    basic: { username: acc.username, password: accounts.getPassword(id) },
  });

  const need = first && first.requiresTwoFactorAuth;
  accounts.setMeta(id, { twoFactor: { method: methodOf(need), at: Date.now() } });
  if (Array.isArray(need)) {
    if (need.includes('totp')) {
      const params = accounts.getTotpParams(id);
      if (!params) throw new ApiError('Ce compte demande un code TOTP mais aucune clé OTP n\'est enregistrée.');
      const c = await totp.fresh(params, config.get().totpMinRemainingSec);
      log.addSecret(c.code);
      await request(jar, 'POST', '/auth/twofactorauth/totp/verify', { body: { code: c.code } });
    } else if (need.includes('emailOtp')) {
      pending.set(id, { jar });
      log.info('API : un code de vérification a été envoyé par e-mail.');
      return { status: 'needEmailCode' };
    } else {
      throw new ApiError(`Méthode de double authentification non prise en charge : ${need.join(', ')}.`);
    }
  }
  return finalize(id, jar);
}

async function submitEmailCode(id, code) {
  const p = pending.get(id);
  if (!p) throw new ApiError('Aucune connexion en attente de code e-mail : relancez la connexion.');
  const clean = String(code || '').replace(/\s/g, '');
  if (!/^\d{6}$/.test(clean)) throw new ApiError('Le code doit contenir 6 chiffres.');
  await request(p.jar, 'POST', '/auth/twofactorauth/emailotp/verify', { body: { code: clean } });
  return finalize(id, p.jar);
}

/** Change le pseudo (displayName). Une seule tentative, plus une seule relance si VRChat réclame le mot de passe. */
async function changeDisplayName(id, newName) {
  const name = String(newName || '').trim();
  if (name.length < 3 || name.length > 30) throw new ApiError('Le pseudo doit contenir entre 3 et 30 caractères.');

  const session = await login(id);
  if (session.status !== 'ok') return session; // code e-mail requis

  const jar = (await loadJar(id)) || (() => { throw new ApiError('Session introuvable, reconnectez-vous.'); })();
  const userId = session.user.id;
  const path = `/users/${encodeURIComponent(userId)}`;

  let updated;
  try {
    updated = await request(jar, 'PUT', path, { body: { displayName: name } });
  } catch (e) {
    const wantsPassword = [400, 401, 403].includes(e.status) && /password|mot de passe/i.test(e.message);
    if (!wantsPassword) throw e;
    log.info('API : VRChat demande le mot de passe actuel, nouvelle tentative (unique).');
    updated = await request(jar, 'PUT', path, { body: { displayName: name, currentPassword: accounts.getPassword(id) } });
  }
  await saveJar(id, jar);
  accounts.setMeta(id, { displayName: (updated && updated.displayName) || name });
  return { status: 'ok', displayName: (updated && updated.displayName) || name };
}


/**
 * VRChat ne remplit plus toujours le champ « state » de GET /auth/user (il peut rester à « offline » alors que le joueur est dans le jeu).
 * On le complète avec les champs de localisation : `presence` (monde / instance) et `location`. Un identifiant de monde « wrld_… »
 * (ou un voyage « traveling ») signifie que le client est en jeu.
 */
function effectiveState(u) {
  const state = typeof u.state === 'string' ? u.state : 'unknown';
  if (state === 'online') return 'online';
  const inWorld = (v) => typeof v === 'string' && (v.startsWith('wrld_') || v === 'traveling' || v.startsWith('traveling:'));
  const pr = u.presence && typeof u.presence === 'object' ? u.presence : null;
  if (inWorld(u.location) || inWorld(u.worldId) || (pr && (inWorld(pr.world) || inWorld(pr.travelingToWorld) || inWorld(pr.instance)))) return 'online';
  return state;
}

/**
 * Interroge l'API (GET /auth/user avec la session enregistrée) et rapporte l'état de présence du compte :
 * « online » = connecté dans le jeu, « active » = session web/API seulement, « offline » = hors ligne.
 * Sans `allowLogin`, jamais de connexion complète (juste la session existante) : utilisable en surveillance.
 * Retourne { api: 'ok'|'nosession'|'expired'|'needEmailCode', userState, displayName }.
 */
async function status(id, { allowLogin = false } = {}) {
  let jar = await loadJar(id);
  if (!jar) {
    if (!allowLogin) return { api: 'nosession' };
    const r = await login(id);
    if (r.status !== 'ok') return { api: 'needEmailCode' };
    jar = await loadJar(id);
  }
  let u;
  try {
    u = await request(jar, 'GET', '/auth/user');
  } catch (e) {
    if (e.status !== 401) throw e;
    if (!allowLogin) return { api: 'expired' };
    const r = await login(id); // session expirée : une seule connexion complète
    if (r.status !== 'ok') return { api: 'needEmailCode' };
    jar = await loadJar(id);
    u = await request(jar, 'GET', '/auth/user');
  }
  if (!u || !u.id || u.requiresTwoFactorAuth) return { api: 'expired' };
  await saveJar(id, jar);
  accounts.setMeta(id, { userId: u.id, displayName: u.displayName });
  const pr = u.presence && typeof u.presence === 'object' ? u.presence : {};
  const short = (v) => (typeof v === 'string' ? v.slice(0, 40) : v === undefined ? '-' : String(v));
  // Diagnostic (aucun secret) : champs de présence renvoyés par VRChat, affichés dans la fenêtre « Vérifier ».
  const debug = `state=${short(u.state)}; location=${short(u.location)}; presence.world=${short(pr.world)}; presence.instance=${short(pr.instance)}; presence.status=${short(pr.status)}; status=${short(u.status)}; last_platform=${short(u.last_platform)}; platform=${short(u.platform)}; last_activity=${short(u.last_activity)}`;
  return { api: 'ok', userState: effectiveState(u), displayName: u.displayName, debug };
}

module.exports = { login, submitEmailCode, changeDisplayName, probe2fa, status, ApiError };
