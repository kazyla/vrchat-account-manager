#pragma once
// ===================== Partie 4 : événements du moteur, fenêtre principale, point d'entrée =====================
static void showMain() {
  if (!IsWindowVisible(g_main))
    ShowWindow(g_main, SW_SHOW);
  if (IsIconic(g_main))
    ShowWindow(g_main, SW_RESTORE);
  forceForeground(g_main);
  if (g_locked && !g_prompting)
    PostMessageW(g_main, WM_APP_PROMPT, 0, 0);
}

static void appendLog(const js::Value& e) {
  time_t t = (time_t)(e["t"].num() / 1000.0);
  wchar_t ts[16] = L"";
  struct tm* lt = localtime(&t);
  if (lt)
    wcsftime(ts, 16, L"%H:%M:%S", lt);
  std::string lv = e["level"].str();
  std::wstring line = std::wstring(ts) +
                      (lv == "error"  ? L"  ✖ "
                       : lv == "warn" ? L"  ⚠ "
                                      : L"  ") +
                      trDyn(W(e["msg"].str())) + L"\r\n";
  int len = GetWindowTextLengthW(g_log);
  if (len > 60000) {  // journal borné : on retire le début
    SendMessageW(g_log, EM_SETSEL, 0, 20000);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)L"");
    len = GetWindowTextLengthW(g_log);
  }
  SendMessageW(g_log, EM_SETSEL, len, len);
  SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)line.c_str());
  SendMessageW(g_log, EM_SCROLLCARET, 0, 0);
}

static void showCodeDialog(const std::string& kind, bool hasTotp) {
  if (g_codeForm)
    return;
  Form f;
  g_codeForm = &f;
  f.title = tr(L"Code de connexion VRChat");
  f.intro = kind == "email"
                ? tr(L"VRChat a envoyé un code à 6 chiffres par e-mail à ce compte. Saisissez-le : la séquence reprend "
                     L"ensuite dans le jeu.")
                : tr(L"VRChat attend un code de double authentification, mais aucune clé OTP n'est enregistrée pour ce "
                     L"compte. Saisissez le code de votre application d'authentification.");
  f.okText = tr(L"Valider");
  f.cancelText = tr(L"Annuler la séquence");
  f.noEscape = true;  // Échap est utilisé par le jeu : pas de fermeture par cette touche
  f.topmost = true;   // visible au-dessus du jeu
  f.fields.push_back({"code", tr(L"Code"), FK_TEXT});
  if (hasTotp)
    f.extra.push_back({ID_EXTRA0, tr(L"Utiliser ma clé TOTP")});
  f.onOk = [](Form& fm) -> std::wstring {
    std::wstring c = trim(fm.text("code"));
    if (c.empty())
      return tr(L"Saisissez le code.");
    js::Value b = js::Value::object();
    b.set("code", js::Value::string(U(c)));
    Result r = awaitCall([b] { return g_api->post("/automation/code", b); });
    return r.ok ? L"" : W(r.error);
  };
  f.onExtra = [](Form& fm, int) {
    js::Value b = js::Value::object();
    b.set("useTotp", js::Value::boolean(true));
    Result r = awaitCall([b] { return g_api->post("/automation/code", b); });
    if (r.ok)
      fm.close(true);
    else
      fm.setError(W(r.error));
  };
  f.onCancel = [](Form&) {
    postStop();
  };
  runForm(f, nullptr);
  g_codeForm = nullptr;
}

static void onEvent(const js::Value& e) {
  std::string t = e["type"].str();
  if (t == "log") {
    appendLog(e);
    std::wstring msg = W(e["msg"].str());
    if (g_run.busy && g_run.kind == "login" && g_miniText)
      SetWindowTextW(g_miniText, msg.c_str());
  } else if (t == "status") {
    g_run.busy = e["busy"].flag();
    g_run.kind = e["kind"].str();
    g_run.accountId = e["accountId"].str();
    std::wstring who;
    for (size_t i = 0; i < g_accounts.size(); i++)
      if (g_accounts[i]["id"].str() == g_run.accountId)
        who = W(g_accounts[i]["nickname"].str());
    showMini(g_run.busy && g_run.kind == "login",
             who.empty() ? std::wstring(tr(L"Connexion en cours…")) : trf(L"Connexion de « {0} » en cours…", {who}));
    if (g_calib)
      calibUpdateButtons();
    setStatusText(g_run.busy ? (g_run.kind == "login" ? tr(L"Connexion dans le jeu en cours… (F9 = arrêt)")
                                                      : tr(L"Calibration / test en cours…"))
                             : tr(L"Prêt"));
    refreshAll();
  } else if (t == "need-code") {
    showCodeDialog(e["kind"].str(), e["hasTotp"].flag());
  } else if (t == "code-received") {
    if (g_codeForm)
      g_codeForm->close(false);
  } else if (t == "presence") {
    loadAccounts();
  } else if (t == "automation-done") {
    if (g_codeForm)
      g_codeForm->close(false);
    std::wstring msg = W(e["message"].str());
    if (msg.empty())
      msg = e["ok"].flag() ? tr(L"Terminé.") : tr(L"Échec.");
    setStatusText(msg);
    if (e["kind"].str() == "login")
      notify(e["ok"].flag() ? tr(L"Connexion terminée") : tr(L"Connexion interrompue"), msg, !e["ok"].flag());
    loadAccounts();
  } else if (t == "calibration-done") {
    calibDone(e);
  }
}

