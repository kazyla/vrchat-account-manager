// ===================== Partie 3 : actions, dialogues, calibration, barre d'arrêt, zone de notification =====================
static void wipeForm(Form& f) {
  for (auto& x : f.fields)
    if (x.kind == FK_PASS || x.kind == FK_TEXT) SecureZeroMemory(x.value.empty() ? nullptr : &x.value[0], x.value.size() * sizeof(wchar_t));
}

// ---------- thème (préférence d'interface, stockée à part du moteur) ----------
static std::wstring iniPath() { return dataDir() + L"interface.ini"; }
static void loadThemeMode() {
  wchar_t b[32] = L"";
  GetPrivateProfileStringW(L"interface", L"theme", L"system", b, 32, iniPath().c_str());
  g_themeMode = wcscmp(b, L"light") == 0 ? 1 : wcscmp(b, L"dark") == 0 ? 2 : 0;
}
static void loadLang() {
  wchar_t b[16] = L"";
  GetPrivateProfileStringW(L"interface", L"lang", L"auto", b, 16, iniPath().c_str());
  applyLangPref(wcscmp(b, L"fr") == 0 ? LANG_FR : wcscmp(b, L"en") == 0 ? LANG_EN : wcscmp(b, L"zh") == 0 ? LANG_ZH : -1);
}
static void relabelUi();
static void setLangPref(int pref) {
  CreateDirectoryW(dataDir().c_str(), nullptr);
  WritePrivateProfileStringW(L"interface", L"lang", pref == LANG_FR ? L"fr" : pref == LANG_EN ? L"en" : pref == LANG_ZH ? L"zh" : L"auto", iniPath().c_str());
  applyLangPref(pref);
  relabelUi();
}
static void setThemeMode(int mode) {
  g_themeMode = mode;
  CreateDirectoryW(dataDir().c_str(), nullptr);
  WritePrivateProfileStringW(L"interface", L"theme", mode == 1 ? L"light" : mode == 2 ? L"dark" : L"system", iniPath().c_str());
  applyThemeColors();
  refreshTheme();
}

// ---------- déverrouillage / création du coffre ----------
static void afterUnlock() {
  g_locked = false;
  startStream();
  loadAccounts();
  refreshAll();
  setStatusText(tr(L"Coffre déverrouillé"));
}
static bool unlockFlow() {
  if (g_prompting || !g_locked) return !g_locked;
  g_prompting = true;
  Result s = awaitCall([] { return g_api->get("/state"); });
  if (!s.ok) {
    g_prompting = false;
    msgBox(trf(L"Le moteur ne répond pas : {0}", {trDyn(W(s.error))}), MB_ICONERROR);
    return false;
  }
  bool exists = s.data["exists"].flag();
  Form f;
  f.title = exists ? tr(L"Déverrouiller le coffre") : tr(L"Créer le coffre chiffré");
  f.intro = exists ? tr(L"Saisissez votre mot de passe maître pour déchiffrer vos comptes.")
                   : tr(L"Premier lancement : choisissez un mot de passe maître. Il chiffre tous vos comptes (AES-256-GCM) et n'est jamais enregistré. S'il est perdu, vos données sont irrécupérables.");
  f.okText = exists ? tr(L"Déverrouiller") : tr(L"Créer le coffre");
  f.fields.push_back({"pw", tr(L"Mot de passe maître"), FK_PASS});
  if (!exists) f.fields.push_back({"pw2", tr(L"Confirmation"), FK_PASS});
  f.onOk = [exists](Form& fm) -> std::wstring {
    if (fm.text("pw").empty()) return tr(L"Saisissez le mot de passe maître.");
    if (!exists && fm.text("pw") != fm.text("pw2")) return tr(L"Les deux mots de passe ne correspondent pas.");
    js::Value b = js::Value::object();
    b.set("password", js::Value::string(U(fm.text("pw")))).set("create", js::Value::boolean(!exists));
    Result r = awaitCall([b] { return g_api->post("/unlock", b); });
    if (!r.ok) return W(r.error);
    g_api->setToken(r.data["token"].str());
    return L"";
  };
  bool ok = runForm(f, currentOwner());
  wipeForm(f);
  g_prompting = false;
  if (ok) afterUnlock();
  return ok;
}

