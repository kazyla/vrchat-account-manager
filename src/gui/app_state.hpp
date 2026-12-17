#pragma once
// ===================== Partie 2 : moteur, modèle, dessin, fenêtre principale =====================
#include <algorithm>
#include <cmath>
#include <ctime>

enum {
  IDC_ADD = 2101,
  IDC_SETTINGS,
  IDC_CALIB,
  IDC_LOCK,
  IDC_STOP,
  IDC_GAME = 2201,
  IDC_REVPW,
  IDC_REVOTP,
  IDC_TOTP,
  IDC_CHECK2FA,
  IDC_APIREFRESH,
  IDC_APICONNECT,
  IDC_NAME,
  IDC_EDIT,
  IDC_DELETE,
  IDC_LIST = 2301,
  IDC_LOG,
  IDC_STATUSBAR,
  IDC_MINI_STOP,
  IDC_NAV_ALL = 2501,
  IDC_NAV_ON,
  IDC_NAV_OFF,
  IDC_NAV_LOG,
  IDC_SEARCH = 2510,
  IDM_OPEN = 2401,
  IDM_TSTOP,
  IDM_AUTOSTART,
  IDM_QUIT,
  IDM_ABOUT,
  IDM_HIDE,
  IDM_CLEARLOG
};
#define WM_APP_EVENT (WM_APP + 1)
#define WM_TRAY (WM_APP + 2)
#define WM_APP_BOOT (WM_APP + 3)
#define WM_APP_STATE (WM_APP + 4)
#define WM_APP_SHOW (WM_APP + 5)
#define WM_APP_PROMPT (WM_APP + 6)

// ---------- état ----------
static HWND g_list, g_detail, g_log, g_status, g_mini, g_miniText;
static std::map<int, HWND> g_btn;
static js::Value g_accounts = js::Value::array();
static std::string g_selId;
static bool g_locked = true, g_prompting = false, g_background = false, g_trayAdded = false, g_quitting = false,
            g_firstHide = true;
static struct {
  bool busy = false;
  std::string kind, accountId;
} g_run;
static Form* g_codeForm = nullptr;
static UINT g_msgTaskbar = 0;
static std::thread g_streamThread;
static std::atomic<bool> g_streamStop{false};
static HICON g_icoIdle, g_icoBusy, g_icoOk;

struct Reveal {
  std::string id, field;
  std::wstring value;
  ULONGLONG until;
};
static std::vector<Reveal> g_reveals;
static struct {
  bool on = false;
  std::string id, code;
  double remaining = 0;
  int period = 30;
  ULONGLONG fetched = 0;
} g_totp;

static std::wstring g_statusText = tr(L"Prêt");
static RECT g_rcStatus{};
static void setStatusText(const std::wstring& t) {
  g_statusText = trDyn(t);
  if (g_main)
    InvalidateRect(g_main, &g_rcStatus, FALSE);
}
static void layoutMain();
static void refreshAll();
static void loadAccounts();
static bool unlockFlow();
static void updateTray();
static void notify(const std::wstring& title, const std::wstring& text, bool error);
static void refreshTheme();

static std::wstring exeDir() {
  wchar_t p[MAX_PATH * 2];
  GetModuleFileNameW(nullptr, p, MAX_PATH * 2);
  std::wstring s = p;
  return s.substr(0, s.find_last_of(L'\\') + 1);
}
// Mode portable : un fichier portable.txt à côté de l'exe place toutes les données dans le sous-dossier data\.
static bool isPortable() {
  return GetFileAttributesW((exeDir() + L"portable.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
}
static std::wstring dataDir() {
  if (isPortable())
    return exeDir() + L"data\\";
  wchar_t p[MAX_PATH];
  if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, p)))
    return std::wstring(p) + L"\\vrc-account-manager\\";
  return L"";
}
// Ancien dossier de données (versions « Gestionnaire VRChat ») : renommé une fois vers le nouveau nom.
static void migrateOldData() {
  if (isPortable())
    return;  // en mode portable, on ne touche jamais aux données de %APPDATA%
  wchar_t p[MAX_PATH];
  if (!SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, p)))
    return;
  std::wstring oldDir = std::wstring(p) + L"\\gestionnaire-comptes-vrchat",
               newDir = std::wstring(p) + L"\\vrc-account-manager";
  if (GetFileAttributesW(oldDir.c_str()) != INVALID_FILE_ATTRIBUTES &&
      GetFileAttributesW(newDir.c_str()) == INVALID_FILE_ATTRIBUTES)
    MoveFileW(oldDir.c_str(), newDir.c_str());
}

