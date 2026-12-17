// Moteur natif — coffre chiffré (AES-256-GCM) protégé par un mot de passe maître.
//  - Clé maître : scrypt(mot de passe, sel aléatoire) ; deux sous-clés distinctes en sont dérivées (HKDF) :
//      * une clé « fichier » qui chiffre l'intégralité de data\vault.enc ;
//      * une clé « champs » qui chiffre chaque secret individuellement (mot de passe, clé OTP, cookies).
//  - En mémoire, les secrets restent donc chiffrés ; on ne les ouvre qu'au moment de s'en servir.
//  - Format strictement identique à la version Node.js : un coffre existant est repris tel quel.
#pragma once
#include "config.hpp"
#include "crypto.hpp"

namespace vam {

static const char* const kFileAad = "vrcam-vault-v1";
static const char* const kFieldAad = "vrcam-field-v1";
static const uint64_t kKdfN = 131072;  // ~128 Mo de mémoire, < 1 s
static const uint32_t kKdfR = 8, kKdfP = 1;
static const uint64_t kMaxMem = 256ULL * 1024 * 1024;

class Vault {
 public:
  explicit Vault(const std::wstring& f) : file(f) {}
  ~Vault() { lock(); }
  std::wstring file;
  Value data;  // { version, accounts: [...] } — uniquement quand le coffre est ouvert

  bool exists() const { return fileExists(file); }
  bool isUnlocked() const { return !fileKey_.empty() && data.isObject(); }

  /** Déverrouille le coffre, ou le crée s'il n'existe pas et que create == true. */
  void unlock(const std::string& password, bool create) {
    std::string pwd = crypto::nfkc(password);
    if (pwd.size() < 8) {
      wipe(pwd);
      throw Error("Le mot de passe maître doit contenir au moins 8 caractères.");
    }
    if (!exists()) {
      if (!create) {
        wipe(pwd);
        throw Error("Aucun coffre : créez-le avec un mot de passe maître.");
      }
      Bytes salt = randomBytes(16);
      Bytes master = crypto::scrypt((const uint8_t*)pwd.data(), pwd.size(), salt.data(), salt.size(), kKdfN, kKdfR,
                                    kKdfP, 32, kMaxMem);
      wipe(pwd);
      setKeys(master, salt, kKdfN, kKdfR, kKdfP);
      wipe(master);
      data = Value::object();
      data.set("version", N(1)).set("accounts", Value::array());
      save();
      return;
    }
    std::string text;
    if (!readFile(file, text)) {
      wipe(pwd);
      throw Error("Lecture du coffre impossible.");
    }
    bool okJson = false;
    Value raw = js::parse(text, &okJson);
    if (!okJson || !raw["kdf"].isObject()) {
      wipe(pwd);
      throw Error("Fichier du coffre illisible.");
    }
    const Value& kdf = raw["kdf"];
    Bytes salt = b64decode(kdf["salt"].str());
    uint64_t N_ = (uint64_t)kdf["N"].num(0);
    uint32_t r = (uint32_t)kdf["r"].num(0), p = (uint32_t)kdf["p"].num(0);
    Bytes master;
    try {
      master = crypto::scrypt((const uint8_t*)pwd.data(), pwd.size(), salt.data(), salt.size(), N_, r, p, 32, kMaxMem);
    } catch (...) {
      wipe(pwd);
      throw;
    }
    wipe(pwd);
    Bytes fk = crypto::hkdf32(master, salt, "vrcam-file");
    Bytes dk = crypto::hkdf32(master, salt, "vrcam-fields");
    wipe(master);
    std::string plain;
    bool good = crypto::gcmDecrypt(fk, b64decode(raw["iv"].str()), b64decode(raw["tag"].str()),
                                   b64decode(raw["data"].str()), kFileAad, plain);
    Value parsed;
    if (good) {
      bool okp = false;
      parsed = js::parse(plain, &okp);
      good = okp && parsed.isObject();
      wipe(plain);
    }
    if (!good) {
      wipe(fk);
      wipe(dk);
      throw Error("Mot de passe maître incorrect.");
    }
    if (!parsed["accounts"].isArray())
      parsed.set("accounts", Value::array());
    lock();
    salt_ = salt;
    n_ = N_;
    r_ = r;
    p_ = p;
    fileKey_ = fk;
    fieldKey_ = dk;
    data = parsed;
  }

  void lock() {
    wipe(fileKey_);
    wipe(fieldKey_);
    data = Value();
  }

  /** Écriture atomique du fichier chiffré. */
  void save() {
    if (!isUnlocked())
      throw Error("Coffre verrouillé.");
    std::string plain = data.dump();
    crypto::GcmOut enc = crypto::gcmEncrypt(fileKey_, (const uint8_t*)plain.data(), plain.size(), kFileAad);
    wipe(plain);
    Value kdf = Value::object();
    kdf.set("name", S("scrypt")).set("N", N((double)n_)).set("r", N(r_)).set("p", N(p_)).set("salt",
                                                                                              S(b64encode(salt_)));
    Value out = Value::object();
    out.set("format", S("vrcam-vault"))
        .set("version", N(1))
        .set("kdf", kdf)
        .set("iv", S(b64encode(enc.iv)))
        .set("tag", S(b64encode(enc.tag)))
        .set("data", S(b64encode(enc.data)));
    size_t slash = file.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
      makeDirs(file.substr(0, slash));
    writeFileAtomic(file, out.dump());
  }

  /** Chiffre un secret : « v1.iv.tag.contenu » (base64). */
  std::string seal(const std::string& plain) {
    if (fieldKey_.empty())
      throw Error("Coffre verrouillé.");
    crypto::GcmOut e = crypto::gcmEncrypt(fieldKey_, (const uint8_t*)plain.data(), plain.size(), kFieldAad);
    return "v1." + b64encode(e.iv) + "." + b64encode(e.tag) + "." + b64encode(e.data);
  }

  /** Déchiffre un secret, au moment de l'utilisation uniquement. */
  std::string open(const std::string& sealed) {
    if (fieldKey_.empty())
      throw Error("Coffre verrouillé.");
    std::vector<std::string> parts;
    size_t a = 0;
    for (;;) {
      size_t b = sealed.find('.', a);
      parts.push_back(sealed.substr(a, b == std::string::npos ? std::string::npos : b - a));
      if (b == std::string::npos)
        break;
      a = b + 1;
    }
    if (parts.empty() || parts[0] != "v1")
      throw Error("Format de secret inconnu.");
    while (parts.size() < 4)
      parts.push_back("");
    std::string out;
    if (!crypto::gcmDecrypt(fieldKey_, b64decode(parts[1]), b64decode(parts[2]), b64decode(parts[3]), kFieldAad, out))
      throw Error("Unsupported state or unable to authenticate data");
    return out;
  }

 private:
  void setKeys(const Bytes& master, const Bytes& salt, uint64_t N_, uint32_t r, uint32_t p) {
    salt_ = salt;
    n_ = N_;
    r_ = r;
    p_ = p;
    fileKey_ = crypto::hkdf32(master, salt, "vrcam-file");
    fieldKey_ = crypto::hkdf32(master, salt, "vrcam-fields");
  }
  Bytes fileKey_, fieldKey_, salt_;
  uint64_t n_ = kKdfN;
  uint32_t r_ = kKdfR, p_ = kKdfP;
};

inline Vault& vault() {
  static Vault v(L"");
  return v;
}

}  // namespace vam
