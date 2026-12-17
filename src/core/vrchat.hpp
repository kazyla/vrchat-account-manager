// Moteur natif — client minimal de l'API VRChat (https://api.vrchat.cloud/api/1), en WinHTTP.
//  - User-Agent identifiable, exigé par VRChat.
//  - Cookies « auth » / « twoFactorAuth » conservés par compte, puis chiffrés dans le coffre (même format qu'avant).
//  - Toutes les requêtes passent par une file qui impose un délai minimal entre deux appels.
//  - AUCUNE boucle de nouvelle tentative ; deux connexions complètes d'un même compte sont espacées d'au moins 30 s.
#pragma once
#include <winhttp.h>
#include "accounts.hpp"
#include "log.hpp"

namespace vam {

// ---------- coffre de cookies minimal (relit aussi l'ancien format tough-cookie) ----------
struct Cookie {
  std::string key, value, domain, path;
  bool secure = false;
  double expires = INFINITY;
};
struct CookieJar {
  std::vector<Cookie> cookies;
  std::string accountId;

  static double jsNumber(const Value& v) {
    if (v.type == Value::Number)
      return v.n;
    if (v.type == Value::Null)
      return 0;
    if (v.type == Value::Bool)
      return v.b ? 1 : 0;
    if (v.type == Value::String) {
      std::string t = trim(v.s);
      if (t.empty())
        return 0;
      if (t == "Infinity")
        return INFINITY;
      if (t == "-Infinity")
        return -INFINITY;
      char* e = nullptr;
      double d = std::strtod(t.c_str(), &e);
      return (e && !*e) ? d : NAN;
    }
    return NAN;  // champ absent (undefined)
  }

  static bool deserialize(const std::string& json, CookieJar& jar) {
    bool ok = false;
    Value data = js::parse(json, &ok);
    if (!ok)
      return false;
    jar.cookies.clear();
    for (const Value& c : data["cookies"].a) {
      if (!c.isObject() || !truthy(c["key"]))
        continue;
      Cookie k;
      k.key = c["key"].str();
      k.value = c["value"].isNull() ? "" : c["value"].str();
      k.domain = truthy(c["domain"]) ? c["domain"].str() : "";
      k.path = truthy(c["path"]) ? c["path"].str() : "/";
      k.secure = truthy(c["secure"]);
      k.expires = INFINITY;
      if (truthy(c["expires"]) && c["expires"].str() != "Infinity") {
        double t = parseDate(c["expires"].str());
        k.expires = std::isfinite(t) ? t : INFINITY;
      } else if (c.has("maxAge") && std::isfinite(jsNumber(c["maxAge"]))) {
        k.expires = nowMs() + jsNumber(c["maxAge"]) * 1000;  // ancien format : durée sans date de création connue
      }
      jar.cookies.push_back(k);
    }
    return true;
  }

  std::string serialize() const {
    Value list = Value::array();
    for (const Cookie& c : cookies) {
      Value o = Value::object();
      o.set("key", S(c.key))
          .set("value", S(c.value))
          .set("domain", S(c.domain))
          .set("path", S(c.path))
          .set("secure", B(c.secure))
          .set("expires", S(std::isfinite(c.expires) ? isoTime(c.expires) : "Infinity"));
      list.push(o);
    }
    Value out = Value::object();
    out.set("version", S("mini-1")).set("cookies", list);
    return out.dump();
  }