// ---------- moteur (vamcore.dll, chargé dans ce processus) ----------
static bool startEngine(std::wstring& err) {
  std::wstring base = dataDir();
  if (base.empty()) {
    err = tr(L"Dossier de données introuvable (%APPDATA%).");
    return false;
  }
  base.pop_back();
  std::wstring detail;
  if (!CoreClient::start(base, detail)) {
    err = std::wstring(tr(L"Le moteur est introuvable :\n")) + detail;
    return false;
  }
  return g_api->get("/state").status > 0;
}
static bool bootEngine() {
  std::wstring err;
  setStatusText(tr(L"Démarrage du moteur…"));
  Result r = awaitCall([&]() -> Result {
    Result x;
    x.ok = startEngine(err);
    if (!x.ok && err.empty())
      err = tr(L"Le moteur ne répond pas.");
    return x;
  });
  if (!r.ok) {
    msgBox(err, MB_ICONERROR);
    setStatusText(tr(L"Moteur indisponible"));
    return false;
  }
  setStatusText(tr(L"Moteur prêt"));
  return true;
}

// ---------- modèle ----------
static const js::Value* selAccount() {
  for (size_t i = 0; i < g_accounts.size(); i++)
    if (g_accounts[i]["id"].str() == g_selId)
      return &g_accounts[i];
  return nullptr;
}
struct StatusInfo {
  std::wstring text;
  COLORREF col;
};
static StatusInfo statusOf(const js::Value& a) {
  std::string s = a["presence"]["state"].str("never");
  if (s == "connected")
    return {tr(L"Connecté dans le jeu (confirmé par l'API)"), T::ok};
  if (s == "screen")
    return {tr(L"Connecté à l'écran, API non confirmée"), T::warn};
  if (s == "connecting")
    return {tr(L"Connexion en cours…"), T::info};
  if (s == "disconnected")
    return {tr(L"Déconnecté"), T::danger};
  return {tr(L"Pas encore connecté"), T::idle};
}

static COLORREF mix(COLORREF a, COLORREF b, double t) {
  return mixColor(a, b, t);
}
static COLORREF avatarColor(const std::string& name) {
  static const COLORREF pal[] = {RGB(79, 91, 213),  RGB(0, 150, 160),  RGB(214, 96, 62),
                                 RGB(150, 84, 200), RGB(46, 134, 193), RGB(196, 78, 130)};
  unsigned h = 7;
  for (unsigned char c : name)
    h = h * 31 + c;
  return pal[h % 6];
}
static void drawAvatar(HDC dc, int cx, int cy, int rad, const std::string& nick, const StatusInfo& st, bool withDot) {
  aaEllipse(dc, cx - rad, cy - rad, cx + rad, cy + rad, avatarColor(nick));
  std::wstring w = W(nick);
  std::wstring ini = w.empty() ? L"?" : w.substr(0, 1);
  CharUpperBuffW(&ini[0], 1);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, RGB(255, 255, 255));
  SelectObject(dc, rad > S(22) ? g_fontBig : g_fontBold);
  RECT t{cx - rad, cy - rad, cx + rad, cy + rad};
  DrawTextW(dc, ini.c_str(), -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  if (withDot) {
    int dr = std::max(S(5), rad / 4), dx = cx + rad * 7 / 10, dy = cy + rad * 7 / 10;
    aaEllipse(dc, dx - dr - S(2), dy - dr - S(2), dx + dr + S(2), dy + dr + S(2), T::card);
    aaEllipse(dc, dx - dr, dy - dr, dx + dr, dy + dr, st.col);
  }
}