// ---------- code reçu par e-mail pour l'API ----------
static bool apiCodeFlow(const std::string& id, const std::wstring& nick, HWND owner) {
  Form f;
  f.title = tr(L"Code e-mail VRChat");
  f.intro = trf(L"VRChat a envoyé un code à 6 chiffres par e-mail au compte « {0} ». Saisissez-le pour finaliser la connexion à l'API.", {nick});
  f.okText = tr(L"Valider");
  f.fields.push_back({"code", tr(L"Code"), FK_TEXT});
  f.onOk = [id](Form& fm) -> std::wstring {
    std::wstring c = trim(fm.text("code"));
    if (c.empty()) return tr(L"Saisissez le code reçu.");
    js::Value b = js::Value::object();
    b.set("code", js::Value::string(U(c)));
    Result r = awaitCall([id, b] { return g_api->post("/accounts/" + id + "/api-email-code", b); });
    if (r.locked()) { handleLocked(); return tr(L"Coffre verrouillé."); }
    return r.ok ? L"" : W(r.error);
  };
  return runForm(f, owner);
}

// ---------- formulaire de compte ----------
static void accountForm(const js::Value* a) {
  bool edit = a != nullptr;
  std::string id = edit ? (*a)["id"].str() : "";
  Form f;
  f.title = edit ? trf(L"Modifier « {0} »", {W((*a)["nickname"].str())}) : std::wstring(tr(L"Ajouter un compte"));
  f.intro = edit ? tr(L"Laissez un champ secret vide pour le conserver tel quel.") : tr(L"Le mot de passe et la clé OTP sont chiffrés (AES-256-GCM) dans le coffre ; ils ne sont jamais écrits en clair sur le disque.");
  Field n{"nickname", tr(L"Pseudo (nom affiché)"), FK_TEXT};
  Field u{"username", tr(L"Identifiant (e-mail)"), FK_TEXT};
  if (edit) { n.value = W((*a)["nickname"].str()); u.value = W((*a)["username"].str()); }
  f.fields.push_back(n);
  f.fields.push_back(u);
  f.fields.push_back({"password", edit ? tr(L"Mot de passe (inchangé si vide)") : tr(L"Mot de passe"), FK_PASS});
  f.fields.push_back({"totp", edit ? tr(L"Clé OTP (inchangée si vide)") : tr(L"Clé OTP (facultatif)"), FK_PASS});
  Field info{"", tr(L"Clé OTP : clé secrète (base32) ou lien otpauth:// fourni par le site lors de l'activation de la double authentification."), FK_INFO};
  f.fields.push_back(info);
  if (edit && (*a)["hasTotp"].flag()) {
    Field c{"clear", tr(L"Supprimer la clé OTP enregistrée"), FK_CHECK};
    f.fields.push_back(c);
  }
  f.okText = edit ? tr(L"Enregistrer") : tr(L"Ajouter");
  f.onOk = [edit, id](Form& fm) -> std::wstring {
    std::wstring nick = trim(fm.text("nickname")), user = trim(fm.text("username"));
    if (nick.empty() || user.empty()) return tr(L"Le pseudo et l'identifiant sont obligatoires.");
    if (!edit && fm.text("password").empty()) return tr(L"Le mot de passe est obligatoire.");
    js::Value b = js::Value::object();
    b.set("nickname", js::Value::string(U(nick))).set("username", js::Value::string(U(user)));
    if (!fm.text("password").empty()) b.set("password", js::Value::string(U(fm.text("password"))));
    if (!trim(fm.text("totp")).empty()) b.set("totpInput", js::Value::string(U(trim(fm.text("totp")))));
    if (fm.checked("clear")) b.set("clearTotp", js::Value::boolean(true));
    Result r = awaitCall([edit, id, b] { return edit ? g_api->put("/accounts/" + id, b) : g_api->post("/accounts", b); });
    if (r.locked()) { handleLocked(); return tr(L"Coffre verrouillé."); }
    if (!r.ok) return W(r.error);
    if (!edit && r.data["id"].isString()) g_selId = r.data["id"].str();
    return L"";
  };
  bool ok = runForm(f, currentOwner());
  wipeForm(f);
  if (ok) { clearSecrets(); loadAccounts(); }
}

