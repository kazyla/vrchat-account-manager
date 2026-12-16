'use strict';
/**
 * Reconnaissance d'image en JavaScript pur (le fork gratuit de nut-js n'embarque plus de « template matcher »).
 *
 * Méthode : corrélation croisée normalisée à moyenne nulle (ZNCC) sur des images en niveaux de gris.
 *   1. recherche grossière sur des images réduites (facteur 2 ou 4) avec images intégrales pour la variance ;
 *   2. affinage à pleine résolution autour des meilleurs candidats.
 * Le score vaut 1.0 pour une image identique, ~0 pour une image sans rapport ; il est insensible
 * aux variations globales de luminosité/contraste.
 */
const fs = require('fs');
let JimpLib = null;
const jimp = () => JimpLib || (JimpLib = require('jimp')); // chargé à la première utilisation (≈ 10 Mo)

const cache = new Map();

/** Convertit un tampon brut (RGBA, BGRA, RGB ou BGR) en niveaux de gris. */
function grayFromRaw(data, width, height, channels, bgr) {
  const gray = new Float32Array(width * height);
  const rOff = bgr ? 2 : 0;
  const bOff = bgr ? 0 : 2;
  for (let i = 0, o = 0; i < gray.length; i++, o += channels) {
    gray[i] = 0.299 * data[o + rOff] + 0.587 * data[o + 1] + 0.114 * data[o + bOff];
  }
  return { data: gray, w: width, h: height };
}

/**
 * Charge un modèle. `scale` ≠ 1 redimensionne l'image (modèles intégrés capturés en 1920×1080,
 * adaptés à la taille réelle de la fenêtre).
 */
async function loadTemplate(file, scale = 1, { mask = false } = {}) {
  let st;
  try {
    st = fs.statSync(file);
  } catch {
    return null;
  }
  const key = `${file}@${scale.toFixed(3)}${mask ? '+mask' : ''}`;
  const hit = cache.get(key);
  if (hit && hit.mtime === st.mtimeMs) return hit.tpl;
  const img = await jimp().read(file);
  if (Math.abs(scale - 1) > 0.01) {
    img.resize(Math.max(8, Math.round(img.bitmap.width * scale)), Math.max(8, Math.round(img.bitmap.height * scale)), jimp().RESIZE_BILINEAR);
  }
  const { data, width, height } = img.bitmap;
  const g = grayFromRaw(data, width, height, 4, false);
  const tpl = { w: width, h: height, gray: g.data, scaled: new Map(), maskedScaled: new Map(), mask: null };
  if (mask) tpl.mask = alphaMask(data, width, height) || autoMask(g.data, width, height);
  cache.set(key, { mtime: st.mtimeMs, tpl });
  return tpl;
}

function downscale(src, w, h, f) {
  if (f === 1) return { data: src, w, h };
  const nw = Math.floor(w / f);
  const nh = Math.floor(h / f);
  const out = new Float32Array(nw * nh);
  const inv = 1 / (f * f);
  for (let y = 0; y < nh; y++) {
    for (let x = 0; x < nw; x++) {
      let s = 0;
      for (let dy = 0; dy < f; dy++) {
        const row = (y * f + dy) * w + x * f;
        for (let dx = 0; dx < f; dx++) s += src[row + dx];
      }
      out[y * nw + x] = s * inv;
    }
  }
  return { data: out, w: nw, h: nh };
}

/** Modèle réduit, centré (moyenne nulle) et sa somme des carrés. */
function prepTemplate(tpl, f) {
  let p = tpl.scaled.get(f);
  if (p) return p;
  const d = downscale(tpl.gray, tpl.w, tpl.h, f);
  const n = d.w * d.h;
  let mean = 0;
  for (let i = 0; i < n; i++) mean += d.data[i];
  mean /= n;
  const tz = new Float32Array(n);
  let varT = 0;
  for (let i = 0; i < n; i++) {
    const v = d.data[i] - mean;
    tz[i] = v;
    varT += v * v;
  }
  p = { tz, w: d.w, h: d.h, varT };
  tpl.scaled.set(f, p);
  return p;
}

