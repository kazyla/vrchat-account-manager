// Fonctions communes à l'installeur et au désinstalleur (Windows).
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <algorithm>
#include <string>
#include <vector>
#include <initializer_list>
#define I18N_TABLE "../installer/i18n_inst_table.hpp"
#include "../gui/i18n.hpp"

#define APP_TITLE L"VRC Account Manager"
#define APP_VER L"3.1.0"
#define APP_EXE L"VRC Account Manager.exe"
#define APP_ENGINE_DIR L"engine"  // ancien moteur Node (versions 3.0.x), supprimé à la mise à jour
#define APP_CORE_DLL L"vamcore.dll"
static const wchar_t* kUninstKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VRCAccountManager";
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunValue = L"VRCAccountManager";

inline std::wstring W(const std::string& s) {
  if (s.empty())
    return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}
inline std::wstring folder(int csidl) {
  wchar_t p[MAX_PATH] = L"";
  SHGetFolderPathW(nullptr, csidl, nullptr, SHGFP_TYPE_CURRENT, p);
  return p;
}
inline std::wstring join(const std::wstring& a, const std::wstring& b) {
  if (a.empty())
    return b;
  return (a.back() == L'\\' ? a : a + L"\\") + b;
}
inline bool exists(const std::wstring& p) {
  return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}
inline std::wstring exePath() {
  wchar_t p[MAX_PATH * 2];
  GetModuleFileNameW(nullptr, p, MAX_PATH * 2);
  return p;
}
inline std::wstring dirOf(const std::wstring& p) {
  size_t i = p.find_last_of(L'\\');
  return i == std::wstring::npos ? L"" : p.substr(0, i);
}
inline bool hasFlag(const wchar_t* flag) {
  int n = 0;
  LPWSTR* a = CommandLineToArgvW(GetCommandLineW(), &n);
  bool f = false;
  for (int i = 1; a && i < n; i++)
    if (_wcsicmp(a[i], flag) == 0)
      f = true;
  if (a)
    LocalFree(a);
  return f;
}
inline std::wstring argAfter(const wchar_t* flag) {
  int n = 0;
  LPWSTR* a = CommandLineToArgvW(GetCommandLineW(), &n);
  std::wstring r;
  for (int i = 1; a && i + 1 < n; i++)
    if (_wcsicmp(a[i], flag) == 0)
      r = a[i + 1];
  if (a)
    LocalFree(a);
  return r;
}

// ---------- registre ----------
inline std::wstring regGet(const wchar_t* key, const wchar_t* name) {
  wchar_t b[1024] = L"";
  DWORD sz = sizeof b;
  if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, b, &sz) != ERROR_SUCCESS)
    return L"";
  return b;
}
inline void regSet(HKEY k, const wchar_t* name, const std::wstring& v) {
  RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}
inline void regSetDword(HKEY k, const wchar_t* name, DWORD v) {
  RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&v, sizeof v);
}

// ---------- processus ----------
// Arrête les processus de l'application (exe et moteur) lancés depuis ce dossier.
inline void killIn(const std::wstring& dir) {
  std::wstring d = dir;
  for (auto& c : d)
    c = (wchar_t)towlower(c);
  if (!d.empty() && d.back() != L'\\')
    d += L'\\';
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE)
    return;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof pe;
  bool any = false;
  if (Process32FirstW(snap, &pe)) {
    do {
      if (pe.th32ProcessID == GetCurrentProcessId())
        continue;
      HANDLE h =
          OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
      if (!h)
        continue;
      wchar_t path[MAX_PATH * 2];
      DWORD len = MAX_PATH * 2;
      if (QueryFullProcessImageNameW(h, 0, path, &len)) {
        std::wstring p = path;
        for (auto& c : p)
          c = (wchar_t)towlower(c);
        if (p.compare(0, d.size(), d) == 0) {
          TerminateProcess(h, 0);
          WaitForSingleObject(h, 4000);
          any = true;
        }
      }
      CloseHandle(h);
    } while (Process32NextW(snap, &pe));
  }
  CloseHandle(snap);
  if (any)
    Sleep(500);
}

