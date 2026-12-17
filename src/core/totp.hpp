// Moteur natif — codes TOTP (RFC 6238). Les paramètres { secret, period, digits, algorithm } sont stockés chiffrés
// avec le compte, au même format que la version Node.js (bibliothèque otpauth).
#pragma once
#include "crypto.hpp"

namespace vam {
namespace totp {

inline bool base32Decode(const std::string& in, Bytes& out) {
  out.clear();
  uint32_t acc = 0;
  int bits = 0;
  for (char ch : in) {
    char c = ch;
    if (c == '=')
      break;
    if (c >= 'a' && c <= 'z')
      c = (char)(c - 'a' + 'A');
    int v;
    if (c >= 'A' && c <= 'Z')
      v = c - 'A';
    else if (c >= '2' && c <= '7')
      v = c - '2' + 26;
    else
      return false;
    acc = acc << 5 | (uint32_t)v;
    bits += 5;
    if (bits >= 8) {
      bits -= 8;
      out.push_back((uint8_t)(acc >> bits & 0xFF));
    }
  }
  return true;
}
inline std::string base32Encode(const Bytes& b) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
  std::string o;
  uint32_t acc = 0;
  int bits = 0;
  for (uint8_t x : b) {
    acc = acc << 8 | x;
    bits += 8;
    while (bits >= 5) {
      bits -= 5;
      o += t[acc >> bits & 31];
    }
  }
  if (bits > 0)
    o += t[acc << (5 - bits) & 31];
  return o;
}

inline std::string urlDecode(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
      o += (char)std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
      i += 2;
    } else if (s[i] == '+')
      o += ' ';
    else
      o += s[i];
  }
  return o;
}

inline const wchar_t* algId(const std::string& alg) {
  std::string a = upper(alg);
  if (a == "SHA1")
    return BCRYPT_SHA1_ALGORITHM;
  if (a == "SHA256")
    return BCRYPT_SHA256_ALGORITHM;
  if (a == "SHA384")
    return BCRYPT_SHA384_ALGORITHM;
  if (a == "SHA512")
    return BCRYPT_SHA512_ALGORITHM;
  return nullptr;
}

