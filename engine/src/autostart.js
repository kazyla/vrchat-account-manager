'use strict';
/** Lancement avec Windows : simple valeur dans la clé « Run » de l'utilisateur (aucun service, aucune tâche planifiée). */
const { execFile } = require('child_process');

const KEY = 'HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run';
const NAME = 'VRCAccountManager';

const reg = (args) =>
  new Promise((resolve) => {
    if (process.platform !== 'win32') return resolve({ ok: false, out: '' });
    execFile('reg', args, { windowsHide: true }, (err, stdout) => resolve({ ok: !err, out: String(stdout || '') }));
  });

async function isEnabled() {
  return (await reg(['query', KEY, '/v', NAME])).ok;
}

async function set(enabled) {
  if (enabled) {
    const cmd = `"${process.execPath}" --background`;
    return (await reg(['add', KEY, '/v', NAME, '/t', 'REG_SZ', '/d', cmd, '/f'])).ok;
  }
  return (await reg(['delete', KEY, '/v', NAME, '/f'])).ok || true;
}

module.exports = { isEnabled, set };
