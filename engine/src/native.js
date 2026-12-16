'use strict';
/**
 * Chargement des modules natifs (clavier/souris, hook clavier, icône de la barre d'état).
 * Dans l'exécutable (.exe), ils sont dans le dossier « native\ » à côté de l'exe : jamais chargés
 * tant qu'on n'en a pas besoin, ce qui garde la mémoire au repos très basse.
 */
const path = require('path');
const { createRequire } = require('module');
const runtime = require('./runtime');

let req = null;

function load(name) {
  if (!req) {
    req = runtime.isSea ? createRequire(path.join(runtime.appDir, 'native', 'index.js')) : require;
  }
  return req(name);
}

module.exports = { load };