// ---------- fichiers ----------
// Supprime récursivement un dossier (les liens symboliques ne sont pas suivis). Retourne le nombre d'échecs.
inline int removeTree(const std::wstring& dir) {
  int failed = 0;
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(join(dir, L"*").c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      std::wstring name = fd.cFileName;
      if (name == L"." || name == L"..")
        continue;
      std::wstring full = join(dir, name);
      bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0,
           link = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
      if (isDir && !link) {
        failed += removeTree(full);
      } else {
        SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_NORMAL);
        bool ok = false;
        for (int i = 0; i < 12 && !ok; i++) {
          ok = isDir ? RemoveDirectoryW(full.c_str()) != 0 : DeleteFileW(full.c_str()) != 0;
          if (!ok)
            Sleep(250);
        }
        if (!ok)
          failed++;
      }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
  }
  SetFileAttributesW(dir.c_str(), FILE_ATTRIBUTE_NORMAL);
  bool ok = false;
  for (int i = 0; i < 12 && !ok; i++) {
    ok = RemoveDirectoryW(dir.c_str()) != 0 || !exists(dir);
    if (!ok)
      Sleep(250);
  }
  if (!ok)
    failed++;
  return failed;
}
inline void makeDirs(const std::wstring& p) {
  for (size_t i = 3; i < p.size(); i++)
    if (p[i] == L'\\')
      CreateDirectoryW(p.substr(0, i).c_str(), nullptr);
  CreateDirectoryW(p.c_str(), nullptr);
}

// ---------- raccourcis ----------
inline bool createLink(const std::wstring& lnk, const std::wstring& target, const std::wstring& args,
                       const std::wstring& workDir, const std::wstring& icon, const std::wstring& desc) {
  IShellLinkW* sl = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl)) || !sl)
    return false;
  sl->SetPath(target.c_str());
  sl->SetArguments(args.c_str());
  sl->SetWorkingDirectory(workDir.c_str());
  sl->SetIconLocation(icon.c_str(), 0);
  sl->SetDescription(desc.c_str());
  IPersistFile* pf = nullptr;
  bool ok = false;
  if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf)) && pf) {
    ok = SUCCEEDED(pf->Save(lnk.c_str(), TRUE));
    pf->Release();
  }
  sl->Release();
  return ok;
}
inline std::wstring desktopLink() {
  return join(folder(CSIDL_DESKTOPDIRECTORY), std::wstring(APP_TITLE) + L".lnk");
}
inline std::wstring startMenuDir() {
  return join(folder(CSIDL_PROGRAMS), APP_TITLE);
}
inline std::wstring dataDir() {
  return join(folder(CSIDL_APPDATA), L"vrc-account-manager");
}
inline std::wstring oldDataDir() {
  return join(folder(CSIDL_APPDATA), L"gestionnaire-comptes-vrchat");
}  // versions « Gestionnaire VRChat »
// Langue : préférence enregistrée par l'application (interface.ini), sinon langue de Windows.
inline void initLang() {
  wchar_t b[16] = L"auto";
  for (const std::wstring& d : {dataDir(), oldDataDir()}) {
    std::wstring ini = join(d, L"interface.ini");
    if (exists(ini)) {
      GetPrivateProfileStringW(L"interface", L"lang", L"auto", b, 16, ini.c_str());
      break;
    }
  }
  applyLangPref(wcscmp(b, L"fr") == 0   ? LANG_FR
                : wcscmp(b, L"en") == 0 ? LANG_EN
                : wcscmp(b, L"zh") == 0 ? LANG_ZH
                                        : -1);
}

// Un dossier est « à nous » s'il contient l'exe de l'application (garde-fou avant toute suppression).
inline bool isOurInstall(const std::wstring& dir) {
  if (dir.size() < 12 || dir.find(L'\\') == std::wstring::npos)
    return false;
  std::wstring lower = dir;
  for (auto& c : lower)
    c = (wchar_t)towlower(c);
  std::wstring profile = folder(CSIDL_PROFILE), pf = folder(CSIDL_PROGRAM_FILES), win = folder(CSIDL_WINDOWS);
  for (auto& c : profile)
    c = (wchar_t)towlower(c);
  for (auto& c : pf)
    c = (wchar_t)towlower(c);
  for (auto& c : win)
    c = (wchar_t)towlower(c);
  while (!lower.empty() && lower.back() == L'\\')
    lower.pop_back();
  if (lower == profile || lower == pf || lower == win)
    return false;
  return exists(join(dir, APP_EXE)) && (exists(join(dir, APP_CORE_DLL)) || exists(join(dir, APP_ENGINE_DIR)));
}