  void setCookie(const std::string& header, const std::string& host) {
    std::vector<std::string> parts;
    size_t a = 0;
    for (;;) {
      size_t b = header.find(';', a);
      parts.push_back(trim(header.substr(a, b == std::string::npos ? std::string::npos : b - a)));
      if (b == std::string::npos)
        break;
      a = b + 1;
    }
    size_t eq = parts[0].find('=');
    if (eq == std::string::npos || eq < 1)
      return;
    Cookie c;
    c.key = parts[0].substr(0, eq);
    c.value = parts[0].substr(eq + 1);
    c.domain = host;
    c.path = "/";
    bool hasMaxAge = false;
    double maxAge = 0;
    for (size_t i = 1; i < parts.size(); i++) {
      std::string attr = parts[i];
      size_t e = attr.find('=');
      std::string name = lower(trim(attr.substr(0, e)));
      std::string val = e == std::string::npos ? "" : trim(attr.substr(e + 1));
      if (name == "path" && !val.empty() && val[0] == '/')
        c.path = val;
      else if (name == "secure")
        c.secure = true;
      else if (name == "max-age") {
        bool digits = !val.empty();
        for (size_t k = 0; k < val.size(); k++)
          if (!(isdigit((unsigned char)val[k]) || (k == 0 && val[k] == '-')))
            digits = false;
        if (digits && !(val.size() == 1 && val[0] == '-')) {
          hasMaxAge = true;
          maxAge = std::strtod(val.c_str(), nullptr);
        }
      } else if (name == "expires") {
        double t = parseDate(val);
        if (std::isfinite(t))
          c.expires = t;
      }
    }
    if (hasMaxAge)
      c.expires = nowMs() + maxAge * 1000;  // Max-Age l'emporte sur Expires
    cookies.erase(std::remove_if(cookies.begin(), cookies.end(),
                                 [&](const Cookie& x) {
                                   return x.key == c.key && x.domain == c.domain && x.path == c.path;
                                 }),
                  cookies.end());
    if (!c.value.empty() && c.expires > nowMs())
      cookies.push_back(c);
  }

