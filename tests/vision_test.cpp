// Reconnaissance d'image du moteur sur des images synthétiques : chaque modèle intégré est collé sur un fond
// (à 3 échelles) puis recherché. Compilé avec src/core/vamcore.rc (modèles intégrés en ressources).
#include "../src/core/automation.hpp"

using namespace vam;
static int fails = 0;
#define CHECK(c, ...)                         \
  do {                                        \
    std::printf((c) ? "ok    " : "ECHEC: ");  \
    std::printf(__VA_ARGS__);                 \
    std::printf("\n");                        \
    if (!(c))                                 \
      fails++;                                \
  } while (0)

// Fond uni légèrement texturé (comme les panneaux de VRChat), reproductible.
static std::vector<uint8_t> background(int w, int h, uint32_t seed) {
  std::vector<uint8_t> px((size_t)w * h * 4);
  uint32_t s = seed;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      s = s * 1664525u + 1013904223u;
      size_t i = ((size_t)y * w + x) * 4;
      int v = 40 + (x * 3 + y) % 50 + (int)((s >> 24) % 10);
      px[i] = (uint8_t)v;
      px[i + 1] = (uint8_t)(v + 8);
      px[i + 2] = (uint8_t)(v + 4);
      px[i + 3] = 255;
    }
  return px;
}
// Colle une image RGBA (transparence comprise) dans un fond BGRA.
static void paste(std::vector<uint8_t>& bgra, int w, const Rgba& t, int ox, int oy) {
  for (int y = 0; y < t.h; y++)
    for (int x = 0; x < t.w; x++) {
      const uint8_t* s = &t.px[((size_t)y * t.w + x) * 4];
      uint8_t* d = &bgra[((size_t)(oy + y) * w + ox + x) * 4];
      double a = s[3] / 255.0;
      d[2] = (uint8_t)jsRound(s[0] * a + d[2] * (1 - a));
      d[1] = (uint8_t)jsRound(s[1] * a + d[1] * (1 - a));
      d[0] = (uint8_t)jsRound(s[2] * a + d[0] * (1 - a));
    }
}

int main() {
  selfModule() = GetModuleHandleW(nullptr);
  image::ComInit com;
  const int kW = 900, kH = 520;
  int n = 0;
  for (const automation::Step& st : automation::kSteps) {
    if (!image::hasBuiltin(st.id))
      continue;
    for (double scale : {1.0, 0.75, 1.333}) {
      const void* d;
      size_t sz;
      Rgba raw;
      if (!image::builtinData(st.id, d, sz) || !image::loadMemory(d, sz, raw)) {
        CHECK(false, "%s : chargement", st.id);
        continue;
      }
      if (std::abs(scale - 1) > 0.01)
        raw = image::resizeBilinear(raw, std::max(8, (int)jsRound(raw.w * scale)),
                                    std::max(8, (int)jsRound(raw.h * scale)));
      auto bg = background(kW, kH, 1234u + (uint32_t)n++);
      int ox = 137 + n * 13 % 300, oy = 71 + n * 29 % 200;
      paste(bg, kW, raw, ox, oy);
      auto tpl = vision::loadTemplate(L"", st.id, scale, st.transparent);
      vision::Gray g = vision::grayFromRaw(bg.data(), kW, kH, 4, true);
      vision::Match m;
      bool got = tpl && vision::find(g, *tpl, m);
      bool good = got && std::abs(m.x - ox) <= 1 && std::abs(m.y - oy) <= 1 && m.score >= 0.85;
      CHECK(good, "%-17s x%.2f : score %.3f en (%d,%d), attendu (%d,%d)", st.id, scale, got ? m.score : -1, m.x, m.y,
            ox, oy);
    }
  }
  {  // aucun faux positif sur un fond sans élément
    auto bg = background(kW, kH, 99);
    vision::Gray g = vision::grayFromRaw(bg.data(), kW, kH, 4, true);
    double top = -1;
    for (const automation::Step& st : automation::kSteps) {
      auto tpl = vision::loadTemplate(L"", st.id, 1.0, st.transparent);
      vision::Match m;
      if (tpl && vision::find(g, *tpl, m) && m.score > top)
        top = m.score;
    }
    CHECK(top < 0.6, "aucun faux positif sur un fond vide (meilleur score %.3f)", top);
  }
  {  // PNG : écriture puis relecture à l'identique
    auto bg = background(64, 40, 7);
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring f = std::wstring(tmp) + L"vam-vision-test.png";
    bool saved = image::savePng(f, 64, 40, bg);
    Rgba back;
    bool same = image::loadFile(f, back) && back.w == 64 && back.h == 40;
    for (int i = 0; same && i < 64 * 40; i++)
      same = back.px[i * 4] == bg[i * 4 + 2] && back.px[i * 4 + 2] == bg[i * 4] && back.px[i * 4 + 3] == 255;
    DeleteFileW(f.c_str());
    CHECK(saved && same, "PNG écrit puis relu à l'identique");
  }
  std::printf(fails ? "%d échec(s)\n" : "TOUT OK\n", fails);
  return fails ? 1 : 0;
}