function integral(data, w, h) {
  const W = w + 1;
  const s = new Float64Array(W * (h + 1));
  const q = new Float64Array(W * (h + 1));
  for (let y = 0; y < h; y++) {
    let rs = 0;
    let rq = 0;
    for (let x = 0; x < w; x++) {
      const v = data[y * w + x];
      rs += v;
      rq += v * v;
      s[(y + 1) * W + x + 1] = s[y * W + x + 1] + rs;
      q[(y + 1) * W + x + 1] = q[y * W + x + 1] + rq;
    }
  }
  return { s, q, W };
}

/** Insère un candidat dans la liste des meilleurs, en évitant les doublons voisins. */
function keepBest(list, cand, k, minDx, minDy) {
  for (const c of list) {
    if (Math.abs(c.x - cand.x) < minDx && Math.abs(c.y - cand.y) < minDy) {
      if (cand.score > c.score) Object.assign(c, cand);
      return;
    }
  }
  list.push(cand);
  list.sort((a, b) => b.score - a.score);
  if (list.length > k) list.pop();
}

function coarseSearch(img, p, k) {
  const { data, w, h } = img;
  if (w < p.w || h < p.h) return [];
  const ii = integral(data, w, h);
  const { s, q, W } = ii;
  const N = p.w * p.h;
  const { tz, varT } = p;
  const best = [];
  for (let y = 0; y <= h - p.h; y++) {
    for (let x = 0; x <= w - p.w; x++) {
      const a = (y + p.h) * W + x + p.w;
      const b = y * W + x + p.w;
      const c = (y + p.h) * W + x;
      const d = y * W + x;
      const sum = s[a] - s[b] - s[c] + s[d];
      const sq = q[a] - q[b] - q[c] + q[d];
      const varI = sq - (sum * sum) / N;
      if (varI < N * 4) continue; // zone quasi uniforme : inutilisable
      let cross = 0;
      for (let j = 0; j < p.h; j++) {
        let ti = j * p.w;
        let si = (y + j) * w + x;
        for (let i = 0; i < p.w; i++) cross += tz[ti++] * data[si++];
      }
      const score = cross / Math.sqrt(varT * varI);
      if (score > 0.3 && (best.length < k || score > best[best.length - 1].score)) {
        keepBest(best, { score, x, y }, k, p.w / 2, p.h / 2);
      }
    }
  }
  return best;
}

/** ZNCC exacte à une position pleine résolution. */
function nccAt(img, p, x, y) {
  const { data, w, h } = img;
  if (x < 0 || y < 0 || x + p.w > w || y + p.h > h) return -1;
  const N = p.w * p.h;
  let sum = 0;
  let sq = 0;
  let cross = 0;
  for (let j = 0; j < p.h; j++) {
    let ti = j * p.w;
    let si = (y + j) * w + x;
    for (let i = 0; i < p.w; i++) {
      const v = data[si++];
      sum += v;
      sq += v * v;
      cross += p.tz[ti++] * v;
    }
  }
  const varI = sq - (sum * sum) / N;
  if (varI < N * 4) return -1;
  return cross / Math.sqrt(p.varT * varI);
}

/** Facteur de réduction pour la recherche grossière (les modèles fins, comme une ligne de texte, passent à ÷2). */
function chooseFactor(tpl) {
  if (tpl.w >= 64 && tpl.h >= 32) return 4;
  if (tpl.w >= 24 && tpl.h >= 10) return 2;
  return 1;
}


// ---------------------------------------------------------------------------------------------
// Modèles à fond transparent (icône d'engrenage sur une tuile translucide, texte sur le tourbillon
// de connexion…) : le fond change d'un monde à l'autre. On ne compare donc que la SILHOUETTE
// de l'élément (masque) et un mince liseré autour, pas le fond.
// ---------------------------------------------------------------------------------------------