  std::string cookieString(const std::string& host, const std::string& path) {
    double now = nowMs();
    cookies.erase(std::remove_if(cookies.begin(), cookies.end(), [&](const Cookie& c) { return !(c.expires > now); }),
                  cookies.end());
    std::string out;
    for (const Cookie& c : cookies) {
      if (!c.domain.empty() && c.domain != host)
        continue;
      if (path.compare(0, c.path.size(), c.path) != 0)
        continue;
      if (!out.empty())
        out += "; ";
      out += c.key + "=" + c.value;
    }
    return out;
  }
};

namespace vrchat {

static const char* const kHost = "api.vrchat.cloud";
static const char* const kBase = "/api/1";
static const double kLoginCooldownMs = 30000;

// --- File d'attente : délai minimal entre deux requêtes ---
inline void throttle() {
  static std::mutex m;
  static double last = 0;
  std::lock_guard<std::mutex> l(m);
  double wait = last + config::num(config::get(), "apiMinIntervalMs") - nowMs();
  if (wait > 0)
    Sleep((DWORD)wait);
  last = nowMs();
}

/** Message d'erreur lisible (en français quand c'est possible) à partir de la réponse VRChat. */
inline std::string explain(int status, const Value& json, const std::string& text) {
  std::string raw;
  if (json["error"]["message"].isString())
    raw = json["error"]["message"].s;
  else if (json.isString())
    raw = json.s;
  while (!raw.empty() && raw[0] == '"')
    raw.erase(0, 1);
  while (!raw.empty() && raw.back() == '"')
    raw.pop_back();
  raw = trim(raw);
  std::string low = lower(raw);
  auto has = [&](const char* w) { return low.find(w) != std::string::npos; };
  std::string fr;
  if (status == 429)
    fr = "Trop de requêtes (429) : VRChat limite le débit. Patientez quelques minutes avant de réessayer.";
  else if (has("invalid username/email or password"))
    fr = "Identifiant ou mot de passe refusé par VRChat.";
  else if (has("already") && (has("name") || has("display")))
    fr = "Ce pseudo est déjà pris.";
  else if (has("too soon") || has("cooldown") || has("days") || has("can only change"))
    fr = "Délai minimum non écoulé depuis le dernier changement de pseudo.";
  else if (status == 401)
    fr = "Session refusée (401) : reconnexion nécessaire.";
  else if (status == 403)
    fr = "Action refusée par VRChat (403).";
  std::string base = !fr.empty()    ? fr
                     : !raw.empty() ? raw
                     : !text.empty() ? jsSlice(text, 200)
                                     : "Erreur HTTP " + itos(status);
  return (!raw.empty() && !fr.empty() && raw != fr) ? base + " (VRChat : « " + raw + " »)" : base;
}

inline bool looksLikeEmail(const std::string& u) {
  if (u.empty() || u.size() > 120)
    return false;
  for (unsigned char c : u)
    if (c < 0x21 || c > 0x7E)
      return false;
  for (size_t i = 1; i < u.size(); i++) {
    if (u[i] != '@')
      continue;
    for (size_t j = i + 2; j + 1 < u.size(); j++)
      if (u[j] == '.')
        return true;
  }
  return false;
}
/** User-Agent identifiable : l'e-mail du compte s'il en est un, sinon celui des réglages. */
inline std::string userAgentFor(const std::string& accountId) {
  std::string user;
  if (!accountId.empty()) {
    try {
      DataLock l(dataMutex());
      const Value& a = accounts::find(accountId);
      if (a["username"].isString())
        user = trim(a["username"].s);
    } catch (...) {
      /* compte supprimé ou coffre verrouillé : User-Agent des réglages */
    }
  }
  if (looksLikeEmail(user))
    return "VRCAccountManager/3.1 (" + user + ")";
  return config::str(config::get(), "userAgent");
}

inline std::string encodeURIComponent(const std::string& s) {
  static const char* hexd = "0123456789ABCDEF";
  std::string o;
  for (unsigned char c : s) {
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '!' || c == '~' || c == '*' || c == '\'' || c == '(' ||
        c == ')')
      o += (char)c;
    else {
      o += '%';
      o += hexd[c >> 4];
      o += hexd[c & 15];
    }
  }
  return o;
}

inline HINTERNET session() {
  static HINTERNET h = [] {
    HINTERNET s = WinHttpOpen(L"VRCAccountManager/3.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s)  // Windows < 8.1 : proxy par défaut
      s = WinHttpOpen(L"VRCAccountManager/3.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                      WINHTTP_NO_PROXY_BYPASS, 0);
    if (s) {
      DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
      protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
      if (!WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof protocols)) {
        protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof protocols);
      }
    }
    return s;
  }();
  return h;
}

struct Basic {
  std::string username, password;
};

/** Requête vers l'API. Retourne le JSON de la réponse (null si ce n'est pas du JSON) ; lève ApiError sinon. */
inline Value request(CookieJar& jar, const std::string& method, const std::string& path, const Basic* basic = nullptr,
                     const Value* body = nullptr) {
  throttle();
  std::string fullPath = std::string(kBase) + path;
  std::string headers = "User-Agent: " + userAgentFor(jar.accountId) + "\r\nAccept: application/json\r\n";
  std::string cookie = jar.cookieString(kHost, fullPath);
  if (!cookie.empty())
    headers += "Cookie: " + cookie + "\r\n";
  if (basic) {
    std::string token = encodeURIComponent(basic->username) + ":" + encodeURIComponent(basic->password);
    headers += "Authorization: Basic " + b64encode(token) + "\r\n";
    wipe(token);
  }
  std::string payload;
  if (body) {
    headers += "Content-Type: application/json\r\n";
    payload = body->dump();
  }
  auto fail = [](DWORD code) {
    return ApiError("Impossible de joindre l'API VRChat : " +
                    std::string(code == ERROR_WINHTTP_TIMEOUT               ? "délai dépassé"
                                : code == ERROR_WINHTTP_NAME_NOT_RESOLVED   ? "ENOTFOUND"
                                : code == ERROR_WINHTTP_CANNOT_CONNECT      ? "ECONNREFUSED"
                                : code == ERROR_WINHTTP_CONNECTION_ERROR    ? "ECONNRESET"
                                : code == ERROR_WINHTTP_SECURE_FAILURE      ? "erreur TLS"
                                                                            : "erreur " + std::to_string(code)));
  };
  HINTERNET s = session();
  if (!s)
    throw fail(GetLastError());
  HINTERNET con = WinHttpConnect(s, W(kHost).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
  if (!con)
    throw fail(GetLastError());
  HINTERNET req = WinHttpOpenRequest(con, W(method).c_str(), W(fullPath).c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
  if (!req) {
    DWORD e = GetLastError();
    WinHttpCloseHandle(con);
    throw fail(e);
  }
  DWORD features = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS;  // cookies gérés ici ; redirect: 'manual'
  WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &features, sizeof features);
  WinHttpSetTimeouts(req, 20000, 20000, 20000, 20000);
  std::wstring wh = W(headers);
  BOOL ok = WinHttpSendRequest(req, wh.c_str(), (DWORD)-1L, payload.empty() ? WINHTTP_NO_REQUEST_DATA : &payload[0],
                               (DWORD)payload.size(), (DWORD)payload.size(), 0);
  SecureZeroMemory(&wh[0], wh.size() * sizeof(wchar_t));
  wipe(headers);
  if (ok)
    ok = WinHttpReceiveResponse(req, nullptr);
  if (!ok) {
    DWORD e = GetLastError();
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    throw fail(e);
  }
  DWORD status = 0, sz = sizeof status;
  WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status,
                      &sz, WINHTTP_NO_HEADER_INDEX);
  for (DWORD index = 0;;) {
    DWORD len = 0;
    DWORD before = index;
    WinHttpQueryHeaders(req, WINHTTP_QUERY_SET_COOKIE, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &len, &index);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || len == 0)
      break;
    std::wstring buf(len / sizeof(wchar_t) + 1, L'\0');
    index = before;
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_SET_COOKIE, WINHTTP_HEADER_NAME_BY_INDEX, &buf[0], &len, &index))
      break;
    buf.resize(len / sizeof(wchar_t));
    try {
      jar.setCookie(U(buf), kHost);
    } catch (...) {
      /* cookie invalide ignoré */
    }
    if (index == before)
      break;
  }
  std::string text;
  for (;;) {
    DWORD avail = 0;
    if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0)
      break;
    std::string chunk(avail, '\0');
    DWORD got = 0;
    if (!WinHttpReadData(req, &chunk[0], avail, &got) || got == 0)
      break;
    text.append(chunk, 0, got);
  }
  WinHttpCloseHandle(req);
  WinHttpCloseHandle(con);
  bool okJson = false;
  Value json = js::parse(text, &okJson);
  if (!okJson)
    json = Value();
  if (status < 200 || status > 299)
    throw ApiError(explain((int)status, json, text), (int)status);
  return json;
}

