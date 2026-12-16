'use strict';
/** Gestion des comptes (CRUD) au-dessus du coffre chiffré. */
const crypto = require('crypto');
const { vault } = require('./storage');
const totp = require('./totp');

function list() {
  return vault.data.accounts;
}

function find(id) {
  const a = list().find((x) => x.id === id);
  if (!a) throw new Error('Compte introuvable.');
  return a;
}

/** Vue sans aucun secret, envoyée à l'interface. */
function view(a) {
  return {
    id: a.id,
    nickname: a.nickname,
    username: a.username,
    hasPassword: Boolean(a.password),
    hasTotp: Boolean(a.totp),
    hasSession: Boolean(a.session),
    sessionAt: a.sessionAt || null,
    userId: a.userId || null,
    displayName: a.displayName || null,
    lastGameLogin: a.lastGameLogin || null,
    twoFactor: a.twoFactor || null, // { method: 'totp' | 'emailOtp' | 'none' | 'other', at }
    createdAt: a.createdAt,
  };
}

function publicList() {
  return list().map(view);
}

function clean(s, max) {
  return String(s || '').trim().slice(0, max);
}

function create({ nickname, username, password, totpInput }) {
  const user = clean(username, 200);
  if (!user) throw new Error('Identifiant ou e-mail requis.');
  if (!password) throw new Error('Mot de passe requis.');
  const account = {
    id: crypto.randomUUID(),
    nickname: clean(nickname, 60) || user,
    username: user,
    password: vault.seal(password),
    totp: null,
    session: null,
    createdAt: Date.now(),
  };
  const params = totp.parseInput(totpInput);
  if (params) account.totp = vault.seal(JSON.stringify(params));
  list().push(account);
  vault.save();
  return view(account);
}

/** Les champs secrets laissés vides restent inchangés. */
function update(id, { nickname, username, password, totpInput, clearTotp }) {
  const a = find(id);
  let credentialsChanged = false;
  if (nickname !== undefined && clean(nickname, 60)) a.nickname = clean(nickname, 60);
  if (username !== undefined && clean(username, 200) && clean(username, 200) !== a.username) {
    a.username = clean(username, 200);
    credentialsChanged = true;
  }
  if (password) {
    a.password = vault.seal(password);
    credentialsChanged = true;
  }
  if (clearTotp) a.totp = null;
  else if (totpInput && String(totpInput).trim()) {
    a.totp = vault.seal(JSON.stringify(totp.parseInput(totpInput)));
  }
  if (credentialsChanged) a.session = null; // l'ancienne session n'est plus valable
  vault.save();
  return view(a);
}

function remove(id) {
  const i = list().findIndex((x) => x.id === id);
  if (i === -1) throw new Error('Compte introuvable.');
  list().splice(i, 1);
  vault.save();
}

// --- Accès aux secrets (déchiffrés à la demande, jamais conservés) ---
function getPassword(id) {
  return vault.open(find(id).password);
}

function getTotpParams(id) {
  const a = find(id);
  return a.totp ? JSON.parse(vault.open(a.totp)) : null;
}

function getSession(id) {
  const a = find(id);
  return a.session ? vault.open(a.session) : null;
}

function setSession(id, json) {
  find(id).session = json ? vault.seal(json) : null;
  vault.save();
}

function revealField(id, field) {
  if (field === 'password') return getPassword(id);
  if (field === 'totp') {
    const p = getTotpParams(id);
    return p ? p.secret : '';
  }
  throw new Error('Champ inconnu.');
}

function totpNow(id) {
  const p = getTotpParams(id);
  if (!p) throw new Error('Aucune clé OTP enregistrée pour ce compte.');
  return totp.current(p);
}

function setMeta(id, patch) {
  Object.assign(find(id), patch);
  vault.save();
}

module.exports = {
  find,
  publicList,
  view,
  create,
  update,
  remove,
  getPassword,
  getTotpParams,
  getSession,
  setSession,
  revealField,
  totpNow,
  setMeta,
};
