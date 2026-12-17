// Désinstalleur : supprime l'application, les raccourcis, les clés de registre et (au choix) les données.
#include "common.hpp"
#include <cstdio>

static bool g_silent = false;

static void say(const std::wstring& t, UINT icon = MB_ICONINFORMATION) {
  if (!g_silent)
    MessageBoxW(nullptr, t.c_str(), trf(L"Désinstallation de {0}", {APP_TITLE}).c_str(), icon | MB_SETFOREGROUND);
}

// Étape 2 : exécutée depuis une copie dans %TEMP% (un exe ne peut pas supprimer son propre dossier).
static int doUninstall(const std::wstring& dir, bool purge) {
  killIn(dir);
  int failed = 0;
  std::wstring left;
  if (exists(dir)) {
    if (!isOurInstall(dir)) {
      say(trf(L"Le dossier d'installation enregistré ne semble pas être celui de l'application :\n{0}\n\nPar sécurité, "
              L"rien n'a été supprimé dans ce dossier.",
              {dir}),
          MB_ICONWARNING);
    } else {
      failed += removeTree(dir);
    }
  }
  // raccourcis
  DeleteFileW(desktopLink().c_str());
  std::wstring sm = startMenuDir();
  if (exists(sm))
    removeTree(sm);
  // démarrage automatique
  HKEY r;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &r) == ERROR_SUCCESS) {
    RegDeleteValueW(r, kRunValue);
    RegCloseKey(r);
  }
  // données personnelles (coffre chiffré, réglages, modèles calibrés)
  if (purge) {
    for (const std::wstring& dd : {dataDir(), oldDataDir()})
      if (exists(dd) && (dd.find(L"vrc-account-manager") != std::wstring::npos ||
                         dd.find(L"gestionnaire-comptes-vrchat") != std::wstring::npos))
        failed += removeTree(dd);
  }
  // entrée « Applications et fonctionnalités »
  RegDeleteKeyW(HKEY_CURRENT_USER, kUninstKey);
  if (failed > 0)
    say(trf(L"La désinstallation est terminée, mais {0} élément(s) n'ont pas pu être supprimés (fichiers encore "
            L"utilisés ?).\nRedémarrez puis supprimez manuellement :\n{1}",
            {std::to_wstring(failed), dir}),
        MB_ICONWARNING);
  else
    say(purge ? trf(L"{0} et toutes ses données ont été supprimés.", {APP_TITLE})
              : trf(L"{0} a été désinstallé.\nVos données (coffre chiffré, réglages) ont été conservées dans :\n{1}",
                    {APP_TITLE, dataDir()}));
  // la copie temporaire s'efface elle-même une fois terminée
  std::wstring me = exePath();
  if (me.find(L"GVUninstall_") != std::wstring::npos) {
    std::wstring cmd = L"cmd.exe /c ping -n 3 127.0.0.1 >nul & del /f /q \"" + me + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr,
                       &si, &pi)) {
      CloseHandle(pi.hProcess);
      CloseHandle(pi.hThread);
    }
  }
  return failed ? 3 : 0;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  initLang();
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  g_silent = hasFlag(L"/S");
  bool purge = hasFlag(L"/PURGE");
  std::wstring runDir = argAfter(L"/_run");
  if (!runDir.empty())
    return doUninstall(runDir, purge);  // étape 2 (copie temporaire)

  // étape 1 : trouver le dossier d'installation (registre, sinon dossier de cet exe)
  std::wstring dir = regGet(kUninstKey, L"InstallLocation");
  if (dir.empty() || !exists(dir))
    dir = dirOf(exePath());
  if (!exists(join(dir, APP_EXE))) {
    say(trf(L"{0} ne semble pas installé (dossier introuvable).", {APP_TITLE}), MB_ICONWARNING);
    RegDeleteKeyW(HKEY_CURRENT_USER, kUninstKey);  // nettoie une entrée orpheline
    return 1;
  }
  if (!g_silent) {
    if (MessageBoxW(nullptr, trf(L"Voulez-vous désinstaller {0} ?\n\nDossier :\n{1}", {APP_TITLE, dir}).c_str(),
                    trf(L"Désinstallation de {0}", {APP_TITLE}).c_str(),
                    MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES)
      return 0;
    if (!purge && exists(dataDir())) {
      int r =
          MessageBoxW(nullptr,
                      tr(L"Supprimer aussi vos données personnelles ?\n\n• coffre chiffré avec vos comptes\n• réglages "
                         L"et modèles d'images calibrés\n\nCette suppression est IRRÉVERSIBLE.\nChoisissez « Non » "
                         L"pour les conserver (utile si vous réinstallez plus tard)."),
                      trf(L"Désinstallation de {0}", {APP_TITLE}).c_str(),
                      MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2 | MB_SETFOREGROUND);
      purge = r == IDYES;
    }
  }
  // copie temporaire, relancée pour effectuer la suppression
  wchar_t tmp[MAX_PATH];
  GetTempPathW(MAX_PATH, tmp);
  std::wstring copy = join(tmp, L"GVUninstall_" + std::to_wstring(GetCurrentProcessId()) + L".exe");
  if (!CopyFileW(exePath().c_str(), copy.c_str(), FALSE)) {
    return doUninstall(dir, purge);  // repli : on essaie directement
  }
  std::wstring cmd =
      L"\"" + copy + L"\" /_run \"" + dir + L"\"" + (g_silent ? L" /S" : L"") + (purge ? L" /PURGE" : L"");
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(copy.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
    return doUninstall(dir, purge);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return 0;
}