// --- Sessions par compte ---
struct SessionState {
  std::mutex m;
  std::map<std::string, CookieJar> pending;  // en attente du code e-mail
  std::map<std::string, double> lastLoginAttempt;
};
inline SessionState& ss() {
  static SessionState s;
  return s;
}

inline bool loadJar(const std::string& id, CookieJar& jar) {
  std::string json = accounts::getSession(id);
  if (json.empty())
    return false;
  bool ok = CookieJar::deserialize(json, jar);
  wipe(json);
  jar.accountId = id;
  return ok;
}
inline void saveJar(const std::string& id, const CookieJar& jar) {
  std::string s = jar.serialize();
  accounts::setSession(id, s);
  wipe(s);
  accounts::setMeta(id, Value::object().set("sessionAt", N(nowMs())));
}
inline Value userMeta(const Value& u) {
  return Value::object().set("userId", u["id"]).set("displayName", u["displayName"]);
}
inline Value userBrief(const Value& u) {
  return Value::object().set("id", u["id"]).set("displayName", u["displayName"]);
}

inline Value finalize(const std::string& id, CookieJar& jar) {
  Value user = request(jar, "GET", "/auth/user");
  if (!truthy(user["id"]) || truthy(user["requiresTwoFactorAuth"]))
    throw ApiError("Connexion incomplète : double authentification non validée.");
  saveJar(id, jar);
  accounts::setMeta(id, userMeta(user));
  {
    std::lock_guard<std::mutex> l(ss().m);
    ss().pending.erase(id);
  }
  return Value::object().set("status", S("ok")).set("user", userBrief(user));
}