// ---------- fenêtre principale ----------
static RECT g_rcSide, g_rcListPane, g_rcDetailPane, g_rcSearch;
enum { IDC_MORE = 2106, IDM_THEME0 = 2410 };
static int g_grpY[3];
static void makeButtons(HWND h) {
  struct B {
    int id;
    const wchar_t* t;
    int kind;
    wchar_t g;
  };
  const B all[] = {{IDC_NAV_ALL, tr(L"Tous les comptes"), BK_NAV, 0xE716},
                   {IDC_NAV_ON, tr(L"Connectés"), BK_NAV, 0xE73E},
                   {IDC_NAV_OFF, tr(L"Non connectés"), BK_NAV, 0xE711},
                   {IDC_SETTINGS, tr(L"Réglages"), BK_NAV, 0xE713},
                   {IDC_CALIB, tr(L"Calibration"), BK_NAV, 0xE722},
                   {IDC_NAV_LOG, tr(L"Journal"), BK_NAV, 0xE8A5},
                   {IDC_STOP, tr(L"■  Arrêter (F9)"), BK_DANGER, 0},
                   {IDC_LOCK, tr(L"Verrouiller"), BK_NAV, 0xE72E},
                   {IDC_MORE, tr(L"Plus"), BK_NAV, 0xE712},
                   {IDC_ADD, L"", BK_PRIMARY, 0xE710},
                   {IDC_GAME, tr(L"Se connecter dans le jeu"), BK_PRIMARY, 0xE768},
                   {IDC_EDIT, tr(L"Modifier"), BK_SECONDARY, 0xE70F},
                   {IDC_DELETE, L"", BK_DANGER, 0xE74D}};
  for (auto& b : all)
    g_btn[b.id] = mkButton(h, b.t, b.kind, 0, 0, 10, 10, b.id, b.g);
}
static void applyNavVisibility() {
  bool log = g_nav == 3;
  int cmd = log ? SW_HIDE : SW_SHOW;
  if (g_list)
    ShowWindow(g_list, cmd);
  if (g_search)
    ShowWindow(g_search, cmd);
  if (g_detail)
    ShowWindow(g_detail, cmd);
  if (g_btn.count(IDC_ADD))
    ShowWindow(g_btn[IDC_ADD], cmd);
  if (g_log)
    ShowWindow(g_log, log ? SW_SHOW : SW_HIDE);
}
static void layoutMain() {
  if (!g_main || !g_list)
    return;
  RECT rc;
  GetClientRect(g_main, &rc);
  int W0 = rc.right, H0 = rc.bottom, stH = S(26), sideW = S(224), listW = S(340);
  g_rcStatus = {sideW, H0 - stH, W0, H0};
  g_rcSide = {0, 0, sideW, H0};
  int paneBottom = H0 - stH;
  g_rcListPane = {sideW, 0, sideW + listW, paneBottom};
  g_rcDetailPane = {sideW + listW, 0, W0, paneBottom};
  // barre latérale
  int bx = S(10), bw = sideW - S(20), bh = S(38), gap = S(4);
  int y = S(90);
  for (int id : {IDC_NAV_ALL, IDC_NAV_ON, IDC_NAV_OFF}) {
    MoveWindow(g_btn[id], bx, y, bw, bh, TRUE);
    y += bh + gap;
  }
  y += S(40);
  for (int id : {IDC_SETTINGS, IDC_CALIB, IDC_NAV_LOG}) {
    MoveWindow(g_btn[id], bx, y, bw, bh, TRUE);
    y += bh + gap;
  }
  int by = H0 - S(14) - bh;
  MoveWindow(g_btn[IDC_MORE], bx, by, bw, bh, TRUE);
  by -= bh + gap;
  MoveWindow(g_btn[IDC_LOCK], bx, by, bw, bh, TRUE);
  by -= bh + S(10);
  MoveWindow(g_btn[IDC_STOP], bx, by, bw, S(40), TRUE);
  // colonne des comptes : recherche + « + », puis liste
  int lx = g_rcListPane.left, m = S(16);
  g_rcSearch = {lx + m, S(16), lx + listW - m - S(48), S(16) + S(40)};
  MoveWindow(g_search, g_rcSearch.left + S(38), g_rcSearch.top + S(10), (g_rcSearch.right - g_rcSearch.left) - S(48),
             S(20), TRUE);
  MoveWindow(g_btn[IDC_ADD], lx + listW - m - S(40), S(16), S(40), S(40), TRUE);
  MoveWindow(g_list, lx, S(72), listW - 1, paneBottom - S(72), TRUE);
  // fiche : en-tête fixe (boutons), corps défilant
  int dx = g_rcDetailPane.left, hh = S(kHeaderH);
  MoveWindow(g_btn[IDC_GAME], dx + S(28), S(94), S(250), S(40), TRUE);
  MoveWindow(g_btn[IDC_EDIT], dx + S(28) + S(260), S(94), S(112), S(40), TRUE);
  MoveWindow(g_btn[IDC_DELETE], dx + S(28) + S(260) + S(122), S(94), S(40), S(40), TRUE);
  MoveWindow(g_detail, dx, hh, W0 - dx, paneBottom - hh, TRUE);
  // journal : prend la place des deux colonnes
  MoveWindow(g_log, sideW + S(24), S(64), W0 - sideW - S(48), paneBottom - S(64) - S(24), TRUE);
  applyNavVisibility();
  InvalidateRect(g_main, nullptr, TRUE);
  InvalidateRect(g_detail, nullptr, FALSE);
}
static void paintMain(HDC dc) {
  RECT rc;
  GetClientRect(g_main, &rc);
  SetBkMode(dc, TRANSPARENT);
  // barre latérale (fond de fenêtre)
  static HICON ic = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 32, 32, 0);
  int isz = S(30);
  DrawIconEx(dc, S(18), S(20), ic, isz, isz, 0, nullptr, DI_NORMAL);
  SelectObject(dc, g_fontBold);
  SetTextColor(dc, T::text);
  RECT t{S(18) + isz + S(10), S(20), g_rcSide.right - S(8), S(20) + isz};
  DrawTextW(dc, L"VRC Account Manager", -1, &t, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
  SelectObject(dc, g_fontSmall);
  SetTextColor(dc, T::sub);
  RECT h1{S(20), S(66), g_rcSide.right, S(84)};
  DrawTextW(dc, tr(L"COMPTES"), -1, &h1, DT_SINGLELINE | DT_NOPREFIX);
  RECT h2{S(20), S(90) + (S(38) + S(4)) * 3 + S(10), g_rcSide.right, S(90) + (S(38) + S(4)) * 3 + S(28)};
  DrawTextW(dc, tr(L"OUTILS"), -1, &h2, DT_SINGLELINE | DT_NOPREFIX);
  // volets blancs façon Bitwarden : plats, séparés par un trait
  auto pane = [&](RECT r) {
    HBRUSH b = CreateSolidBrush(T::card);
    FillRect(dc, &r, b);
    DeleteObject(b);
  };
  auto vline = [&](int x, int y0, int y1) {
    HPEN p = CreatePen(PS_SOLID, 1, T::border);
    HGDIOBJ o = SelectObject(dc, p);
    MoveToEx(dc, x, y0, nullptr);
    LineTo(dc, x, y1);
    SelectObject(dc, o);
    DeleteObject(p);
  };
  if (g_nav != 3) {
    pane(g_rcListPane);
    pane(g_rcDetailPane);
    vline(g_rcListPane.left, 0, g_rcListPane.bottom);
    vline(g_rcDetailPane.left, 0, g_rcDetailPane.bottom);
    // champ de recherche
    fillRoundRect(dc, g_rcSearch, S(8), T::field, T::border);
    RECT mg{g_rcSearch.left + S(6), g_rcSearch.top, g_rcSearch.left + S(34), g_rcSearch.bottom};
    drawGlyph(dc, 0xE721, mg, T::sub);
    paintHeader(dc, g_rcDetailPane);
    if (selAccount() && !g_locked) {
      HPEN p = CreatePen(PS_SOLID, 1, T::border);
      HGDIOBJ o = SelectObject(dc, p);
      MoveToEx(dc, g_rcDetailPane.left, S(kHeaderH), nullptr);
      LineTo(dc, g_rcDetailPane.right, S(kHeaderH));
      SelectObject(dc, o);
      DeleteObject(p);
    }
  } else {
    RECT r{g_rcSide.right, 0, rc.right, g_rcListPane.bottom};
    pane(r);
    vline(r.left, 0, r.bottom);
    SelectObject(dc, g_fontBig);
    SetTextColor(dc, T::text);
    RECT jt{r.left + S(24), S(16), r.right - S(24), S(56)};
    DrawTextW(dc, tr(L"Journal"), -1, &jt, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
  }
  // ligne d'état en bas
  SetTextColor(dc, T::sub);
  SelectObject(dc, g_font);
  RECT st{g_rcStatus.left + S(20), g_rcStatus.top, rc.right - S(20), g_rcStatus.bottom};
  DrawTextW(dc, g_statusText.c_str(), -1, &st, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}

static void relabelUi() {
  auto set = [&](int id, const wchar_t* t) {
    if (g_btn.count(id))
      SetWindowTextW(g_btn[id], t);
  };
  set(IDC_SETTINGS, tr(L"Réglages"));
  set(IDC_CALIB, tr(L"Calibration"));
  set(IDC_NAV_LOG, tr(L"Journal"));
  set(IDC_STOP, tr(L"■  Arrêter (F9)"));
  set(IDC_MORE, tr(L"Plus"));
  set(IDC_GAME, tr(L"Se connecter dans le jeu"));
  set(IDC_EDIT, tr(L"Modifier"));
  if (g_search)
    SendMessageW(g_search, 0x1501 /*EM_SETCUEBANNER*/, TRUE, (LPARAM)tr(L"Rechercher dans les comptes"));
  if (g_mini) {
    HWND b = GetDlgItem(g_mini, IDC_MINI_STOP);
    if (b)
      SetWindowTextW(b, tr(L"■  Arrêter (F9)"));
  }
  if (g_calib) {
    DestroyWindow(g_calib);
    g_calib = nullptr;
    g_calibList = g_calibLive = nullptr;
  }  // recréée dans la nouvelle langue à la prochaine ouverture
  updateButtons();
  updateTray();
  setStatusText(g_locked ? tr(L"Coffre verrouillé") : tr(L"Prêt"));
  RedrawWindow(g_main, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}
static void refreshTheme() {
  darkTitle(g_main);
  themeCtl(g_list, L"DarkMode_Explorer");
  themeCtl(g_log, L"DarkMode_Explorer");
  if (g_calib) {
    darkTitle(g_calib);
    themeCtl(g_calibList, L"DarkMode_Explorer");
    RedrawWindow(g_calib, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
  }
  RedrawWindow(g_main, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}

static void moreMenu() {
  HMENU m = CreatePopupMenu(), th = CreatePopupMenu();
  AppendMenuW(th, MF_STRING | (g_themeMode == 0 ? MF_CHECKED : 0), IDM_THEME0, tr(L"Suivre Windows"));
  AppendMenuW(th, MF_STRING | (g_themeMode == 1 ? MF_CHECKED : 0), IDM_THEME0 + 1, tr(L"Clair"));
  AppendMenuW(th, MF_STRING | (g_themeMode == 2 ? MF_CHECKED : 0), IDM_THEME0 + 2, tr(L"Sombre"));
  AppendMenuW(m, MF_POPUP, (UINT_PTR)th, tr(L"Thème"));
  AppendMenuW(m, MF_STRING | (autostartOn() ? MF_CHECKED : 0), IDM_AUTOSTART,
              tr(L"Lancer avec Windows (en arrière-plan)"));
  AppendMenuW(m, MF_STRING, IDM_CLEARLOG, tr(L"Effacer le journal"));
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, IDM_HIDE, tr(L"Réduire dans la zone de notification"));
  AppendMenuW(m, MF_STRING, IDM_ABOUT, tr(L"À propos"));
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, IDM_QUIT, tr(L"Quitter"));
  RECT r;
  GetWindowRect(g_btn[IDC_MORE], &r);
  TrackPopupMenu(m, TPM_LEFTALIGN | TPM_BOTTOMALIGN, r.left, r.top - 2, 0, g_main, nullptr);
  DestroyMenu(m);
}

static void quitApp() {
  if (g_quitting)
    return;
  g_quitting = true;
  if (g_run.busy)
    g_api->post("/automation/stop");
  stopStreamThread();
  removeTray();
  DestroyWindow(g_main);
}

static void trayMenu() {
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING, IDM_OPEN, tr(L"Ouvrir"));
  AppendMenuW(m, MF_STRING | (g_run.busy ? 0 : MF_GRAYED), IDM_TSTOP, tr(L"Arrêter la séquence (F9)"));
  AppendMenuW(m, MF_STRING | (autostartOn() ? MF_CHECKED : 0), IDM_AUTOSTART, tr(L"Lancer avec Windows"));
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, IDM_QUIT, tr(L"Quitter"));
  SetMenuDefaultItem(m, IDM_OPEN, FALSE);
  POINT p;
  GetCursorPos(&p);
  SetForegroundWindow(g_main);
  TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, p.x, p.y, 0, g_main, nullptr);
  PostMessageW(g_main, WM_NULL, 0, 0);
  DestroyMenu(m);
}