// ---------- actions sur le compte sélectionné ----------
static void actDelete() {
  const js::Value* a = selAccount();
  if (!a) return;
  std::string id = (*a)["id"].str();
  if (msgBox(trf(L"Supprimer définitivement « {0} » (mot de passe, clé OTP et session compris) ?", {W((*a)["nickname"].str())}), MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES) return;
  Result r = awaitCall([id] { return g_api->del("/accounts/" + id); });
  if (okResult(r)) { clearSecrets(); g_selId.clear(); loadAccounts(); }
}
static void actGame() {
  const js::Value* a = selAccount();
  if (!a) return;
  std::string id = (*a)["id"].str();
  Result r = awaitCall([id] { return g_api->post("/accounts/" + id + "/game-login"); });
  okResult(r);
}
static void actReveal(const char* field) {
  const js::Value* a = selAccount();
  if (!a) return;
  std::string id = (*a)["id"].str();
  if (findReveal(id, field)) { dropReveal(id, field); refreshAll(); return; }
  js::Value b = js::Value::object();
  b.set("field", js::Value::string(field));
  Result r = awaitCall([id, b] { return g_api->post("/accounts/" + id + "/reveal", b); });
  if (!okResult(r)) return;
  g_reveals.push_back({id, field, W(r.data["value"].str()), GetTickCount64() + 20000});  // masqué après 20 s
  refreshAll();
}
static void applyTotp(const std::string& id, const js::Value& d) {
  g_totp.on = true;
  g_totp.id = id;
  g_totp.code = d["code"].str();
  g_totp.remaining = d["remaining"].num(30);
  g_totp.period = (int)d["period"].num(30);
  g_totp.fetched = GetTickCount64();
}
static void actTotp() {
  const js::Value* a = selAccount();
  if (!a) return;
  std::string id = (*a)["id"].str();
  if (g_totp.on && g_totp.id == id) { clearSecrets(); refreshAll(); return; }
  Result r = awaitCall([id] { return g_api->get("/accounts/" + id + "/totp"); });
  if (!okResult(r)) return;
  applyTotp(id, r.data);
  refreshAll();
}
static void actApi(bool connect) {
  const js::Value* a = selAccount();
  if (!a) return;
  std::string id = (*a)["id"].str();
  std::wstring nick = W((*a)["nickname"].str());
  js::Value b = js::Value::object();
  b.set("connect", js::Value::boolean(connect));
  setStatusText(tr(L"Interrogation de l'API VRChat…"));
  Result r = awaitCall([id, b] { return g_api->post("/accounts/" + id + "/api-status", b); });
  setStatusText(tr(L"Prêt"));
  if (!okResult(r)) return;
  std::string api = r.data["api"].str();
  if (api == "needEmailCode") {
    apiCodeFlow(id, nick, currentOwner());
  } else if (api == "nosession") {
    msgBox(tr(L"Aucune session API enregistrée : utilisez « Connexion API »."), MB_ICONWARNING);
  } else if (api == "expired") {
    msgBox(tr(L"Session API expirée : utilisez « Connexion API »."), MB_ICONWARNING);
  } else {
    std::string us = r.data["userState"].str();
    std::wstring t = us == "online" ? tr(L"en ligne dans le jeu") : us == "active" ? tr(L"actif (site/API), pas dans le jeu") : us == "offline" ? tr(L"hors ligne") : W(us);
    std::wstring who = W(r.data["displayName"].str());
    std::wstring msg = trf(L"Session API valide{0}. L'API sert uniquement à changer le pseudo : il n'est pas nécessaire d'être dans un monde VRChat.", {who.empty() ? std::wstring() : L" (" + who + L")"});
    msg += L"\n\n" + trf(L"Présence actuelle : {0}.", {t});
    msgBox(msg, MB_ICONINFORMATION);
  }
  loadAccounts();
}
static void actCheck2fa() {
  const js::Value* a = selAccount();
  if (!a) return;
  std::string id = (*a)["id"].str();
  if (msgBox(tr(L"Cette vérification interroge l'API VRChat (une seule requête). Si le compte utilise le code par e-mail, VRChat enverra un e-mail. Continuer ?"), MB_ICONQUESTION | MB_YESNO) != IDYES) return;
  Result r = awaitCall([id] { return g_api->post("/accounts/" + id + "/check-2fa"); });
  if (!okResult(r)) return;
  std::string m = r.data["method"].str();
  bool key = r.data["hasKey"].flag();
  std::wstring t = m == "totp" ? (key ? tr(L"TOTP actif : la clé enregistrée sera utilisée automatiquement.") : tr(L"TOTP actif, mais aucune clé OTP enregistrée : ajoutez-la avec « Modifier »."))
                 : m == "emailOtp" ? tr(L"Code par e-mail : une fenêtre vous demandera le code à chaque connexion.")
                 : m == "none" ? tr(L"Aucune double authentification.") : tr(L"Méthode non prise en charge.");
  msgBox(t, (m == "totp" && !key) ? MB_ICONWARNING : MB_ICONINFORMATION);
  loadAccounts();
}
static void actName() {
  const js::Value* a = selAccount();
  if (!a) return;
  std::string id = (*a)["id"].str();
  std::wstring nick = W((*a)["nickname"].str());
  auto result = std::make_shared<std::wstring>();
  Form f;
  f.title = tr(L"Changer le pseudo VRChat");
  f.intro = tr(L"Le nouveau pseudo est appliqué via l'API VRChat (soumis à ses règles et à ses délais).");
  f.okText = tr(L"Changer");
  Field n{"name", tr(L"Nouveau pseudo"), FK_TEXT};
  n.value = W((*a)["displayName"].str());
  f.fields.push_back(n);
  f.onOk = [id, nick, result](Form& fm) -> std::wstring {
    std::wstring name = trim(fm.text("name"));
    if (name.empty()) return tr(L"Saisissez le nouveau pseudo.");
    js::Value b = js::Value::object();
    b.set("displayName", js::Value::string(U(name)));
    auto call = [id, b] { return awaitCall([id, b] { return g_api->post("/accounts/" + id + "/display-name", b); }); };
    Result r = call();
    if (r.locked()) { handleLocked(); return tr(L"Coffre verrouillé."); }
    if (r.ok && r.data["status"].str() == "needEmailCode") {
      if (!apiCodeFlow(id, nick, fm.hwnd)) return tr(L"Code non validé : le pseudo n'a pas été changé.");
      r = call();
      if (!r.ok) return W(r.error);
      if (r.data["status"].str() == "needEmailCode") return tr(L"VRChat demande encore un code : réessayez.");
    }
    if (!r.ok) return W(r.error);
    *result = W(r.data["displayName"].str());
    return L"";
  };
  if (runForm(f, currentOwner())) {
    msgBox(trf(L"Pseudo VRChat changé : {0}", {*result}), MB_ICONINFORMATION);
    loadAccounts();
  }
}

// ---------- réglages ----------
struct SDef { const char* key; const wchar_t* label; int kind; };
static const SDef kSettings[] = {
  {"userAgent", L"User-Agent de secours (l'e-mail du compte est utilisé automatiquement)", FK_TEXT},
  {"turbo", L"Mode turbo (clics ultra rapides)", FK_CHECK},
  {"clickDelayMs", L"Délai entre clics, ms (1–200)", FK_TEXT},
  {"speed", L"Vitesse globale (0,5–10)", FK_TEXT},
  {"actionDelayMs", L"Pause entre actions, ms (50–5000)", FK_TEXT},
  {"stepTimeoutMs", L"Délai max. par étape, ms (2000–120000)", FK_TEXT},
  {"confidence", L"Confiance de reconnaissance (0,5–0,99)", FK_TEXT},
  {"inputMode", L"Saisie du texte", FK_COMBO},
  {"typingDelayMs", L"Délai de frappe, ms (0–500)", FK_TEXT},
  {"screen", L"Écran du jeu", FK_COMBO},
  {"windowTitle", L"Titre de la fenêtre du jeu", FK_TEXT},
  {"totpMinRemainingSec", L"TOTP : attendre si moins de … s (1–15)", FK_TEXT},
  {"idleLockMinutes", L"Verrouillage auto, minutes (0 = jamais)", FK_TEXT},
  {"parkDelayMs", L"Délai avant garage du curseur, ms (0–1000)", FK_TEXT},
  {"holdMs", L"Durée d'appui du clic, ms (0–200)", FK_TEXT},
  {"settleMs", L"Stabilisation avant clic, ms (0–300)", FK_TEXT},
  {"apiMinIntervalMs", L"Intervalle min. entre requêtes API, ms", FK_TEXT},
  {"escLongPressMs", L"Appui long Échap, ms (300–5000)", FK_TEXT},
  {"mouseMoveThresholdPx", L"Seuil de mouvement souris, px (20–1000)", FK_TEXT},
  {"stopOnMouseMove", L"Arrêter si je bouge la souris", FK_CHECK},
};
static void settingsForm() {
  Result cur = awaitCall([] { return g_api->get("/settings"); });
  if (!okResult(cur)) return;
  Result scr = awaitCall([] { return g_api->get("/screens"); });
  std::vector<std::string> screenVals{"auto"};
  std::vector<std::wstring> screenOpts{tr(L"Automatique")};
  if (scr.ok)
    for (size_t i = 0; i < scr.data.size(); i++) {
      const js::Value& s = scr.data[i];
      screenVals.push_back(js::Value::numText(s["index"].num()));
      screenOpts.push_back(trf(L"Écran {0} ({1}×{2})", {std::to_wstring((int)s["index"].num() + 1), std::to_wstring((int)s["w"].num()), std::to_wstring((int)s["h"].num())}) + (s["primary"].flag() ? std::wstring(tr(L" — principal")) : std::wstring()));
    }
  Form f;
  f.title = tr(L"Réglages");
  f.width = 640;
  f.labelW = 300;
  f.okText = tr(L"Enregistrer");
  auto newTheme = std::make_shared<int>(g_themeMode);
  {
    Field t{"__theme", tr(L"Thème de l'interface"), FK_COMBO};
    t.opts = {tr(L"Suivre Windows (par défaut)"), tr(L"Clair"), tr(L"Sombre")};
    t.sel = g_themeMode;
    f.fields.push_back(t);
  }
  auto newLang = std::make_shared<int>(g_langPref);
  {
    Field t{"__lang", tr(L"Langue"), FK_COMBO};
    t.opts = {tr(L"Suivre le PC (par défaut)"), L"Français", L"English", L"简体中文"};
    t.sel = g_langPref + 1;
    f.fields.push_back(t);
  }
  std::string curScreen = cur.data["screen"].str("auto");
  for (const SDef& d : kSettings) {
    Field x{d.key, tr(d.label), d.kind};
    const js::Value& v = cur.data[d.key];
    if (d.kind == FK_CHECK) x.checked = v.flag();
    else if (d.kind == FK_COMBO) {
      if (std::string(d.key) == "inputMode") { x.opts = {tr(L"Coller (rapide)"), tr(L"Taper touche par touche")}; x.sel = v.str() == "type" ? 1 : 0; }
      else {
        x.opts = screenOpts;
        for (size_t i = 0; i < screenVals.size(); i++) if (screenVals[i] == curScreen) x.sel = (int)i;
      }
    } else x.value = W(v.str());
    f.fields.push_back(x);
  }
  f.onOk = [screenVals, newTheme, newLang](Form& fm) -> std::wstring {
    *newTheme = std::max(0, fm.sel("__theme"));
    *newLang = std::max(0, fm.sel("__lang")) - 1;
    js::Value b = js::Value::object();
    for (const SDef& d : kSettings) {
      std::string k = d.key;
      if (d.kind == FK_CHECK) b.set(k, js::Value::boolean(fm.checked(k)));
      else if (d.kind == FK_COMBO) {
        if (k == "inputMode") b.set(k, js::Value::string(fm.sel(k) == 1 ? "type" : "paste"));
        else {
          const std::string& sv = screenVals[(size_t)std::max(0, fm.sel(k))];
          b.set(k, sv == "auto" ? js::Value::string("auto") : js::Value::number(std::atof(sv.c_str())));
        }
      } else if (k == "userAgent" || k == "windowTitle") {
        b.set(k, js::Value::string(U(trim(fm.text(k)))));
      } else {
        std::wstring t = trim(fm.text(k));
        for (auto& c : t) if (c == L',') c = L'.';
        wchar_t* end = nullptr;
        double n = wcstod(t.c_str(), &end);
        if (t.empty() || *end) return trf(L"« {0} » doit être un nombre.", {tr(d.label)});
        b.set(k, js::Value::number(n));
      }
    }
    Result r = awaitCall([b] { return g_api->put("/settings", b); });
    if (r.locked()) { handleLocked(); return tr(L"Coffre verrouillé."); }
    return r.ok ? L"" : W(r.error);
  };
  bool saved = runForm(f, currentOwner());
  if (saved && *newTheme != g_themeMode) setThemeMode(*newTheme);
  if (saved && *newLang != g_langPref) setLangPref(*newLang);
}

// ---------- barre d'arrêt (pendant la connexion dans le jeu) ----------
static const wchar_t* kMiniClass = L"VRCMini";
static HBRUSH g_miniBrush;
static LRESULT CALLBACK miniProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
    case WM_COMMAND:
      if (LOWORD(w) == IDC_MINI_STOP) postStop();
      return 0;
    case WM_DRAWITEM: {
      DRAWITEMSTRUCT* d = (DRAWITEMSTRUCT*)l;
      if (d->CtlType == ODT_BUTTON) { drawButton(d, RGB(28, 34, 58)); return TRUE; }
      break;
    }
    case WM_CTLCOLORSTATIC:
      SetTextColor((HDC)w, RGB(240, 244, 255));
      SetBkMode((HDC)w, TRANSPARENT);
      return (LRESULT)g_miniBrush;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
  }
  return DefWindowProcW(h, m, w, l);
}
static void createMini() {
  g_miniBrush = CreateSolidBrush(RGB(28, 34, 58));
  WNDCLASSW wc{};
  wc.lpfnWndProc = miniProc;
  wc.hInstance = g_inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = g_miniBrush;
  wc.lpszClassName = kMiniClass;
  RegisterClassW(&wc);
  g_mini = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kMiniClass, L"", WS_POPUP, 0, 0, S(520), S(48), nullptr, nullptr, g_inst, nullptr);
  g_miniText = CreateWindowExW(0, L"STATIC", tr(L"Connexion en cours…"), WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, S(14), S(6), S(360), S(36), g_mini, nullptr, g_inst, nullptr);
  mkButton(g_mini, tr(L"■  Arrêter (F9)"), BK_DANGER, S(378), S(8), S(130), S(32), IDC_MINI_STOP);
  applyFont(g_mini);
}
static void showMini(bool on, const std::wstring& text) {
  if (!g_mini) return;
  if (on) {
    SetWindowTextW(g_miniText, text.c_str());
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    int w = S(520);
    SetWindowPos(g_mini, HWND_TOPMOST, mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - w) / 2, mi.rcWork.top + S(6), w, S(48), SWP_NOACTIVATE | SWP_SHOWWINDOW);
  } else {
    ShowWindow(g_mini, SW_HIDE);
  }
}

