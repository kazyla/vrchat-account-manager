'use strict';
/**
 * Icône dans la barre d'état (près de l'horloge). Petit programme natif (systray2, ≈ 8 Mo) piloté par ce processus ;
 * chargé depuis le dossier « native\ ». Menu : ouvrir l'interface, arrêter la séquence, lancer avec Windows, quitter.
 */
const fs = require('fs');
const path = require('path');
const native = require('./native');
const config = require('./config');

function icon() {
  try {
    return fs.readFileSync(path.join(config.ROOT, 'build', 'icon.ico')).toString('base64');
  } catch {
    return '';
  }
}

async function start({ onOpen, onStop, onQuit, onAutostart, autostartOn }) {
  const SysTray = native.load('systray2').default;
  const state = { busy: false, autostart: Boolean(autostartOn), tip: 'Gestionnaire VRChat : actif en arrière-plan' };
  // Le menu est construit UNE fois : systray2 numérote les éléments à la création et retrouve l'élément cliqué par
  // ce numéro. On modifie donc les mêmes objets (jamais de nouveaux) avant de renvoyer le menu.
  const items = [
    { title: 'Ouvrir le gestionnaire', tooltip: '', enabled: true },
    { title: 'Arrêter la séquence en cours (F9)', tooltip: '', enabled: false },
    { title: '<SEPARATOR>', tooltip: '', enabled: true },
    { title: 'Lancer avec Windows', tooltip: '', checked: state.autostart, enabled: true },
    { title: '<SEPARATOR>', tooltip: '', enabled: true },
    { title: 'Quitter', tooltip: '', enabled: true },
  ];
  const menu = { icon: icon(), title: '', tooltip: state.tip, items };
  const tray = new SysTray({ menu, debug: false, copyDir: false });
  await tray.ready();
  const refresh = () => {
    items[1].enabled = state.busy;
    items[3].checked = state.autostart;
    menu.tooltip = state.tip;
    return tray.sendAction({ type: 'update-menu', menu }).catch(() => {});
  };
  tray.onClick(async (a) => {
    try {
      if (a.seq_id === 0) onOpen();
      else if (a.seq_id === 1) onStop();
      else if (a.seq_id === 3) {
        state.autostart = !state.autostart;
        await onAutostart(state.autostart);
        refresh();
      } else if (a.seq_id === 5) onQuit();
    } catch {
      /* une erreur de menu ne doit jamais arrêter l'application */
    }
  });
  tray.onExit(() => onQuit());
  return {
    set(partial) {
      Object.assign(state, partial);
      refresh();
    },
    kill: () => tray.kill(false).catch(() => {}),
  };
}

module.exports = { start };
