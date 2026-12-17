// Moteur natif — réglages non secrets (data\config.json, en clair) : délais, timeouts, calibration…
// Aucun mot de passe, clé OTP ou cookie ici : tout cela vit dans le coffre chiffré.
#pragma once
#include "base.hpp"

namespace vam {

struct Paths {
  std::wstring base;       // dossier de données de l'application (…\vrc-account-manager)
  std::wstring data;       // base\data : coffre et réglages
  std::wstring templates;  // base\templates : modèles d'images calibrés
};
inline Paths& paths() {
  static Paths p;
  return p;
}

namespace config {

inline Value defaults() {
  Value d = Value::object();
  d.set("configVersion", N(4))
      // VRChat exige un User-Agent identifiable avec un moyen de contact.
      .set("userAgent", S("VRCAccountManager/3.1 votre.email@exemple.com"))
      .set("turbo", B(true))  // enchaîne les actions sans pause : clic dès que l'élément est détecté
      .set("clickDelayMs", N(5))
      .set("parkDelayMs", N(100))
      .set("holdMs", N(25))
      .set("settleMs", N(25))
      .set("idleLockMinutes", N(120))
      .set("speed", N(1.5))
      .set("actionDelayMs", N(300))
      .set("stepTimeoutMs", N(15000))
      .set("retryIntervalMs", N(400))
      .set("confidence", N(0.85))
      .set("inputMode", S("paste"))
      .set("typingDelayMs", N(30))
      .set("windowTitle", S("VRChat"))
      .set("screen", S("auto"))
      .set("stopOnMouseMove", B(true))
      .set("mouseMoveThresholdPx", N(150))
      .set("escLongPressMs", N(1000))
      .set("totpMinRemainingSec", N(3))
      .set("apiMinIntervalMs", N(1500))
      .set("calibration", Value::object());
  return d;
}
inline bool range(const std::string& k, double& lo, double& hi) {
  static const std::map<std::string, std::pair<double, double>> r = {
      {"speed", {0.5, 10}},
      {"clickDelayMs", {1, 200}},      {"parkDelayMs", {0, 1000}},
      {"holdMs", {0, 200}},            {"settleMs", {0, 300}},
      {"idleLockMinutes", {0, 1440}},  {"actionDelayMs", {50, 5000}},
      {"stepTimeoutMs", {2000, 120000}}, {"retryIntervalMs", {100, 5000}},
      {"confidence", {0.5, 0.99}},     {"typingDelayMs", {0, 500}},
      {"mouseMoveThresholdPx", {20, 1000}}, {"escLongPressMs", {300, 5000}},
      {"totpMinRemainingSec", {1, 15}}, {"apiMinIntervalMs", {1000, 30000}},
  };
  auto it = r.find(k);
  if (it == r.end())
    return false;
  lo = it->second.first;
  hi = it->second.second;
  return true;
}

struct State {
  Value cfg;
  bool loaded = false;
};
inline State& state() {
  static State s;
  return s;
}
inline std::wstring file() {
  return paths().data + L"\\config.json";
}

inline void save() {
  writeFileAtomic(file(), state().cfg.dump());
}

inline void load() {
  DataLock l(dataMutex());
  makeDirs(paths().data);
  makeDirs(paths().templates);
  Value stored = Value::object();
  std::string raw;
  if (readFile(file(), raw)) {
    bool ok = false;
    Value v = js::parse(raw, &ok);
    if (ok && v.isObject())
      stored = v;
  }
  double ver = stored["configVersion"].num(1);
  if (ver < 1 || std::isnan(ver))
    ver = 1;
  // Migration v2 : ancien seuil de souris (60 px) jugé trop sensible → valeur par défaut actuelle.
  if (ver < 2)
    stored.erase("mouseMoveThresholdPx");
  // Migration v4 : la fenêtre ne se masque plus toute seule pendant une connexion.
  if (ver < 4)
    stored.erase("desktopHideDuringLogin");
  // Migration v3 : nouveaux délais plus rapides (ancienne valeur par défaut : settleMs 40).
  if (ver < 3 && stored["settleMs"].num(-1) == 40)
    stored.erase("settleMs");
  Value c = defaults();
  for (auto& kv : stored.o)
    if (c.has(kv.first))  // les réglages disparus (ex. port / openBrowser de l'ancien serveur) sont abandonnés
      c.set(kv.first, kv.second);
  c.set("configVersion", N(4));
  c.set("calibration", stored["calibration"].isObject() ? stored["calibration"] : Value::object());
  state().cfg = c;
  state().loaded = true;
}

inline Value get() {
  DataLock l(dataMutex());
  if (!state().loaded)
    load();
  return state().cfg;
}

// Conversions au sens de JavaScript : Number(x), Boolean(x), String(x).
inline double toNumber(const Value& v) {
  switch (v.type) {
    case Value::Number:
      return v.n;
    case Value::Bool:
      return v.b ? 1 : 0;
    case Value::Null:
      return 0;
    case Value::String: {
      std::string t = trim(v.s);
      if (t.empty())
        return 0;
      char* end = nullptr;
      double d = std::strtod(t.c_str(), &end);
      return (end && *end == 0) ? d : NAN;
    }
    default:
      return NAN;
  }
}
inline std::string toString(const Value& v) {
  if (v.type == Value::Null)
    return "null";
  if (v.type == Value::Array || v.type == Value::Object)
    return v.dump();
  return v.str();
}

/** Met à jour les réglages (valeurs validées ; la calibration passe par setCalibration). */
inline Value update(const Value& patch) {
  DataLock l(dataMutex());
  if (!state().loaded)
    load();
  Value def = defaults();
  Value& cfg = state().cfg;
  Value next = cfg;
  for (auto& kv : patch.o) {
    const std::string& key = kv.first;
    if (key == "calibration" || key == "configVersion" || !def.has(key))
      continue;
    const Value& d = def[key];
    Value value;
    if (d.type == Value::Number) {
      double n = toNumber(kv.second);
      if (!std::isfinite(n))
        throw Error("Valeur numérique invalide pour « " + key + " ».");
      double lo, hi;
      if (range(key, lo, hi))
        n = std::min(hi, std::max(lo, n));
      value = N(n);
    } else if (d.type == Value::Bool) {
      value = B(truthy(kv.second));
    } else {
      std::string s = trim(toString(kv.second));
      if (key == "inputMode" && s != "paste" && s != "type")
        throw Error("Mode de saisie invalide.");
      if (key == "screen" && s != "auto") {
        bool digits = !s.empty();
        for (char c : s)
          if (c < '0' || c > '9')
            digits = false;
        if (!digits)
          throw Error("Écran invalide.");
      }
      if (key == "userAgent") {
        bool okUa = s.size() >= 5 && s.size() <= 200;
        for (unsigned char c : s)
          if (c < 0x20 || c > 0x7E)
            okUa = false;
        if (!okUa)
          throw Error("User-Agent invalide (ASCII, 5 à 200 caractères).");
      }
      if (key == "windowTitle" && s.empty())
        throw Error("Titre de fenêtre vide.");
      value = S(s);
    }
    next.set(key, value);
  }
  cfg = next;
  save();
  return cfg;
}

inline void setCalibration(const std::string& stepId, const Value& data) {
  DataLock l(dataMutex());
  if (!state().loaded)
    load();
  Value* cal = state().cfg.get("calibration");
  cal->set(stepId, data);
  save();
}
inline void clearCalibration(const std::string& stepId) {
  DataLock l(dataMutex());
  if (!state().loaded)
    load();
  Value* cal = state().cfg.get("calibration");
  cal->erase(stepId);
  save();
}

// Lecture typée d'un réglage.
inline double num(const Value& c, const char* k) {
  return toNumber(c[k]);
}
inline bool flag(const Value& c, const char* k) {
  return truthy(c[k]);
}
inline std::string str(const Value& c, const char* k) {
  return toString(c[k]);
}

}  // namespace config
}  // namespace vam