/** Masque issu du canal alpha du PNG (si le modèle contient de la transparence). */
function alphaMask(data, w, h) {
  const m = new Uint8Array(w * h);
  let transparent = 0;
  for (let i = 0; i < w * h; i++) {
    if (data[i * 4 + 3] < 250) transparent++;
    m[i] = data[i * 4 + 3] >= 128 ? 1 : 0;
  }
  return transparent > 8 ? m : null;
}

/** Seuil d'Otsu sur une image en niveaux de gris (0..255). */
function otsu(gray) {
  const hist = new Float64Array(256);
  for (let i = 0; i < gray.length; i++) hist[Math.max(0, Math.min(255, Math.round(gray[i])))]++;
  const total = gray.length;
  let sum = 0;
  for (let t = 0; t < 256; t++) sum += t * hist[t];
  let sumB = 0;
  let wB = 0;
  let best = 0;
  let thr = 128;
  for (let t = 0; t < 256; t++) {
    wB += hist[t];
    if (!wB) continue;
    const wF = total - wB;
    if (!wF) break;
    sumB += t * hist[t];
    const between = wB * wF * (sumB / wB - (sum - sumB) / wF) ** 2;
    if (between > best) {
      best = between;
      thr = t;
    }
  }
  return thr;
}

/**
 * Masque automatique : éléments clairs (icône, texte) = premier plan, plus un liseré autour
 * (le contraste avec le fond proche fait partie de la forme). Null si la séparation est douteuse.
 */
function autoMask(gray, w, h) {
  const thr = otsu(gray);
  const fg = new Uint8Array(w * h);
  let count = 0;
  for (let i = 0; i < fg.length; i++) if (gray[i] > thr) (fg[i] = 1), count++;
  const frac = count / fg.length;
  if (frac < 0.03 || frac > 0.6) return null;
  const r = 1; // liseré d'1 px : garde le contraste de la silhouette sans reprendre le fond (mesuré : meilleur compromis)
  const m = new Uint8Array(w * h);
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      if (!fg[y * w + x]) continue;
      for (let dy = -r; dy <= r; dy++) {
        const yy = y + dy;
        if (yy < 0 || yy >= h) continue;
        for (let dx = -r; dx <= r; dx++) {
          const xx = x + dx;
          if (xx >= 0 && xx < w) m[yy * w + xx] = 1;
        }
      }
    }
  }
  let n = 0;
  for (let i = 0; i < m.length; i++) n += m[i];
  return n >= 30 ? m : null;
}

/** Modèle masqué, réduit d'un facteur f : positions des pixels retenus, valeurs centrées, variance. */
function prepMasked(tpl, f) {
  let p = tpl.maskedScaled.get(f);
  if (p) return p;
  const d = downscale(tpl.gray, tpl.w, tpl.h, f);
  const dx = [];
  const dy = [];
  const vals = [];
  for (let y = 0; y < d.h; y++) {
    for (let x = 0; x < d.w; x++) {
      // un pixel réduit est retenu si au moins la moitié de son bloc d'origine l'est
      let c = 0;
      for (let j = 0; j < f; j++) for (let i = 0; i < f; i++) c += tpl.mask[(y * f + j) * tpl.w + x * f + i];
      if (c * 2 >= f * f) {
        dx.push(x);
        dy.push(y);
        vals.push(d.data[y * d.w + x]);
      }
    }
  }
  const n = vals.length;
  let mean = 0;
  for (const v of vals) mean += v;
  mean /= n || 1;
  const tz = new Float32Array(n);
  let varT = 0;
  for (let k = 0; k < n; k++) {
    tz[k] = vals[k] - mean;
    varT += tz[k] * tz[k];
  }
  p = { n, dx: Int32Array.from(dx), dy: Int32Array.from(dy), tz, varT, w: d.w, h: d.h };
  tpl.maskedScaled.set(f, p);
  return p;
}