/** Accepte une clé base32 (espaces/tirets tolérés) ou une URL otpauth://totp/... Retourne null si vide. */
inline Value parseInput(const std::string& input) {
  std::string s = trim(input);
  if (s.empty())
    return Value();
  if (lower(s.substr(0, std::min<size_t>(10, s.size()))) == "otpauth://") {
    std::string rest = s.substr(10);
    size_t slash = rest.find('/');
    std::string type = lower(slash == std::string::npos ? rest : rest.substr(0, slash));
    if (type == "hotp")
      throw Error("Seuls les codes TOTP sont pris en charge.");
    if (type != "totp" || slash == std::string::npos)
      throw Error("URL otpauth:// invalide.");
    size_t q = rest.find('?');
    std::map<std::string, std::string> params;
    if (q != std::string::npos) {
      std::string query = rest.substr(q + 1);
      size_t hash = query.find('#');
      if (hash != std::string::npos)
        query.resize(hash);
      size_t a = 0;
      while (a <= query.size()) {
        size_t b = query.find('&', a);
        std::string kv = query.substr(a, b == std::string::npos ? std::string::npos : b - a);
        size_t eq = kv.find('=');
        if (!kv.empty())
          params[lower(urlDecode(kv.substr(0, eq)))] = eq == std::string::npos ? "" : urlDecode(kv.substr(eq + 1));
        if (b == std::string::npos)
          break;
        a = b + 1;
      }
    }
    Bytes key;
    std::string secret = params["secret"];
    secret.erase(std::remove_if(secret.begin(), secret.end(), [](char c) { return c == ' '; }), secret.end());
    if (secret.empty() || !base32Decode(secret, key) || key.empty())
      throw Error("URL otpauth:// invalide.");
    std::string alg = params.count("algorithm") ? upper(params["algorithm"]) : "SHA1";
    if (!algId(alg))
      throw Error("URL otpauth:// invalide.");
    double digits = 6, period = 30;
    if (params.count("digits")) {
      char* e = nullptr;
      digits = std::strtod(params["digits"].c_str(), &e);
      if (!e || *e || digits < 1 || digits > 10 || std::floor(digits) != digits)
        throw Error("URL otpauth:// invalide.");
    }
    if (params.count("period")) {
      char* e = nullptr;
      period = std::strtod(params["period"].c_str(), &e);
      if (!e || *e || period < 1 || std::floor(period) != period)
        throw Error("URL otpauth:// invalide.");
    }
    Value p = Value::object();
    p.set("secret", S(base32Encode(key))).set("period", N(period)).set("digits", N(digits)).set("algorithm", S(alg));
    wipe(key);
    return p;
  }
  std::string clean;
  for (char c : s)
    if (c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\f' && c != '\v' && c != '-')
      clean += c;
  while (!clean.empty() && clean.back() == '=')
    clean.pop_back();
  clean = upper(clean);
  bool okKey = clean.size() >= 16;
  for (char c : clean)
    if (!((c >= 'A' && c <= 'Z') || (c >= '2' && c <= '7')))
      okKey = false;
  if (!okKey)
    throw Error("Clé OTP invalide : base32 attendu (A–Z, 2–7, 16 caractères minimum).");
  Value p = Value::object();
  p.set("secret", S(clean)).set("period", N(30)).set("digits", N(6)).set("algorithm", S("SHA1"));
  return p;
}

struct Code {
  std::string code;
  int remaining;
  int period;
};

inline Code current(const Value& params) {
  int period = (int)params["period"].num(30);
  if (period <= 0)
    period = 30;
  int digits = (int)params["digits"].num(6);
  if (digits <= 0)
    digits = 6;
  std::string alg = params["algorithm"].str("SHA1");
  const wchar_t* id = algId(alg.empty() ? "SHA1" : alg);
  if (!id)
    throw Error("Algorithme TOTP non pris en charge.");
  Bytes key;
  if (!base32Decode(params["secret"].str(), key))
    throw Error("Clé OTP invalide.");
  long long secs = (long long)std::floor(nowMs() / 1000);
  uint64_t counter = (uint64_t)(secs / period);
  uint8_t msg[8];
  for (int i = 7; i >= 0; i--) {
    msg[i] = (uint8_t)(counter & 0xFF);
    counter >>= 8;
  }
  Bytes h = crypto::hmac(id, key.data(), key.size(), msg, 8);
  wipe(key);
  int off = h.back() & 0x0F;
  uint64_t bin = ((uint64_t)(h[(size_t)off] & 0x7F) << 24) | ((uint64_t)h[(size_t)off + 1] << 16) |
                 ((uint64_t)h[(size_t)off + 2] << 8) | h[(size_t)off + 3];
  uint64_t mod = 1;
  for (int i = 0; i < digits; i++)
    mod *= 10;
  std::string c = std::to_string(bin % mod);
  while ((int)c.size() < digits)
    c = "0" + c;
  return {c, (int)(period - secs % period), period};
}

/**
 * Code généré « au dernier moment » : s'il reste moins de minRemaining secondes, on attend le code suivant.
 * Le même code ne sert qu'une fois (VRChat refuse un code TOTP déjà utilisé).
 */
inline Code fresh(const Value& params, int minRemaining, std::function<void(int)> onWait,
                  std::function<void(int)> sleepFn) {
  static std::mutex m;
  static std::map<std::string, std::string> lastUsed;
  std::string secret = params["secret"].str();
  Code c = current(params);
  bool reused;
  {
    std::lock_guard<std::mutex> l(m);
    reused = lastUsed.count(secret) && lastUsed[secret] == c.code;
  }
  if (c.remaining < minRemaining || reused) {
    if (onWait)
      onWait(c.remaining);
    if (sleepFn)
      sleepFn((c.remaining + 1) * 1000);
    else
      Sleep((DWORD)(c.remaining + 1) * 1000);
    c = current(params);
  }
  std::lock_guard<std::mutex> l(m);
  lastUsed[secret] = c.code;
  return c;
}

}  // namespace totp
}  // namespace vam
