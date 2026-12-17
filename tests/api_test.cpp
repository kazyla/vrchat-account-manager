// Test de vamcore.dll à travers le vrai client de l'interface (Api + CoreClient).
// Usage : api_test <dossier>            parcours complet sur un dossier de données vide
//         api_test --node-vault <dossier>  ouvre un coffre créé par l'ancien moteur Node (tests/fixtures/node-vault)
// Aucune entrée souris / clavier n'est simulée : la fenêtre du jeu visée a un titre inexistant.
#include <windows.h>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>
#include "../src/gui/api.hpp"

static int fails = 0;
#define CHECK(c, m)                  \
  do {                               \
    if (!(c)) {                      \
      std::printf("ECHEC: %s\n", m); \
      fails++;                       \
    } else                           \
      std::printf("ok    %s\n", m);  \
  } while (0)

static std::wstring wide(const char* s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  std::wstring w((size_t)n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
  w.resize((size_t)n - 1);
  return w;
}
static js::Value str(const std::string& s) {
  return js::Value::string(s);
}
static js::Value obj() {
  return js::Value::object();
}
static const std::string kPw = "Mdp\"1\xc3\xa9\xf0\x9f\x98\x80 x";  // Mdp"1é😀 x

static void nodeVault(Api& api) {
  Result s = api.get("/state");
  CHECK(s.ok && s.data["exists"].flag() && !s.data["unlocked"].flag(), "coffre Node détecté");
  Result bad = api.post("/unlock", obj().set("password", str("mauvais-mdp-123")));
  CHECK(bad.status == 401 && bad.error == "Mot de passe maître incorrect.", "mauvais mot de passe refusé");
  Result u = api.post("/unlock", obj().set("password", str("node-maitre-456")));
  CHECK(u.ok, "déverrouillage du coffre créé par Node");
  api.setToken(u.data["token"].str());
  Result l = api.get("/accounts");
  CHECK(l.ok && l.data.size() == 1 && l.data[0]["nickname"].str() == "Compte Node", "compte Node listé");
  std::string id = l.data[0]["id"].str();
  Result rv = api.post("/accounts/" + id + "/reveal", obj().set("field", str("password")));
  CHECK(rv.ok && rv.data["value"].str() == kPw, "mot de passe Node déchiffré (UTF-8, emoji)");
  Result rt = api.post("/accounts/" + id + "/reveal", obj().set("field", str("totp")));
  CHECK(rt.ok && rt.data["value"].str() == "JBSWY3DPEHPK3PXP", "clé OTP Node déchiffrée");
  Result up = api.put("/accounts/" + id, obj().set("nickname", str("Compte Node modifié")));
  CHECK(up.ok, "modification puis réécriture du coffre");
  api.post("/lock");
  Result u2 = api.post("/unlock", obj().set("password", str("node-maitre-456")));
  api.setToken(u2.data["token"].str());
  Result l2 = api.get("/accounts");
  CHECK(u2.ok && l2.data[0]["nickname"].str() == "Compte Node modifié", "coffre réécrit relu");
}

static void fullRun(Api& api) {
  Result s = api.get("/state");
  CHECK(s.ok && !s.data["exists"].flag() && !s.data["unlocked"].flag() && s.data["idleMinutes"].num() == 120,
        "GET /state (pas de coffre)");
  Result noauth = api.get("/accounts");
  CHECK(noauth.status == 401 && noauth.error == "Coffre verrouillé.", "401 sans jeton");
  Result shortpw = api.post("/unlock", obj().set("password", str("court")).set("create", js::Value::boolean(true)));
  CHECK(shortpw.status == 401 && shortpw.error == "Le mot de passe maître doit contenir au moins 8 caractères.",
        "mot de passe trop court");
  Result nocreate = api.post("/unlock", obj().set("password", str("test-maitre-123")));
  CHECK(nocreate.status == 401 && nocreate.error == "Aucun coffre : créez-le avec un mot de passe maître.",
        "pas de coffre sans create");
  Result u = api.post("/unlock", obj().set("password", str("test-maitre-123")).set("create", js::Value::boolean(true)));
  CHECK(u.ok && u.data["token"].str().size() == 64, "création du coffre");
  api.setToken(u.data["token"].str());
  Result s2 = api.get("/state");
  CHECK(s2.data["unlocked"].flag() && s2.data["idleRemainingSec"].num() > 7000, "état déverrouillé");

  std::vector<js::Value> events;
  std::mutex em;
  std::thread th([&] {
    api.stream([&](const js::Value& e) {
      std::lock_guard<std::mutex> l(em);
      events.push_back(e);
    });
  });

  Result bad = api.post("/accounts", obj().set("username", str("")));
  CHECK(bad.status == 400 && bad.error == "Identifiant ou e-mail requis.", "validation création");
  Result badTotp = api.post(
      "/accounts",
      obj().set("username", str("a@b.fr")).set("password", str("x")).set("totpInput", str("pas-une-cle!")));
  CHECK(badTotp.status == 400 && !badTotp.error.empty(), "clé OTP invalide refusée");
  js::Value acc = obj();
  acc.set("nickname", str("Test \xc3\xa9"))
      .set("username", str("u@x.fr"))
      .set("password", str(kPw))
      .set("totpInput", str("otpauth://totp/VRChat:u%40x.fr?secret=JBSWY3DPEHPK3PXP&issuer=VRChat"));
  Result c = api.post("/accounts", acc);
  CHECK(c.ok && c.data["hasTotp"].flag() && c.data["hasPassword"].flag() && c.data["password"].isNull(),
        "création compte (aucun secret renvoyé)");
  std::string id = c.data["id"].str();
  Result l = api.get("/accounts");
  CHECK(l.ok && l.data.size() == 1 && l.data[0]["nickname"].str() == "Test \xc3\xa9" &&
            l.data[0]["presence"]["state"].str() == "never",
        "liste comptes (UTF-8 + présence)");
  Result rv = api.post("/accounts/" + id + "/reveal", obj().set("field", str("password")));
  CHECK(rv.ok && rv.data["value"].str() == kPw, "reveal mot de passe");
  Result tc = api.get("/accounts/" + id + "/totp");
  CHECK(tc.ok && tc.data["code"].str().size() == 6 && tc.data["period"].num() == 30, "code TOTP");

  Result st = api.get("/settings");
  CHECK(st.ok && st.data["turbo"].flag() && !st.data.has("calibration") && !st.data.has("port"), "GET /settings");
  Result up = api.put("/settings",
                      obj().set("speed", js::Value::number(99)).set("windowTitle", str("VRChat-test-inexistant-xyz")));
  CHECK(up.ok && up.data["speed"].num() == 10 && up.data["windowTitle"].str() == "VRChat-test-inexistant-xyz",
        "PUT /settings (bornes)");
  Result upBad = api.put("/settings", obj().set("inputMode", str("x")));
  CHECK(upBad.status == 400 && upBad.error == "Mode de saisie invalide.", "réglage invalide refusé");
  Result scr = api.get("/screens");
  CHECK(scr.ok && scr.data.size() >= 1 && scr.data[0]["w"].num() > 0, "écrans");
  Result cal = api.get("/calibration");
  int builtin = 0;
  for (size_t i = 0; i < cal.data.size(); i++)
    if (cal.data[i]["source"].str() == "default")
      builtin++;
  CHECK(cal.ok && cal.data.size() == 15 && builtin == 14, "calibration : 15 étapes, 14 modèles intégrés");
  Result as = api.get("/automation/status");
  CHECK(as.ok && !as.data["busy"].flag(), "automatisation libre");
  Result code = api.post("/automation/code", obj().set("code", str("123456")));
  CHECK(code.status == 400 && code.error == "Aucun code n'est attendu pour le moment.", "code non attendu");

  // Connexion dans le jeu : fenêtre introuvable (titre de test) -> échec propre, aucune entrée simulée.
  Result gl = api.post("/accounts/" + id + "/game-login");
  CHECK(gl.status == 202 && gl.data["started"].flag(), "game-login 202");
  bool done = false, sawBusy = false, sawPresence = false;
  std::string doneMsg;
  for (int i = 0; i < 100 && !done; i++) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::lock_guard<std::mutex> lk(em);
    for (auto& e : events) {
      std::string t = e["type"].str();
      sawBusy |= t == "status" && e["busy"].flag();
      sawPresence |= t == "presence";
      if (t == "automation-done") {
        done = true;
        doneMsg = e["message"].str();
      }
    }
  }
  CHECK(done && sawBusy && sawPresence, "événements status / presence / automation-done");
  CHECK(doneMsg.find("introuvable") != std::string::npos, "échec propre (fenêtre absente)");
  Result l2 = api.get("/accounts");
  CHECK(l2.data[0]["presence"]["state"].str() == "disconnected" && !l2.data[0]["lastGameLogin"]["ok"].flag(),
        "présence + lastGameLogin après échec");
  CHECK(api.post("/calibration/gear/test").status == 202, "test de calibration 202");
  std::this_thread::sleep_for(std::chrono::milliseconds(600));
  Result cu = api.post("/calibration/inconnu/start");
  CHECK(cu.status == 400 && cu.error == "Étape inconnue.", "étape inconnue");
  Result nf = api.get("/inexistant");
  CHECK(nf.status == 404 && nf.error == "Introuvable.", "404");
  Result ci = api.post("/accounts/inconnu/check-2fa");
  CHECK(ci.status == 400 && ci.error == "Compte introuvable.", "compte inconnu");
  Result wrong = api.post("/unlock", obj().set("password", str("faux-mot-de-passe")));
  CHECK(wrong.status == 401 && wrong.error == "Mot de passe maître incorrect.", "mauvais mot de passe (coffre ouvert)");
  CHECK(api.get("/accounts").ok, "session conservée");

  api.stopStream();
  th.join();
  size_t logs = 0;
  bool leaked = false;
  for (auto& e : events) {
    logs += e["type"].str() == "log";
    leaked |= e.dump().find("Mdp") != std::string::npos;
  }
  CHECK(logs >= 3, "journal reçu en direct");
  CHECK(!leaked, "aucun secret dans le flux");

  CHECK(api.post("/lock").ok, "verrouillage");
  CHECK(api.get("/accounts").status == 401, "401 après verrouillage");
  Result s3 = api.get("/state");
  CHECK(s3.data["exists"].flag() && !s3.data["unlocked"].flag() && s3.data["reason"].str() == "manual",
        "état verrouillé (manual)");
}

int main(int argc, char** argv) {
  bool node = argc == 3 && std::string(argv[1]) == "--node-vault";
  if (argc < 2 || (argc == 3 && !node))
    return 2;
  std::wstring err;
  bool started = CoreClient::start(wide(argv[argc - 1]), err);
  CHECK(started, "chargement et démarrage de vamcore.dll");
  if (!started) {
    std::wprintf(L"%ls\n", err.c_str());
    return 1;
  }
  Api api;
  if (node)
    nodeVault(api);
  else
    fullRun(api);
  CoreClient::stop();
  std::printf(fails ? "%d échec(s)\n" : "TOUT OK\n", fails);
  return fails ? 1 : 0;
}