/** ZNCC restreinte aux pixels du masque, à la position (x, y). */
function maskedAt(img, p, off, x, y) {
  const base = y * img.w + x;
  const d = img.data;
  let s = 0;
  let s2 = 0;
  let c = 0;
  for (let k = 0; k < p.n; k++) {
    const v = d[base + off[k]];
    s += v;
    s2 += v * v;
    c += p.tz[k] * v;
  }
  const varI = s2 - (s * s) / p.n;
  if (varI < p.n * 4) return -1;
  return c / Math.sqrt(p.varT * varI);
}

function maskOffsets(p, width) {
  const off = new Int32Array(p.n);
  for (let k = 0; k < p.n; k++) off[k] = p.dy[k] * width + p.dx[k];
  return off;
}

function findMasked(search, tpl) {
  const f = chooseFactor(tpl);
  const pc = prepMasked(tpl, f);
  if (pc.n < 20 || pc.varT < pc.n * 4) return null;
  const small = downscale(search.data, search.w, search.h, f);
  const cands = [];
  if (small.w >= pc.w && small.h >= pc.h) {
    const off = maskOffsets(pc, small.w);
    for (let y = 0; y <= small.h - pc.h; y++) {
      for (let x = 0; x <= small.w - pc.w; x++) {
        const score = maskedAt(small, pc, off, x, y);
        if (score > 0.3 && (cands.length < 3 || score > cands[cands.length - 1].score)) keepBest(cands, { score, x: x * f, y: y * f }, 3, tpl.w / 2, tpl.h / 2);
      }
    }
  }
  const pf = prepMasked(tpl, 1);
  const offF = maskOffsets(pf, search.w);
  let best = null;
  const r = f + 1;
  for (const c of cands) {
    for (let dy = -r; dy <= r; dy++) {
      for (let dx = -r; dx <= r; dx++) {
        const x = c.x + dx;
        const y = c.y + dy;
        if (x < 0 || y < 0 || x + tpl.w > search.w || y + tpl.h > search.h) continue;
        const score = maskedAt(search, pf, offF, x, y);
        if (!best || score > best.score) best = { score, x, y };
      }
    }
  }
  return best;
}

/**
 * Cherche `tpl` dans `search` ({ data, w, h } en niveaux de gris).
 * Retourne le meilleur { score, x, y } (coin supérieur gauche, pixels de l'image) ou null.
 */
function find(search, tpl) {
  if (tpl.mask) return findMasked(search, tpl);
  const full = prepTemplate(tpl, 1);
  if (full.varT < tpl.w * tpl.h * 4) return null; // modèle trop uniforme
  const f = chooseFactor(tpl);
  let candidates;
  if (f === 1) {
    candidates = [];
    for (let y = 0; y <= search.h - tpl.h; y++) {
      for (let x = 0; x <= search.w - tpl.w; x++) {
        const score = nccAt(search, full, x, y);
        if (score > 0.3) keepBest(candidates, { score, x, y }, 3, tpl.w / 2, tpl.h / 2);
      }
    }
  } else {
    const small = downscale(search.data, search.w, search.h, f);
    candidates = coarseSearch(small, prepTemplate(tpl, f), 3).map((c) => ({ score: c.score, x: c.x * f, y: c.y * f }));
  }
  let best = null;
  const r = f + 1;
  for (const c of candidates) {
    for (let dy = -r; dy <= r; dy++) {
      for (let dx = -r; dx <= r; dx++) {
        const score = nccAt(search, full, c.x + dx, c.y + dy);
        if (!best || score > best.score) best = { score, x: c.x + dx, y: c.y + dy };
      }
    }
  }
  return best;
}

/** Extrait un rectangle d'une image en niveaux de gris. */
function crop(img, x, y, w, h) {
  const out = new Float32Array(w * h);
  for (let j = 0; j < h; j++) {
    const src = (y + j) * img.w + x;
    out.set(img.data.subarray(src, src + w), j * w);
  }
  return { data: out, w, h };
}

module.exports = { loadTemplate, grayFromRaw, find, crop };