// ---------- fenêtre de calibration (pop-up en bas à droite, toujours visible) ----------
static const wchar_t* kCalibClass = L"VRCCalib";
static HWND g_calib, g_calibList, g_calibHint, g_calibLive;
static js::Value g_steps = js::Value::array();
enum { IDC_CAL_LIST = 3001, IDC_CAL_GO, IDC_CAL_TEST, IDC_CAL_RESET, IDC_CAL_CLOSE };
static int calibSel() { return (int)SendMessageW(g_calibList, LB_GETCURSEL, 0, 0); }
static void calibFill() {
  int keep = calibSel();
  SendMessageW(g_calibList, LB_RESETCONTENT, 0, 0);
  for (size_t i = 0; i < g_steps.size(); i++) {
    const js::Value& s = g_steps[i];
    std::string src = s["source"].str();
    std::wstring state = src == "user" ? tr(L"✔ calibré") : src == "default" ? tr(L"modèle intégré") : tr(L"⚠ à calibrer");
    SendMessageW(g_calibList, LB_ADDSTRING, 0, (LPARAM)(W(s["label"].str()) + L"  —  " + state).c_str());
  }
  if (g_steps.size()) SendMessageW(g_calibList, LB_SETCURSEL, keep >= 0 ? keep : 0, 0);
  int i = calibSel();
  SetWindowTextW(g_calibHint, i >= 0 && (size_t)i < g_steps.size() ? W(g_steps[(size_t)i]["hint"].str()).c_str() : L"");
}
static void calibReload() {
  if (g_locked) return;
  Result r = awaitCall([] { return g_api->get("/calibration"); });
  if (!okResult(r, true)) return;
  g_steps = r.data;
  calibFill();
}
static void calibAction(int id) {
  int i = calibSel();
  if (i < 0 || (size_t)i >= g_steps.size()) return;
  std::string step = g_steps[(size_t)i]["id"].str();
  Result r;
  if (id == IDC_CAL_GO) r = awaitCall([step] { return g_api->post("/calibration/" + step + "/start"); });
  else if (id == IDC_CAL_TEST) r = awaitCall([step] { return g_api->post("/calibration/" + step + "/test"); });
  else {
    if (g_steps[(size_t)i]["source"].str() != "user") { msgBox(tr(L"Aucune calibration personnelle à supprimer pour cette étape."), MB_ICONINFORMATION); return; }
    r = awaitCall([step] { return g_api->del("/calibration/" + step); });
    calibReload();
  }
  okResult(r);
}
static LRESULT CALLBACK calibProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
    case WM_COMMAND: {
      int id = LOWORD(w);
      if (id == IDC_CAL_LIST && HIWORD(w) == LBN_SELCHANGE) { calibFill(); return 0; }
      if (id == IDC_CAL_CLOSE) { ShowWindow(h, SW_HIDE); return 0; }
      if (HIWORD(w) != BN_CLICKED && id != IDC_CAL_LIST) break;
      if (id == IDC_CAL_GO || id == IDC_CAL_TEST || id == IDC_CAL_RESET) { calibAction(id); return 0; }
      break;
    }
    case WM_DRAWITEM: {
      DRAWITEMSTRUCT* d = (DRAWITEMSTRUCT*)l;
      if (d->CtlType == ODT_BUTTON) { drawButton(d, T::card); return TRUE; }
      break;
    }
    case WM_ERASEBKGND: {
      RECT r;
      GetClientRect(h, &r);
      FillRect((HDC)w, &r, g_brCard);
      return 1;
    }
    case WM_CTLCOLORLISTBOX:
      SetTextColor((HDC)w, T::text);
      SetBkColor((HDC)w, T::field);
      return (LRESULT)g_brField;
    case WM_CTLCOLORSTATIC: {
      SetTextColor((HDC)w, (HWND)l == g_calibLive ? T::accent : T::text);
      SetBkMode((HDC)w, TRANSPARENT);
      return (LRESULT)g_brCard;
    }
    case WM_CLOSE: ShowWindow(h, SW_HIDE); return 0;
  }
  return DefWindowProcW(h, m, w, l);
}
static void showCalib() {
  if (!g_calib) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = calibProc;
    wc.hInstance = g_inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(IDI_APP));
    wc.lpszClassName = kCalibClass;
    RegisterClassW(&wc);
    g_calib = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kCalibClass, tr(L"Calibration"), WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, S(440), S(420), nullptr, nullptr, g_inst, nullptr);
    auto mk = [&](const wchar_t* c, const wchar_t* t, DWORD st, DWORD ex, int x, int y, int w, int h, int id) {
      return CreateWindowExW(ex, c, t, WS_CHILD | WS_VISIBLE | st, S(x), S(y), S(w), S(h), g_calib, (HMENU)(INT_PTR)id, g_inst, nullptr);
    };
    mk(L"STATIC", tr(L"Étapes à calibrer (le jeu doit être ouvert à l'étape indiquée) :"), SS_LEFT, 0, 12, 10, 416, 18, -1);
    g_calibList = mk(L"LISTBOX", L"", LBS_NOTIFY | WS_VSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 12, 32, 416, 150, IDC_CAL_LIST);
    g_calibHint = mk(L"STATIC", L"", SS_LEFT, 0, 12, 188, 416, 50, -1);
    g_calibLive = mk(L"STATIC", L"", SS_LEFT, 0, 12, 244, 416, 52, -1);
    mkButton(g_calib, tr(L"Calibrer"), BK_PRIMARY, S(12), S(310), S(100), S(34), IDC_CAL_GO);
    mkButton(g_calib, tr(L"Tester"), BK_SECONDARY, S(118), S(310), S(100), S(34), IDC_CAL_TEST);
    mkButton(g_calib, tr(L"Réinitialiser"), BK_SECONDARY, S(224), S(310), S(100), S(34), IDC_CAL_RESET);
    mkButton(g_calib, tr(L"Fermer"), BK_SECONDARY, S(330), S(310), S(98), S(34), IDC_CAL_CLOSE);
    applyFont(g_calib);
    darkTitle(g_calib);
    themeCtl(g_calibList, L"DarkMode_Explorer");
    SendMessageW(g_calibLive, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
  }
  RECT wa;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
  RECT rc{0, 0, S(440), S(372)};
  AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
  int w = rc.right - rc.left, hh = rc.bottom - rc.top;
  SetWindowPos(g_calib, HWND_TOPMOST, wa.right - w - S(12), wa.bottom - hh - S(12), w, hh, SWP_SHOWWINDOW);  // en bas à droite
  calibReload();
}