static void onTick() {
  ULONGLONG now = GetTickCount64();
  bool changed = false;
  for (size_t i = 0; i < g_reveals.size();) {
    if (g_reveals[i].until <= now) {
      SecureZeroMemory(&g_reveals[i].value[0], g_reveals[i].value.size() * sizeof(wchar_t));
      g_reveals.erase(g_reveals.begin() + (long)i);
      changed = true;
    } else
      i++;
  }
  if (changed)
    updateButtons();
  if (g_totp.on) {
    double left = g_totp.remaining - (double)(now - g_totp.fetched) / 1000.0;
    static std::atomic<bool> fetching{false};
    if (left <= 0 && !fetching) {
      fetching = true;
      std::string id = g_totp.id;
      std::thread([id] {
        Result* r = new Result(g_api->get("/accounts/" + id + "/totp"));
        PostMessageW(g_main, WM_APP + 7, (WPARAM) new std::string(id), (LPARAM)r);
        fetching = false;
      }).detach();
    }
    changed = true;
  }
  if (changed && g_detail)
    InvalidateRect(g_detail, nullptr, FALSE);
}

// ---------- presse-papiers (effacé au bout de 20 s, exclu de l'historique Windows) ----------
static std::wstring g_clip;
static void putClipboard(const std::wstring& s, const std::wstring& what) {
  if (!OpenClipboard(g_main))
    return;
  EmptyClipboard();
  HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
  if (g) {
    memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(g);
    SetClipboardData(CF_UNICODETEXT, g);
  }
  UINT f1 = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"),
       f2 = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
  if (HGLOBAL a = GlobalAlloc(GMEM_MOVEABLE, 1))
    SetClipboardData(f1, a);
  if (HGLOBAL b = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD))) {
    *(DWORD*)GlobalLock(b) = 0;
    GlobalUnlock(b);
    SetClipboardData(f2, b);
  }
  CloseClipboard();
  g_clip = s;
  SetTimer(g_main, 3, 20000, nullptr);
  setStatusText(trf(L"{0} copié — effacé du presse-papiers dans 20 s", {what}));
}
static void clearClipboardIfMine() {
  KillTimer(g_main, 3);
  if (g_clip.empty() || !OpenClipboard(g_main))
    return;
  HANDLE h = GetClipboardData(CF_UNICODETEXT);
  if (h) {
    const wchar_t* p = (const wchar_t*)GlobalLock(h);
    if (p && g_clip == p)
      EmptyClipboard();
    GlobalUnlock(h);
  }
  CloseClipboard();
  SecureZeroMemory(&g_clip[0], g_clip.size() * sizeof(wchar_t));
  g_clip.clear();
  setStatusText(tr(L"Presse-papiers effacé"));
}
static void doAction(const std::string& a) {
  const js::Value* acc = selAccount();
  if (!acc)
    return;
  std::string id = (*acc)["id"].str();
  if (a == "rev:password")
    actReveal("password");
  else if (a == "rev:totp")
    actReveal("totp");
  else if (a == "copy:user")
    putClipboard(W((*acc)["username"].str()), tr(L"Identifiant"));
  else if (a == "copy:password" || a == "copy:totp-key") {
    std::string field = a == "copy:password" ? "password" : "totp";
    js::Value b = js::Value::object();
    b.set("field", js::Value::string(field));
    Result r = awaitCall([id, b] { return g_api->post("/accounts/" + id + "/reveal", b); });
    if (!okResult(r))
      return;
    std::wstring v = W(r.data["value"].str());
    putClipboard(v, field == "password" ? tr(L"Mot de passe") : tr(L"Clé OTP"));
    SecureZeroMemory(&v[0], v.size() * sizeof(wchar_t));
  } else if (a == "copy:totp") {
    if (g_totp.on && g_totp.id == id && !g_totp.code.empty())
      putClipboard(W(g_totp.code), tr(L"Code TOTP"));
  } else if (a == "name")
    actName();
  else if (a == "check2fa")
    actCheck2fa();
  else if (a == "apirefresh")
    actApi(false);
  else if (a == "apiconnect")
    actApi(true);
}

