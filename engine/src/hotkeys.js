'use strict';
/**
 * Écoute clavier globale (uiohook-napi), uniquement pendant la calibration ou une séquence automatique :
 *  - touche F8 pour valider la position de la souris en calibration ;
 *  - appui long sur Échap = arrêt d'urgence.
 * Le hook est démarré à la demande et arrêté ensuite ; rien n'est enregistré ni journalisé.
 */
let lib; // undefined = pas encore chargé, false = indisponible
let refs = 0;

function load() {
  if (lib === undefined) {
    try {
      lib = require('./native').load('uiohook-napi');
    } catch {
      lib = false;
    }
  }
  return lib;
}

function available() {
  return Boolean(load());
}

function acquire() {
  const l = load();
  if (!l) return false;
  if (refs++ === 0) l.uIOhook.start();
  return true;
}

function release() {
  const l = load();
  if (!l || refs === 0) return;
  if (--refs === 0) l.uIOhook.stop();
}

/** Attend l'appui sur l'une des touches de `keyNames` (ex. ['F8']). Retourne { promise, cancel }. */
function waitForKey(keyNames, timeoutMs) {
  const l = load();
  let finish = () => {};
  const promise = new Promise((resolve) => {
    if (!l || !acquire()) return resolve('unavailable');
    let done = false;
    const codes = new Map(keyNames.map((n) => [l.UiohookKey[n], n]));
    const timer = setTimeout(() => finish('timeout'), timeoutMs);
    const onKey = (e) => codes.has(e.keycode) && finish(codes.get(e.keycode));
    finish = (result) => {
      if (done) return;
      done = true;
      clearTimeout(timer);
      l.uIOhook.removeListener('keydown', onKey);
      release();
      resolve(result);
    };
    l.uIOhook.on('keydown', onKey);
  });
  return { promise, cancel: () => finish('cancelled') };
}

/**
 * Arrêt d'urgence : appelle `onTrigger(raison)` si Échap reste enfoncée `ms` millisecondes, ou dès l'appui sur F9.
 * Retourne une fonction d'arrêt (ou null si le hook est indisponible).
 */
function watchEscapeLongPress(ms, onTrigger) {
  const l = load();
  if (!l || !acquire()) return null;
  let timer = null;
  const esc = l.UiohookKey.Escape;
  const f9 = l.UiohookKey.F9;
  const down = (e) => {
    if (e.keycode === esc && !timer) timer = setTimeout(() => onTrigger('Échap maintenue'), ms);
    else if (e.keycode === f9) onTrigger('touche F9');
  };
  const up = (e) => {
    if (e.keycode === esc && timer) {
      clearTimeout(timer);
      timer = null;
    }
  };
  l.uIOhook.on('keydown', down);
  l.uIOhook.on('keyup', up);
  return () => {
    clearTimeout(timer);
    l.uIOhook.removeListener('keydown', down);
    l.uIOhook.removeListener('keyup', up);
    release();
  };
}

module.exports = { available, waitForKey, watchEscapeLongPress };
