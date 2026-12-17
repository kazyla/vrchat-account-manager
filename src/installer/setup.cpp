// Installeur : l'archive de l'application est collée à la fin de ce .exe (voir build_installer dans scripts/build.py).
#include "common.hpp"
#include <commctrl.h>
#include <atomic>
#include <functional>
#include <cstdio>
#include <thread>
#include "zip.hpp"

enum { IDC_PATH = 101, IDC_BROWSE, IDC_DESK, IDC_MENU, IDC_AUTO, IDC_PROG, IDC_STATUS, IDC_LAUNCH, IDC_TITLE };
#define WM_DONE (WM_APP + 1)
#define WM_PROG (WM_APP + 2)

static HWND g_wnd, g_path, g_prog, g_status, g_btnOk, g_btnCancel, g_desk, g_menu, g_auto, g_launch, g_browse;
static HFONT g_font, g_fontTitle;
static std::atomic<bool> g_running{false};
static std::vector<uint8_t> g_payload;  // archive ZIP lue à la fin de l'exe
static std::wstring g_installedDir;
static std::wstring g_error;

// ---------- lecture de l'archive embarquée ----------
static bool loadPayload(std::wstring& err) {
  HANDLE f = CreateFileW(exePath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) {
    err = tr(L"Impossible de lire l'installeur.");
    return false;
  }
  LARGE_INTEGER sz;
  GetFileSizeEx(f, &sz);
  uint8_t trl[16];
  DWORD got = 0;
  LARGE_INTEGER pos;
  pos.QuadPart = sz.QuadPart - 16;
  SetFilePointerEx(f, pos, nullptr, FILE_BEGIN);
  if (!ReadFile(f, trl, 16, &got, nullptr) || got != 16 || memcmp(trl + 8, "GVZIP001", 8) != 0) {
    CloseHandle(f);
    err = tr(L"Archive d'installation introuvable dans cet exécutable.");
    return false;
  }
  uint64_t zsz = 0;
  memcpy(&zsz, trl, 8);
  if (zsz == 0 || zsz > (uint64_t)sz.QuadPart - 16) {
    CloseHandle(f);
    err = tr(L"Archive d'installation invalide.");
    return false;
  }
  pos.QuadPart = sz.QuadPart - 16 - (LONGLONG)zsz;
  SetFilePointerEx(f, pos, nullptr, FILE_BEGIN);
  g_payload.resize((size_t)zsz);
  size_t done = 0;
  while (done < g_payload.size()) {
    DWORD want = (DWORD)std::min<size_t>(g_payload.size() - done, 1 << 24), r = 0;
    if (!ReadFile(f, g_payload.data() + done, want, &r, nullptr) || r == 0)
      break;
    done += r;
  }
  CloseHandle(f);
  if (done != g_payload.size()) {
    err = tr(L"Lecture de l'archive incomplète.");
    return false;
  }
  return true;
}

struct Options {
  std::wstring dir;
  bool desktop, menu, autostart;
};

