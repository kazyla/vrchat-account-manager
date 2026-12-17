// Moteur natif — routes JSON appelées directement par l'interface (aucun réseau, aucun port). Jetons de session aléatoires générés au déverrouillage, verrouillage
// automatique après inactivité, essais de mot de passe freinés.
#pragma once
#include "presence.hpp"

namespace vam {
namespace router {

struct Response {
  int status = 200;
  Value body;
};

struct Session {
  std::mutex m;
  std::set<std::string> tokens;
  std::atomic<uint64_t> lastActivity{0};  // tick()
  std::string lockReason;                 // "idle" | "manual" | "" (aucun)
  std::atomic<int> failedUnlocks{0};
};
inline Session& ses() {
  static Session s;
  return s;
}

inline bool tokenOk(const std::string& t) {
  std::lock_guard<std::mutex> l(ses().m);
  return !t.empty() && ses().tokens.count(t) > 0;
}
inline bool unlocked() {
  DataLock l(dataMutex());
  return vault().isUnlocked();
}
inline double idleMs() {
  double m = config::num(config::get(), "idleLockMinutes");
  return std::max(0.0, std::isfinite(m) ? m : 0) * 60000;
}
inline void touch() {
  ses().lastActivity = tick();
}
inline void lockNow(const std::string& reason) {
  {
    std::lock_guard<std::mutex> l(ses().m);
    ses().tokens.clear();
    ses().lockReason = reason;
  }
  DataLock l(dataMutex());
  if (vault().isUnlocked())
    vault().lock();
}

/** Verrouillage automatique : vérifié toutes les 20 s. */
inline void startIdleWatch() {
  touch();
  spawn([] {
    while (idleSleep(20000)) {
      double ms = idleMs();
      if (!ms || !unlocked())
        continue;
      if (truthy(automation::status()["busy"])) {
        touch();  // une séquence est en cours : on ne verrouille pas en plein milieu
        continue;
      }
      if ((double)(tick() - ses().lastActivity) > ms) {
        log::info("Coffre verrouillé automatiquement après inactivité.");
        lockNow("idle");
      }
    }
  });
}

inline Value ok() {
  return Value::object().set("ok", B(true));
}
inline Value err(const std::string& m) {
  return Value::object().set("error", S(m));
}
inline std::string decodeParam(const std::string& s) {
  return totp::urlDecode(s);
}
inline std::vector<std::string> split(const std::string& path) {
  std::vector<std::string> parts;
  size_t i = 0;
  while (i < path.size()) {
    size_t j = path.find('/', i);
    if (j == std::string::npos)
      j = path.size();
    if (j > i)
      parts.push_back(decodeParam(path.substr(i, j - i)));
    i = j + 1;
  }
  return parts;
}

// ---------- routes publiques ----------
inline Response getState(const std::string& token) {
  bool valid = unlocked() && tokenOk(token);
  double ms = idleMs();
  std::string reason;
  {
    std::lock_guard<std::mutex> l(ses().m);
    reason = ses().lockReason;
  }
  bool exists;
  {
    DataLock l(dataMutex());
    exists = vault().exists();
  }
  Value remaining;
  if (valid && ms)
    remaining = N((double)std::max(0LL, jsRound((ms - (double)(tick() - ses().lastActivity)) / 1000)));
  Response r;
  r.body = Value::object()
               .set("exists", B(exists))
               .set("unlocked", B(valid))
               .set("reason", valid || reason.empty() ? Value() : S(reason))
               .set("idleMinutes", N(ms / 60000))
               .set("idleRemainingSec", remaining);
  return r;
}

inline Response postUnlock(const Value& body) {
  int failed = ses().failedUnlocks;
  if (failed > 0)
    Sleep((DWORD)std::min(failed, 6) * 800);  // freine les essais répétés
  std::string password = body["password"].isString() ? body["password"].s : "";
  try {
    DataLock l(dataMutex());
    if (vault().isUnlocked()) {
      // Coffre déjà ouvert : on vérifie le mot de passe sur une copie, sans toucher à la session en cours.
      Vault probe(vault().file);
      probe.unlock(password, false);
      probe.lock();
    } else {
      vault().unlock(password, truthy(body["create"]));
    }
  } catch (const std::exception& e) {
    wipe(password);
    ses().failedUnlocks++;
    return {401, err(e.what())};
  }
  wipe(password);
  ses().failedUnlocks = 0;
  std::string token = randomHex(32);
  {
    std::lock_guard<std::mutex> l(ses().m);
    ses().tokens.insert(token);
    ses().lockReason.clear();
  }
  touch();
  spawn([] { presence::onUnlock(); });  // repère les comptes déjà en ligne (lecture seule, espacée)
  return {200, Value::object().set("token", S(token))};
}

// ---------- routes protégées ----------
inline Response route(const std::string& method, const std::vector<std::string>& p, const Value& body) {
  const size_t n = p.size();
  auto is = [&](const char* m, std::initializer_list<const char*> parts) {
    if (method != m || n != parts.size())
      return false;
    size_t i = 0;
    for (const char* s : parts) {
      if (*s != ':' && p[i] != s)
        return false;
      i++;
    }
    return true;
  };

  if (is("POST", {"lock"})) {
    automation::stop();
    lockNow("manual");
    return {200, ok()};
  }
  // --- comptes ---
  if (is("GET", {"accounts"})) {
    Value list = accounts::publicList();  // verrou des données relâché avant d'ajouter la présence
    for (Value& a : list.a)
      a.set("presence", presence::view(a["id"].str()));
    return {200, list};
  }
  if (is("POST", {"accounts"}))
    return {200, accounts::create(body)};
  if (is("PUT", {"accounts", ":id"}))
    return {200, accounts::update(p[1], body)};
  if (is("DELETE", {"accounts", ":id"})) {
    accounts::remove(p[1]);
    return {200, ok()};
  }
  if (is("POST", {"accounts", ":id", "reveal"})) {
    std::string v = accounts::revealField(p[1], body["field"].isString() ? body["field"].s : "");
    Response r{200, Value::object().set("value", S(v))};
    wipe(v);
    return r;
  }
  if (is("GET", {"accounts", ":id", "totp"}))
    return {200, accounts::totpNow(p[1])};
  // --- connexion dans le client ---
  if (is("POST", {"accounts", ":id", "game-login"})) {
    automation::startGameLogin(p[1]);
    return {202, Value::object().set("started", B(true))};
  }
  if (is("POST", {"automation", "stop"})) {
    automation::stop();
    return {200, ok()};
  }
  if (is("POST", {"automation", "code"})) {
    automation::submitCode(body["code"], truthy(body["useTotp"]));
    return {200, ok()};
  }
  if (is("GET", {"automation", "status"}))
    return {200, automation::status()};
  // --- API VRChat ---
  if (is("POST", {"accounts", ":id", "api-login"}))
    return {200, vrchat::login(p[1])};
  if (is("POST", {"accounts", ":id", "api-status"}))
    return {200, presence::refresh(p[1], truthy(body["connect"]))};
  if (is("POST", {"accounts", ":id", "check-2fa"}))
    return {200, vrchat::probe2fa(p[1])};
  if (is("POST", {"accounts", ":id", "api-email-code"}))
    return {200, vrchat::submitEmailCode(p[1], body["code"])};
  if (is("POST", {"accounts", ":id", "display-name"}))
    return {200, vrchat::changeDisplayName(p[1], body["displayName"])};
  // --- réglages et calibration ---
  if (is("GET", {"settings"})) {
    Value c = config::get();
    c.erase("calibration");
    return {200, c};
  }
  if (is("PUT", {"settings"})) {
    Value c = config::update(body);
    c.erase("calibration");
    return {200, c};
  }
  if (is("GET", {"screens"}))
    return {200, win::listScreens()};
  if (is("GET", {"calibration"}))
    return {200, automation::calibrationInfo()};
  if (is("POST", {"calibration", ":step", "start"})) {
    automation::startCalibration(p[1]);
    return {202, Value::object().set("started", B(true))};
  }
  if (is("POST", {"calibration", ":step", "test"})) {
    automation::startTest(p[1]);
    return {202, Value::object().set("started", B(true))};
  }
  if (is("DELETE", {"calibration", ":step"})) {
    automation::deleteTemplate(p[1]);
    return {200, ok()};
  }
  return {404, err("Introuvable.")};
}

/** Point d'entrée : méthode, chemin (ex. « /accounts/<id>/totp »), corps JSON, jeton de session. */
inline Response handle(const std::string& method, const std::string& path, const std::string& rawBody,
                       const std::string& token) {
  Value body = Value::object();
  if (method != "GET" && !trim(rawBody).empty()) {
    if (rawBody.size() > 100 * 1024)
      return {413, err("Requête trop volumineuse.")};
    bool parsed = false;
    Value v = js::parse(rawBody, &parsed);
    if (!parsed)
      return {400, err("JSON invalide.")};
    if (v.isObject())
      body = v;
  }
  std::vector<std::string> p = split(path);
  try {
    if (method == "GET" && p.size() == 1 && p[0] == "state")
      return getState(token);
    if (method == "POST" && p.size() == 1 && p[0] == "unlock")
      return postUnlock(body);
    // Tout ce qui suit exige le jeton.
    if (!unlocked() || !tokenOk(token)) {
      std::string reason;
      {
        std::lock_guard<std::mutex> l(ses().m);
        reason = ses().lockReason;
      }
      return {401, err(reason == "idle" ? "Verrouillé après inactivité." : "Coffre verrouillé.")};
    }
    touch();
    return route(method, p, body);
  } catch (const Error& e) {
    return {e.api ? 422 : 400, err(e.what())};
  } catch (const std::exception& e) {
    return {400, err(*e.what() ? e.what() : "Erreur inconnue.")};
  } catch (...) {
    return {400, err("Erreur inconnue.")};
  }
}

}  // namespace router
}  // namespace vam
