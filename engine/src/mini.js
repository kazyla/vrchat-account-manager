'use strict';
/**
 * Mini-serveur HTTP (remplace Express : -16 Mo de RAM, démarrage plus rapide).
 * Ne couvre que ce dont l'application a besoin : routes avec paramètres (:id), routeurs montés sur un préfixe,
 * middlewares, JSON limité en taille, fichiers statiques, flux SSE et gestion d'erreurs à 4 arguments.
 */
const http = require('http');
const fs = require('fs');
const path = require('path');

const TYPES = {
  '.html': 'text/html; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.png': 'image/png',
  '.svg': 'image/svg+xml',
  '.ico': 'image/x-icon',
  '.txt': 'text/plain; charset=utf-8',
};

class Router {
  constructor() {
    this.stack = [];
  }

  use(a, b) {
    const prefix = typeof a === 'string' ? a : '';
    const fn = typeof a === 'string' ? b : a;
    this.stack.push({ use: true, prefix, fn });
  }

  add(method, pattern, fns) {
    const keys = [];
    const src = pattern.replace(/[.*+?^${}()|[\]\\]/g, '\\$&').replace(/:([A-Za-z_]\w*)/g, (m, k) => {
      keys.push(k);
      return '([^/]+)';
    });
    this.stack.push({ method, re: new RegExp(`^${src}/?$`), keys, fns: fns.flat() });
  }

  handle(req, res, done) {
    let i = 0;
    const call = (fn, err, next) => {
      try {
        if (err) {
          if (fn.length === 4) return fn(err, req, res, next);
          return next(err);
        }
        if (fn.length === 4) return next();
        const r = fn.handle ? fn.handle(req, res, next) : fn(req, res, next);
        if (r && typeof r.catch === 'function') r.catch(next);
      } catch (e) {
        next(e);
      }
    };
    const step = (err) => {
      const layer = this.stack[i++];
      if (!layer) return done(err);
      if (layer.use) {
        const p = layer.prefix;
        if (p && !(req.path === p || req.path.startsWith(`${p}/`))) return step(err);
        const saved = req.path;
        if (p) req.path = req.path.slice(p.length) || '/';
        return call(layer.fn, err, (e) => {
          req.path = saved;
          step(e);
        });
      }
      if (err || layer.method !== req.method || !layer.re.test(req.path)) return step(err);
      const m = layer.re.exec(req.path);
      req.params = {};
      layer.keys.forEach((k, n) => {
        try {
          req.params[k] = decodeURIComponent(m[n + 1]);
        } catch {
          req.params[k] = m[n + 1];
        }
      });
      let j = 0;
      const inner = (e) => {
        const fn = layer.fns[j++];
        if (!fn) return step(e);
        call(fn, e, inner);
      };
      inner();
    };
    step();
  }
}
for (const m of ['get', 'post', 'put', 'delete']) {
  Router.prototype[m] = function route(pattern, ...fns) {
    this.add(m.toUpperCase(), pattern, fns);
  };
}

function decorate(req, res) {
  const url = new URL(req.url, 'http://127.0.0.1');
  req.path = url.pathname;
  req.query = Object.fromEntries(url.searchParams);
  req.params = {};
  req.body = {};
  req.get = (h) => req.headers[String(h).toLowerCase()];
  res.status = (n) => {
    res.statusCode = n;
    return res;
  };
  res.set = (a, b) => {
    if (typeof a === 'string') res.setHeader(a, b);
    else for (const [k, v] of Object.entries(a)) res.setHeader(k, v);
    return res;
  };
  res.send = (s) => {
    if (!res.getHeader('Content-Type')) res.setHeader('Content-Type', 'text/html; charset=utf-8');
    res.end(s);
  };
  res.json = (o) => {
    res.setHeader('Content-Type', 'application/json; charset=utf-8');
    res.end(JSON.stringify(o));
  };
  res.sendFile = (file) => {
    const type = TYPES[path.extname(file).toLowerCase()] || 'application/octet-stream';
    const s = fs.createReadStream(file);
    s.on('error', () => {
      if (!res.headersSent) res.statusCode = 404;
      res.end();
    });
    res.setHeader('Content-Type', type);
    s.pipe(res);
  };
}

/** Lit le corps JSON (limité), comme express.json. */
function json({ limit = 100 * 1024 } = {}) {
  return (req, res, next) => {
    if (req.method === 'GET' || req.method === 'HEAD') return next();
    let size = 0;
    const chunks = [];
    let stopped = false;
    req.on('data', (c) => {
      if (stopped) return;
      size += c.length;
      if (size > limit) {
        stopped = true;
        res.status(413).json({ error: 'Requête trop volumineuse.' });
        req.destroy();
        return;
      }
      chunks.push(c);
    });
    req.on('end', () => {
      if (stopped) return;
      const raw = Buffer.concat(chunks).toString('utf8');
      if (!raw.trim()) return next();
      if (!/json/i.test(req.headers['content-type'] || '')) return next();
      try {
        req.body = JSON.parse(raw);
      } catch {
        return res.status(400).json({ error: 'JSON invalide.' });
      }
      next();
    });
    req.on('error', next);
  };
}

/** Fichiers statiques d'un dossier (lecture seule, sans sortie du dossier). */
function serveStatic(dir) {
  const root = path.resolve(dir);
  return (req, res, next) => {
    if (req.method !== 'GET' && req.method !== 'HEAD') return next();
    let rel;
    try {
      rel = decodeURIComponent(req.path);
    } catch {
      return next();
    }
    if (rel.endsWith('/')) rel += 'index.html';
    const file = path.join(root, rel);
    if (file !== root && !file.startsWith(root + path.sep)) return next();
    fs.stat(file, (err, st) => {
      if (err || !st.isFile()) return next();
      res.setHeader('Content-Type', TYPES[path.extname(file).toLowerCase()] || 'application/octet-stream');
      res.setHeader('Content-Length', st.size);
      if (req.method === 'HEAD') return res.end();
      fs.createReadStream(file).pipe(res);
    });
  };
}

function createApp() {
  const app = new Router();
  app.listen = (port, host, cb) => {
    const server = http.createServer((req, res) => {
      decorate(req, res);
      app.handle(req, res, (err) => {
        if (res.headersSent) return res.end();
        if (err) return res.status(500).json({ error: err.message || 'Erreur inconnue.' });
        res.status(404).json({ error: 'Introuvable.' });
      });
    });
    server.keepAliveTimeout = 5000;
    server.listen(port, host, cb);
    return server;
  };
  return app;
}

module.exports = { createApp, Router, json, serveStatic };