static bool runInstall(const Options& o, std::function<void(int, const std::wstring&)> progress, std::wstring& err) {
  gz::Zip zip;
  std::string e;
  if (!zip.open(g_payload.data(), g_payload.size(), e)) {
    err = trf(L"Archive corrompue : {0}", {W(e)});
    return false;
  }
  std::wstring dir = o.dir;
  while (dir.size() > 3 && dir.back() == L'\\')
    dir.pop_back();
  // dossier existant non vide et qui n'est pas une installation précédente : on crée un sous-dossier dédié
  if (exists(dir) && !exists(join(dir, L"uninstall.exe"))) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(join(dir, L"*").c_str(), &fd);
    bool nonEmpty = false;
    if (h != INVALID_HANDLE_VALUE) {
      do {
        std::wstring n = fd.cFileName;
        if (n != L"." && n != L"..")
          nonEmpty = true;
      } while (!nonEmpty && FindNextFileW(h, &fd));
      FindClose(h);
    }
    if (nonEmpty)
      dir = join(dir, APP_TITLE);
  }
  makeDirs(dir);
  if (!exists(dir)) {
    err = trf(L"Impossible de créer le dossier : {0}", {dir});
    return false;
  }
  progress(1, tr(L"Fermeture de l'application si elle est ouverte…"));
  killIn(dir);
  // Mise à jour depuis une version à moteur Node : l'ancien dossier engine\ n'est plus utilisé.
  if (isOurInstall(dir) && exists(join(dir, APP_ENGINE_DIR)))
    removeTree(join(dir, APP_ENGINE_DIR));
  size_t total = 0, done = 0, files = 0;
  for (auto& en : zip.entries)
    total += en.usize;
  if (total == 0)
    total = 1;
  for (auto& en : zip.entries) {
    if (!gz::safeName(en.name)) {
      err = trf(L"Nom de fichier refusé dans l'archive : {0}", {W(en.name)});
      return false;
    }
    std::wstring rel = W(en.name);
    for (auto& c : rel)
      if (c == L'/')
        c = L'\\';
    std::wstring full = join(dir, rel);
    if (en.dir) {
      makeDirs(full);
      continue;
    }
    makeDirs(dirOf(full));
    std::vector<uint8_t> data;
    if (!zip.extract(en, data, e)) {
      err = trf(L"« {0} » : {1}", {rel, W(e)});
      return false;
    }
    HANDLE f = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 20 && f == INVALID_HANDLE_VALUE;
         i++) {  // fichier verrouillé (ancienne version) : on réessaie un peu
      f = CreateFileW(full.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (f == INVALID_HANDLE_VALUE)
        Sleep(250);
    }
    if (f == INVALID_HANDLE_VALUE) {
      err = trf(L"Impossible d'écrire « {0} » (fichier utilisé ?).", {rel});
      return false;
    }
    size_t off = 0;
    while (off < data.size()) {
      DWORD w = 0;
      if (!WriteFile(f, data.data() + off, (DWORD)std::min<size_t>(data.size() - off, 1 << 24), &w, nullptr) ||
          w == 0) {
        CloseHandle(f);
        err = trf(L"Écriture échouée : « {0} » (disque plein ?).", {rel});
        return false;
      }
      off += w;
    }
    CloseHandle(f);
    done += en.usize;
    files++;
    if (files % 8 == 0 || en.usize > (1u << 20))
      progress((int)(2 + done * 90 / total), trf(L"Copie : {0}", {rel}));
  }
  progress(94, tr(L"Enregistrement dans Windows…"));
  std::wstring exe = join(dir, APP_EXE), unin = join(dir, L"uninstall.exe");
  if (!exists(exe) || !exists(unin)) {
    err = tr(L"L'archive est incomplète (exécutable ou désinstalleur manquant).");
    return false;
  }
  // entrée « Applications et fonctionnalités »
  HKEY k;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kUninstKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
    regSet(k, L"DisplayName", APP_TITLE);
    regSet(k, L"DisplayVersion", APP_VER);
    regSet(k, L"Publisher", tr(L"Usage personnel"));
    regSet(k, L"DisplayIcon", exe + L",0");
    regSet(k, L"InstallLocation", dir);
    regSet(k, L"UninstallString", L"\"" + unin + L"\"");
    regSet(k, L"QuietUninstallString", L"\"" + unin + L"\" /S");
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t dt[16];
    swprintf(dt, 16, L"%04d%02d%02d", st.wYear, st.wMonth, st.wDay);
    regSet(k, L"InstallDate", dt);
    regSetDword(k, L"EstimatedSize", (DWORD)(total / 1024));
    regSetDword(k, L"NoModify", 1);
    regSetDword(k, L"NoRepair", 1);
    RegCloseKey(k);
  } else {
    err = tr(L"Impossible d'écrire dans le registre (clé de désinstallation).");
    return false;
  }
  progress(96, tr(L"Création des raccourcis…"));
  if (o.desktop)
    createLink(desktopLink(), exe, L"", dir, exe, APP_TITLE);
  if (o.menu) {
    makeDirs(startMenuDir());
    createLink(join(startMenuDir(), std::wstring(APP_TITLE) + L".lnk"), exe, L"", dir, exe, APP_TITLE);
    createLink(join(startMenuDir(), (std::wstring(tr(L"Désinstaller")) + L".lnk")), unin, L"", dir, exe,
               trf(L"Désinstaller {0}", {APP_TITLE}));
  }
  if (o.autostart) {
    HKEY r;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_WRITE, nullptr, &r, nullptr) == ERROR_SUCCESS) {
      regSet(r, kRunValue, L"\"" + exe + L"\" --background");
      RegCloseKey(r);
    }
  }
  g_installedDir = dir;
  progress(100, tr(L"Installation terminée."));
  return true;
}

