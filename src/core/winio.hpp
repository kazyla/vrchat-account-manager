// Moteur natif — interactions avec Windows : écrans, fenêtre du jeu, souris / clavier (SendInput), capture d'écran,
// presse-papiers « discret » (hors historique Win+V et cloud), touches globales (F8, F9, Échap maintenue).
// Le processus est « DPI aware » (manifeste de l'interface) : toutes les coordonnées sont en pixels physiques.
#pragma once
#include "log.hpp"

namespace vam {
namespace win {

// ---------- écrans ----------
struct Rect {
  double left = 0, top = 0, width = 0, height = 0;
};
inline Value listScreens() {
  struct Ctx {
    Value list = Value::array();
  } ctx;
  EnumDisplayMonitors(
      nullptr, nullptr,
      [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
        Ctx* c = (Ctx*)p;
        MONITORINFOEXW mi;
        mi.cbSize = sizeof mi;
        if (GetMonitorInfoW(m, &mi)) {
          Value s = Value::object();
          s.set("index", N((double)c->list.size()))
              .set("name", S(U(mi.szDevice)))
              .set("primary", B((mi.dwFlags & MONITORINFOF_PRIMARY) != 0))
              .set("x", N(mi.rcMonitor.left))
              .set("y", N(mi.rcMonitor.top))
              .set("w", N(mi.rcMonitor.right - mi.rcMonitor.left))
              .set("h", N(mi.rcMonitor.bottom - mi.rcMonitor.top));
          c->list.push(s);
        }
        return TRUE;
      },
      (LPARAM)&ctx);
  return ctx.list;
}
inline RECT virtualScreen() {
  RECT r;
  r.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
  r.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
  r.right = r.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
  r.bottom = r.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
  return r;
}

// ---------- fenêtres ----------
inline std::string windowTitle(HWND h) {
  int n = GetWindowTextLengthW(h);
  if (n <= 0)
    return "";
  std::wstring s((size_t)n + 1, L'\0');
  n = GetWindowTextW(h, &s[0], n + 1);
  s.resize((size_t)std::max(0, n));
  return U(s);
}
/** Fenêtre visible de premier niveau dont le titre (sans espaces autour) est exactement `title`. */
inline HWND findWindowByTitle(const std::string& title) {
  struct Ctx {
    std::string title;
    HWND found = nullptr;
  } ctx{title, nullptr};
  EnumWindows(
      [](HWND h, LPARAM p) -> BOOL {
        Ctx* c = (Ctx*)p;
        if (!IsWindowVisible(h))
          return TRUE;
        if (trim(windowTitle(h)) == c->title) {
          c->found = h;
          return FALSE;
        }
        return TRUE;
      },
      (LPARAM)&ctx);
  return ctx.found;
}
inline std::string foregroundTitle() {
  HWND h = GetForegroundWindow();
  return h ? trim(windowTitle(h)) : "";
}
inline void sendAltTap() {
  INPUT in[2] = {};
  in[0].type = in[1].type = INPUT_KEYBOARD;
  in[0].ki.wVk = in[1].ki.wVk = VK_MENU;
  in[1].ki.dwFlags = KEYEVENTF_KEYUP;
  SendInput(2, in, sizeof(INPUT));
}
/** Met la fenêtre au premier plan (restaure si réduite ; contourne le verrou de premier plan de Windows). */
inline void focusWindow(HWND h, bool strong) {
  if (IsIconic(h))
    ShowWindow(h, SW_RESTORE);
  if (!strong) {
    SetForegroundWindow(h);
    return;
  }
  HWND fg = GetForegroundWindow();
  DWORD me = GetCurrentThreadId();
  DWORD other = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
  bool attached = other && other != me && AttachThreadInput(me, other, TRUE);
  sendAltTap();  // une entrée clavier récente autorise le changement de premier plan
  BringWindowToTop(h);
  SetForegroundWindow(h);
  SetActiveWindow(h);
  if (attached)
    AttachThreadInput(me, other, FALSE);
}
/** Zone cliente (zone de rendu du jeu) en coordonnées écran. */
inline bool clientRect(HWND h, Rect& r) {
  RECT rc;
  if (!GetClientRect(h, &rc))
    return false;
  POINT p{0, 0};
  if (!ClientToScreen(h, &p))
    return false;
  r.left = p.x;
  r.top = p.y;
  r.width = rc.right - rc.left;
  r.height = rc.bottom - rc.top;
  return true;
}

// ---------- souris ----------
inline POINT cursor() {
  POINT p{0, 0};
  GetCursorPos(&p);
  return p;
}
inline void mouseMove(double x, double y) {
  int ix = (int)jsRound(x), iy = (int)jsRound(y);
  RECT v = virtualScreen();
  INPUT in = {};
  in.type = INPUT_MOUSE;
  int vw = std::max<int>(1, v.right - v.left - 1), vh = std::max<int>(1, v.bottom - v.top - 1);
  in.mi.dx = (LONG)(((long long)(ix - v.left) * 65535 + vw / 2) / vw);
  in.mi.dy = (LONG)(((long long)(iy - v.top) * 65535 + vh / 2) / vh);
  in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
  SendInput(1, &in, sizeof(INPUT));
  POINT p = cursor();
  if (p.x != ix || p.y != iy)
    SetCursorPos(ix, iy);  // arrondi de la normalisation : position exacte garantie
}
inline void mouseButton(bool down) {
  INPUT in = {};
  in.type = INPUT_MOUSE;
  in.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
  SendInput(1, &in, sizeof(INPUT));
}

// ---------- clavier ----------
inline bool isExtended(WORD vk) {
  switch (vk) {
    case VK_RCONTROL:
    case VK_RMENU:
    case VK_INSERT:
    case VK_DELETE:
    case VK_HOME:
    case VK_END:
    case VK_PRIOR:
    case VK_NEXT:
    case VK_LEFT:
    case VK_RIGHT:
    case VK_UP:
    case VK_DOWN:
      return true;
  }
  return false;
}
inline void key(WORD vk, bool down) {
  INPUT in = {};
  in.type = INPUT_KEYBOARD;
  in.ki.wVk = vk;
  in.ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
  in.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) | (isExtended(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
  SendInput(1, &in, sizeof(INPUT));
}
inline void tap(WORD vk) {
  key(vk, true);
  key(vk, false);
}
// Frappe d'un caractère Unicode (indépendante de la disposition du clavier, AZERTY compris).
inline void typeChar(wchar_t c) {
  INPUT in[2] = {};
  in[0].type = in[1].type = INPUT_KEYBOARD;
  in[0].ki.wScan = in[1].ki.wScan = c;
  in[0].ki.dwFlags = KEYEVENTF_UNICODE;
  in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
  SendInput(2, in, sizeof(INPUT));
}

// ---------- capture d'écran ----------
struct Capture {
  int left = 0, top = 0, w = 0, h = 0;
  std::vector<uint8_t> bgra;  // w*h*4, ordre B, G, R, A
};
inline bool grab(int left, int top, int w, int h, Capture& out) {
  out.left = left;
  out.top = top;
  out.w = w;
  out.h = h;
  out.bgra.assign((size_t)w * h * 4, 0);
  HDC screen = GetDC(nullptr);
  if (!screen)
    return false;
  HDC mem = CreateCompatibleDC(screen);
  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;  // de haut en bas
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  bool ok = false;
  if (bmp && bits) {
    HGDIOBJ old = SelectObject(mem, bmp);
    ok = BitBlt(mem, 0, 0, w, h, screen, left, top, SRCCOPY | CAPTUREBLT) != FALSE;
    GdiFlush();
    if (ok)
      memcpy(out.bgra.data(), bits, out.bgra.size());
    SelectObject(mem, old);
  }
  if (bmp)
    DeleteObject(bmp);
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
  return ok;
}

// ---------- presse-papiers (thread dédié avec sa propre fenêtre de messages) ----------
class Clipboard {
 public:
  static Clipboard& get() {
    static Clipboard c;
    return c;
  }
  /** Place `text` dans le presse-papiers, marqué « à exclure de l'historique Windows et du cloud ». */
  bool set(const std::string& text) {
    std::wstring w = W(text);
    LRESULT r = call(1, &w);
    SecureZeroMemory(&w[0], w.size() * sizeof(wchar_t));
    return r == 1;
  }
  bool clear() { return call(2, nullptr) == 1; }
  /** Vide le presse-papiers dans `ms` millisecondes (annulé par un nouveau set()). */
  void clearSoon(int ms) { call(3, (void*)(intptr_t)ms); }
  void cancelClear() { call(4, nullptr); }

 private:
  HWND hwnd_ = nullptr;
  std::mutex m_;
  std::condition_variable cv_;
  bool ready_ = false;
  bool mine_ = false;  // le contenu actuel vient de nous
  static const UINT kMsg = WM_APP + 77;

  Clipboard() {
    std::thread([this] { loop(); }).detach();
    std::unique_lock<std::mutex> l(m_);
    cv_.wait_for(l, std::chrono::seconds(5), [this] { return ready_; });
  }
  LRESULT call(int op, void* arg) {
    if (!hwnd_)
      return 0;
    DWORD_PTR res = 0;
    if (!SendMessageTimeoutW(hwnd_, kMsg, (WPARAM)op, (LPARAM)arg, SMTO_NORMAL, 5000, &res))
      return 0;
    return (LRESULT)res;
  }
  static bool openRetry(HWND h) {
    for (int i = 0; i < 10; i++) {
      if (OpenClipboard(h))
        return true;
      Sleep(10 + i * 10);
    }
    return false;
  }
  LRESULT doSet(const std::wstring& w) {
    KillTimer(hwnd_, 1);
    if (!openRetry(hwnd_))
      return 0;
    EmptyClipboard();
    bool ok = false;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
    if (g) {
      void* p = GlobalLock(g);
      memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
      GlobalUnlock(g);
      ok = SetClipboardData(CF_UNICODETEXT, g) != nullptr;
      if (!ok)
        GlobalFree(g);
    }
    const wchar_t* fmts[] = {L"CanIncludeInClipboardHistory", L"CanUploadToCloudClipboard",
                             L"ExcludeClipboardContentFromMonitorProcessing"};
    for (const wchar_t* f : fmts) {
      UINT id = RegisterClipboardFormatW(f);
      HGLOBAL z = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
      if (z && !SetClipboardData(id, z))
        GlobalFree(z);
    }
    CloseClipboard();
    mine_ = ok;
    return ok ? 1 : 0;
  }
  LRESULT doClear() {
    KillTimer(hwnd_, 1);
    if (!openRetry(hwnd_))
      return 0;
    EmptyClipboard();
    CloseClipboard();
    mine_ = false;
    return 1;
  }
  static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Clipboard* self = (Clipboard*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (self && m == kMsg) {
      switch ((int)w) {
        case 1:
          return self->doSet(*(const std::wstring*)l);
        case 2:
          return self->doClear();
        case 3:
          SetTimer(h, 1, (UINT)std::max<intptr_t>(1, (intptr_t)l), nullptr);
          return 1;
        case 4:
          KillTimer(h, 1);
          return 1;
      }
    }
    if (self && m == WM_TIMER && w == 1) {
      KillTimer(h, 1);
      if (self->mine_)
        self->doClear();
      return 0;
    }
    return DefWindowProcW(h, m, w, l);
  }
  void loop() {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"VRCAMClipboard";
    RegisterClassW(&wc);
    HWND h = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (h)
      SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)this);
    {
      std::lock_guard<std::mutex> l(m_);
      hwnd_ = h;
      ready_ = true;
    }
    cv_.notify_all();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
};

// ---------- touches globales (hook clavier bas niveau, actif seulement pendant une séquence) ----------
// Les touches injectées par le programme lui-même sont ignorées. Rien n'est enregistré ni journalisé.
class KeyHook {
 public:
  typedef std::function<void(DWORD vk, bool down)> Fn;
  static KeyHook& get() {
    static KeyHook k;
    return k;
  }
  int add(Fn fn) {
    std::lock_guard<std::mutex> l(m_);
    int id = next_++;
    fns_[id] = std::move(fn);
    if (fns_.size() == 1)
      start();
    return id;
  }
  void remove(int id) {
    std::thread t;
    {
      std::lock_guard<std::mutex> l(m_);
      if (!fns_.erase(id) || !fns_.empty())
        return;
      if (threadId_)
        PostThreadMessageW(threadId_, WM_QUIT, 0, 0);
      t.swap(thread_);
      threadId_ = 0;
    }
    if (t.joinable())
      t.join();
  }
  bool available() const { return ok_; }

