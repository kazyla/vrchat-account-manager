'use strict';
/** Génération des codes TOTP (otpauth). Les paramètres sont stockés chiffrés avec le compte. */
const OTPAuth = require('otpauth');

/** Accepte une clé base32 (espaces/tirets tolérés) ou une URL otpauth://totp/... */
function parseInput(input) {
  const s = String(input || '').trim();
  if (!s) return null;
  if (/^otpauth:\/\//i.test(s)) {
    let parsed;
    try {
      parsed = OTPAuth.URI.parse(s);
    } catch {
      throw new Error('URL otpauth:// invalide.');
    }
    if (!(parsed instanceof OTPAuth.TOTP)) throw new Error('Seuls les codes TOTP sont pris en charge.');
    return {
      secret: parsed.secret.base32,
      period: parsed.period,
      digits: parsed.digits,
      algorithm: parsed.algorithm,
    };
  }
  const clean = s.replace(/[\s-]/g, '').replace(/=+$/, '').toUpperCase();
  if (!/^[A-Z2-7]{16,}$/.test(clean)) throw new Error('Clé OTP invalide : base32 attendu (A–Z, 2–7, 16 caractères minimum).');
  return { secret: clean, period: 30, digits: 6, algorithm: 'SHA1' };
}

function build(params) {
  return new OTPAuth.TOTP({
    secret: OTPAuth.Secret.fromBase32(params.secret),
    period: params.period || 30,
    digits: params.digits || 6,
    algorithm: params.algorithm || 'SHA1',
  });
}

/** Code courant + secondes restantes de validité. */
function current(params) {
  const t = build(params);
  const remaining = t.period - (Math.floor(Date.now() / 1000) % t.period);
  return { code: t.generate(), remaining, period: t.period };
}

/**
 * Code généré « au dernier moment » : s'il reste moins de minRemaining secondes,
 * on attend le code suivant. `sleepFn` permet d'utiliser une attente interruptible.
 */
const lastUsed = new Map(); // clé -> dernier code remis (VRChat refuse un code TOTP déjà utilisé)

async function fresh(params, minRemaining = 3, { onWait, sleepFn } = {}) {
  const sleep = sleepFn || ((ms) => new Promise((r) => setTimeout(r, ms)));
  let c = current(params);
  // Le même code ne sert qu'une fois : si le jeu vient de l'utiliser, on attend le code suivant (API juste après le jeu).
  if (c.remaining < minRemaining || lastUsed.get(params.secret) === c.code) {
    if (onWait) onWait(c.remaining);
    await sleep((c.remaining + 1) * 1000);
    c = current(params);
  }
  lastUsed.set(params.secret, c.code);
  return c;
}

module.exports = { parseInput, current, fresh };
