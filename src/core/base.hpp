// Moteur natif — bases communes : texte UTF-8 / UTF-16, temps, fichiers, base64, aléa, erreurs.
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include "../common/json.hpp"

namespace vam {

using js::Value;
typedef std::vector<uint8_t> Bytes;

// ---------- erreurs ----------
// Erreur « normale » (HTTP 400 côté interface) ; api = true pour une erreur de l'API VRChat (HTTP 422).
struct Error : std::runtime_error {
  int status;
  bool api;
  explicit Error(const std::string& m, int st = 0, bool isApi = false) : std::runtime_error(m), status(st), api(isApi) {}
};
inline Error ApiError(const std::string& m, int status = 0) {
  return Error(m, status, true);
}
// Séquence interrompue (bouton Arrêter, F9, souris…).
struct AbortError : std::runtime_error {
  explicit AbortError(const std::string& m) : std::runtime_error(m) {}
};

// ---------- verrou global des données (coffre, comptes, réglages) ----------
inline std::recursive_mutex& dataMutex() {
  static std::recursive_mutex m;
  return m;
}
typedef std::lock_guard<std::recursive_mutex> DataLock;

// Arrêt du moteur : les threads de fond s'arrêtent d'eux-mêmes.
inline std::atomic<bool>& shuttingDown() {
  static std::atomic<bool> v{false};
  return v;
}

// ---------- texte ----------
inline std::wstring W(const std::string& s) {
  if (s.empty())
    return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}
inline std::string U(const std::wstring& w) {
  if (w.empty())
    return "";
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s((size_t)n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}
inline bool isSpaceW(wchar_t c) {
  return c == L' ' || c == L'\t' || c == L'\n' || c == L'\r' || c == L'\f' || c == L'\v' || c == 0xA0 ||
         c == 0xFEFF || c == 0x2028 || c == 0x2029 || c == 0x3000 || (c >= 0x2000 && c <= 0x200A);
}
// Équivalent de String.prototype.trim() de JavaScript.
inline std::string trim(const std::string& s) {
  std::wstring w = W(s);
  size_t a = 0, b = w.size();
  while (a < b && isSpaceW(w[a]))
    a++;
  while (b > a && isSpaceW(w[b - 1]))
    b--;
  return U(w.substr(a, b - a));
}
// Longueur en unités UTF-16 (comme .length en JavaScript).
inline size_t jsLength(const std::string& s) {
  return W(s).size();
}
// .slice(0, max) en unités UTF-16.
inline std::string jsSlice(const std::string& s, size_t max) {
  std::wstring w = W(s);
  if (w.size() <= max)
    return s;
  w.resize(max);
  if (!w.empty() && w.back() >= 0xD800 && w.back() < 0xDC00)
    w.pop_back();  // ne coupe pas une paire de substitution (JS le ferait, mais le résultat serait invalide)
  return U(w);
}
inline std::string lower(std::string s) {
  for (auto& c : s)
    if (c >= 'A' && c <= 'Z')
      c = (char)(c - 'A' + 'a');
  return s;
}
inline std::string upper(std::string s) {
  for (auto& c : s)
    if (c >= 'a' && c <= 'z')
      c = (char)(c - 'a' + 'A');
  return s;
}
inline void replaceAll(std::string& s, const std::string& from, const std::string& to) {
  if (from.empty())
    return;
  size_t p = 0;
  while ((p = s.find(from, p)) != std::string::npos) {
    s.replace(p, from.size(), to);
    p += to.size();
  }
}
inline std::string fixed2(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.2f", v);
  return b;
}
inline std::string itos(long long v) {
  return std::to_string(v);
}
inline long long jsRound(double v) {  // Math.round
  return (long long)std::floor(v + 0.5);
}
// Valeur « vraie » au sens de JavaScript (Boolean(x)).
inline bool truthy(const Value& v) {
  switch (v.type) {
    case Value::Null:
      return false;
    case Value::Bool:
      return v.b;
    case Value::Number:
      return v.n != 0 && !std::isnan(v.n);
    case Value::String:
      return !v.s.empty();
    default:
      return true;
  }
}
inline Value orNull(const Value& v) {
  return truthy(v) ? v : Value();
}
inline Value S(const std::string& s) {
  return Value::string(s);
}
inline Value N(double n) {
  return Value::number(n);
}
inline Value B(bool b) {
  return Value::boolean(b);
}

// ---------- temps ----------
inline double nowMs() {  // Date.now()
  FILETIME ft;
  GetSystemTimePreciseAsFileTime(&ft);
  ULARGE_INTEGER u;
  u.LowPart = ft.dwLowDateTime;
  u.HighPart = ft.dwHighDateTime;
  return (double)((u.QuadPart - 116444736000000000ULL) / 10000ULL);
}
inline uint64_t tick() {
  return GetTickCount64();
}
// Jours depuis 1970-01-01 (algorithme de H. Hinnant).
inline long long daysFromCivil(long long y, unsigned m, unsigned d) {
  y -= m <= 2;
  const long long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long long)doe - 719468;
}
inline std::string isoTime(double ms) {  // new Date(ms).toISOString()
  long long t = (long long)std::floor(ms);
  long long days = t >= 0 ? t / 86400000 : -((-t + 86399999) / 86400000);
  long long rem = t - days * 86400000;
  long long z = days + 719468;
  const long long era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  long long y = (long long)yoe + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;
  const unsigned m = mp < 10 ? mp + 3 : mp - 9;
  y += m <= 2;
  char b[40];
  std::snprintf(b, sizeof b, "%04lld-%02u-%02uT%02lld:%02lld:%02lld.%03lldZ", y, m, d, rem / 3600000, rem / 60000 % 60,
                rem / 1000 % 60, rem % 1000);
  return b;
}
// Date.parse pour les formats rencontrés : ISO 8601 et dates HTTP / cookies (« Wed, 21 Oct 2026 07:28:00 GMT »).
inline double parseDate(const std::string& raw) {
  std::string s = trim(raw);
  int Y, Mo, D, h = 0, mi = 0, se = 0;
  char tz[16] = "";
  double frac = 0;
  if (s.size() >= 10 && s[4] == '-' && s[7] == '-') {
    if (std::sscanf(s.c_str(), "%4d-%2d-%2d", &Y, &Mo, &D) != 3)
      return NAN;
    size_t p = 10;
    double offset = 0;
    bool local = s.size() > 10;  // ISO avec heure sans fuseau = heure locale (rare ici : traité comme UTC)
    (void)local;
    if (p < s.size() && (s[p] == 'T' || s[p] == ' ')) {
      p++;
      if (std::sscanf(s.c_str() + p, "%2d:%2d", &h, &mi) != 2)
        return NAN;
      p += 5;
      if (p < s.size() && s[p] == ':') {
        if (std::sscanf(s.c_str() + p + 1, "%2d", &se) != 1)
          return NAN;
        p += 3;
        if (p < s.size() && s[p] == '.') {
          size_t q = p + 1;
          double scale = 0.1;
          while (q < s.size() && s[q] >= '0' && s[q] <= '9') {
            frac += (s[q] - '0') * scale;
            scale /= 10;
            q++;
          }
          p = q;
        }
      }
      if (p < s.size()) {
        if (s[p] == 'Z')
          offset = 0;
        else if (s[p] == '+' || s[p] == '-') {
          int oh = 0, om = 0;
          if (std::sscanf(s.c_str() + p + 1, "%2d:%2d", &oh, &om) < 1)
            return NAN;
          offset = (s[p] == '+' ? 1 : -1) * (oh * 60 + om) * 60000.0;
        }
      }
    }
    if (Mo < 1 || Mo > 12 || D < 1 || D > 31)
      return NAN;
    double t = (double)daysFromCivil(Y, (unsigned)Mo, (unsigned)D) * 86400000.0 + h * 3600000.0 + mi * 60000.0 +
               se * 1000.0 + std::floor(frac * 1000 + 0.5);
    return t - offset;
  }
  static const char* months[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
  std::string t = s;
  for (auto& c : t)
    if (c == '-' || c == ',')
      c = ' ';
  char mon[8] = "";
  const char* p = t.c_str();
  // saute le jour de la semaine éventuel
  while (*p == ' ')
    p++;
  if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) {
    while (*p && *p != ' ')
      p++;
  }
  if (std::sscanf(p, "%d %3s %d %d:%d:%d %15s", &D, mon, &Y, &h, &mi, &se, tz) < 6)
    return NAN;
  int m = -1;
  std::string ml = lower(mon);
  for (int i = 0; i < 12; i++)
    if (ml == months[i])
      m = i + 1;
  if (m < 0 || D < 1 || D > 31)
    return NAN;
  if (Y < 100)
    Y += Y < 70 ? 2000 : 1900;
  return (double)daysFromCivil(Y, (unsigned)m, (unsigned)D) * 86400000.0 + h * 3600000.0 + mi * 60000.0 + se * 1000.0;
}

// ---------- fichiers (chemins UTF-16) ----------
inline bool fileExists(const std::wstring& p) {
  DWORD a = GetFileAttributesW(p.c_str());
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
inline void makeDirs(const std::wstring& dir) {
  if (dir.empty())
    return;
  std::wstring cur;
  for (size_t i = 0; i < dir.size(); i++) {
    cur += dir[i];
    if ((dir[i] == L'\\' || dir[i] == L'/') && cur.size() > 3)
      CreateDirectoryW(cur.c_str(), nullptr);
  }
  CreateDirectoryW(dir.c_str(), nullptr);
}
inline bool readFile(const std::wstring& p, std::string& out) {
  HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                         nullptr);
  if (f == INVALID_HANDLE_VALUE)
    return false;
  LARGE_INTEGER sz;
  if (!GetFileSizeEx(f, &sz) || sz.QuadPart > (1LL << 30)) {
    CloseHandle(f);
    return false;
  }
  out.assign((size_t)sz.QuadPart, '\0');
  size_t done = 0;
  while (done < out.size()) {
    DWORD got = 0;
    if (!ReadFile(f, &out[done], (DWORD)std::min<size_t>(out.size() - done, 1 << 24), &got, nullptr) || !got)
      break;
    done += got;
  }
  CloseHandle(f);
  out.resize(done);
  return true;
}
inline bool writeFileRaw(const std::wstring& p, const std::string& data) {
  HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE)
    return false;
  size_t off = 0;
  bool ok = true;
  while (off < data.size()) {
    DWORD w = 0;
    if (!WriteFile(f, data.data() + off, (DWORD)std::min<size_t>(data.size() - off, 1 << 24), &w, nullptr) || !w) {
      ok = false;
      break;
    }
    off += w;
  }
  if (ok)
    FlushFileBuffers(f);
  CloseHandle(f);
  return ok;
}
// Écriture atomique : fichier temporaire puis renommage.
inline void writeFileAtomic(const std::wstring& p, const std::string& data) {
  std::wstring tmp = p + L".tmp";
  if (!writeFileRaw(tmp, data))
    throw Error("Écriture impossible : " + U(p));
  if (!MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(tmp.c_str());
    throw Error("Écriture impossible : " + U(p));
  }
}
inline long long fileStamp(const std::wstring& p) {
  WIN32_FILE_ATTRIBUTE_DATA d;
  if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d))
    return -1;
  return ((long long)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime) ^
         ((long long)d.nFileSizeLow << 1);
}