static std::wstring agoText(double ts) {
  long long m = (long long)std::llround((std::time(nullptr) * 1000.0 - ts) / 60000.0);
  if (m < 1)
    return tr(L"moins d'une minute");
  if (m < 60)
    return std::to_wstring(m) + tr(L" min");
  long long h = m / 60;
  return h < 48 ? std::to_wstring(h) + tr(L" h") : std::to_wstring(h / 24) + tr(L" j");
}
static std::wstring twoFactorText(const js::Value& a) {
  bool has = a["hasTotp"].flag();
  const js::Value& tf = a["twoFactor"];
  if (tf.isNull())
    return has ? tr(L"Clé OTP enregistrée (méthode VRChat non vérifiée)") : tr(L"Non vérifiée");
  std::string m = tf["method"].str();
  if (m == "totp")
    return has ? tr(L"TOTP actif ✓ — clé enregistrée : code automatique")
               : tr(L"⚠ TOTP actif, mais aucune clé OTP enregistrée");
  if (m == "emailOtp")
    return tr(L"Code par e-mail (vous le saisirez à chaque connexion)");
  if (m == "none")
    return tr(L"Aucune");
  return tr(L"Autre méthode (non prise en charge)");
}
static bool anyConnected() {
  for (size_t i = 0; i < g_accounts.size(); i++)
    if (g_accounts[i]["presence"]["state"].str() == "connected")
      return true;
  return false;
}
static void clearSecrets() {
  for (auto& r : g_reveals)
    SecureZeroMemory(&r.value[0], r.value.size() * sizeof(wchar_t));
  g_reveals.clear();
  g_totp.on = false;
  g_totp.code.assign(g_totp.code.size(), '0');
  g_totp.code.clear();
}
static const Reveal* findReveal(const std::string& id, const std::string& field) {
  for (auto& r : g_reveals)
    if (r.id == id && r.field == field)
      return &r;
  return nullptr;
}
static void dropReveal(const std::string& id, const std::string& field) {
  for (size_t i = 0; i < g_reveals.size(); i++)
    if (g_reveals[i].id == id && g_reveals[i].field == field) {
      SecureZeroMemory(&g_reveals[i].value[0], g_reveals[i].value.size() * sizeof(wchar_t));
      g_reveals.erase(g_reveals.begin() + (long)i);
      return;
    }
}

// ---------- vérification d'un résultat ----------
static void handleLocked();
static bool okResult(const Result& r, bool quiet = false) {
  if (r.ok)
    return true;
  if (r.locked()) {
    handleLocked();
    return false;
  }
  if (!quiet)
    msgBox(W(r.error), MB_ICONWARNING);
  return false;
}

// ---------- flux d'événements ----------
static void startStream() {
  g_streamStop = true;
  g_api->stopStream();
  if (g_streamThread.joinable())
    g_streamThread.join();
  g_streamStop = false;
  g_api->resetStream();
  g_streamThread = std::thread([] {
    while (!g_streamStop) {
      g_api->stream([](const js::Value& e) { PostMessageW(g_main, WM_APP_EVENT, 0, (LPARAM) new js::Value(e)); });
      for (int i = 0; i < 15 && !g_streamStop; i++)
        Sleep(100);
    }
  });
}
static void stopStreamThread() {
  g_streamStop = true;
  g_api->stopStream();
  if (g_streamThread.joinable())
    g_streamThread.join();
}
static void postStop() {
  std::thread([] { g_api->post("/automation/stop"); }).detach();
}

static void handleLocked() {
  if (g_locked)
    return;
  g_locked = true;
  g_api->setToken("");
  stopStreamThread();
  clearSecrets();
  g_accounts = js::Value::array();
  g_selId.clear();
  g_run = {};
  refreshAll();
  setStatusText(tr(L"Coffre verrouillé"));
  PostMessageW(g_main, WM_APP_PROMPT, 0, 0);
}

static void loadAccounts() {
  if (g_locked)
    return;
  Result r = awaitCall([] { return g_api->get("/accounts"); });
  if (!okResult(r, true)) {
    if (!r.locked() && r.status == 0)
      setStatusText(W(r.error));
    return;
  }
  g_accounts = r.data;
  bool found = false;
  for (size_t i = 0; i < g_accounts.size(); i++)
    if (g_accounts[i]["id"].str() == g_selId)
      found = true;
  if (!found)
    g_selId = g_accounts.size() ? g_accounts[0]["id"].str() : "";
  refreshAll();
}

