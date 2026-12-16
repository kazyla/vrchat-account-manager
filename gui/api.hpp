// Client de l'API du moteur : appels JSON + modèle de données (comptes, statut).
#pragma once
#include <memory>
#include <mutex>
#include <string>
#include "json.hpp"
#include "transport.hpp"

struct Result {
  bool ok = false;
  int status = 0;
  js::Value data;
  std::string error;
  bool locked() const { return status == 401 || status == 423; }
};

class Api {
 public:
  explicit Api(int port) : tr_(makeTransport(port)) {}

  void setToken(const std::string& t) { std::lock_guard<std::mutex> l(m_); token_ = t; }
  std::string token() { std::lock_guard<std::mutex> l(m_); return token_; }

  Result call(const std::string& method, const std::string& path, const js::Value* body = nullptr) {
    Result r;
    HttpResponse h = tr_->request(method, "/api" + path, body ? body->dump() : (method == "GET" ? "" : "{}"), token());
    r.status = h.status;
    if (h.status == 0) { r.error = h.error.empty() ? "Le moteur ne répond pas." : h.error; return r; }
    bool parsed = false;
    r.data = js::parse(h.body, &parsed);
    r.ok = h.status >= 200 && h.status < 300;
    if (!r.ok) {
      r.error = parsed ? r.data["error"].str() : "";
      if (r.error.empty()) r.error = "Erreur " + std::to_string(h.status);
    }
    return r;
  }
  Result get(const std::string& p) { return call("GET", p); }
  Result post(const std::string& p, const js::Value& b = js::Value::object()) { return call("POST", p, &b); }
  Result put(const std::string& p, const js::Value& b) { return call("PUT", p, &b); }
  Result del(const std::string& p) { return call("DELETE", p); }

  void stream(const std::function<void(const js::Value&)>& onEvent) {
    tr_->stream("/api/events", token(), [&](const std::string& d) {
      bool ok = false;
      js::Value v = js::parse(d, &ok);
      if (ok) onEvent(v);
    });
  }
  void stopStream() { tr_->stopStream(); }
  void resetStream() { tr_->resetStream(); }

 private:
  std::unique_ptr<Transport> tr_;
  std::mutex m_;
  std::string token_;
};