// ---------- base64 / hexadécimal ----------
inline std::string b64encode(const uint8_t* p, size_t n) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string o;
  o.reserve((n + 2) / 3 * 4);
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? (uint32_t)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
    o += t[v >> 18 & 63];
    o += t[v >> 12 & 63];
    o += i + 1 < n ? t[v >> 6 & 63] : '=';
    o += i + 2 < n ? t[v & 63] : '=';
  }
  return o;
}
inline std::string b64encode(const Bytes& b) {
  return b64encode(b.data(), b.size());
}
inline std::string b64encode(const std::string& s) {
  return b64encode((const uint8_t*)s.data(), s.size());
}
// Décodage tolérant (comme Buffer.from(s, 'base64') : ignore les caractères invalides et le remplissage).
inline Bytes b64decode(const std::string& s) {
  Bytes o;
  uint32_t acc = 0;
  int bits = 0;
  for (unsigned char c : s) {
    int v;
    if (c >= 'A' && c <= 'Z')
      v = c - 'A';
    else if (c >= 'a' && c <= 'z')
      v = c - 'a' + 26;
    else if (c >= '0' && c <= '9')
      v = c - '0' + 52;
    else if (c == '+' || c == '-')
      v = 62;
    else if (c == '/' || c == '_')
      v = 63;
    else if (c == '=')
      break;
    else
      continue;
    acc = acc << 6 | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      o.push_back((uint8_t)(acc >> bits & 0xFF));
    }
  }
  return o;
}
inline std::string hex(const uint8_t* p, size_t n) {
  static const char* d = "0123456789abcdef";
  std::string o;
  for (size_t i = 0; i < n; i++) {
    o += d[p[i] >> 4];
    o += d[p[i] & 15];
  }
  return o;
}