 private:
  std::mutex m_;
  std::map<int, Fn> fns_;
  int next_ = 1;
  std::thread thread_;
  DWORD threadId_ = 0;
  std::atomic<bool> ok_{true};

  static LRESULT CALLBACK proc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION) {
      const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)l;
      if (!(k->flags & LLKHF_INJECTED)) {
        bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN;
        bool up = w == WM_KEYUP || w == WM_SYSKEYUP;
        if (down || up) {
          KeyHook& self = get();
          std::map<int, Fn> copy;
          {
            std::lock_guard<std::mutex> lk(self.m_);
            copy = self.fns_;
          }
          for (auto& kv : copy) {
            try {
              kv.second(k->vkCode, down);
            } catch (...) {
            }
          }
        }
      }
    }
    return CallNextHookEx(nullptr, code, w, l);
  }
  void start() {
    std::mutex rm;
    std::condition_variable rcv;
    bool started = false;
    thread_ = std::thread([&, this] {
      MSG msg;
      PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);  // crée la file de messages du thread
      HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, proc, GetModuleHandleW(nullptr), 0);
      ok_ = hook != nullptr;
      {
        std::lock_guard<std::mutex> l(rm);
        threadId_ = GetCurrentThreadId();
        started = true;
      }
      rcv.notify_all();
      while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
      }
      if (hook)
        UnhookWindowsHookEx(hook);
    });
    std::unique_lock<std::mutex> l(rm);
    rcv.wait(l, [&] { return started; });
  }
};

}  // namespace win
}  // namespace vam
