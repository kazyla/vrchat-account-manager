'use strict';
/** Détecte si le code tourne dans l'exécutable (Node « single executable ») et où se trouve le dossier de l'application. */
const path = require('path');

let sea = false;
try {
  sea = require('node:sea').isSea();
} catch {
  sea = false;
}

module.exports = {
  isSea: sea,
  // Dans l'exe : le dossier qui contient l'exe (public\, defaults\, build\, native\ sont à côté).
  // En développement : la racine du projet.
  appDir: sea ? path.dirname(process.execPath) : path.resolve(__dirname, '..'),
};
