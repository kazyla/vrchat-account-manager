'use strict';
/**
 * Coffre de cookies minimal (remplace tough-cookie : -6 Mo de RAM). Suffisant pour l'API VRChat :
 * mémorise les cookies « auth » et « twoFactorAuth », respecte Max-Age / Expires / Path / Secure.
 * Relit aussi l'ancien format sérialisé par tough-cookie, pour ne pas perdre les sessions déjà enregistrées.
 */
class CookieJar {
  constructor(cookies = []) {
    this.cookies = cookies;
  }

  static async deserialize(json) {
    const data = typeof json === 'string' ? JSON.parse(json) : json;
    const list = [];
    for (const c of (data && data.cookies) || []) {
      if (!c || !c.key) continue;
      let expires = Infinity;
      if (c.expires && c.expires !== 'Infinity') {
        expires = Date.parse(c.expires);
        if (!Number.isFinite(expires)) expires = Infinity;
      } else if (Number.isFinite(Number(c.maxAge))) {
        expires = Date.now() + Number(c.maxAge) * 1000; // ancien format : durée sans date de création connue
      }
      list.push({ key: String(c.key), value: String(c.value ?? ''), domain: String(c.domain || ''), path: c.path || '/', secure: Boolean(c.secure), expires });
    }
    return new CookieJar(list);
  }

  async serialize() {
    return {
      version: 'mini-1',
      cookies: this.cookies.map((c) => ({
        key: c.key,
        value: c.value,
        domain: c.domain,
        path: c.path,
        secure: c.secure,
        expires: Number.isFinite(c.expires) ? new Date(c.expires).toISOString() : 'Infinity',
      })),
    };
  }

  async setCookie(setCookie, url) {
    const u = new URL(url);
    const parts = String(setCookie).split(';').map((s) => s.trim());
    const eq = parts[0].indexOf('=');
    if (eq < 1) return;
    const cookie = { key: parts[0].slice(0, eq), value: parts[0].slice(eq + 1), domain: u.hostname, path: '/', secure: false, expires: Infinity };
    let maxAge = null;
    for (const attr of parts.slice(1)) {
      const [k, ...v] = attr.split('=');
      const name = k.trim().toLowerCase();
      const val = v.join('=').trim();
      if (name === 'path' && val.startsWith('/')) cookie.path = val;
      else if (name === 'secure') cookie.secure = true;
      else if (name === 'max-age' && /^-?\d+$/.test(val)) maxAge = Number(val);
      else if (name === 'expires') {
        const t = Date.parse(val);
        if (Number.isFinite(t)) cookie.expires = t;
      }
    }
    if (maxAge !== null) cookie.expires = Date.now() + maxAge * 1000; // Max-Age l'emporte sur Expires
    this.cookies = this.cookies.filter((c) => !(c.key === cookie.key && c.domain === cookie.domain && c.path === cookie.path));
    if (cookie.value !== '' && cookie.expires > Date.now()) this.cookies.push(cookie);
  }

  async getCookieString(url) {
    const u = new URL(url);
    const now = Date.now();
    this.cookies = this.cookies.filter((c) => c.expires > now);
    return this.cookies
      .filter((c) => (!c.domain || c.domain === u.hostname) && u.pathname.startsWith(c.path) && (!c.secure || u.protocol === 'https:'))
      .map((c) => `${c.key}=${c.value}`)
      .join('; ');
  }
}

module.exports = { CookieJar };
