// Moteur natif — état de connexion RÉEL de chaque compte, confirmé par l'API VRChat (champ « state » de GET /auth/user) :
//   never        : pas encore connecté (rien vu depuis le lancement) ;
//   connecting   : séquence de connexion dans le jeu en cours ;
//   screen       : le jeu affiche la connexion, pas (encore) confirmée par l'API ;
//   connected    : confirmé par l'API (state = « online ») ;
//   disconnected : plus connecté (compte remplacé par un autre, échec, ou jeu fermé).
// Quand un autre compte se connecte, l'ancien passe tout de suite à « disconnected ».
// Les vérifications sont espacées (file d'attente de l'API) et n'effectuent jamais de nouvelle tentative en boucle.
// Le verrou interne n'est JAMAIS tenu pendant un appel aux comptes, à l'API ou l'émission d'un événement.
#pragma once
#include "automation.hpp"
#include "vrchat.hpp"

namespace vam {
namespace presence {

struct Entry {
  std::string state = "never";
  std::string detail;
  Value at;         // horodatage (ms) ou null
  Value userState;  // état vu par l'API (ou absent)
  Value apiAt;
};
struct State {
  std::mutex m;
  std::map<std::string, Entry> states;
  std::map<std::string, int> misses;  // contrôles « hors ligne » consécutifs
  std::string previousId;             // compte connecté avant la séquence en cours
  std::atomic<int> token{0};          // invalide les vérifications devenues obsolètes
};
inline State& st() {
  static State s;
  return s;
}
static const int kConfirmDelays[] = {3000, 6000, 10000};
static const uint64_t kMonitorMs = 180000;  // 1 requête par compte « connecté » toutes les 3 min

inline bool live(const std::string& s) {
  return s == "connected" || s == "screen" || s == "connecting";
}

inline Value toValue(const Entry& e) {
  Value v = Value::object();
  v.set("state", S(e.state)).set("detail", S(e.detail)).set("at", e.at);
  if (!e.userState.isNull())
    v.set("userState", e.userState);
  if (!e.apiAt.isNull())
    v.set("apiAt", e.apiAt);
  return v;
}

inline Entry get(const std::string& id) {
  std::lock_guard<std::mutex> l(st().m);
  auto it = st().states.find(id);
  return it == st().states.end() ? Entry() : it->second;
}
inline Value view(const std::string& id) {
  return toValue(get(id));
}

inline void set(const std::string& id, const std::string& state, const std::string& detail,
                const Value& userState = Value()) {
  {
    std::lock_guard<std::mutex> l(st().m);
    Entry e;
    e.state = state;
    e.detail = detail;
    e.at = N(nowMs());
    e.userState = userState;
    st().states[id] = e;
    if (state == "connected")
      st().misses.erase(id);
  }
  log::emitEvent("presence", Value::object().set("accountId", S(id)));
}

inline bool exists(const std::string& id) {
  return accounts::exists(id);
}

inline void begin(const std::string& id) {
  std::vector<std::pair<std::string, std::string>> others;
  {
    std::lock_guard<std::mutex> l(st().m);
    st().previousId.clear();
    for (auto& kv : st().states)
      if (kv.first != id && live(kv.second.state))
        others.push_back({kv.first, kv.second.state});
  }
  for (auto& o : others) {
    if (o.second != "connecting") {
      std::lock_guard<std::mutex> l(st().m);
      st().previousId = o.first;
    }
    set(o.first, "disconnected", "Remplacé par un autre compte dans le jeu.");
  }
  st().token++;
  set(id, "connecting", "Connexion dans le jeu en cours…");
}

inline std::string userStateText(const Value& u) {
  std::string s = u.isString() ? u.s : "";
  if (s == "online")
    return "en ligne dans le jeu";
  if (s == "active")
    return "actif sur le site/l'API seulement";
  if (s == "offline")
    return "hors ligne";
  return s.empty() ? "inconnu" : s;
}
inline std::string confirmedText(const Value& r) {
  return "Confirmé par l'API VRChat" + (truthy(r["displayName"]) ? " (" + r["displayName"].str() + ")" : std::string()) +
         " : en ligne dans le jeu.";
}

/** Après une séquence réussie à l'écran : confirme par l'API que le compte est bien « online » (3 contrôles espacés). */
inline void confirm(const std::string& id) {
  int my = ++st().token;
  set(id, "screen", "Connexion vue à l'écran, confirmation par l'API VRChat en cours…");
  Value last;
  for (size_t i = 0; i < sizeof kConfirmDelays / sizeof kConfirmDelays[0]; i++) {
    if (!idleSleep((uint64_t)kConfirmDelays[i]))
      return;
    if (my != st().token || !exists(id))
      return;
    try {
      Value r = vrchat::status(id, i == 0);
      last = r;
      if (r["api"].str() == "needEmailCode") {
        set(id, "screen",
            "Connexion vue à l'écran. Confirmation API impossible sans code e-mail : bouton « Connexion API ».");
        return;
      }
      if (r["api"].str() == "ok" && r["userState"].str() == "online") {
        set(id, "connected", confirmedText(r), S("online"));
        return;
      }
    } catch (const Error& e) {
      last = Value::object().set("api", S("error")).set("message", S(e.what()));
      if (e.status == 429)
        break;  // limite de débit : on n'insiste pas
    } catch (const std::exception& e) {
      last = Value::object().set("api", S("error")).set("message", S(e.what()));
    }
  }
  if (my != st().token || !exists(id))
    return;
  if (last["api"].str() == "ok") {
    set(id, "screen", "Connexion vue à l'écran, mais l'API indique : " + userStateText(last["userState"]) + ".",
        last["userState"]);
  } else {
    set(id, "screen",
        "Connexion vue à l'écran, non confirmée par l'API" +
            (truthy(last["message"]) ? " (" + last["message"].str() + ")" : std::string()) + ".");
  }
}

/** Vérification à la demande (ou en surveillance) : sans connexion complète, avec la session déjà enregistrée. */
inline Value refresh(const std::string& id, bool allowLogin = false) {
  Value r = vrchat::status(id, allowLogin);
  if (r["api"].str() == "ok") {
    Entry cur = get(id);
    if (r["userState"].str() == "online") {
      set(id, "connected", confirmedText(r), S("online"));
    } else if (live(cur.state) && cur.state != "connecting") {
      set(id, "disconnected", "Plus connecté dans le jeu (API : " + userStateText(r["userState"]) + ").",
          r["userState"]);
    } else {
      {
        std::lock_guard<std::mutex> l(st().m);
        Entry& e = st().states[id];  // crée l'entrée « never » si besoin
        e.userState = r["userState"];
        e.apiAt = N(nowMs());
      }
      log::emitEvent("presence", Value::object().set("accountId", S(id)));
    }
  }
  Value out = r;
  out.set("presence", view(id));
  return out;
}

inline void onDone(const Value& ev) {
  std::string id = ev["accountId"].str();
  if (id.empty() || !exists(id))
    return;
  if (truthy(ev["ok"])) {
    spawn([id] { confirm(id); });
    return;
  }
  st().token++;
  set(id, "disconnected",
      truthy(ev["aborted"]) ? "Séquence arrêtée avant la fin."
                            : "Échec de la connexion : " + jsSlice(ev["message"].str(), 160));
  // La séquence a pu échouer avant la déconnexion de l'ancien compte : l'API dit ce qu'il en est vraiment.
  std::string prev;
  {
    std::lock_guard<std::mutex> l(st().m);
    prev.swap(st().previousId);
  }
  if (!prev.empty() && exists(prev)) {
    spawn([prev] {
      refresh(prev);
      Entry e = get(prev);
      if (e.state == "disconnected" && e.userState.str() == "online")
        set(prev, "connected", "Toujours connecté (confirmé par l'API).");
    });
  }
}

/** Au déverrouillage : repère les comptes déjà en ligne (session API enregistrée), un par un. */
inline void onUnlock() {
  Value list;
  try {
    list = accounts::publicList();
  } catch (...) {
    return;
  }
  for (const Value& a : list.a) {
    if (shuttingDown())
      return;
    {
      DataLock l(dataMutex());
      if (!vault().isUnlocked())
        return;
    }
    std::string id = a["id"].str();
    bool known;
    {
      std::lock_guard<std::mutex> l(st().m);
      known = st().states.count(id) > 0;
    }
    if (!truthy(a["hasSession"]) || known)
      continue;
    try {
      Value r = vrchat::status(id, false);
      if (r["api"].str() == "ok" && r["userState"].str() == "online")
        set(id, "connected",
            "Déjà en ligne dans le jeu (confirmé par l'API" +
                (truthy(r["displayName"]) ? ", " + r["displayName"].str() : std::string()) + ").",
            S("online"));
    } catch (...) {
      /* hors ligne ou limite de débit : sans importance ici */
    }
  }
}

/** Surveillance : un compte « connecté » repasse à « déconnecté » dès que l'API le voit hors ligne (2 contrôles). */
inline void monitorTick() {
  {
    DataLock l(dataMutex());
    if (!vault().isUnlocked())
      return;
  }
  if (truthy(automation::status()["busy"]))
    return;
  std::vector<std::string> ids;
  {
    std::lock_guard<std::mutex> l(st().m);
    for (auto& kv : st().states)
      if (kv.second.state == "connected")
        ids.push_back(kv.first);
  }
  for (const std::string& id : ids) {
    if (shuttingDown() || !exists(id))
      continue;
    try {
      Value r = vrchat::status(id, false);
      if (r["api"].str() != "ok")
        continue;
      if (r["userState"].str() == "online") {
        std::lock_guard<std::mutex> l(st().m);
        st().misses.erase(id);
      } else {
        bool second;
        {
          std::lock_guard<std::mutex> l(st().m);
          second = st().misses[id] + 1 >= 2;
          if (!second)
            st().misses[id]++;
        }
        if (second)
          set(id, "disconnected",
              "Le jeu n'est plus connecté à ce compte (API : " + userStateText(r["userState"]) + ").", r["userState"]);
      }
    } catch (const Error& e) {
      if (e.status == 429)
        break;  // limité par VRChat : on arrête ce tour, aucune insistance
    } catch (...) {
      /* réseau indisponible : on garde l'état */
    }
  }
}

inline void init() {
  log::onEvent([](const Value& ev) {
    std::string type = ev["type"].str();
    if (type == "status" && truthy(ev["busy"]) && ev["kind"].str() == "login" && truthy(ev["accountId"])) {
      std::string id = ev["accountId"].str();
      if (get(id).state != "connecting")
        begin(id);
    } else if (type == "automation-done" && ev["kind"].str() == "login") {
      onDone(ev);
    }
  });
  spawn([] {
    while (idleSleep(kMonitorMs))
      monitorTick();
  });
}

}  // namespace presence
}  // namespace vam
