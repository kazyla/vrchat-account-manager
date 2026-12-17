// Moteur natif — reconnaissance d'image : corrélation croisée normalisée à moyenne nulle (ZNCC) en niveaux de gris.
//   1. recherche grossière sur des images réduites (facteur 2 ou 4), images intégrales pour la variance ;
//   2. affinage à pleine résolution autour des meilleurs candidats.
// Le score vaut 1.0 pour une image identique, ~0 pour une image sans rapport ; il est insensible aux variations
// globales de luminosité et de contraste. Modèles à fond transparent : seule la silhouette (masque) est comparée.
#pragma once
#include "image.hpp"

namespace vam {
namespace vision {

struct Gray {
  std::vector<float> data;
  int w = 0, h = 0;
};
struct Match {
  double score = -1;
  int x = 0, y = 0;
};
struct Prep {  // modèle réduit, centré (moyenne nulle)
  std::vector<float> tz;
  int w = 0, h = 0;
  double varT = 0;
};
struct MaskPrep {
  int n = 0, w = 0, h = 0;
  std::vector<int> dx, dy;
  std::vector<float> tz;
  double varT = 0;
};
struct Template {
  int w = 0, h = 0;
  std::vector<float> gray;
  std::vector<uint8_t> mask;  // vide = pas de masque
  std::map<int, Prep> scaled;
  std::map<int, MaskPrep> maskedScaled;
};
typedef std::shared_ptr<Template> TemplatePtr;

/** Niveaux de gris depuis un tampon brut (RGBA ou BGRA). */
inline Gray grayFromRaw(const uint8_t* data, int w, int h, int channels, bool bgr) {
  Gray g;
  g.w = w;
  g.h = h;
  g.data.resize((size_t)w * h);
  int rOff = bgr ? 2 : 0, bOff = bgr ? 0 : 2;
  for (size_t i = 0, o = 0; i < g.data.size(); i++, o += (size_t)channels)
    g.data[i] = (float)(0.299 * data[o + rOff] + 0.587 * data[o + 1] + 0.114 * data[o + bOff]);
  return g;
}

inline Gray downscale(const std::vector<float>& src, int w, int h, int f) {
  Gray o;
  if (f == 1) {
    o.data = src;
    o.w = w;
    o.h = h;
    return o;
  }
  o.w = w / f;
  o.h = h / f;
  o.data.assign((size_t)o.w * o.h, 0);
  double inv = 1.0 / (f * f);
  for (int y = 0; y < o.h; y++)
    for (int x = 0; x < o.w; x++) {
      double s = 0;
      for (int dy = 0; dy < f; dy++) {
        size_t row = (size_t)(y * f + dy) * w + (size_t)x * f;
        for (int dx = 0; dx < f; dx++)
          s += src[row + dx];
      }
      o.data[(size_t)y * o.w + x] = (float)(s * inv);
    }
  return o;
}

inline const Prep& prepTemplate(Template& tpl, int f) {
  auto it = tpl.scaled.find(f);
  if (it != tpl.scaled.end())
    return it->second;
  Gray d = downscale(tpl.gray, tpl.w, tpl.h, f);
  size_t n = d.data.size();
  double mean = 0;
  for (size_t i = 0; i < n; i++)
    mean += d.data[i];
  mean /= (double)n;
  Prep p;
  p.w = d.w;
  p.h = d.h;
  p.tz.resize(n);
  for (size_t i = 0; i < n; i++) {
    float v = (float)(d.data[i] - mean);
    p.tz[i] = v;
    p.varT += (double)v * v;
  }
  return tpl.scaled[f] = p;
}

/** Insère un candidat dans la liste des meilleurs, en évitant les doublons voisins. */
inline void keepBest(std::vector<Match>& list, const Match& cand, size_t k, double minDx, double minDy) {
  for (Match& c : list)
    if (std::abs(c.x - cand.x) < minDx && std::abs(c.y - cand.y) < minDy) {
      if (cand.score > c.score)
        c = cand;
      return;
    }
  list.push_back(cand);
  std::stable_sort(list.begin(), list.end(), [](const Match& a, const Match& b) { return a.score > b.score; });
  if (list.size() > k)
    list.pop_back();
}

inline std::vector<Match> coarseSearch(const Gray& img, const Prep& p, size_t k) {
  std::vector<Match> best;
  const int w = img.w, h = img.h;
  if (w < p.w || h < p.h)
    return best;
  const int Wd = w + 1;
  std::vector<double> s((size_t)Wd * (h + 1), 0), q((size_t)Wd * (h + 1), 0);
  for (int y = 0; y < h; y++) {
    double rs = 0, rq = 0;
    for (int x = 0; x < w; x++) {
      double v = img.data[(size_t)y * w + x];
      rs += v;
      rq += v * v;
      s[(size_t)(y + 1) * Wd + x + 1] = s[(size_t)y * Wd + x + 1] + rs;
      q[(size_t)(y + 1) * Wd + x + 1] = q[(size_t)y * Wd + x + 1] + rq;
    }
  }
  const double Nn = (double)p.w * p.h;
  for (int y = 0; y <= h - p.h; y++) {
    for (int x = 0; x <= w - p.w; x++) {
      size_t a = (size_t)(y + p.h) * Wd + x + p.w, b = (size_t)y * Wd + x + p.w, c = (size_t)(y + p.h) * Wd + x,
             d = (size_t)y * Wd + x;
      double sum = s[a] - s[b] - s[c] + s[d];
      double sq = q[a] - q[b] - q[c] + q[d];
      double varI = sq - (sum * sum) / Nn;
      if (varI < Nn * 4)
        continue;  // zone quasi uniforme : inutilisable
      double cross = 0;
      for (int j = 0; j < p.h; j++) {
        const float* ti = &p.tz[(size_t)j * p.w];
        const float* si = &img.data[(size_t)(y + j) * w + x];
        for (int i = 0; i < p.w; i++)
          cross += (double)ti[i] * si[i];
      }
      double score = cross / std::sqrt(p.varT * varI);
      if (score > 0.3 && (best.size() < k || score > best.back().score))
        keepBest(best, Match{score, x, y}, k, p.w / 2.0, p.h / 2.0);
    }
  }
  return best;
}

/** ZNCC exacte à une position pleine résolution. */
inline double nccAt(const Gray& img, const Prep& p, int x, int y) {
  if (x < 0 || y < 0 || x + p.w > img.w || y + p.h > img.h)
    return -1;
  const double Nn = (double)p.w * p.h;
  double sum = 0, sq = 0, cross = 0;
  for (int j = 0; j < p.h; j++) {
    const float* ti = &p.tz[(size_t)j * p.w];
    const float* si = &img.data[(size_t)(y + j) * img.w + x];
    for (int i = 0; i < p.w; i++) {
      double v = si[i];
      sum += v;
      sq += v * v;
      cross += (double)ti[i] * v;
    }
  }
  double varI = sq - (sum * sum) / Nn;
  if (varI < Nn * 4)
    return -1;
  return cross / std::sqrt(p.varT * varI);
}

/** Facteur de réduction pour la recherche grossière (les modèles fins passent à ÷2). */
inline int chooseFactor(const Template& tpl) {
  if (tpl.w >= 64 && tpl.h >= 32)
    return 4;
  if (tpl.w >= 24 && tpl.h >= 10)
    return 2;
  return 1;
}

// ---------- modèles à fond transparent : silhouette seulement ----------
/** Masque issu du canal alpha du PNG (si le modèle contient de la transparence). */
inline std::vector<uint8_t> alphaMask(const std::vector<uint8_t>& rgba, int w, int h) {
  std::vector<uint8_t> m((size_t)w * h);
  int transparent = 0;
  for (size_t i = 0; i < m.size(); i++) {
    if (rgba[i * 4 + 3] < 250)
      transparent++;
    m[i] = rgba[i * 4 + 3] >= 128 ? 1 : 0;
  }
  if (transparent > 8)
    return m;
  return {};
}
/** Seuil d'Otsu sur une image en niveaux de gris (0..255). */
inline int otsu(const std::vector<float>& gray) {
  double hist[256] = {0};
  for (float g : gray)
    hist[std::max(0, std::min(255, (int)std::floor(g + 0.5)))]++;
  double total = (double)gray.size(), sum = 0;
  for (int t = 0; t < 256; t++)
    sum += t * hist[t];
  double sumB = 0, wB = 0, best = 0;
  int thr = 128;
  for (int t = 0; t < 256; t++) {
    wB += hist[t];
    if (!wB)
      continue;
    double wF = total - wB;
    if (!wF)
      break;
    sumB += t * hist[t];
    double diff = sumB / wB - (sum - sumB) / wF;
    double between = wB * wF * diff * diff;
    if (between > best) {
      best = between;
      thr = t;
    }
  }
  return thr;
}
/** Masque automatique : éléments clairs (icône, texte) = premier plan, plus un liseré d'1 px. Vide si douteux. */
inline std::vector<uint8_t> autoMask(const std::vector<float>& gray, int w, int h) {
  int thr = otsu(gray);
  std::vector<uint8_t> fg((size_t)w * h, 0);
  size_t count = 0;
  for (size_t i = 0; i < fg.size(); i++)
    if (gray[i] > thr) {
      fg[i] = 1;
      count++;
    }
  double frac = (double)count / fg.size();
  if (frac < 0.03 || frac > 0.6)
    return {};
  std::vector<uint8_t> m((size_t)w * h, 0);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      if (!fg[(size_t)y * w + x])
        continue;
      for (int dy = -1; dy <= 1; dy++) {
        int yy = y + dy;
        if (yy < 0 || yy >= h)
          continue;
        for (int dx = -1; dx <= 1; dx++) {
          int xx = x + dx;
          if (xx >= 0 && xx < w)
            m[(size_t)yy * w + xx] = 1;
        }
      }
    }
  int n = 0;
  for (uint8_t v : m)
    n += v;
  if (n >= 30)
    return m;
  return {};
}

inline const MaskPrep& prepMasked(Template& tpl, int f) {
  auto it = tpl.maskedScaled.find(f);
  if (it != tpl.maskedScaled.end())
    return it->second;
  Gray d = downscale(tpl.gray, tpl.w, tpl.h, f);
  MaskPrep p;
  p.w = d.w;
  p.h = d.h;
  std::vector<float> vals;
  for (int y = 0; y < d.h; y++)
    for (int x = 0; x < d.w; x++) {
      // un pixel réduit est retenu si au moins la moitié de son bloc d'origine l'est
      int c = 0;
      for (int j = 0; j < f; j++)
        for (int i = 0; i < f; i++)
          c += tpl.mask[(size_t)(y * f + j) * tpl.w + (size_t)x * f + i];
      if (c * 2 >= f * f) {
        p.dx.push_back(x);
        p.dy.push_back(y);
        vals.push_back(d.data[(size_t)y * d.w + x]);
      }
    }
  p.n = (int)vals.size();
  double mean = 0;
  for (float v : vals)
    mean += v;
  mean /= p.n ? p.n : 1;
  p.tz.resize(vals.size());
  for (size_t k = 0; k < vals.size(); k++) {
    p.tz[k] = (float)(vals[k] - mean);
    p.varT += (double)p.tz[k] * p.tz[k];
  }
  return tpl.maskedScaled[f] = p;
}

/** ZNCC restreinte aux pixels du masque, à la position (x, y). */
inline double maskedAt(const Gray& img, const MaskPrep& p, const std::vector<int>& off, int x, int y) {
  const float* d = &img.data[(size_t)y * img.w + x];
  double s = 0, s2 = 0, c = 0;
  for (int k = 0; k < p.n; k++) {
    double v = d[off[(size_t)k]];
    s += v;
    s2 += v * v;
    c += (double)p.tz[(size_t)k] * v;
  }
  double varI = s2 - (s * s) / p.n;
  if (varI < p.n * 4.0)
    return -1;
  return c / std::sqrt(p.varT * varI);
}
inline std::vector<int> maskOffsets(const MaskPrep& p, int width) {
  std::vector<int> off((size_t)p.n);
  for (int k = 0; k < p.n; k++)
    off[(size_t)k] = p.dy[(size_t)k] * width + p.dx[(size_t)k];
  return off;
}

inline bool findMasked(const Gray& search, Template& tpl, Match& best) {
  int f = chooseFactor(tpl);
  const MaskPrep& pc = prepMasked(tpl, f);
  if (pc.n < 20 || pc.varT < pc.n * 4.0)
    return false;
  Gray small = downscale(search.data, search.w, search.h, f);
  std::vector<Match> cands;
  if (small.w >= pc.w && small.h >= pc.h) {
    std::vector<int> off = maskOffsets(pc, small.w);
    for (int y = 0; y <= small.h - pc.h; y++)
      for (int x = 0; x <= small.w - pc.w; x++) {
        double score = maskedAt(small, pc, off, x, y);
        if (score > 0.3 && (cands.size() < 3 || score > cands.back().score))
          keepBest(cands, Match{score, x * f, y * f}, 3, tpl.w / 2.0, tpl.h / 2.0);
      }
  }
  const MaskPrep& pf = prepMasked(tpl, 1);
  std::vector<int> offF = maskOffsets(pf, search.w);
  bool found = false;
  int r = f + 1;
  for (const Match& c : cands)
    for (int dy = -r; dy <= r; dy++)
      for (int dx = -r; dx <= r; dx++) {
        int x = c.x + dx, y = c.y + dy;
        if (x < 0 || y < 0 || x + tpl.w > search.w || y + tpl.h > search.h)
          continue;
        double score = maskedAt(search, pf, offF, x, y);
        if (!found || score > best.score) {
          best = Match{score, x, y};
          found = true;
        }
      }
  return found;
}

/** Cherche `tpl` dans `search`. Retourne le meilleur résultat (coin supérieur gauche) ou false. */
inline bool find(const Gray& search, Template& tpl, Match& best) {
  if (!tpl.mask.empty())
    return findMasked(search, tpl, best);
  const Prep& full = prepTemplate(tpl, 1);
  if (full.varT < (double)tpl.w * tpl.h * 4)
    return false;  // modèle trop uniforme
  int f = chooseFactor(tpl);
  std::vector<Match> candidates;
  if (f == 1) {
    for (int y = 0; y <= search.h - tpl.h; y++)
      for (int x = 0; x <= search.w - tpl.w; x++) {
        double score = nccAt(search, full, x, y);
        if (score > 0.3)
          keepBest(candidates, Match{score, x, y}, 3, tpl.w / 2.0, tpl.h / 2.0);
      }
  } else {
    Gray small = downscale(search.data, search.w, search.h, f);
    for (const Match& c : coarseSearch(small, prepTemplate(tpl, f), 3))
      candidates.push_back(Match{c.score, c.x * f, c.y * f});
  }
  bool found = false;
  int r = f + 1;
  for (const Match& c : candidates)
    for (int dy = -r; dy <= r; dy++)
      for (int dx = -r; dx <= r; dx++) {
        double score = nccAt(search, full, c.x + dx, c.y + dy);
        if (!found || score > best.score) {
          best = Match{score, c.x + dx, c.y + dy};
          found = true;
        }
      }
  return found;
}

/** Extrait un rectangle d'une image en niveaux de gris. */
inline Gray crop(const Gray& img, int x, int y, int w, int h) {
  Gray o;
  o.w = w;
  o.h = h;
  o.data.resize((size_t)w * h);
  for (int j = 0; j < h; j++)
    memcpy(&o.data[(size_t)j * w], &img.data[(size_t)(y + j) * img.w + x], (size_t)w * sizeof(float));
  return o;
}

/**
 * Charge un modèle (fichier calibré, ou ressource intégrée si `file` est vide). `scale` ≠ 1 redimensionne l'image
 * (modèles intégrés capturés en 1920×1080, adaptés à la taille réelle de la fenêtre). Cache par fichier et échelle.
 */
inline TemplatePtr loadTemplate(const std::wstring& file, const std::string& builtinId, double scale, bool mask) {
  static std::mutex m;
  static std::map<std::string, std::pair<long long, TemplatePtr>> cache;
  long long stamp = 0;
  if (!file.empty()) {
    stamp = fileStamp(file);
    if (stamp == -1)
      return nullptr;
  }
  char sc[32];
  std::snprintf(sc, sizeof sc, "%.3f", scale);
  std::string key = (file.empty() ? "builtin:" + builtinId : U(file)) + "@" + sc + (mask ? "+mask" : "");
  {
    std::lock_guard<std::mutex> l(m);
    auto it = cache.find(key);
    if (it != cache.end() && it->second.first == stamp)
      return it->second.second;
  }
  Rgba img;
  bool ok;
  if (file.empty()) {
    const void* d;
    size_t sz;
    ok = image::builtinData(builtinId, d, sz) && image::loadMemory(d, sz, img);
  } else {
    ok = image::loadFile(file, img);
  }
  if (!ok)
    return nullptr;
  if (std::abs(scale - 1) > 0.01) {
    int nw = std::max(8, (int)jsRound(img.w * scale)), nh = std::max(8, (int)jsRound(img.h * scale));
    img = image::resizeBilinear(img, nw, nh);
  }
  auto tpl = std::make_shared<Template>();
  tpl->w = img.w;
  tpl->h = img.h;
  Gray g = grayFromRaw(img.px.data(), img.w, img.h, 4, false);
  tpl->gray = g.data;
  if (mask) {
    tpl->mask = alphaMask(img.px, img.w, img.h);
    if (tpl->mask.empty())
      tpl->mask = autoMask(tpl->gray, img.w, img.h);
  }
  std::lock_guard<std::mutex> l(m);
  cache[key] = {stamp, tpl};
  return tpl;
}

}  // namespace vision
}  // namespace vam