static LRESULT CALLBACK mainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
    case WM_CREATE: {
      g_main = h;
      g_dpi = windowDpi(h);
      rebuildFonts();
      makeButtons(h);
      g_list = CreateWindowExW(
          0, L"LISTBOX", L"",
          WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT, 0,
          0, 10, 10, h, (HMENU)(INT_PTR)IDC_LIST, g_inst, nullptr);
      g_search = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP, 0, 0, 10, 10, h,
                                 (HMENU)(INT_PTR)IDC_SEARCH, g_inst, nullptr);
      SendMessageW(g_search, 0x1501 /*EM_SETCUEBANNER*/, TRUE, (LPARAM)tr(L"Rechercher dans les comptes"));
      g_detail = CreateWindowExW(0, L"VRCDetail", L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, 10, 10, h,
                                 nullptr, g_inst, nullptr);
      g_log = CreateWindowExW(0, L"EDIT", L"",
                              WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 0, 0,
                              10, 10, h, (HMENU)(INT_PTR)IDC_LOG, g_inst, nullptr);
      applyFont(h);
      SendMessageW(g_log, WM_SETFONT, (WPARAM)g_fontMono, TRUE);
      SendMessageW(g_log, EM_SETLIMITTEXT, 200000, 0);
      SendMessageW(g_list, LB_SETITEMHEIGHT, 0, S(62));
      themeCtl(g_list, L"DarkMode_Explorer");
      themeCtl(g_log, L"DarkMode_Explorer");
      darkTitle(h);
      SetTimer(h, 1, 250, nullptr);
      SetTimer(h, 2, 30000, nullptr);
      return 0;
    }
    case WM_SIZE:
      layoutMain();
      return 0;
    case WM_GETMINMAXINFO: {
      MINMAXINFO* mm = (MINMAXINFO*)l;
      RECT wa;
      SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
      mm->ptMinTrackSize.x = std::min<int>(S(1040), (int)(wa.right - wa.left));
      mm->ptMinTrackSize.y = std::min<int>(S(680), (int)(wa.bottom - wa.top));
      return 0;
    }
    case WM_DPICHANGED: {
      g_dpi = HIWORD(w);
      rebuildFonts();
      applyFont(h);
      SendMessageW(g_log, WM_SETFONT, (WPARAM)g_fontMono, TRUE);
      SendMessageW(g_list, LB_SETITEMHEIGHT, 0, S(62));
      RECT* r = (RECT*)l;
      SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      layoutMain();
      return 0;
    }
    case WM_MEASUREITEM: {
      MEASUREITEMSTRUCT* mi = (MEASUREITEMSTRUCT*)l;
      if (mi->CtlID == IDC_LIST) {
        mi->itemHeight = S(62);
        return TRUE;
      }
      break;
    }
    case WM_DRAWITEM: {
      DRAWITEMSTRUCT* d = (DRAWITEMSTRUCT*)l;
      if (d->CtlID == IDC_LIST) {
        drawListItem(d);
        return TRUE;
      }
      if (d->CtlType == ODT_BUTTON) {
        drawButton(d, (d->CtlID == IDC_ADD || (d->CtlID >= IDC_GAME && d->CtlID <= IDC_DELETE)) ? T::card : T::bg);
        return TRUE;
      }
      break;
    }
    case WM_ERASEBKGND: {
      RECT r;
      GetClientRect(h, &r);
      FillRect((HDC)w, &r, g_brBg);
      return 1;
    }
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      paintMain(dc);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_CTLCOLORLISTBOX:  // zone vide sous les comptes : couleur de la carte (sinon blanc en thème sombre)
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT: {
      if ((HWND)l == g_search) {
        SetTextColor((HDC)w, T::text);
        SetBkColor((HDC)w, T::field);
        return (LRESULT)g_brField;
      }
      SetTextColor((HDC)w, T::text);
      SetBkColor((HDC)w, T::card);
      return (LRESULT)g_brCard;
    }
    case WM_SETTINGCHANGE:
      if (l && g_themeMode == 0 && wcscmp((const wchar_t*)l, L"ImmersiveColorSet") == 0) {
        applyThemeColors();
        refreshTheme();
      }
      return 0;
    case WM_APP + 8: {  // clic sur une valeur secrète : afficher / masquer
      std::string* f = (std::string*)l;
      doAction(*f);
      delete f;
      return 0;
    }
    case WM_INITMENUPOPUP:
      CheckMenuItem((HMENU)w, IDM_AUTOSTART, MF_BYCOMMAND | (autostartOn() ? MF_CHECKED : MF_UNCHECKED));
      return 0;
    case WM_COMMAND: {
      int id = LOWORD(w), code = HIWORD(w);
      if (id == IDC_LIST && code == LBN_SELCHANGE) {
        int i = (int)SendMessageW(g_list, LB_GETCURSEL, 0, 0);
        if (i >= 0 && (size_t)i < g_view.size()) {
          g_selId = g_accounts[(size_t)g_view[(size_t)i]]["id"].str();
          clearSecrets();
          g_scroll = 0;
          refreshAll();
        }
        return 0;
      }
      if (id == IDC_SEARCH && code == EN_CHANGE) {
        fillList();
        return 0;
      }
      switch (id) {
        case IDC_ADD:
          if (!g_locked)
            accountForm(nullptr);
          break;
        case IDC_EDIT:
          accountForm(selAccount());
          break;
        case IDC_DELETE:
          actDelete();
          break;
        case IDC_GAME:
          actGame();
          break;
        case IDC_MORE:
          moreMenu();
          break;
        case IDC_NAV_ALL:
        case IDC_NAV_ON:
        case IDC_NAV_OFF:
        case IDC_NAV_LOG:
          g_nav = id - IDC_NAV_ALL;
          refreshAll();
          applyNavVisibility();
          InvalidateRect(h, nullptr, TRUE);
          break;
        case IDM_THEME0:
        case IDM_THEME0 + 1:
        case IDM_THEME0 + 2:
          setThemeMode(id - IDM_THEME0);
          break;
        case IDC_TOTP:
          actTotp();
          break;
        case IDC_CHECK2FA:
          actCheck2fa();
          break;
        case IDC_APIREFRESH:
          actApi(false);
          break;
        case IDC_APICONNECT:
          actApi(true);
          break;
        case IDC_NAME:
          actName();
          break;
        case IDC_SETTINGS:
          if (!g_locked)
            settingsForm();
          break;
        case IDC_CALIB:
          if (!g_locked)
            showCalib();
          break;
        case IDC_STOP:
        case IDM_TSTOP:
          postStop();
          break;
        case IDC_LOCK:
          if (g_locked)
            unlockFlow();
          else {
            Result r = awaitCall([] { return g_api->post("/lock"); });
            (void)r;
            handleLocked();
          }
          break;
        case IDM_OPEN:
          showMain();
          break;
        case IDM_HIDE:
          ShowWindow(h, SW_HIDE);
          break;
        case IDM_QUIT:
          quitApp();
          break;
        case IDM_CLEARLOG:
          SetWindowTextW(g_log, L"");
          break;
        case IDM_AUTOSTART:
          setAutostart(!autostartOn());
          break;
        case IDM_ABOUT:
          msgBox(std::wstring(APP_NAME) + L" " + APP_VERSION +
                     tr(L"\n\nApplication Windows native (Win32) pour changer de compte VRChat.\nLe moteur natif "
                        L"(vamcore.dll) tourne dans l'application, sans serveur local ; vos secrets restent chiffrés (AES-256-GCM) dans le coffre.\n\nUsage "
                        L"personnel uniquement."),
                 MB_ICONINFORMATION);
          break;
      }
      return 0;
    }
    case WM_TIMER:
      if (w == 3)
        clearClipboardIfMine();
      else if (w == 1)
        onTick();
      else if (w == 2) {
        std::thread([] {
          Result r = g_api->get("/state");
          PostMessageW(g_main, WM_APP_STATE, r.status == 0 ? (WPARAM)-1 : (WPARAM)(r.data["unlocked"].flag() ? 1 : 0),
                       0);
        }).detach();
      }
      return 0;
    case WM_APP_EVENT: {
      js::Value* e = (js::Value*)l;
      onEvent(*e);
      delete e;
      return 0;
    }
    case WM_APP + 7: {  // nouveau code TOTP
      std::string* id = (std::string*)w;
      Result* r = (Result*)l;
      if (r->ok && g_totp.on && g_totp.id == *id)
        applyTotp(*id, r->data);
      else if (!r->ok && r->locked())
        handleLocked();
      else if (!r->ok && g_totp.on) {
        g_totp.fetched = GetTickCount64();
        g_totp.remaining = 5;
      }  // erreur : on réessaie dans 5 s
      delete id;
      delete r;
      return 0;
    }
    case WM_APP_STATE: {
      int st = (int)w;
      if (st == -1) {  // moteur injoignable : on le relance
        if (!g_quitting) {
          if (!g_locked)
            handleLocked();
          if (bootEngine() && IsWindowVisible(g_main))
            PostMessageW(h, WM_APP_PROMPT, 0, 0);
        }
      } else if (st == 0 && !g_locked) {
        handleLocked();  // verrouillage automatique par inactivité côté moteur
      }
      return 0;
    }
    case WM_APP_BOOT:
      if (bootEngine() && !g_background)
        unlockFlow();
      return 0;
    case WM_APP_PROMPT:
      if (g_locked && !g_prompting && IsWindowVisible(h) && !IsIconic(h))
        unlockFlow();
      return 0;
    case WM_APP_SHOW:
      showMain();
      return 0;
    case WM_TRAY:
      if (LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == WM_LBUTTONDBLCLK)
        showMain();
      else if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU)
        trayMenu();
      return 0;
    case WM_CLOSE:
      if (g_quitting)
        break;
      ShowWindow(h, SW_HIDE);  // la croix réduit dans la zone de notification ; « Quitter » ferme vraiment
      if (g_firstHide) {
        g_firstHide = false;
        notify(APP_NAME, tr(L"L'application continue en arrière-plan. Clic droit sur l'icône pour quitter."), false);
      }
      return 0;
    case WM_DESTROY:
      KillTimer(h, 1);
      KillTimer(h, 2);
      PostQuitMessage(0);
      return 0;
    default:
      if (m == g_msgTaskbar && m != 0) {
        g_trayAdded = false;
        addTray();
        updateTray();
        return 0;
      }
  }
  return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  g_inst = inst;
  std::wstring cmd = GetCommandLineW();
  g_background = cmd.find(L"--background") != std::wstring::npos;
  HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\VRCAccountManagerNative");
  if (GetLastError() == ERROR_ALREADY_EXISTS) {  // déjà lancé : on ramène la fenêtre existante
    HWND other = FindWindowW(L"VRCMain", nullptr);
    if (other)
      PostMessageW(other, WM_APP_SHOW, 0, 0);
    return 0;
  }
  INITCOMMONCONTROLSEX ic{sizeof ic, ICC_WIN95_CLASSES | ICC_BAR_CLASSES};
  InitCommonControlsEx(&ic);
  migrateOldData();
  loadThemeMode();
  loadLang();
  applyThemeColors();
  g_dpi = windowDpi(nullptr);
  rebuildFonts();
  g_api = new Api();
  g_msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");
  registerFormClass();
  int sm = GetSystemMetrics(SM_CXSMICON);
  g_icoIdle = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_TRAY_IDLE), IMAGE_ICON, sm, sm, 0);
  g_icoBusy = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_TRAY_BUSY), IMAGE_ICON, sm, sm, 0);
  g_icoOk = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_TRAY_OK), IMAGE_ICON, sm, sm, 0);

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = mainProc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = nullptr;
  wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                               GetSystemMetrics(SM_CYICON), 0);
  wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, sm, sm, 0);
  wc.lpszClassName = L"VRCMain";
  RegisterClassExW(&wc);
  WNDCLASSW dc{};
  dc.lpfnWndProc = detailProc;
  dc.hInstance = inst;
  dc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  dc.lpszClassName = L"VRCDetail";
  RegisterClassW(&dc);

  g_main = CreateWindowExW(0, L"VRCMain", APP_NAME, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                           S(1180), S(800), nullptr, nullptr, inst, nullptr);
  createMini();
  refreshTheme();
  addTray();
  layoutMain();
  refreshAll();
  if (!g_background)
    ShowWindow(g_main, SW_SHOW);
  PostMessageW(g_main, WM_APP_BOOT, 0, 0);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (g_main && (msg.hwnd == g_main || IsChild(g_main, msg.hwnd)) && IsDialogMessageW(g_main, &msg))
      continue;
    if (g_calib && IsChild(g_calib, msg.hwnd) && IsDialogMessageW(g_calib, &msg))
      continue;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  stopStreamThread();
  CoreClient::stop();  // arrête une séquence en cours et referme le coffre (clés effacées de la mémoire)
  removeTray();
  CloseHandle(mtx);
  return 0;
}
