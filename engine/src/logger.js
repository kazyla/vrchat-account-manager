'use strict';
/**
 * Journal en direct (affiché dans l'interface via SSE).
 * Les secrets enregistrés avec addSecret() sont masqués dans tous les messages :
 * ils ne peuvent donc jamais finir dans le journal, même par accident.
 */
const { EventEmitter } = require('events');

const bus = new EventEmitter();
bus.setMaxListeners(50);
const history = [];
const secrets = new Set();

function redact(message) {
  let s = String(message);
  for (const secret of secrets) s = s.split(secret).join('•••');
  return s;
}

function addSecret(value) {
  if (typeof value === 'string' && value.length >= 4) secrets.add(value);
}
function clearSecrets() {
  secrets.clear();
}

function push(level, message) {
  const entry = { t: Date.now(), level, msg: redact(message) };
  history.push(entry);
  if (history.length > 300) history.shift();
  bus.emit('log', entry);
  if (level === 'error') console.error(`[${level}] ${entry.msg}`);
}

/** Événement structuré pour l'interface (statut, demande de code, fin de séquence…). */
function emitEvent(type, payload = {}) {
  bus.emit('event', { type, ...payload });
}

module.exports = {
  bus,
  history,
  addSecret,
  clearSecrets,
  emitEvent,
  info: (m) => push('info', m),
  ok: (m) => push('ok', m),
  warn: (m) => push('warn', m),
  error: (m) => push('error', m),
};
