// Transport de test (Linux) : client HTTP/1.1 minimal sur sockets, avec décodage « chunked ».
#include "transport.hpp"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <atomic>
#include <cstring>

namespace {
class PosixTransport : public Transport {
 public:
  explicit PosixTransport(int port) : port_(port) {}

  HttpResponse request(const std::string& method, const std::string& path, const std::string& body, const std::string& token) override {
    HttpResponse r;
    int fd = connectSock();
    if (fd < 0) { r.error = "connexion impossible"; return r; }
    std::string req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port_) + "\r\nConnection: close\r\nX-Requested-With: gestionnaire\r\n";
    if (!token.empty()) req += "X-Session-Token: " + token + "\r\n";
    if (!body.empty() || method == "POST" || method == "PUT") req += "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
    req += "\r\n" + body;
    ::send(fd, req.data(), req.size(), 0);
    std::string raw;
    char buf[8192];
    ssize_t n;
    while ((n = ::recv(fd, buf, sizeof buf, 0)) > 0) raw.append(buf, (size_t)n);
    ::close(fd);
    parse(raw, r);
    return r;
  }

  void stream(const std::string& path, const std::string& token, const std::function<void(const std::string&)>& onData) override {
    if (stop_) return;
    int fd = connectSock();
    if (fd < 0) return;
    fd_ = fd;
    std::string req = "GET " + path + (token.empty() ? "" : (path.find('?') == std::string::npos ? "?token=" : "&token=") + token) + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port_) + "\r\nAccept: text/event-stream\r\n\r\n";
    ::send(fd, req.data(), req.size(), 0);
    std::string buf, out;
    char tmp[4096];
    bool headers = true;
    ssize_t n;
    while (!stop_ && (n = ::recv(fd, tmp, sizeof tmp, 0)) > 0) {
      buf.append(tmp, (size_t)n);
      if (headers) {
        size_t e = buf.find("\r\n\r\n");
        if (e == std::string::npos) continue;
        buf.erase(0, e + 4);
        headers = false;
      }
      // décodage chunked : <taille hex>\r\n<données>\r\n
      for (;;) {
        size_t e = buf.find("\r\n");
        if (e == std::string::npos) break;
        size_t len = std::strtoul(buf.substr(0, e).c_str(), nullptr, 16);
        if (buf.size() < e + 2 + len + 2) break;
        out += buf.substr(e + 2, len);
        buf.erase(0, e + 2 + len + 2);
      }
      size_t nl;
      while ((nl = out.find('\n')) != std::string::npos) {
        std::string line = out.substr(0, nl);
        out.erase(0, nl + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("data: ", 0) == 0) onData(line.substr(6));
      }
    }
    ::close(fd);
    fd_ = -1;
  }
  void resetStream() override { stop_ = false; }
  void stopStream() override {
    stop_ = true;
    int fd = fd_;
    if (fd >= 0) ::shutdown(fd, SHUT_RDWR);
  }

 private:
  int port_;
  std::atomic<bool> stop_{false};
  std::atomic<int> fd_{-1};
  int connectSock() {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port_);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (::connect(fd, (sockaddr*)&a, sizeof a) != 0) { ::close(fd); return -1; }
    return fd;
  }
  static void parse(const std::string& raw, HttpResponse& r) {
    size_t e = raw.find("\r\n\r\n");
    if (e == std::string::npos) { r.error = "réponse invalide"; return; }
    std::string head = raw.substr(0, e);
    r.status = std::atoi(head.c_str() + head.find(' ') + 1);
    std::string body = raw.substr(e + 4);
    std::string lower = head;
    for (auto& c : lower) c = (char)std::tolower((unsigned char)c);
    if (lower.find("transfer-encoding: chunked") != std::string::npos) {
      std::string out;
      size_t p = 0;
      while (p < body.size()) {
        size_t le = body.find("\r\n", p);
        if (le == std::string::npos) break;
        size_t len = std::strtoul(body.substr(p, le - p).c_str(), nullptr, 16);
        if (len == 0) break;
        out += body.substr(le + 2, len);
        p = le + 2 + len + 2;
      }
      body = out;
    }
    r.body = body;
  }
};
}  // namespace

Transport* makeTransport(int port) { return new PosixTransport(port); }
