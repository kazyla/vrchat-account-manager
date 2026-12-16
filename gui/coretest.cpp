// Test Linux du noyau (JSON + transport + client) contre le moteur réel.
#include <cstdio>
#include <thread>
#include <chrono>
#include "api.hpp"
static int fails = 0;
#define CHECK(c, m) do { if (!(c)) { std::printf("ECHEC: %s\n", m); fails++; } else std::printf("ok    %s\n", m); } while (0)
int main(int argc, char** argv) {
  int port = argc > 1 ? std::atoi(argv[1]) : 3210;
  // JSON
  bool ok;
  js::Value v = js::parse("{\"a\":[1,2.5,\"x\\u00e9\\ud83d\\ude00\\n\"],\"b\":{\"c\":true,\"d\":null}}", &ok);
  CHECK(ok && v["a"][1].num() == 2.5 && v["a"][2].str() == "x\xc3\xa9\xf0\x9f\x98\x80\n" && v["b"]["c"].flag() && v["b"]["d"].isNull(), "JSON parse");
  CHECK(js::parse("{bad", &ok).isNull() && !ok, "JSON invalide refusé");
  js::Value o = js::Value::object();
  o.set("pw", js::Value::string("a\"b\\c\n")).set("n", js::Value::number(3));
  CHECK(o.dump() == "{\"pw\":\"a\\\"b\\\\c\\n\",\"n\":3}", "JSON dump");
  Api api(port);
  Result s = api.get("/state");
  CHECK(s.ok && s.data["exists"].isNull() == false, "GET /state");
  bool exists = s.data["exists"].flag();
  js::Value b = js::Value::object();
  b.set("password", js::Value::string("test-maitre-123")).set("create", js::Value::boolean(!exists));
  Result u = api.post("/unlock", b);
  CHECK(u.ok && !u.data["token"].str().empty(), "unlock/create");
  api.setToken(u.data["token"].str());
  Result bad = api.post("/unlock", js::Value::object().set("password", js::Value::string("x")));
  CHECK(!bad.ok && !bad.error.empty(), "erreur lisible");
  js::Value acc = js::Value::object();
  acc.set("nickname", js::Value::string("Test é")).set("username", js::Value::string("u@x.fr")).set("password", js::Value::string("Mdp\"1"));
  Result c = api.post("/accounts", acc);
  CHECK(c.ok, "création compte");
  Result l = api.get("/accounts");
  CHECK(l.ok && l.data.isArray() && l.data.size() >= 1 && l.data[0]["nickname"].str() == "Test é", "liste comptes UTF-8");
  std::string id = l.data[0]["id"].str();
  Result rv = api.post("/accounts/" + id + "/reveal", js::Value::object().set("field", js::Value::string("password")));
  CHECK(rv.ok && rv.data["value"].str() == "Mdp\"1", "reveal");
  Result st = api.get("/settings");
  CHECK(st.ok && st.data.isObject(), "settings");
  Result cal = api.get("/calibration");
  CHECK(cal.ok && cal.data.size() > 0, "calibration liste");
  // flux d'événements
  int got = 0;
  std::thread t([&] { api.stream([&](const js::Value& e) { if (!e["type"].str().empty()) got++; }); });
  std::this_thread::sleep_for(std::chrono::milliseconds(800));
  api.stopStream();
  t.join();
  CHECK(got >= 1, "SSE reçoit des événements");
  Result d = api.del("/accounts/" + id);
  CHECK(d.ok, "suppression");
  Result nf = api.get("/inexistant");
  CHECK(!nf.ok && nf.status == 404, "404");
  std::printf(fails ? "%d échec(s)\n" : "TOUT OK\n", fails);
  return fails ? 1 : 0;
}
