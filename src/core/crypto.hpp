// Moteur natif — cryptographie (API BCrypt de Windows) : HMAC, PBKDF2, scrypt, HKDF, AES-256-GCM.
// Les paramètres et formats sont identiques à ceux de Node.js (crypto) : un coffre existant reste lisible.
#pragma once
#include "base.hpp"

#ifndef STATUS_AUTH_TAG_MISMATCH
#define STATUS_AUTH_TAG_MISMATCH ((NTSTATUS)0xC000A002L)
#endif

namespace vam {
namespace crypto {

// Fournisseurs d'algorithmes ouverts une seule fois (utilisables depuis plusieurs threads).
inline BCRYPT_ALG_HANDLE hmacProvider(const wchar_t* alg) {
  static std::mutex m;
  static std::map<std::wstring, BCRYPT_ALG_HANDLE> cache;
  std::lock_guard<std::mutex> l(m);
  auto it = cache.find(alg);
  if (it != cache.end())
    return it->second;
  BCRYPT_ALG_HANDLE h = nullptr;
  if (BCryptOpenAlgorithmProvider(&h, alg, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0)
    throw Error("Algorithme cryptographique indisponible.");
  cache[alg] = h;
  return h;
}

inline Bytes hmac(const wchar_t* alg, const uint8_t* key, size_t keyLen, const uint8_t* data, size_t len) {
  BCRYPT_ALG_HANDLE a = hmacProvider(alg);
  DWORD hashLen = 0, got = 0;
  BCryptGetProperty(a, BCRYPT_HASH_LENGTH, (PUCHAR)&hashLen, sizeof hashLen, &got, 0);
  BCRYPT_HASH_HANDLE h = nullptr;
  static const uint8_t empty = 0;
  if (BCryptCreateHash(a, &h, nullptr, 0, (PUCHAR)(keyLen ? key : &empty), (ULONG)keyLen, 0) != 0)
    throw Error("HMAC indisponible.");
  Bytes out(hashLen);
  BCryptHashData(h, (PUCHAR)(len ? data : &empty), (ULONG)len, 0);
  BCryptFinishHash(h, out.data(), hashLen, 0);
  BCryptDestroyHash(h);
  return out;
}
inline Bytes hmacSha256(const Bytes& key, const Bytes& data) {
  return hmac(BCRYPT_SHA256_ALGORITHM, key.data(), key.size(), data.data(), data.size());
}

inline Bytes pbkdf2Sha256(const uint8_t* pwd, size_t pwdLen, const uint8_t* salt, size_t saltLen, ULONGLONG iter,
                          size_t dkLen) {
  Bytes out(dkLen);
  static const uint8_t empty = 0;
  if (BCryptDeriveKeyPBKDF2(hmacProvider(BCRYPT_SHA256_ALGORITHM), (PUCHAR)(pwdLen ? pwd : &empty), (ULONG)pwdLen,
                            (PUCHAR)(saltLen ? salt : &empty), (ULONG)saltLen, iter, out.data(), (ULONG)dkLen,
                            0) != 0)
    throw Error("PBKDF2 indisponible.");
  return out;
}

// ---------- scrypt (RFC 7914) ----------
inline uint32_t rotl(uint32_t a, int b) {
  return (a << b) | (a >> (32 - b));
}
inline void salsa20_8(uint32_t B[16]) {
  uint32_t x[16];
  memcpy(x, B, 64);
  for (int i = 0; i < 8; i += 2) {
    x[4] ^= rotl(x[0] + x[12], 7);
    x[8] ^= rotl(x[4] + x[0], 9);
    x[12] ^= rotl(x[8] + x[4], 13);
    x[0] ^= rotl(x[12] + x[8], 18);
    x[9] ^= rotl(x[5] + x[1], 7);
    x[13] ^= rotl(x[9] + x[5], 9);
    x[1] ^= rotl(x[13] + x[9], 13);
    x[5] ^= rotl(x[1] + x[13], 18);
    x[14] ^= rotl(x[10] + x[6], 7);
    x[2] ^= rotl(x[14] + x[10], 9);
    x[6] ^= rotl(x[2] + x[14], 13);
    x[10] ^= rotl(x[6] + x[2], 18);
    x[3] ^= rotl(x[15] + x[11], 7);
    x[7] ^= rotl(x[3] + x[15], 9);
    x[11] ^= rotl(x[7] + x[3], 13);
    x[15] ^= rotl(x[11] + x[7], 18);
    x[1] ^= rotl(x[0] + x[3], 7);
    x[2] ^= rotl(x[1] + x[0], 9);
    x[3] ^= rotl(x[2] + x[1], 13);
    x[0] ^= rotl(x[3] + x[2], 18);
    x[6] ^= rotl(x[5] + x[4], 7);
    x[7] ^= rotl(x[6] + x[5], 9);
    x[4] ^= rotl(x[7] + x[6], 13);
    x[5] ^= rotl(x[4] + x[7], 18);
    x[11] ^= rotl(x[10] + x[9], 7);
    x[8] ^= rotl(x[11] + x[10], 9);
    x[9] ^= rotl(x[8] + x[11], 13);
    x[10] ^= rotl(x[9] + x[8], 18);
    x[12] ^= rotl(x[15] + x[14], 7);
    x[13] ^= rotl(x[12] + x[15], 9);
    x[14] ^= rotl(x[13] + x[12], 13);
    x[15] ^= rotl(x[14] + x[13], 18);
  }
  for (int i = 0; i < 16; i++)
    B[i] += x[i];
}
// BlockMix : B (2r blocs de 16 mots) -> Y, avec X de travail.
inline void blockMix(const uint32_t* B, uint32_t* Y, uint32_t r) {
  uint32_t X[16];
  memcpy(X, &B[(2 * r - 1) * 16], 64);
  for (uint32_t i = 0; i < 2 * r; i++) {
    for (int k = 0; k < 16; k++)
      X[k] ^= B[i * 16 + k];
    salsa20_8(X);
    // les blocs pairs vont dans la première moitié, les impairs dans la seconde
    memcpy(&Y[((i & 1) * r + i / 2) * 16], X, 64);
  }
}
inline Bytes scrypt(const uint8_t* pwd, size_t pwdLen, const uint8_t* salt, size_t saltLen, uint64_t N, uint32_t r,
                    uint32_t p, size_t dkLen, uint64_t maxmem) {
  if (N < 2 || (N & (N - 1)) || r == 0 || p == 0 || N > (1ULL << 24) || r > 64 || p > 16)
    throw Error("Paramètres scrypt invalides.");
  if (128ULL * N * r > maxmem)
    throw Error("Paramètres scrypt invalides (mémoire).");
  const size_t words = 32 * (size_t)r;  // un bloc de 128·r octets
  Bytes Bbytes = pbkdf2Sha256(pwd, pwdLen, salt, saltLen, 1, (size_t)p * 128 * r);
  std::unique_ptr<uint32_t[]> V(new (std::nothrow) uint32_t[words * N]);
  if (!V)
    throw Error("Mémoire insuffisante pour déchiffrer le coffre.");
  std::vector<uint32_t> X(words), Y(words);
  for (uint32_t i = 0; i < p; i++) {
    uint8_t* blk = &Bbytes[(size_t)i * 128 * r];
    for (size_t k = 0; k < words; k++)
      X[k] = (uint32_t)blk[k * 4] | (uint32_t)blk[k * 4 + 1] << 8 | (uint32_t)blk[k * 4 + 2] << 16 |
             (uint32_t)blk[k * 4 + 3] << 24;
    for (uint64_t j = 0; j < N; j++) {
      memcpy(&V[words * j], X.data(), words * 4);
      blockMix(X.data(), Y.data(), r);
      X.swap(Y);
    }
    for (uint64_t j = 0; j < N; j++) {
      uint64_t idx = X[(2 * r - 1) * 16] & (N - 1);
      const uint32_t* v = &V[words * idx];
      for (size_t k = 0; k < words; k++)
        X[k] ^= v[k];
      blockMix(X.data(), Y.data(), r);
      X.swap(Y);
    }
    for (size_t k = 0; k < words; k++) {
      blk[k * 4] = (uint8_t)X[k];
      blk[k * 4 + 1] = (uint8_t)(X[k] >> 8);
      blk[k * 4 + 2] = (uint8_t)(X[k] >> 16);
      blk[k * 4 + 3] = (uint8_t)(X[k] >> 24);
    }
  }
  SecureZeroMemory(V.get(), words * N * 4);
  Bytes out = pbkdf2Sha256(pwd, pwdLen, Bbytes.data(), Bbytes.size(), 1, dkLen);
  wipe(Bbytes);
  return out;
}

// HKDF-SHA256 (RFC 5869), comme crypto.hkdfSync('sha256', ikm, salt, info, len) ; len <= 32 ici.
inline Bytes hkdf32(const Bytes& ikm, const Bytes& salt, const std::string& info) {
  Bytes prk = hmacSha256(salt, ikm);
  Bytes msg(info.begin(), info.end());
  msg.push_back(1);
  Bytes okm = hmacSha256(prk, msg);
  wipe(prk);
  return okm;
}

// ---------- AES-256-GCM ----------
inline BCRYPT_ALG_HANDLE aesGcm() {
  static BCRYPT_ALG_HANDLE h = [] {
    BCRYPT_ALG_HANDLE a = nullptr;
    if (BCryptOpenAlgorithmProvider(&a, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0 ||
        BCryptSetProperty(a, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) !=
            0)
      return (BCRYPT_ALG_HANDLE) nullptr;
    return a;
  }();
  if (!h)
    throw Error("AES-GCM indisponible.");
  return h;
}
struct GcmOut {
  Bytes iv, tag, data;
};
inline GcmOut gcmEncrypt(const Bytes& key, const uint8_t* plain, size_t len, const std::string& aad) {
  GcmOut o;
  o.iv = randomBytes(12);
  o.tag.assign(16, 0);
  o.data.assign(len, 0);
  BCRYPT_KEY_HANDLE k = nullptr;
  if (BCryptGenerateSymmetricKey(aesGcm(), &k, nullptr, 0, (PUCHAR)key.data(), (ULONG)key.size(), 0) != 0)
    throw Error("Clé AES invalide.");
  BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
  BCRYPT_INIT_AUTH_MODE_INFO(info);
  info.pbNonce = o.iv.data();
  info.cbNonce = 12;
  info.pbAuthData = (PUCHAR)aad.data();
  info.cbAuthData = (ULONG)aad.size();
  info.pbTag = o.tag.data();
  info.cbTag = 16;
  ULONG got = 0;
  NTSTATUS st = BCryptEncrypt(k, (PUCHAR)plain, (ULONG)len, &info, nullptr, 0, len ? o.data.data() : nullptr,
                              (ULONG)len, &got, 0);
  BCryptDestroyKey(k);
  if (st != 0)
    throw Error("Chiffrement impossible.");
  return o;
}
// Retourne false si l'authentification échoue (mauvaise clé ou données altérées).
inline bool gcmDecrypt(const Bytes& key, const Bytes& iv, const Bytes& tag, const Bytes& data, const std::string& aad,
                       std::string& out) {
  if (iv.empty() || tag.size() != 16)
    return false;
  BCRYPT_KEY_HANDLE k = nullptr;
  if (BCryptGenerateSymmetricKey(aesGcm(), &k, nullptr, 0, (PUCHAR)key.data(), (ULONG)key.size(), 0) != 0)
    return false;
  BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
  BCRYPT_INIT_AUTH_MODE_INFO(info);
  info.pbNonce = (PUCHAR)iv.data();
  info.cbNonce = (ULONG)iv.size();
  info.pbAuthData = (PUCHAR)aad.data();
  info.cbAuthData = (ULONG)aad.size();
  info.pbTag = (PUCHAR)tag.data();
  info.cbTag = 16;
  out.assign(data.size(), '\0');
  ULONG got = 0;
  NTSTATUS st = BCryptDecrypt(k, (PUCHAR)data.data(), (ULONG)data.size(), &info, nullptr, 0,
                              data.empty() ? nullptr : (PUCHAR)&out[0], (ULONG)data.size(), &got, 0);
  BCryptDestroyKey(k);
  if (st != 0) {
    wipe(out);
    return false;
  }
  return true;
}

// ---------- normalisation NFKC du mot de passe (String.prototype.normalize('NFKC')) ----------
inline std::string nfkc(const std::string& s) {
  typedef int(WINAPI * Fn)(int, LPCWSTR, int, LPWSTR, int);
  static Fn fn = [] {
    Fn f = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "NormalizeString");
    if (!f) {
      HMODULE m = LoadLibraryW(L"normaliz.dll");
      if (m)
        f = (Fn)(void*)GetProcAddress(m, "NormalizeString");
    }
    return f;
  }();
  std::wstring w = W(s);
  if (!fn || w.empty())
    return s;
  int n = fn(5 /*NormalizationKC*/, w.c_str(), (int)w.size(), nullptr, 0);
  if (n <= 0)
    return s;
  std::wstring o((size_t)n, L'\0');
  for (int tries = 0; tries < 3; tries++) {
    int r = fn(5, w.c_str(), (int)w.size(), &o[0], (int)o.size());
    if (r > 0) {
      o.resize((size_t)r);
      std::string res = U(o);
      SecureZeroMemory(&w[0], w.size() * sizeof(wchar_t));
      SecureZeroMemory(&o[0], o.size() * sizeof(wchar_t));
      return res;
    }
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
      break;
    o.assign((size_t)(-r) + 16, L'\0');
  }
  return s;
}

}  // namespace crypto
}  // namespace vam
