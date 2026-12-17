// Moteur natif — gestion des comptes (CRUD) au-dessus du coffre chiffré.
#pragma once
#include "totp.hpp"
#include "vault.hpp"

namespace vam {
namespace accounts {

inline Value& list() {
  Vault& v = vault();
  if (!v.isUnlocked())
    throw Error("Coffre verrouillé.");
  Value* a = v.data.get("accounts");
  return *a;
}

inline Value& find(const std::string& id) {
  Value& l = list();
  for (auto& a : l.a)
    if (a["id"].str() == id && a["id"].isString())
      return a;
  throw Error("Compte introuvable.");
}

inline bool exists(const std::string& id) {
  DataLock l(dataMutex());
  try {
    find(id);
    return true;
  } catch (...) {
    return false;
  }
}

/** Vue sans aucun secret, envoyée à l'interface. */
inline Value view(const Value& a) {
  Value v = Value::object();
  v.set("id", a["id"])
      .set("nickname", a["nickname"])
      .set("username", a["username"])
      .set("hasPassword", B(truthy(a["password"])))
      .set("hasTotp", B(truthy(a["totp"])))
      .set("hasSession", B(truthy(a["session"])))
      .set("sessionAt", orNull(a["sessionAt"]))
      .set("userId", orNull(a["userId"]))
      .set("displayName", orNull(a["displayName"]))
      .set("lastGameLogin", orNull(a["lastGameLogin"]))
      .set("twoFactor", orNull(a["twoFactor"]))  // { method: 'totp' | 'emailOtp' | 'none' | 'other', at }
      .set("createdAt", a["createdAt"]);
  return v;
}

inline Value publicList() {
  DataLock l(dataMutex());
  Value out = Value::array();
  for (const auto& a : list().a)
    out.push(view(a));
  return out;
}

inline std::string clean(const Value& s, size_t max) {
  std::string t = s.isNull() ? "" : (s.isString() ? s.s : s.str());
  return jsSlice(trim(t), max);
}

inline Value create(const Value& b) {
  DataLock l(dataMutex());
  Vault& v = vault();
  std::string user = clean(b["username"], 200);
  if (user.empty())
    throw Error("Identifiant ou e-mail requis.");
  if (!truthy(b["password"]))
    throw Error("Mot de passe requis.");
  std::string nick = clean(b["nickname"], 60);
  Value params = totp::parseInput(b["totpInput"].isString() ? b["totpInput"].s : "");
  Value acc = Value::object();
  acc.set("id", S(randomUUID()))
      .set("nickname", S(nick.empty() ? user : nick))
      .set("username", S(user))
      .set("password", S(v.seal(b["password"].str())))
      .set("totp", Value())
      .set("session", Value())
      .set("createdAt", N(nowMs()));
  if (!params.isNull())
    acc.set("totp", S(v.seal(params.dump())));
  list().push(acc);
  v.save();
  return view(acc);
}

/** Les champs secrets laissés vides restent inchangés. */
inline Value update(const std::string& id, const Value& b) {
  DataLock l(dataMutex());
  Vault& v = vault();
  Value& a = find(id);
  bool credentialsChanged = false;
  if (b.has("nickname") && !clean(b["nickname"], 60).empty())
    a.set("nickname", S(clean(b["nickname"], 60)));
  if (b.has("username")) {
    std::string u = clean(b["username"], 200);
    if (!u.empty() && u != a["username"].str()) {
      a.set("username", S(u));
      credentialsChanged = true;
    }
  }
  if (truthy(b["password"])) {
    a.set("password", S(v.seal(b["password"].str())));
    credentialsChanged = true;
  }
  if (truthy(b["clearTotp"]))
    a.set("totp", Value());
  else if (truthy(b["totpInput"]) && !trim(b["totpInput"].str()).empty()) {
    Value params = totp::parseInput(b["totpInput"].str());
    a.set("totp", S(v.seal(params.dump())));
  }
  if (credentialsChanged)
    a.set("session", Value());  // l'ancienne session n'est plus valable
  v.save();
  return view(a);
}

inline void remove(const std::string& id) {
  DataLock l(dataMutex());
  Value& lst = list();
  for (size_t i = 0; i < lst.a.size(); i++)
    if (lst.a[i]["id"].str() == id) {
      lst.a.erase(lst.a.begin() + (long)i);
      vault().save();
      return;
    }
  throw Error("Compte introuvable.");
}

// --- Accès aux secrets (déchiffrés à la demande, jamais conservés) ---
inline std::string getPassword(const std::string& id) {
  DataLock l(dataMutex());
  return vault().open(find(id)["password"].str());
}
inline Value getTotpParams(const std::string& id) {
  DataLock l(dataMutex());
  const Value& a = find(id);
  if (!truthy(a["totp"]))
    return Value();
  std::string j = vault().open(a["totp"].str());
  Value p = js::parse(j);
  wipe(j);
  return p;
}
inline std::string getSession(const std::string& id) {
  DataLock l(dataMutex());
  const Value& a = find(id);
  return truthy(a["session"]) ? vault().open(a["session"].str()) : "";
}
inline void setSession(const std::string& id, const std::string& json) {
  DataLock l(dataMutex());
  find(id).set("session", json.empty() ? Value() : S(vault().seal(json)));
  vault().save();
}
inline std::string revealField(const std::string& id, const std::string& field) {
  if (field == "password")
    return getPassword(id);
  if (field == "totp") {
    Value p = getTotpParams(id);
    return p.isNull() ? "" : p["secret"].str();
  }
  throw Error("Champ inconnu.");
}
inline Value totpNow(const std::string& id) {
  Value p = getTotpParams(id);
  if (p.isNull())
    throw Error("Aucune clé OTP enregistrée pour ce compte.");
  totp::Code c = totp::current(p);
  Value o = Value::object();
  o.set("code", S(c.code)).set("remaining", N(c.remaining)).set("period", N(c.period));
  return o;
}
inline void setMeta(const std::string& id, const Value& patch) {
  DataLock l(dataMutex());
  Value& a = find(id);
  for (auto& kv : patch.o)
    a.set(kv.first, kv.second);
  vault().save();
}
// Copie d'un compte (avec ses champs chiffrés, jamais déchiffrés ici).
inline Value raw(const std::string& id) {
  DataLock l(dataMutex());
  return find(id);
}

}  // namespace accounts
}  // namespace vam
