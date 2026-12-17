// Moteur natif — journal en direct et événements pour l'interface.
// Les secrets enregistrés avec addSecret() sont masqués dans tous les messages : ils ne peuvent jamais finir dans le
// journal, même par accident.
#pragma once
#include "base.hpp"

namespace vam {
namespace log {

typedef std::function<void(const Value&)> Listener;

// Abonné de l'interface : après unsubscribe(), plus aucun appel (le verrou de l'abonné garantit l'ordre).
struct Sub {
  std::mutex m;
  bool alive = true;
  Listener fn;
};
typedef std::shared_ptr<Sub> SubPtr;

struct Bus {
  std::mutex m;
  std::deque<Value> history;  // entrées { t, level, msg }
  std::set<std::string> secrets;
  std::map<int, Listener> internal;   // auditeurs du moteur (présence…)
  std::map<int, SubPtr> subscribers;  // flux vers l'interface (journal + événements)
  int nextId = 1;
};
inline Bus& bus() {
  static Bus b;
  return b;
}

inline std::string redact(std::string s) {
  Bus& b = bus();
  std::lock_guard<std::mutex> l(b.m);
  for (const std::string& sec : b.secrets)
    replaceAll(s, sec, "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2");  // •••
  return s;
}
inline void addSecret(const std::string& v) {
  if (jsLength(v) < 4)
    return;
  Bus& b = bus();
  std::lock_guard<std::mutex> l(b.m);
  b.secrets.insert(v);
}
inline void clearSecrets() {
  Bus& b = bus();
  std::lock_guard<std::mutex> l(b.m);
  for (auto it = b.secrets.begin(); it != b.secrets.end(); ++it) {
    std::string s = *it;
    wipe(s);
  }
  b.secrets.clear();
}

inline void deliver(const std::map<int, Listener>& to, const Value& ev) {
  for (auto& kv : to) {
    try {
      kv.second(ev);
    } catch (...) {
    }
  }
}
inline void deliver(const std::map<int, SubPtr>& to, const Value& ev) {
  for (auto& kv : to) {
    std::lock_guard<std::mutex> l(kv.second->m);
    if (!kv.second->alive)
      continue;
    try {
      kv.second->fn(ev);
    } catch (...) {
    }
  }
}

inline void push(const char* level, const std::string& message) {
  Value e = Value::object();
  e.set("t", N(nowMs())).set("level", S(level)).set("msg", S(redact(message)));
  Bus& b = bus();
  std::map<int, SubPtr> subs;
  {
    std::lock_guard<std::mutex> l(b.m);
    b.history.push_back(e);
    if (b.history.size() > 300)
      b.history.pop_front();
    subs = b.subscribers;
  }
  Value ev = Value::object();
  ev.set("type", S("log"));
  for (auto& kv : e.o)
    ev.set(kv.first, kv.second);
  deliver(subs, ev);
}
inline void info(const std::string& m) {
  push("info", m);
}
inline void ok(const std::string& m) {
  push("ok", m);
}
inline void warn(const std::string& m) {
  push("warn", m);
}
inline void error(const std::string& m) {
  push("error", m);
}

/** Événement structuré pour l'interface (statut, demande de code, fin de séquence…) : { type, ...payload }. */
inline void emitEvent(const std::string& type, const Value& payload = Value::object()) {
  Value ev = Value::object();
  ev.set("type", S(type));
  for (auto& kv : payload.o)
    ev.set(kv.first, kv.second);
  Bus& b = bus();
  std::map<int, Listener> in;
  std::map<int, SubPtr> subs;
  {
    std::lock_guard<std::mutex> l(b.m);
    in = b.internal;
    subs = b.subscribers;
  }
  deliver(in, ev);
  deliver(subs, ev);
}

inline int onEvent(Listener fn) {
  Bus& b = bus();
  std::lock_guard<std::mutex> l(b.m);
  int id = b.nextId++;
  b.internal[id] = std::move(fn);
  return id;
}
// Abonnement de l'interface : reçoit d'abord l'historique du journal, puis tout en direct.
inline int subscribe(Listener fn, const Value& status) {
  Bus& b = bus();
  SubPtr sub = std::make_shared<Sub>();
  sub->fn = std::move(fn);
  // Le verrou de l'abonné est pris AVANT l'inscription : les événements en direct attendent la fin de l'historique.
  std::lock_guard<std::mutex> sl(sub->m);
  std::deque<Value> hist;
  int id;
  {
    std::lock_guard<std::mutex> l(b.m);
    hist = b.history;
    id = b.nextId++;
    b.subscribers[id] = sub;
  }
  try {
    for (const Value& e : hist) {
      Value ev = Value::object();
      ev.set("type", S("log"));
      for (auto& kv : e.o)
        ev.set(kv.first, kv.second);
      sub->fn(ev);
    }
    Value st = Value::object();
    st.set("type", S("status"));
    for (auto& kv : status.o)
      st.set(kv.first, kv.second);
    sub->fn(st);
  } catch (...) {
  }
  return id;
}
inline void unsubscribe(int id) {
  Bus& b = bus();
  SubPtr sub;
  {
    std::lock_guard<std::mutex> l(b.m);
    auto it = b.subscribers.find(id);
    if (it == b.subscribers.end())
      return;
    sub = it->second;
    b.subscribers.erase(it);
  }
  std::lock_guard<std::mutex> sl(sub->m);  // attend la fin d'un appel en cours
  sub->alive = false;
}

}  // namespace log
}  // namespace vam