// ---------- fenêtre ----------
static std::wstring browseFolder(HWND owner) {
  BROWSEINFOW bi{};
  bi.hwndOwner = owner;
  static std::wstring browseTitle;
  browseTitle = tr(L"Choisissez le dossier d'installation");
  bi.lpszTitle = browseTitle.c_str();
  bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
  PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
  if (!pidl)
    return L"";
  wchar_t p[MAX_PATH] = L"";
  SHGetPathFromIDListW(pidl, p);
  CoTaskMemFree(pidl);
  return p;
}
static std::wstring getText(HWND h) {
  int n = GetWindowTextLengthW(h);
  std::wstring s((size_t)n + 1, L'\0');
  GetWindowTextW(h, &s[0], n + 1);
  s.resize((size_t)n);
  return s;
}
static bool checked(HWND h) {
  return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

static BOOL CALLBACK fontCb(HWND h, LPARAM) {
  SendMessageW(h, WM_SETFONT, (WPARAM)g_font, TRUE);
  return TRUE;
}

static void startInstall() {
  Options o{getText(g_path), checked(g_desk), checked(g_menu), checked(g_auto)};
  if (o.dir.size() < 4) {
    MessageBoxW(g_wnd, tr(L"Indiquez un dossier d'installation valide."), APP_TITLE, MB_ICONWARNING);
    return;
  }
  g_running = true;
  for (HWND h : {g_path, g_browse, g_desk, g_menu, g_auto, g_btnOk})
    EnableWindow(h, FALSE);
  ShowWindow(g_prog, SW_SHOW);
  SendMessageW(g_prog, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
  std::thread([o] {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::wstring err;
    bool ok = runInstall(
        o,
        [](int pct, const std::wstring& txt) {
          std::wstring* s = new std::wstring(txt);
          PostMessageW(g_wnd, WM_PROG, (WPARAM)pct, (LPARAM)s);
        },
        err);
    g_error = err;
    CoUninitialize();
    PostMessageW(g_wnd, WM_DONE, ok ? 1 : 0, 0);
  }).detach();
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
    case WM_COMMAND:
      switch (LOWORD(w)) {
        case IDC_BROWSE: {
          std::wstring d = browseFolder(h);
          if (!d.empty())
            SetWindowTextW(g_path, join(d, APP_TITLE).c_str());
          return 0;
        }
        case IDOK:
          if (g_installedDir.empty())
            startInstall();
          else {
            if (checked(g_launch))
              ShellExecuteW(nullptr, L"open", join(g_installedDir, APP_EXE).c_str(), nullptr, g_installedDir.c_str(),
                            SW_SHOWNORMAL);
            DestroyWindow(h);
          }
          return 0;
        case IDCANCEL:
          if (g_running)
            return 0;
          DestroyWindow(h);
          return 0;
      }
      break;
    case WM_PROG: {
      std::wstring* s = (std::wstring*)l;
      SendMessageW(g_prog, PBM_SETPOS, w, 0);
      SetWindowTextW(g_status, s->c_str());
      delete s;
      return 0;
    }
    case WM_DONE:
      g_running = false;
      if (w) {
        SetWindowTextW(g_status, trf(L"{0} est installé.", {APP_TITLE}).c_str());
        SetWindowTextW(g_btnOk, tr(L"Terminer"));
        EnableWindow(g_btnOk, TRUE);
        EnableWindow(g_btnCancel, FALSE);
        ShowWindow(g_launch, SW_SHOW);
      } else {
        SetWindowTextW(g_status, trf(L"Échec : {0}", {g_error}).c_str());
        MessageBoxW(h, trf(L"L'installation a échoué :\n\n{0}", {g_error}).c_str(), APP_TITLE, MB_ICONERROR);
        for (HWND x : {g_path, g_browse, g_desk, g_menu, g_auto, g_btnOk})
          EnableWindow(x, TRUE);
        ShowWindow(g_prog, SW_HIDE);
      }
      return 0;
    case WM_CLOSE:
      if (g_running)
        return 0;
      DestroyWindow(h);
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  initLang();
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  INITCOMMONCONTROLSEX ic{sizeof ic, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&ic);
  std::wstring err;
  if (!loadPayload(err)) {
    MessageBoxW(nullptr, err.c_str(), APP_TITLE, MB_ICONERROR);
    return 1;
  }
  std::wstring defDir = join(join(folder(CSIDL_LOCAL_APPDATA), L"Programs"), APP_TITLE);
  std::wstring prev = regGet(kUninstKey, L"InstallLocation");  // mise à jour : même dossier
  if (!prev.empty())
    defDir = prev;

  if (hasFlag(L"/S")) {  // installation silencieuse
    Options o{defDir, true, true, false};
    std::wstring d = argAfter(L"/D");
    if (!d.empty())
      o.dir = d;
    std::wstring e;
    bool ok = runInstall(o, [](int, const std::wstring&) {}, e);
    return ok ? 0 : 2;
  }

  NONCLIENTMETRICSW ncm{sizeof ncm};
  SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0);
  g_font = CreateFontIndirectW(&ncm.lfMessageFont);
  LOGFONTW lf = ncm.lfMessageFont;
  lf.lfHeight = lf.lfHeight * 18 / 10;
  lf.lfWeight = FW_SEMIBOLD;
  g_fontTitle = CreateFontIndirectW(&lf);
  int dpi = 96;
  HDC dc = GetDC(nullptr);
  dpi = GetDeviceCaps(dc, LOGPIXELSX);
  ReleaseDC(nullptr, dc);
  auto S = [&](int v) {
    return MulDiv(v, dpi, 96);
  };

  WNDCLASSW wc{};
  wc.lpfnWndProc = proc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
  wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
  wc.lpszClassName = L"GVSetup";
  RegisterClassW(&wc);
  int W0 = S(560), H0 = S(400);
  RECT r{0, 0, W0, H0};
  AdjustWindowRect(&r, WS_CAPTION | WS_SYSMENU, FALSE);
  int sx = GetSystemMetrics(SM_CXSCREEN), sy = GetSystemMetrics(SM_CYSCREEN);
  g_wnd = CreateWindowExW(0, L"GVSetup", trf(L"Installation de {0}", {APP_TITLE}).c_str(), WS_CAPTION | WS_SYSMENU,
                          (sx - (r.right - r.left)) / 2, (sy - (r.bottom - r.top)) / 2, r.right - r.left,
                          r.bottom - r.top, nullptr, nullptr, inst, nullptr);
  auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD st, int x, int y, int w, int h, int id, DWORD ex = 0) {
    return CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | st, S(x), S(y), S(w), S(h), g_wnd, (HMENU)(INT_PTR)id,
                           inst, nullptr);
  };
  HWND title = mk(L"STATIC", trf(L"Installer {0}", {APP_TITLE}).c_str(), SS_LEFT, 24, 20, 510, 34, IDC_TITLE);
  mk(L"STATIC",
     tr(L"Application Windows pour gérer plusieurs comptes VRChat et vous y connecter automatiquement. Installation "
        L"pour votre compte Windows uniquement : aucun droit administrateur n'est nécessaire."),
     SS_LEFT, 24, 62, 510, 48, -1);
  mk(L"STATIC", tr(L"Dossier d'installation :"), SS_LEFT, 24, 124, 300, 18, -1);
  g_path = mk(L"EDIT", defDir.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, 24, 146, 410, 26, IDC_PATH, WS_EX_CLIENTEDGE);
  g_browse = mk(L"BUTTON", tr(L"Parcourir…"), BS_PUSHBUTTON | WS_TABSTOP, 444, 145, 92, 28, IDC_BROWSE);
  g_desk =
      mk(L"BUTTON", tr(L"Créer un raccourci sur le Bureau"), BS_AUTOCHECKBOX | WS_TABSTOP, 24, 190, 510, 22, IDC_DESK);
  g_menu = mk(L"BUTTON", tr(L"Ajouter au menu Démarrer"), BS_AUTOCHECKBOX | WS_TABSTOP, 24, 216, 510, 22, IDC_MENU);
  g_auto = mk(L"BUTTON", tr(L"Lancer avec Windows (en arrière-plan)"), BS_AUTOCHECKBOX | WS_TABSTOP, 24, 242, 510, 22,
              IDC_AUTO);
  SendMessageW(g_desk, BM_SETCHECK, BST_CHECKED, 0);
  SendMessageW(g_menu, BM_SETCHECK, BST_CHECKED, 0);
  g_launch = mk(L"BUTTON", trf(L"Lancer {0} maintenant", {APP_TITLE}).c_str(), BS_AUTOCHECKBOX | WS_TABSTOP, 24, 216,
                510, 22, IDC_LAUNCH);
  SendMessageW(g_launch, BM_SETCHECK, BST_CHECKED, 0);
  ShowWindow(g_launch, SW_HIDE);
  g_prog = mk(PROGRESS_CLASSW, L"", 0, 24, 290, 512, 16, IDC_PROG);
  ShowWindow(g_prog, SW_HIDE);
  g_status = mk(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 24, 312, 512, 20, IDC_STATUS);
  g_btnOk = mk(L"BUTTON", tr(L"Installer"), BS_DEFPUSHBUTTON | WS_TABSTOP, 346, 346, 92, 30, IDOK);
  g_btnCancel = mk(L"BUTTON", tr(L"Annuler"), BS_PUSHBUTTON | WS_TABSTOP, 444, 346, 92, 30, IDCANCEL);
  EnumChildWindows(g_wnd, fontCb, 0);
  SendMessageW(title, WM_SETFONT, (WPARAM)g_fontTitle, TRUE);
  ShowWindow(g_wnd, SW_SHOW);
  UpdateWindow(g_wnd);
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (!IsDialogMessageW(g_wnd, &msg)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
  return 0;
}