// ---------- filtres, recherche, liste ----------
static int g_nav = 0;  // 0 = tous, 1 = connectés, 2 = non connectés, 3 = journal
static HWND g_search;
static std::vector<int> g_view;  // indices (dans g_accounts) des comptes affichés
static bool isConnected(const js::Value& a) {
  return a["presence"]["state"].str() == "connected";
}
static void buildView() {
  g_view.clear();
  std::wstring q = g_search ? getText(g_search) : L"";
  CharLowerBuffW(&q[0], (DWORD)q.size());
  for (size_t i = 0; i < g_accounts.size(); i++) {
    const js::Value& a = g_accounts[i];
    if (g_nav == 1 && !isConnected(a))
      continue;
    if (g_nav == 2 && isConnected(a))
      continue;
    if (!q.empty()) {
      std::wstring h = W(a["nickname"].str() + " " + a["username"].str());
      CharLowerBuffW(&h[0], (DWORD)h.size());
      if (h.find(q) == std::wstring::npos)
        continue;
    }
    g_view.push_back((int)i);
  }
}
static void fillList() {
  buildView();
  SendMessageW(g_list, WM_SETREDRAW, FALSE, 0);
  SendMessageW(g_list, LB_RESETCONTENT, 0, 0);
  int sel = -1;
  for (size_t i = 0; i < g_view.size(); i++) {
    SendMessageW(g_list, LB_ADDSTRING, 0, (LPARAM)W(g_accounts[(size_t)g_view[i]]["nickname"].str()).c_str());
    if (g_accounts[(size_t)g_view[i]]["id"].str() == g_selId)
      sel = (int)i;
  }
  if (sel >= 0)
    SendMessageW(g_list, LB_SETCURSEL, sel, 0);
  SendMessageW(g_list, WM_SETREDRAW, TRUE, 0);
  InvalidateRect(g_list, nullptr, TRUE);
}
static void drawListItem(DRAWITEMSTRUCT* d) {
  if (d->itemID == (UINT)-1 || (size_t)d->itemID >= g_view.size())
    return;
  const js::Value& a = g_accounts[(size_t)g_view[d->itemID]];
  bool sel = (d->itemState & ODS_SELECTED) != 0;
  HDC dc = d->hDC;
  RECT r = d->rcItem;
  HBRUSH bg = CreateSolidBrush(sel ? T::accentSoft : T::card);
  FillRect(dc, &r, bg);
  DeleteObject(bg);
  if (sel) {
    RECT bar{r.left, r.top, r.left + S(3), r.bottom};
    HBRUSH ab = CreateSolidBrush(T::accent);
    FillRect(dc, &bar, ab);
    DeleteObject(ab);
  }
  StatusInfo st = statusOf(a);
  int cy = (r.top + r.bottom) / 2, rad = S(19);
  drawAvatar(dc, r.left + S(18) + rad, cy, rad, a["nickname"].str(), st, true);
  SetBkMode(dc, TRANSPARENT);
  int tx = r.left + S(18) + 2 * rad + S(14);
  RECT t1{tx, cy - S(21), r.right - S(10), cy + S(1)};
  SelectObject(dc, g_fontBold);
  SetTextColor(dc, T::text);
  DrawTextW(dc, W(a["nickname"].str()).c_str(), -1, &t1, DT_SINGLELINE | DT_BOTTOM | DT_END_ELLIPSIS | DT_NOPREFIX);
  RECT t2{tx, cy + S(1), r.right - S(10), cy + S(22)};
  SelectObject(dc, g_fontSmall);
  SetTextColor(dc, T::sub);
  DrawTextW(dc, W(a["username"].str()).c_str(), -1, &t2, DT_SINGLELINE | DT_TOP | DT_END_ELLIPSIS | DT_NOPREFIX);
  HPEN sp = CreatePen(PS_SOLID, 1, T::sep);
  HGDIOBJ o = SelectObject(dc, sp);
  MoveToEx(dc, r.left + S(18), r.bottom - 1, nullptr);
  LineTo(dc, r.right, r.bottom - 1);
  SelectObject(dc, o);
  DeleteObject(sp);
}