// ---------- aléa cryptographique ----------
inline Bytes randomBytes(size_t n) {
  Bytes b(n);
  if (n && BCryptGenRandom(nullptr, b.data(), (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
    throw Error("Générateur aléatoire indisponible.");
  return b;
}
inline std::string randomHex(size_t n) {
  Bytes b = randomBytes(n);
  return hex(b.data(), b.size());
}
inline std::string randomUUID() {  // crypto.randomUUID() (version 4)
  Bytes b = randomBytes(16);
  b[6] = (uint8_t)((b[6] & 0x0F) | 0x40);
  b[8] = (uint8_t)((b[8] & 0x3F) | 0x80);
  std::string h = hex(b.data(), 16);
  return h.substr(0, 8) + "-" + h.substr(8, 4) + "-" + h.substr(12, 4) + "-" + h.substr(16, 4) + "-" + h.substr(20);
}
inline void wipe(std::string& s) {
  if (!s.empty())
    SecureZeroMemory(&s[0], s.size());
  s.clear();
}
inline void wipe(Bytes& b) {
  if (!b.empty())
    SecureZeroMemory(b.data(), b.size());
  b.clear();
}

// ---------- threads de fond : aucune exception ne doit tuer l'application ----------
inline void spawn(std::function<void()> fn) {
  std::thread([fn] {
    try {
      fn();
    } catch (...) {
    }
  }).detach();
}
// Attente qui s'interrompt à l'arrêt du moteur. Retourne false si le moteur s'arrête.
inline bool idleSleep(uint64_t ms) {
  uint64_t end = tick() + ms;
  while (!shuttingDown()) {
    uint64_t now = tick();
    if (now >= end)
      return true;
    Sleep((DWORD)std::min<uint64_t>(end - now, 200));
  }
  return false;
}

}  // namespace vam