// ---------- zone de notification ----------
static const UINT kTrayId = 1;
static NOTIFYICONDATAW trayData() {
  NOTIFYICONDATAW n{};
  n.cbSize = sizeof n;
  n.hWnd = g_main;
  n.uID = kTrayId;
  return n;
}
static void addTray() {
  NOTIFYICONDATAW n = trayData();
  n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  n.uCallbackMessage = WM_TRAY;
  n.hIcon = g_icoIdle;
  wcscpy(n.szTip, APP_NAME);
  g_trayAdded = Shell_NotifyIconW(NIM_ADD, &n) != FALSE;
}
static void updateTray() {
  if (!g_trayAdded) return;
  NOTIFYICONDATAW n = trayData();
  n.uFlags = NIF_ICON | NIF_TIP;
  n.hIcon = g_run.busy ? g_icoBusy : (anyConnected() ? g_icoOk : g_icoIdle);
  std::wstring tip = g_run.busy ? tr(L"VRC Account Manager — connexion en cours (F9 = arrêt)") : g_locked ? tr(L"VRC Account Manager — coffre verrouillé") : L"VRC Account Manager";
  wcsncpy(n.szTip, tip.c_str(), 127);
  Shell_NotifyIconW(NIM_MODIFY, &n);
}
static void notify(const std::wstring& title, const std::wstring& text, bool error) {
  if (!g_trayAdded) return;
  NOTIFYICONDATAW n = trayData();
  n.uFlags = NIF_INFO;
  wcsncpy(n.szInfoTitle, title.c_str(), 63);
  wcsncpy(n.szInfo, text.c_str(), 255);
  n.dwInfoFlags = error ? NIIF_WARNING : NIIF_INFO;
  Shell_NotifyIconW(NIM_MODIFY, &n);
}
static void removeTray() {
  if (!g_trayAdded) return;
  NOTIFYICONDATAW n = trayData();
  Shell_NotifyIconW(NIM_DELETE, &n);
  g_trayAdded = false;
}

// ---------- lancement avec Windows ----------
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool autostartOn() {
  HKEY k;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
  bool ok = RegQueryValueExW(k, L"VRCAccountManager", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
  RegCloseKey(k);
  return ok;
}
static void setAutostart(bool on) {
  HKEY k;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
  if (on) {
    wchar_t p[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, p, MAX_PATH * 2);
    std::wstring v = L"\"" + std::wstring(p) + L"\" --background";
    RegSetValueExW(k, L"VRCAccountManager", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
  } else {
    RegDeleteValueW(k, L"VRCAccountManager");
  }
  RegCloseKey(k);
}