// ---------- fiche : en-tête (peint par la fenêtre principale) ----------
static const int kHeaderH = 150;  // dip
static void paintHeader(HDC dc, RECT pane) {
  const js::Value* a = selAccount();
  if (g_locked || !a)
    return;
  StatusInfo st = statusOf(*a);
  int pad = S(28), y = pane.top + S(22);
  drawAvatar(dc, pane.left + pad + S(26), y + S(26), S(26), (*a)["nickname"].str(), st, false);
  int tx = pane.left + pad + S(26) * 2 + S(16);
  SetBkMode(dc, TRANSPARENT);
  SelectObject(dc, g_fontBig);
  SetTextColor(dc, T::text);
  RECT h{tx, y - S(2), pane.right - pad, y + S(30)};
  DrawTextW(dc, W((*a)["nickname"].str()).c_str(), -1, &h, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  SelectObject(dc, g_fontSmall);
  RECT calc{0, 0, 0, 0};
  DrawTextW(dc, st.text.c_str(), -1, &calc, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
  RECT pill{tx, y + S(32), tx + (calc.right - calc.left) + S(34), y + S(32) + S(24)};
  pill.right = std::min<int>(pill.right, pane.right - pad);
  COLORREF tint = mix(st.col, T::card, g_dark ? 0.78 : 0.88);
  fillRoundRect(dc, pill, S(12), tint, tint);
  aaEllipse(dc, pill.left + S(10), pill.top + S(8), pill.left + S(18), pill.top + S(16), st.col);
  SetTextColor(dc, g_dark ? st.col : mix(st.col, RGB(0, 0, 0), 0.25));
  RECT pt{pill.left + S(24), pill.top, pill.right - S(8), pill.bottom};
  DrawTextW(dc, st.text.c_str(), -1, &pt, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}

// ---------- fiche : corps (fenêtre à part, défilante) ----------
struct Icon {
  wchar_t glyph;
  std::string action;
};
struct Row {
  std::wstring label, value;
  COLORREF col;
  bool mono = false;
  std::string valueAction = "";
  std::vector<Icon> icons;
};
struct Hit {
  RECT r;
  std::string action;
  bool box;
};
static std::vector<Hit> g_hits;  // zones cliquables, en coordonnées du contenu (avant défilement)
static int g_hitHot = -1, g_scroll = 0, g_contentH = 0;

static void drawSection(HDC dc, RECT rc, int& y, const wchar_t* title) {
  SelectObject(dc, g_fontSmall);
  SetTextColor(dc, T::sub);
  RECT t{rc.left + S(28), y, rc.right - S(28), y + S(18)};
  DrawTextW(dc, title, -1, &t, DT_SINGLELINE | DT_NOPREFIX);
  y += S(24);
}
static void drawIconBtn(HDC dc, RECT r, wchar_t g, bool hot) {
  if (hot)
    fillRoundRect(dc, r, S(6), T::btnHover, T::btnBorderHot);
  SelectObject(dc, g_fontIcon);
  SetTextColor(dc, hot ? T::accent : T::sub);
  wchar_t s[2] = {g, 0};
  DrawTextW(dc, s, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}
// Un cadre arrondi contenant des lignes « libellé / valeur » avec boutons-icônes à droite (façon Bitwarden).
static void drawGroup(HDC dc, RECT rc, int& y, const std::vector<Row>& rows) {
  int px = rc.left + S(28), pr = rc.right - S(28);
  int top = y, rowsH = 0;
  std::vector<int> hs;
  for (const Row& r : rows) {
    int iconsW = (int)r.icons.size() * S(34) + S(8);
    SelectObject(dc, r.mono ? g_fontMono : g_font);
    RECT calc{0, 0, std::max<int>(S(60), pr - px - S(32) - iconsW), 0};
    DrawTextW(dc, r.value.c_str(), -1, &calc, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    int h = std::max<int>(S(60), S(36) + (int)(calc.bottom - calc.top) + S(12));
    hs.push_back(h);
    rowsH += h;
  }
  RECT box{px, top, pr, top + rowsH};
  fillRoundRect(dc, box, S(8), T::card, T::border);
  int ry = top;
  for (size_t i = 0; i < rows.size(); i++) {
    const Row& r = rows[i];
    int h = hs[i], iconsW = (int)r.icons.size() * S(34) + S(8);
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, g_fontSmall);
    SetTextColor(dc, T::sub);
    RECT l{px + S(16), ry + S(10), pr - S(16), ry + S(28)};
    DrawTextW(dc, r.label.c_str(), -1, &l, DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, r.mono ? g_fontMono : g_font);
    SetTextColor(dc, r.col);
    RECT v{px + S(16), ry + S(30), pr - S(16) - iconsW, ry + h - S(8)};
    DrawTextW(dc, r.value.c_str(), -1, &v, DT_WORDBREAK | DT_NOPREFIX);
    if (!r.valueAction.empty())
      g_hits.push_back({RECT{px + S(8), ry + S(4), pr - S(8) - iconsW, ry + h - S(4)}, r.valueAction, false});
    int ix = pr - S(10) - S(30);
    for (size_t k = r.icons.size(); k-- > 0;) {
      RECT ib{ix, ry + (h - S(30)) / 2, ix + S(30), ry + (h - S(30)) / 2 + S(30)};
      g_hits.push_back({ib, r.icons[k].action, true});
      drawIconBtn(dc, ib, r.icons[k].glyph, g_hitHot == (int)g_hits.size() - 1);
      ix -= S(34);
    }
    if (i + 1 < rows.size()) {
      HPEN sp = CreatePen(PS_SOLID, 1, T::sep);
      HGDIOBJ o = SelectObject(dc, sp);
      MoveToEx(dc, px + S(16), ry + h, nullptr);
      LineTo(dc, pr - S(16), ry + h);
      SelectObject(dc, o);
      DeleteObject(sp);
    }
    ry += h;
  }
  y = top + rowsH + S(22);
}

static void paintBody(HDC dc, RECT rc) {
  g_hits.clear();
  HBRUSH bgb = CreateSolidBrush(T::card);
  FillRect(dc, &rc, bgb);
  DeleteObject(bgb);
  SetBkMode(dc, TRANSPARENT);
  const js::Value* a = selAccount();
  if (g_locked || !a) {
    SelectObject(dc, g_fontBig);
    SetTextColor(dc, T::text);
    RECT t1{rc.left + S(28), rc.top + S(60), rc.right - S(28), rc.top + S(100)};
    DrawTextW(
        dc,
        g_locked ? tr(L"Coffre verrouillé") : (g_accounts.size() ? tr(L"Sélectionnez un compte") : tr(L"Aucun compte")),
        -1, &t1, DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, g_font);
    SetTextColor(dc, T::sub);
    RECT t{rc.left + S(28), rc.top + S(104), rc.right - S(28), rc.bottom - S(20)};
    DrawTextW(dc,
              g_locked ? tr(L"Cliquez sur « Déverrouiller » en bas à gauche pour accéder à vos comptes.")
                       : tr(L"Utilisez le bouton « + » pour ajouter un compte."),
              -1, &t, DT_WORDBREAK | DT_NOPREFIX);
    g_contentH = 0;
    return;
  }
  SetViewportOrgEx(dc, 0, -g_scroll, nullptr);
  std::string id = (*a)["id"].str();
  StatusInfo st = statusOf(*a);
  COLORREF dark = T::text, grey = T::sub;
  bool hasPw = (*a)["hasPassword"].flag(), hasOtp = (*a)["hasTotp"].flag();
  const Reveal* rp = findReveal(id, "password");
  const Reveal* ro = findReveal(id, "totp");
  int y = S(20);

  drawSection(dc, rc, y, tr(L"INFORMATIONS DU COMPTE"));
  std::vector<Row> info;
  info.push_back({tr(L"Identifiant"), W((*a)["username"].str()), dark, false, "", {{0xE8C8, "copy:user"}}});
  info.push_back({tr(L"Mot de passe"), hasPw ? (rp ? rp->value : L"••••••••••") : tr(L"Non renseigné"),
                  hasPw ? dark : grey, hasPw, hasPw ? "rev:password" : "",
                  hasPw
                      ? std::vector<Icon>{{(wchar_t)(rp ? 0xED1A : 0xE7B3), "rev:password"}, {0xE8C8, "copy:password"}}
                      : std::vector<Icon>{}});
  info.push_back({tr(L"Clé OTP (secret)"), hasOtp ? (ro ? ro->value : L"••••••••••") : tr(L"Non renseignée"),
                  hasOtp ? dark : grey, hasOtp, hasOtp ? "rev:totp" : "",
                  hasOtp ? std::vector<Icon>{{(wchar_t)(ro ? 0xED1A : 0xE7B3), "rev:totp"}, {0xE8C8, "copy:totp-key"}}
                         : std::vector<Icon>{}});
  drawGroup(dc, rc, y, info);

  if (hasOtp) {  // code de vérification en direct, comme Bitwarden
    drawSection(dc, rc, y, tr(L"CODE DE VÉRIFICATION (TOTP)"));
    int px = rc.left + S(28), pr = rc.right - S(28), top = y, h = S(84);
    RECT box{px, top, pr, top + h};
    fillRoundRect(dc, box, S(8), T::card, T::border);
    bool live = g_totp.on && g_totp.id == id && !g_totp.code.empty();
    double left = live ? std::max(0.0, g_totp.remaining - (double)(GetTickCount64() - g_totp.fetched) / 1000.0) : 0;
    COLORREF col = left < 5 && live ? T::danger : T::accent;
    std::string c = live ? g_totp.code : "······";
    if (c.size() == 6 && live)
      c = c.substr(0, 3) + " " + c.substr(3);
    SelectObject(dc, g_fontCode);
    SetTextColor(dc, col);
    RECT cr{px + S(16), top + S(6), px + S(220), top + h - S(14)};
    DrawTextW(dc, W(c).c_str(), -1, &cr, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(dc, g_fontSmall);
    SetTextColor(dc, T::sub);
    RECT lr{px + S(230), top + S(6), pr - S(60), top + h - S(14)};
    DrawTextW(
        dc,
        live ? trf(L"Expire dans {0} s", {std::to_wstring((int)std::ceil(left))}).c_str() : tr(L"Génération du code…"),
        -1, &lr, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    RECT ib{pr - S(10) - S(30), top + (h - S(30)) / 2 - S(4), pr - S(10), top + (h - S(30)) / 2 + S(26)};
    g_hits.push_back({ib, "copy:totp", true});
    drawIconBtn(dc, ib, 0xE8C8, g_hitHot == (int)g_hits.size() - 1);
    // barre de temps en bas du cadre
    RECT track{px + S(16), top + h - S(14), pr - S(16), top + h - S(8)};
    COLORREF tc = mix(T::accent, T::card, 0.75);
    fillRoundRect(dc, track, S(3), tc, tc);
    if (live) {
      RECT fill = track;
      fill.right =
          track.left +
          std::max<int>(S(6), (int)((track.right - track.left) * std::min(1.0, left / std::max(1, g_totp.period))));
      fillRoundRect(dc, fill, S(3), col, col);
    }
    y = top + h + S(22);
  }

  drawSection(dc, rc, y, tr(L"VRCHAT"));
  std::wstring det = W((*a)["presence"]["detail"].str());
  bool twoWarn = (*a)["twoFactor"]["method"].str() == "totp" && !hasOtp;
  std::wstring sess = (*a)["hasSession"].flag()
                          ? std::wstring(tr(L"Enregistrée (chiffrée)")) +
                                ((*a)["sessionAt"].num() > 0 ? trf(L" — il y a {0}", {agoText((*a)["sessionAt"].num())})
                                                             : std::wstring())
                          : tr(L"Aucune");
  std::vector<Row> vr;
  bool noName = (*a)["displayName"].str().empty();
  vr.push_back({tr(L"Pseudo VRChat"),
                noName ? tr(L"Inconnu (visible après une connexion API)") : W((*a)["displayName"].str()),
                noName ? grey : dark,
                false,
                "",
                {{0xE70F, "name"}}});
  vr.push_back({tr(L"Double authentification"),
                twoFactorText(*a),
                twoWarn ? T::danger : dark,
                false,
                "",
                {{0xE73E, "check2fa"}}});
  vr.push_back({tr(L"Session API"), sess, (*a)["hasSession"].flag() ? dark : grey, false, "", {}});
  vr.push_back({tr(L"Statut"),
                st.text + (det.empty() ? L"" : L" — " + det),
                dark,
                false,
                "",
                {{0xE72C, "apirefresh"}, {0xE71B, "apiconnect"}}});
  const js::Value& g = (*a)["lastGameLogin"];
  if (g.isObject() && !g["ok"].flag() && !g["message"].str().empty())
    vr.push_back({tr(L"Dernière erreur"), W(g["message"].str()), T::danger, false, "", {}});
  drawGroup(dc, rc, y, vr);
  g_contentH = y;
  SetViewportOrgEx(dc, 0, 0, nullptr);
}

static int hitAt(LPARAM l) {
  POINT pt{(short)LOWORD(l), (short)HIWORD(l) + g_scroll};
  int found = -1;
  for (size_t i = 0; i < g_hits.size(); i++)
    if (PtInRect(&g_hits[i].r, pt)) {
      found = (int)i;
      if (g_hits[i].box)
        return found;
    }
  return found;
}
static void clampScroll(HWND h) {
  RECT rc;
  GetClientRect(h, &rc);
  g_scroll = std::max<int>(0, std::min<int>(g_scroll, g_contentH - (int)rc.bottom));
}
static LRESULT CALLBACK detailProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
    case WM_MOUSEMOVE: {
      int i = hitAt(l);
      if (i != g_hitHot) {
        g_hitHot = i;
        InvalidateRect(h, nullptr, FALSE);
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
      }
      return 0;
    }
    case WM_MOUSELEAVE:
      if (g_hitHot != -1) {
        g_hitHot = -1;
        InvalidateRect(h, nullptr, FALSE);
      }
      return 0;
    case WM_SETCURSOR:
      if (g_hitHot != -1) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
      }
      break;
    case WM_LBUTTONDOWN: {
      int i = hitAt(l);
      if (i >= 0)
        PostMessageW(g_main, WM_APP + 8, 0, (LPARAM) new std::string(g_hits[(size_t)i].action));
      return 0;
    }
    case WM_MOUSEWHEEL:
      g_scroll -= (short)HIWORD(w) / 2;
      clampScroll(h);
      InvalidateRect(h, nullptr, FALSE);
      return 0;
    case WM_SIZE:
      clampScroll(h);
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT rc;
      GetClientRect(h, &rc);
      HDC mem = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
      HGDIOBJ old = SelectObject(mem, bmp);
      paintBody(mem, rc);
      clampScroll(h);
      BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
      SelectObject(mem, old);
      DeleteObject(bmp);
      DeleteDC(mem);
      EndPaint(h, &ps);
      return 0;
    }
  }
  return DefWindowProcW(h, m, w, l);
}

// ---------- boutons : état et libellés ----------
static void updateButtons() {
  const js::Value* a = selAccount();
  bool has = !g_locked && a;
  auto en = [&](int id, bool on) {
    if (g_btn.count(id))
      EnableWindow(g_btn[id], on ? TRUE : FALSE);
  };
  auto txt = [&](int id, const std::wstring& t) {
    if (g_btn.count(id))
      SetWindowTextW(g_btn[id], t.c_str());
  };
  int nAll = (int)g_accounts.size(), nOn = 0;
  for (size_t i = 0; i < g_accounts.size(); i++)
    if (isConnected(g_accounts[i]))
      nOn++;
  txt(IDC_NAV_ALL, std::wstring(tr(L"Tous les comptes")) + L"\t" + std::to_wstring(nAll));
  txt(IDC_NAV_ON, std::wstring(tr(L"Connectés")) + L"\t" + std::to_wstring(nOn));
  txt(IDC_NAV_OFF, std::wstring(tr(L"Non connectés")) + L"\t" + std::to_wstring(nAll - nOn));
  const int navs[] = {IDC_NAV_ALL, IDC_NAV_ON, IDC_NAV_OFF, IDC_NAV_LOG};
  for (int i = 0; i < 4; i++)
    if (g_btn.count(navs[i]))
      SetWindowLongPtrW(g_btn[navs[i]], GWLP_USERDATA, BK_NAV + (g_nav == i ? 1 : 0)),
          InvalidateRect(g_btn[navs[i]], nullptr, FALSE);
  en(IDC_ADD, !g_locked);
  en(IDC_SETTINGS, !g_locked);
  en(IDC_CALIB, !g_locked && !g_run.busy);
  en(IDC_LOCK, true);
  txt(IDC_LOCK, g_locked ? tr(L"Déverrouiller") : tr(L"Verrouiller"));
  if (g_btn.count(IDC_STOP))
    ShowWindow(g_btn[IDC_STOP], g_run.busy ? SW_SHOW : SW_HIDE);
  en(IDC_GAME, has && !g_run.busy);
  en(IDC_EDIT, has);
  en(IDC_DELETE, has);
  for (int id : {IDC_GAME, IDC_EDIT, IDC_DELETE})
    if (g_btn.count(id))
      ShowWindow(g_btn[id], (has && g_nav != 3) ? SW_SHOW : SW_HIDE);
}
static void armTotp() {  // le code TOTP du compte sélectionné se met à jour tout seul
  const js::Value* a = selAccount();
  if (g_locked || !a || !(*a)["hasTotp"].flag()) {
    g_totp.on = false;
    return;
  }
  std::string id = (*a)["id"].str();
  if (g_totp.on && g_totp.id == id)
    return;
  g_totp.on = true;
  g_totp.id = id;
  g_totp.code.clear();
  g_totp.remaining = 0;
  g_totp.fetched = 0;
}
static void refreshAll() {
  fillList();
  armTotp();
  updateButtons();
  if (g_detail)
    InvalidateRect(g_detail, nullptr, FALSE);
  if (g_main)
    InvalidateRect(g_main, nullptr, FALSE);
  updateTray();
}
