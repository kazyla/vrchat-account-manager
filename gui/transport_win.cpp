// Transport WinHTTP vers le moteur local (127.0.0.1). Aucune donnée ne quitte la machine.
#include "transport.hpp"
#include <windows.h>
#include <winhttp.h>
#include <atomic>
#include <mutex>

namespace {

std::wstring wide(const std::string& s) {
  if (s.empty()) return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}

class WinTransport : public Transport {
 public:
  explicit WinTransport(int port) : port_(port) {
    session_ = WinHttpOpen(L"VRCAccountManager-GUI/3.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    // résolution, connexion, envoi, réception (la création du coffre peut durer quelques secondes)
    if (session_) WinHttpSetTimeouts(session_, 5000, 5000, 30000, 180000);
  }
  ~WinTransport() override {
    stopStream();
    if (session_) WinHttpCloseHandle(session_);
  }

  HttpResponse request(const std::string& method, const std::string& path, const std::string& body, const std::string& token) override {
    HttpResponse r;
    if (!session_) { r.error = "WinHTTP indisponible"; return r; }
    HINTERNET con = WinHttpConnect(session_, L"127.0.0.1", (INTERNET_PORT)port_, 0);
    if (!con) { r.error = "connexion impossible"; return r; }
    HINTERNET req = WinHttpOpenRequest(con, wide(method).c_str(), wide(path).c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!req) { WinHttpCloseHandle(con); r.error = "requête impossible"; return r; }
    std::wstring headers = L"X-Requested-With: gestionnaire\r\n";
    if (!token.empty()) headers += L"X-Session-Token: " + wide(token) + L"\r\n";
    if (!body.empty() || method == "POST" || method == "PUT") headers += L"Content-Type: application/json\r\n";
    BOOL ok = WinHttpSendRequest(req, headers.c_str(), (DWORD)-1L, body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0);
    if (ok) ok = WinHttpReceiveResponse(req, nullptr);
    if (!ok) {
      r.error = "le moteur ne répond pas (erreur " + std::to_string(GetLastError()) + ")";
    } else {
      DWORD code = 0, sz = sizeof code;
      WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
      r.status = (int)code;
      for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
        std::string chunk(avail, '\0');
        DWORD got = 0;
        if (!WinHttpReadData(req, &chunk[0], avail, &got) || got == 0) break;
        r.body.append(chunk, 0, got);
      }
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    return r;
  }

  void stream(const std::string& path, const std::string& token, const std::function<void(const std::string&)>& onData) override {
    if (!session_) return;
    HINTERNET con = WinHttpConnect(session_, L"127.0.0.1", (INTERNET_PORT)port_, 0);
    if (!con) return;
    std::string full = path + (path.find('?') == std::string::npos ? "?token=" : "&token=") + token;
    HINTERNET req = WinHttpOpenRequest(con, L"GET", wide(full).c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!req) { WinHttpCloseHandle(con); return; }
    DWORD infinite = 0;  // pas de délai de réception : le flux reste ouvert
    WinHttpSetOption(req, WINHTTP_OPTION_RECEIVE_TIMEOUT, &infinite, sizeof infinite);
    {
      std::lock_guard<std::mutex> lk(m_);
      if (stop_) { WinHttpCloseHandle(req); WinHttpCloseHandle(con); return; }
      streamReq_ = req;
    }
    if (WinHttpSendRequest(req, L"Accept: text/event-stream\r\n", (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
      std::string pending;
      for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
        std::string chunk(avail, '\0');
        DWORD got = 0;
        if (!WinHttpReadData(req, &chunk[0], avail, &got) || got == 0) break;
        pending.append(chunk, 0, got);
        size_t nl;
        while ((nl = pending.find('\n')) != std::string::npos) {
          std::string line = pending.substr(0, nl);
          pending.erase(0, nl + 1);
          if (!line.empty() && line.back() == '\r') line.pop_back();
          if (line.rfind("data: ", 0) == 0) onData(line.substr(6));
        }
      }
    }
    {
      std::lock_guard<std::mutex> lk(m_);
      if (streamReq_) { WinHttpCloseHandle(streamReq_); streamReq_ = nullptr; }
    }
    WinHttpCloseHandle(con);
  }

  void resetStream() override {
    std::lock_guard<std::mutex> lk(m_);
    stop_ = false;
  }

  void stopStream() override {
    std::lock_guard<std::mutex> lk(m_);
    stop_ = true;
    if (streamReq_) {  // fermer la requête débloque la lecture en cours dans l'autre thread
      WinHttpCloseHandle(streamReq_);
      streamReq_ = nullptr;
    }
  }

 private:
  int port_;
  HINTERNET session_ = nullptr;
  HINTERNET streamReq_ = nullptr;
  std::mutex m_;
  std::atomic<bool> stop_{false};
};

}  // namespace

Transport* makeTransport(int port) { return new WinTransport(port); }
