// Client du moteur natif vamcore.dll, chargé dans le processus de l'interface (aucun réseau, aucun port).
// Requêtes JSON (méthode + chemin + corps) et flux d'événements (rappel de la DLL → file d'attente → thread lecteur).
#pragma once
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>

struct CoreResponse {
  int status = 0;  // 0 = moteur non démarré
  std::string body;
};

class CoreClient {
 public:
  /** Charge vamcore.dll (dossier de l'exe uniquement) et démarre le moteur sur `baseDir`. */
  static bool start(const std::wstring& baseDir, std::wstring& error) {
    Dll& d = dll();
    std::lock_guard<std::mutex> l(d.m);
    if (d.ready)
      return true;
    if (!d.h) {
      std::wstring file = exeDir() + L"vamcore.dll";
      // Chemin complet + dossiers sûrs : aucune DLL homonyme ailleurs ne peut être chargée à sa place.
      d.h = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
      if (!d.h) {
        error = file + L" (" + std::to_wstring(GetLastError()) + L")";
        return false;
      }
      d.start = (StartFn)(void*)GetProcAddress(d.h, "vam_start");
      d.request = (RequestFn)(void*)GetProcAddress(d.h, "vam_request");
      d.free = (FreeFn)(void*)GetProcAddress(d.h, "vam_free");
      d.subscribe = (SubscribeFn)(void*)GetProcAddress(d.h, "vam_subscribe");
      d.unsubscribe = (UnsubscribeFn)(void*)GetProcAddress(d.h, "vam_unsubscribe");
      d.stop = (StopFn)(void*)GetProcAddress(d.h, "vam_stop");
      if (!d.start || !d.request || !d.free || !d.subscribe || !d.unsubscribe || !d.stop) {
        error = L"vamcore.dll : version incompatible.";
        FreeLibrary(d.h);
        d.h = nullptr;
        return false;
      }
    }
    int rc = d.start(baseDir.c_str());
    if (rc != 0) {
      error = L"vamcore.dll : démarrage impossible (" + std::to_wstring(rc) + L").";
      return false;
    }
    d.ready = true;
    return true;
  }
  /** Arrête une séquence en cours et referme le coffre. La DLL reste chargée jusqu'à la fin du processus. */
  static void stop() {
    Dll& d = dll();
    std::lock_guard<std::mutex> l(d.m);
    if (d.ready)
      d.stop();
  }

  CoreResponse request(const std::string& method, const std::string& path, const std::string& body,
                       const std::string& token) {
    CoreResponse r;
    Dll& d = dll();
    if (!d.ready)
      return r;
    char* out = nullptr;
    r.status = d.request(method.c_str(), path.c_str(), body.c_str(), token.c_str(), &out);
    if (out) {
      r.body = out;
      d.free(out);
    }
    return r;
  }

  /** Bloque et transmet chaque événement (JSON) jusqu'à stopStream() ; retourne aussitôt si le jeton est refusé. */
  void stream(const std::string& token, const std::function<void(const std::string&)>& onData) {
    Dll& d = dll();
    if (!d.ready)
      return;
    Queue q;
    {
      std::lock_guard<std::mutex> l(m_);
      if (stop_)
        return;
      cur_ = &q;
    }
    int id = d.subscribe(token.c_str(), &CoreClient::onEvent, &q);
    if (id > 0) {
      for (;;) {
        std::deque<std::string> batch;
        {
          std::unique_lock<std::mutex> l(q.m);
          q.cv.wait(l, [&] { return q.stop || !q.items.empty(); });
          if (q.stop)
            break;
          batch.swap(q.items);
        }
        for (const std::string& s : batch)
          onData(s);
      }
      d.unsubscribe(id);  // plus aucun rappel après son retour
    }
    std::lock_guard<std::mutex> l(m_);
    cur_ = nullptr;
  }
  /** Interrompt stream() ; « collant » : un stream() lancé ensuite retourne aussitôt, jusqu'à resetStream(). */
  void stopStream() {
    std::lock_guard<std::mutex> l(m_);
    stop_ = true;
    if (cur_) {
      {
        std::lock_guard<std::mutex> ql(cur_->m);
        cur_->stop = true;
      }
      cur_->cv.notify_all();
    }
  }
  void resetStream() {
    std::lock_guard<std::mutex> l(m_);
    stop_ = false;
  }

 private:
  typedef void(__cdecl* EventCb)(void* user, const char* json);
  typedef int(__cdecl* StartFn)(const wchar_t*);
  typedef int(__cdecl* RequestFn)(const char*, const char*, const char*, const char*, char**);
  typedef void(__cdecl* FreeFn)(char*);
  typedef int(__cdecl* SubscribeFn)(const char*, EventCb, void*);
  typedef void(__cdecl* UnsubscribeFn)(int);
  typedef void(__cdecl* StopFn)(void);
  struct Dll {
    std::mutex m;
    HMODULE h = nullptr;
    StartFn start = nullptr;
    RequestFn request = nullptr;
    FreeFn free = nullptr;
    SubscribeFn subscribe = nullptr;
    UnsubscribeFn unsubscribe = nullptr;
    StopFn stop = nullptr;
    std::atomic<bool> ready{false};
  };
  static Dll& dll() {
    static Dll d;
    return d;
  }
  static std::wstring exeDir() {
    wchar_t p[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, p, MAX_PATH * 2);
    std::wstring s(p, n);
    return s.substr(0, s.find_last_of(L'\\') + 1);
  }

  struct Queue {
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::string> items;
    bool stop = false;
  };
  static void __cdecl onEvent(void* user, const char* json) {
    Queue* q = (Queue*)user;
    {
      std::lock_guard<std::mutex> l(q->m);
      if (q->items.size() < 5000)
        q->items.emplace_back(json);
    }
    q->cv.notify_one();
  }

  std::mutex m_;
  bool stop_ = false;
  Queue* cur_ = nullptr;
};
