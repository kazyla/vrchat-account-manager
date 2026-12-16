'use strict';
/**
 * Coffre chiffré (AES-256-GCM) protégé par un mot de passe maître.
 *
 * - Clé maître : scrypt(mot de passe, sel aléatoire) ; deux sous-clés distinctes en sont dérivées (HKDF) :
 *     * une clé « fichier » qui chiffre l'intégralité de data/vault.enc ;
 *     * une clé « champs » qui chiffre chaque secret individuellement (mot de passe, clé OTP, cookies).
 * - En mémoire, les secrets restent donc chiffrés ; on ne les ouvre (open) qu'au moment de s'en servir.
 * - Rien de sensible n'est jamais écrit en clair sur le disque.
 */
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const { promisify } = require('util');
const { DATA_DIR } = require('./config');

const scrypt = promisify(crypto.scrypt);
const KDF = { N: 131072, r: 8, p: 1 }; // ~128 Mo de mémoire, < 1 s
const MAXMEM = 256 * 1024 * 1024;
const FILE_AAD = Buffer.from('vrcam-vault-v1');
const FIELD_AAD = Buffer.from('vrcam-field-v1');

function deriveKeys(master, salt) {
  const fileKey = Buffer.from(crypto.hkdfSync('sha256', master, salt, 'vrcam-file', 32));
  const fieldKey = Buffer.from(crypto.hkdfSync('sha256', master, salt, 'vrcam-fields', 32));
  return { fileKey, fieldKey };
}

class Vault {
  constructor(file) {
    this.file = file;
    this.fileKey = null;
    this.fieldKey = null;
    this.salt = null;
    this.data = null;
  }

  exists() {
    return fs.existsSync(this.file);
  }

  isUnlocked() {
    return Boolean(this.fileKey && this.data);
  }

  /** Déverrouille le coffre, ou le crée s'il n'existe pas et que create === true. */
  async unlock(password, { create = false } = {}) {
    const pwd = Buffer.from(String(password).normalize('NFKC'), 'utf8');
    if (pwd.length < 8) throw new Error('Le mot de passe maître doit contenir au moins 8 caractères.');

    if (!this.exists()) {
      if (!create) throw new Error('Aucun coffre : créez-le avec un mot de passe maître.');
      this.salt = crypto.randomBytes(16);
      const master = await scrypt(pwd, this.salt, 32, { ...KDF, maxmem: MAXMEM });
      Object.assign(this, deriveKeys(master, this.salt));
      master.fill(0);
      this.data = { version: 1, accounts: [] };
      this.save();
      return;
    }

    const raw = JSON.parse(fs.readFileSync(this.file, 'utf8'));
    const salt = Buffer.from(raw.kdf.salt, 'base64');
    const master = await scrypt(pwd, salt, 32, { N: raw.kdf.N, r: raw.kdf.r, p: raw.kdf.p, maxmem: MAXMEM });
    const keys = deriveKeys(master, salt);
    master.fill(0);
    try {
      const decipher = crypto.createDecipheriv('aes-256-gcm', keys.fileKey, Buffer.from(raw.iv, 'base64'));
      decipher.setAAD(FILE_AAD);
      decipher.setAuthTag(Buffer.from(raw.tag, 'base64'));
      const plain = Buffer.concat([decipher.update(Buffer.from(raw.data, 'base64')), decipher.final()]);
      this.data = JSON.parse(plain.toString('utf8'));
    } catch {
      throw new Error('Mot de passe maître incorrect.');
    }
    this.salt = salt;
    this.fileKey = keys.fileKey;
    this.fieldKey = keys.fieldKey;
  }

  lock() {
    if (this.fileKey) this.fileKey.fill(0);
    if (this.fieldKey) this.fieldKey.fill(0);
    this.fileKey = this.fieldKey = this.data = null;
  }

  /** Écriture atomique du fichier chiffré. */
  save() {
    if (!this.isUnlocked()) throw new Error('Coffre verrouillé.');
    const iv = crypto.randomBytes(12);
    const cipher = crypto.createCipheriv('aes-256-gcm', this.fileKey, iv);
    cipher.setAAD(FILE_AAD);
    const enc = Buffer.concat([cipher.update(JSON.stringify(this.data), 'utf8'), cipher.final()]);
    const out = {
      format: 'vrcam-vault',
      version: 1,
      kdf: { name: 'scrypt', ...KDF, salt: this.salt.toString('base64') },
      iv: iv.toString('base64'),
      tag: cipher.getAuthTag().toString('base64'),
      data: enc.toString('base64'),
    };
    fs.mkdirSync(path.dirname(this.file), { recursive: true });
    const tmp = this.file + '.tmp';
    fs.writeFileSync(tmp, JSON.stringify(out));
    fs.renameSync(tmp, this.file);
  }

  /** Chiffre un secret : « v1.iv.tag.contenu » (base64). */
  seal(plain) {
    if (!this.fieldKey) throw new Error('Coffre verrouillé.');
    const iv = crypto.randomBytes(12);
    const cipher = crypto.createCipheriv('aes-256-gcm', this.fieldKey, iv);
    cipher.setAAD(FIELD_AAD);
    const enc = Buffer.concat([cipher.update(String(plain), 'utf8'), cipher.final()]);
    return ['v1', iv.toString('base64'), cipher.getAuthTag().toString('base64'), enc.toString('base64')].join('.');
  }

  /** Déchiffre un secret, au moment de l'utilisation uniquement. */
  open(sealed) {
    if (!this.fieldKey) throw new Error('Coffre verrouillé.');
    const [v, iv, tag, enc] = String(sealed).split('.');
    if (v !== 'v1') throw new Error('Format de secret inconnu.');
    const decipher = crypto.createDecipheriv('aes-256-gcm', this.fieldKey, Buffer.from(iv, 'base64'));
    decipher.setAAD(FIELD_AAD);
    decipher.setAuthTag(Buffer.from(tag, 'base64'));
    return Buffer.concat([decipher.update(Buffer.from(enc, 'base64')), decipher.final()]).toString('utf8');
  }
}

const vault = new Vault(path.join(DATA_DIR, 'vault.enc'));

module.exports = { Vault, vault };
