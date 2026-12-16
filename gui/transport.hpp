// Transport HTTP vers le moteur (127.0.0.1) : WinHTTP sous Windows, sockets POSIX pour les tests Linux.
#pragma once
#include <functional>
#include <string>

struct HttpResponse {
  int status = 0;        // 0 = échec de transport (moteur injoignable...)
  std::string body;
  std::string error;     // message de transport
};

class Transport {
 public:
  virtual ~Transport() {}
  virtual HttpResponse request(const std::string& method, const std::string& path, const std::string& body, const std::string& token) = 0;
  // Flux d'événements (SSE) : onData reçoit chaque ligne « data: ... » ; retourne à la fermeture, à une erreur ou à stopStream().
  virtual void stream(const std::string& path, const std::string& token, const std::function<void(const std::string&)>& onData) = 0;
  virtual void stopStream() = 0;   // sticky : un stream() lancé ensuite retourne aussitôt
  virtual void resetStream() = 0;  // autorise de nouveau stream()
};

Transport* makeTransport(int port);