/** Méthode de double authentification exigée, d'après la réponse de VRChat. */
inline std::string methodOf(const Value& need) {
  if (!need.isArray())
    return "none";
  bool totp = false, email = false;
  for (const Value& v : need.a) {
    if (v.str() == "totp")
      totp = true;
    if (v.str() == "emailOtp")
      email = true;
  }
  if (totp)
    return "totp";  // application d'authentification (« otp » = codes de secours)
  if (email)
    return "emailOtp";
  return "other";
}

inline void checkCooldown(const std::string& id, const char* what) {
  std::lock_guard<std::mutex> l(ss().m);
  double since = nowMs() - (ss().lastLoginAttempt.count(id) ? ss().lastLoginAttempt[id] : 0);
  if (since < kLoginCooldownMs)
    throw ApiError("Patientez " + itos((long long)std::ceil((kLoginCooldownMs - since) / 1000)) + " s avant " + what +
                   ".");
  ss().lastLoginAttempt[id] = nowMs();
}

/**
 * Vérifie quelle double authentification VRChat exige pour ce compte, SANS terminer la connexion.
 * Attention : pour un compte à code par e-mail, VRChat envoie un e-mail à cette occasion.
 */
inline Value probe2fa(const std::string& id) {
  checkCooldown(id, "une nouvelle vérification");
  Value acc = accounts::raw(id);
  CookieJar jar;
  jar.accountId = id;
  Basic basic{acc["username"].str(), accounts::getPassword(id)};
  Value first;
  try {
    first = request(jar, "GET", "/auth/user", &basic);
  } catch (...) {
    wipe(basic.password);
    throw;
  }
  wipe(basic.password);
  std::string method = methodOf(first["requiresTwoFactorAuth"]);
  accounts::setMeta(id, Value::object().set("twoFactor", Value::object().set("method", S(method)).set("at", N(nowMs()))));
  if (method == "none" && truthy(first["id"])) {
    // Pas de 2FA : la connexion est déjà complète, on en profite pour enregistrer la session.
    saveJar(id, jar);
    accounts::setMeta(id, userMeta(first));
  }
  return Value::object().set("method", S(method)).set("hasKey", B(truthy(acc["totp"])));
}

/**
 * Connexion à l'API. Réutilise la session enregistrée si elle est encore valide ; sinon connexion complète (une seule
 * tentative). Retourne { status: 'ok', user } ou { status: 'needEmailCode' }.
 */
