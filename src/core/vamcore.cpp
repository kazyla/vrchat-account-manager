// vamcore.dll — moteur natif de VRC Account Manager (coffre chiffré, comptes, TOTP, API VRChat, automatisation).
// Compilation unique (unity build) : tous les modules sont des en-têtes.
//
// Interface C exportée (chaînes UTF-8, sauf le dossier de données en UTF-16) :
//   int  vam_start(const wchar_t* baseDir)                     0 = prêt
//   int  vam_request(method, path, body, token, char** out)    statut HTTP ; *out = JSON (libérer avec vam_free)
//   void vam_free(char* p)
//   int  vam_subscribe(token, cb, user)                        > 0 = abonnement ; 0 = jeton refusé
//   void vam_unsubscribe(int id)
//   void vam_stop(void)
#include "router.hpp"

using namespace vam;

typedef void(__cdecl* vam_event_cb)(void* user, const char* json);

namespace {
std::mutex g_startMx;
std::atomic<bool> g_started{false};
}  // namespace

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    selfModule() = inst;
    DisableThreadLibraryCalls(inst);
  }
  return TRUE;
}

extern "C" {

__declspec(dllexport) int __cdecl vam_start(const wchar_t* baseDir) {
  std::lock_guard<std::mutex> l(g_startMx);
  if (g_started)
    return 0;
  if (!baseDir || !*baseDir)
    return 1;
  try {
    std::wstring base = baseDir;
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/'))
      base.pop_back();
    Paths& p = paths();
    p.base = base;
    p.data = base + L"\\data";
    p.templates = base + L"\\templates";
    makeDirs(p.data);
    makeDirs(p.templates);
    {
      DataLock dl(dataMutex());
      vault().file = p.data + L"\\vault.enc";
      config::load();
    }
    presence::init();
    router::startIdleWatch();
    g_started = true;
    return 0;
  } catch (...) {
    return 2;
  }
}

__declspec(dllexport) int __cdecl vam_request(const char* method, const char* path, const char* body,
                                              const char* token, char** out) {
  router::Response r;
  if (!g_started) {
    r.status = 503;
    r.body = router::err("Moteur non démarré.");
  } else {
    r = router::handle(method ? method : "GET", path ? path : "/", body ? body : "", token ? token : "");
  }
  if (out) {
    std::string s = r.body.dump();
    char* buf = (char*)HeapAlloc(GetProcessHeap(), 0, s.size() + 1);
    if (buf) {
      memcpy(buf, s.c_str(), s.size() + 1);
      SecureZeroMemory(&s[0], s.size());  // la réponse peut contenir un secret révélé
    }
    *out = buf;
  }
  return r.status;
}

__declspec(dllexport) void __cdecl vam_free(char* p) {
  if (p) {
    SecureZeroMemory(p, strlen(p));
    HeapFree(GetProcessHeap(), 0, p);
  }
}

__declspec(dllexport) int __cdecl vam_subscribe(const char* token, vam_event_cb cb, void* user) {
  if (!g_started || !cb)
    return 0;
  if (!router::unlocked() || !router::tokenOk(token ? token : ""))
    return 0;
  return log::subscribe(
      [cb, user](const Value& ev) {
        std::string s = ev.dump();
        cb(user, s.c_str());
      },
      automation::status());
}

__declspec(dllexport) void __cdecl vam_unsubscribe(int id) {
  log::unsubscribe(id);
}

__declspec(dllexport) void __cdecl vam_stop(void) {
  shuttingDown() = true;
  automation::stop();
  // Laisse la séquence en cours relâcher souris / presse-papiers.
  for (int i = 0; i < 20 && truthy(automation::status()["busy"]); i++)
    Sleep(50);
  router::lockNow("manual");
}

}  // extern "C"
