#pragma once
// ===================== Langues : français (source), anglais, chinois simplifié =====================
// tr(L"texte français") renvoie le texte dans la langue courante ; sans entrée dans la table, le français est conservé.
#include <unordered_map>
#ifndef I18N_TABLE
#define I18N_TABLE "i18n_table.hpp"
#endif
#include I18N_TABLE
enum { LANG_FR = 0, LANG_EN = 1, LANG_ZH = 2 };
static int g_lang = LANG_FR;  // langue appliquée
static int g_langPref = -1;   // préférence enregistrée : -1 = suivre le PC, sinon LANG_*
static int systemLang() {
  LANGID id = GetUserDefaultUILanguage();
  switch (PRIMARYLANGID(id)) {
    case LANG_FRENCH:
      return LANG_FR;
    case LANG_CHINESE:
      return LANG_ZH;
    default:
      return LANG_EN;
  }
}
static void applyLangPref(int pref) {
  g_langPref = pref;
  g_lang = pref < 0 ? systemLang() : pref;
}
static const std::unordered_map<std::wstring, const TrRow*>& trMap() {
  static std::unordered_map<std::wstring, const TrRow*> m;
  if (m.empty())
    for (const TrRow& r : kTr)
      m.emplace(r.fr, &r);
  return m;
}
static const wchar_t* tr(const wchar_t* fr) {
  if (g_lang == LANG_FR || !fr || !*fr)
    return fr;
  auto& m = trMap();
  auto it = m.find(fr);
  if (it == m.end())
    return fr;
  return g_lang == LANG_ZH ? it->second->zh : it->second->en;
}
// Traduit un texte reçu du moteur (messages d'erreur) s'il correspond exactement à une entrée de la table.
static std::wstring trDyn(const std::wstring& s) {
  if (g_lang == LANG_FR)
    return s;
  auto& m = trMap();
  auto it = m.find(s);
  if (it == m.end())
    return s;
  return g_lang == LANG_ZH ? it->second->zh : it->second->en;
}
// Modèle avec marqueurs {0}, {1}… (l'ordre des mots change selon la langue).
static std::wstring trf(const wchar_t* fr, std::initializer_list<std::wstring> args = {}) {
  std::wstring t = tr(fr), out;
  for (size_t i = 0; i < t.size(); i++) {
    if (t[i] == L'{' && i + 2 < t.size() && t[i + 1] >= L'0' && t[i + 1] <= L'9' && t[i + 2] == L'}') {
      size_t k = (size_t)(t[i + 1] - L'0');
      if (k < args.size())
        out += *(args.begin() + k);
      i += 2;
    } else
      out += t[i];
  }
  return out;
}