inline Value login(const std::string& id) {
  CookieJar stored;
  if (loadJar(id, stored)) {
    try {
      Value u = request(stored, "GET", "/auth/user");
      if (truthy(u["id"]) && !truthy(u["requiresTwoFactorAuth"])) {
        saveJar(id, stored);
        accounts::setMeta(id, userMeta(u));
        return Value::object().set("status", S("ok")).set("user", userBrief(u)).set("reused", B(true));
      }
    } catch (const Error& e) {
      if (e.status != 401)
        throw;  // 401 = session expirée → connexion complète ci-dessous
    }
  }
  checkCooldown(id, "une nouvelle tentative de connexion");
  Value acc = accounts::raw(id);
  CookieJar jar;
  jar.accountId = id;
  log::info("API : connexion du compte « " + acc["nickname"].str() + " »…");
  Basic basic{acc["username"].str(), accounts::getPassword(id)};
  Value first;
  try {
    first = request(jar, "GET", "/auth/user", &basic);
  } catch (...) {
    wipe(basic.password);
    throw;
  }
  wipe(basic.password);
  const Value& need = first["requiresTwoFactorAuth"];
  accounts::setMeta(
      id, Value::object().set("twoFactor", Value::object().set("method", S(methodOf(need))).set("at", N(nowMs()))));
  if (need.isArray()) {
    std::string m = methodOf(need);
    if (m == "totp") {
      Value params = accounts::getTotpParams(id);
      if (params.isNull())
        throw ApiError("Ce compte demande un code TOTP mais aucune clé OTP n'est enregistrée.");
      totp::Code c = totp::fresh(params, (int)config::num(config::get(), "totpMinRemainingSec"), nullptr, nullptr);
      log::addSecret(c.code);
      Value b = Value::object().set("code", S(c.code));
      request(jar, "POST", "/auth/twofactorauth/totp/verify", nullptr, &b);
    } else if (m == "emailOtp") {
      {
        std::lock_guard<std::mutex> l(ss().m);
        ss().pending[id] = jar;
      }
      log::info("API : un code de vérification a été envoyé par e-mail.");
      return Value::object().set("status", S("needEmailCode"));
    } else {
      std::string list;
      for (const Value& v : need.a)
        list += (list.empty() ? "" : ", ") + v.str();
      throw ApiError("Méthode de double authentification non prise en charge : " + list + ".");
    }
  }
  return finalize(id, jar);
}

inline Value submitEmailCode(const std::string& id, const Value& code) {
  CookieJar jar;
  {
    std::lock_guard<std::mutex> l(ss().m);
    auto it = ss().pending.find(id);
    if (it == ss().pending.end())
      throw ApiError("Aucune connexion en attente de code e-mail : relancez la connexion.");
    jar = it->second;
  }
  std::string clean;
  for (char c : (code.isNull() ? std::string() : code.str()))
    if (!isSpaceW((wchar_t)(unsigned char)c))
      clean += c;
  bool six = clean.size() == 6;
  for (char c : clean)
    if (c < '0' || c > '9')
      six = false;
  if (!six)
    throw ApiError("Le code doit contenir 6 chiffres.");
  Value b = Value::object().set("code", S(clean));
  request(jar, "POST", "/auth/twofactorauth/emailotp/verify", nullptr, &b);
  {
    std::lock_guard<std::mutex> l(ss().m);
    ss().pending[id] = jar;  // cookies mis à jour par la vérification
  }
  return finalize(id, jar);
}

/** Change le pseudo (displayName). Une seule tentative, plus une seule relance si VRChat réclame le mot de passe. */
inline Value changeDisplayName(const std::string& id, const Value& newName) {
  std::string name = trim(newName.isNull() ? "" : newName.str());
  size_t len = jsLength(name);
  if (len < 3 || len > 30)
    throw ApiError("Le pseudo doit contenir entre 3 et 30 caractères.");
  Value session = login(id);
  if (session["status"].str() != "ok")
    return session;  // code e-mail requis
  CookieJar jar;
  if (!loadJar(id, jar))
    throw ApiError("Session introuvable, reconnectez-vous.");
  std::string userId = session["user"]["id"].str();
  std::string path = "/users/" + encodeURIComponent(userId);
  Value updated;
  try {
    Value b = Value::object().set("displayName", S(name));
    updated = request(jar, "PUT", path, nullptr, &b);
  } catch (const Error& e) {
    std::string m = lower(e.what());
    bool wantsPassword = (e.status == 400 || e.status == 401 || e.status == 403) &&
                         (m.find("password") != std::string::npos || m.find("mot de passe") != std::string::npos);
    if (!wantsPassword)
      throw;
    log::info("API : VRChat demande le mot de passe actuel, nouvelle tentative (unique).");
    std::string pw = accounts::getPassword(id);
    Value b = Value::object().set("displayName", S(name)).set("currentPassword", S(pw));
    wipe(pw);
    updated = request(jar, "PUT", path, nullptr, &b);
  }
  saveJar(id, jar);
  std::string dn = truthy(updated["displayName"]) ? updated["displayName"].str() : name;
  accounts::setMeta(id, Value::object().set("displayName", S(dn)));
  return Value::object().set("status", S("ok")).set("displayName", S(dn));
}

/**
 * VRChat ne remplit plus toujours le champ « state » de GET /auth/user ; on le complète avec les champs de
 * localisation : un identifiant de monde « wrld_… » (ou un voyage « traveling ») signifie que le client est en jeu.
 */
inline std::string effectiveState(const Value& u) {
  std::string state = u["state"].isString() ? u["state"].s : "unknown";
  if (state == "online")
    return "online";
  auto inWorld = [](const Value& v) {
    if (!v.isString())
      return false;
    const std::string& s = v.s;
    return s.compare(0, 5, "wrld_") == 0 || s == "traveling" || s.compare(0, 10, "traveling:") == 0;
  };
  const Value& pr = u["presence"];
  if (inWorld(u["location"]) || inWorld(u["worldId"]) ||
      (pr.isObject() && (inWorld(pr["world"]) || inWorld(pr["travelingToWorld"]) || inWorld(pr["instance"]))))
    return "online";
  return state;
}

/**
 * État de présence du compte (GET /auth/user avec la session enregistrée) : « online » = dans le jeu, « active » =
 * session web/API seulement, « offline ». Sans allowLogin, jamais de connexion complète (surveillance).
 * Retourne { api: 'ok'|'nosession'|'expired'|'needEmailCode', userState, displayName }.
 */
inline Value status(const std::string& id, bool allowLogin) {
  CookieJar jar;
  if (!loadJar(id, jar)) {
    if (!allowLogin)
      return Value::object().set("api", S("nosession"));
    Value r = login(id);
    if (r["status"].str() != "ok")
      return Value::object().set("api", S("needEmailCode"));
    loadJar(id, jar);
  }
  Value u;
  try {
    u = request(jar, "GET", "/auth/user");
  } catch (const Error& e) {
    if (e.status != 401)
      throw;
    if (!allowLogin)
      return Value::object().set("api", S("expired"));
    Value r = login(id);  // session expirée : une seule connexion complète
    if (r["status"].str() != "ok")
      return Value::object().set("api", S("needEmailCode"));
    jar = CookieJar();
    loadJar(id, jar);
    u = request(jar, "GET", "/auth/user");
  }
  if (!truthy(u["id"]) || truthy(u["requiresTwoFactorAuth"]))
    return Value::object().set("api", S("expired"));
  saveJar(id, jar);
  accounts::setMeta(id, userMeta(u));
  const Value& pr = u["presence"].isObject() ? u["presence"] : Value::none();
  auto shortv = [](const Value& v) -> std::string {
    if (v.isString())
      return jsSlice(v.s, 40);
    if (v.isNull() && v.type == Value::Null)
      return "-";
    return config::toString(v);
  };
  std::string debug = "state=" + shortv(u["state"]) + "; location=" + shortv(u["location"]) +
                      "; presence.world=" + shortv(pr["world"]) + "; presence.instance=" + shortv(pr["instance"]) +
                      "; presence.status=" + shortv(pr["status"]) + "; status=" + shortv(u["status"]) +
                      "; last_platform=" + shortv(u["last_platform"]) + "; platform=" + shortv(u["platform"]) +
                      "; last_activity=" + shortv(u["last_activity"]);
  return Value::object()
      .set("api", S("ok"))
      .set("userState", S(effectiveState(u)))
      .set("displayName", u["displayName"])
      .set("debug", S(debug));
}

}  // namespace vrchat
}  // namespace vam
