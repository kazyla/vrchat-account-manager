#pragma once
// ===================== Partie 3 : actions, dialogues, calibration, barre d'arrêt, zone de notification
// =====================
static void wipeForm(Form& f) {
  for (auto& x : f.fields)
    if (x.kind == FK_PASS || x.kind == FK_TEXT)
      SecureZeroMemory(x.value.empty() ? nullptr : &x.value[0], x.value.size() * sizeof(wchar_t));
}

// ---------- thème (préférence d'interface, stockée à part du moteur) ----------
static std::wstring iniPath() {
  return dataDir() + L"interface.ini";
}
static void loadThemeMode() {
  wchar_t b[32] = L"";
  GetPrivateProfileStringW(L"interface", L"theme", L"system", b, 32, iniPath().c_str());
  g_themeMode = wcscmp(b, L"light") == 0 ? 1 : wcscmp(b, L"dark") == 0 ? 2 : 0;
}
static void loadLang() {
  wchar_t b[16] = L"";
  GetPrivateProfileStringW(L"interface", L"lang", L"auto", b, 16, iniPath().c_str());
  applyLangPref(wcscmp(b, L"fr") == 0   ? LANG_FR
                : wcscmp(b, L"en") == 0 ? LANG_EN
                : wcscmp(b, L"zh") == 0 ? LANG_ZH
                                        : -1);
}
static void relabelUi();
static void setLangPref(int pref) {
  CreateDirectoryW(dataDir().c_str(), nullptr);
  WritePrivateProfileStringW(L"interface", L"lang",
                             pref == LANG_FR   ? L"fr"
                             : pref == LANG_EN ? L"en"
                             : pref == LANG_ZH ? L"zh"
                                               : L"auto",
                             iniPath().c_str());
  applyLangPref(pref);
  relabelUi();
}
static void setThemeMode(int mode) {
  g_themeMode = mode;
  CreateDirectoryW(dataDir().c_str(), nullptr);
  WritePrivateProfileStringW(L"interface", L"theme",
                             mode == 1   ? L"light"
                             : mode == 2 ? L"dark"
                                         : L"system",
                             iniPath().c_str());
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
  if (g_prompting || !g_locked)
    return !g_locked;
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
                   : tr(L"Premier lancement : choisissez un mot de passe maître. Il chiffre tous vos comptes "
                        L"(AES-256-GCM) et n'est jamais enregistré. S'il est perdu, vos données sont irrécupérables.");
  f.okText = exists ? tr(L"Déverrouiller") : tr(L"Créer le coffre");
  f.fields.push_back({"pw", tr(L"Mot de passe maître"), FK_PASS});
  if (!exists)
    f.fields.push_back({"pw2", tr(L"Confirmation"), FK_PASS});
  f.onOk = [exists](Form& fm) -> std::wstring {
    if (fm.text("pw").empty())
      return tr(L"Saisissez le mot de passe maître.");
    if (!exists && fm.text("pw") != fm.text("pw2"))
      return tr(L"Les deux mots de passe ne correspondent pas.");
    js::Value b = js::Value::object();
    b.set("password", js::Value::string(U(fm.text("pw")))).set("create", js::Value::boolean(!exists));
    Result r = awaitCall([b] { return g_api->post("/unlock", b); });
    if (!r.ok)
      return W(r.error);
    g_api->setToken(r.data["token"].str());
    return L"";
  };
  bool ok = runForm(f, currentOwner());
  wipeForm(f);
  g_prompting = false;
  if (ok)
    afterUnlock();
  return ok;
}

// ---------- code reçu par e-mail pour l'API ----------
static bool apiCodeFlow(const std::string& id, const std::wstring& nick, HWND owner) {
  Form f;
  f.title = tr(L"Code e-mail VRChat");
  f.intro =
      trf(L"VRChat a envoyé un code à 6 chiffres par e-mail au compte « {0} ». Saisissez-le pour finaliser la "
          L"connexion à l'API.",
          {nick});
  f.okText = tr(L"Valider");
  f.fields.push_back({"code", tr(L"Code"), FK_TEXT});
  f.onOk = [id](Form& fm) -> std::wstring {
    std::wstring c = trim(fm.text("code"));
    if (c.empty())
      return tr(L"Saisissez le code reçu.");
    js::Value b = js::Value::object();
    b.set("code", js::Value::string(U(c)));
    Result r = awaitCall([id, b] { return g_api->post("/accounts/" + id + "/api-email-code", b); });
    if (r.locked()) {
      handleLocked();
      return tr(L"Coffre verrouillé.");
    }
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
  f.intro = edit ? tr(L"Laissez un champ secret vide pour le conserver tel quel.")
                 : tr(L"Le mot de passe et la clé OTP sont chiffrés (AES-256-GCM) dans le coffre ; ils ne sont jamais "
                      L"écrits en clair sur le disque.");
  Field n{"nickname", tr(L"Pseudo (nom affiché)"), FK_TEXT};
  Field u{"username", tr(L"Identifiant (e-mail)"), FK_TEXT};
  if (edit) {
    n.value = W((*a)["nickname"].str());
    u.value = W((*a)["username"].str());
  }
  f.fields.push_back(n);
  f.fields.push_back(u);
  f.fields.push_back({"password", edit ? tr(L"Mot de passe (inchangé si vide)") : tr(L"Mot de passe"), FK_PASS});
  f.fields.push_back({"totp", edit ? tr(L"Clé OTP (inchangée si vide)") : tr(L"Clé OTP (facultatif)"), FK_PASS});
  Field info{"",
             tr(L"Clé OTP : clé secrète (base32) ou lien otpauth:// fourni par le site lors de l'activation de la "
                L"double authentification."),
             FK_INFO};
  f.fields.push_back(info);
  if (edit && (*a)["hasTotp"].flag()) {
    Field c{"clear", tr(L"Supprimer la clé OTP enregistrée"), FK_CHECK};
    f.fields.push_back(c);
  }
  f.okText = edit ? tr(L"Enregistrer") : tr(L"Ajouter");
  f.onOk = [edit, id](Form& fm) -> std::wstring {
    std::wstring nick = trim(fm.text("nickname")), user = trim(fm.text("username"));
    if (nick.empty() || user.empty())
      return tr(L"Le pseudo et l'identifiant sont obligatoires.");
    if (!edit && fm.text("password").empty())
      return tr(L"Le mot de passe est obligatoire.");
    js::Value b = js::Value::object();
    b.set("nickname", js::Value::string(U(nick))).set("username", js::Value::string(U(user)));
    if (!fm.text("password").empty())
      b.set("password", js::Value::string(U(fm.text("password"))));
    if (!trim(fm.text("totp")).empty())
      b.set("totpInput", js::Value::string(U(trim(fm.text("totp")))));
    if (fm.checked("clear"))
      b.set("clearTotp", js::Value::boolean(true));
    Result r =
        awaitCall([edit, id, b] { return edit ? g_api->put("/accounts/" + id, b) : g_api->post("/accounts", b); });
    if (r.locked()) {
      handleLocked();
      return tr(L"Coffre verrouillé.");
    }
    if (!r.ok)
      return W(r.error);
    if (!edit && r.data["id"].isString())
      g_selId = r.data["id"].str();
    return L"";
  };
  bool ok = runForm(f, currentOwner());
  wipeForm(f);
  if (ok) {
    clearSecrets();
    loadAccounts();
  }
}

// ---------- actions sur le compte sélectionné ----------
static void actDelete() {
  const js::Value* a = selAccount();
  if (!a)
    return;
  std::string id = (*a)["id"].str();
  if (msgBox(trf(L"Supprimer définitivement « {0} » (mot de passe, clé OTP et session compris) ?",
                 {W((*a)["nickname"].str())}),
             MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES)
    return;
  Result r = awaitCall([id] { return g_api->del("/accounts/" + id); });
  if (okResult(r)) {
    clearSecrets();
    g_selId.clear();
    loadAccounts();
  }
}
static void actGame() {
  const js::Value* a = selAccount();
  if (!a)
    return;
  std::string id = (*a)["id"].str();
  Result r = awaitCall([id] { return g_api->post("/accounts/" + id + "/game-login"); });
  okResult(r);
}
static void actReveal(const char* field) {
  const js::Value* a = selAccount();
  if (!a)
    return;
  std::string id = (*a)["id"].str();
  if (findReveal(id, field)) {
    dropReveal(id, field);
    refreshAll();
    return;
  }
  js::Value b = js::Value::object();
  b.set("field", js::Value::string(field));
  Result r = awaitCall([id, b] { return g_api->post("/accounts/" + id + "/reveal", b); });
  if (!okResult(r))
    return;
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
  if (!a)
    return;
  std::string id = (*a)["id"].str();
  if (g_totp.on && g_totp.id == id) {
    clearSecrets();
    refreshAll();
    return;
  }
  Result r = awaitCall([id] { return g_api->get("/accounts/" + id + "/totp"); });
  if (!okResult(r))
    return;
  applyTotp(id, r.data);
  refreshAll();
}
static void actApi(bool connect) {
  const js::Value* a = selAccount();
  if (!a)
    return;
  std::string id = (*a)["id"].str();
  std::wstring nick = W((*a)["nickname"].str());
  js::Value b = js::Value::object();
  b.set("connect", js::Value::boolean(connect));
  setStatusText(tr(L"Interrogation de l'API VRChat…"));
  Result r = awaitCall([id, b] { return g_api->post("/accounts/" + id + "/api-status", b); });
  setStatusText(tr(L"Prêt"));
  if (!okResult(r))
    return;
  std::string api = r.data["api"].str();
  if (api == "needEmailCode") {
    apiCodeFlow(id, nick, currentOwner());
  } else if (api == "nosession") {
    msgBox(tr(L"Aucune session API enregistrée : utilisez « Connexion API »."), MB_ICONWARNING);
  } else if (api == "expired") {
    msgBox(tr(L"Session API expirée : utilisez « Connexion API »."), MB_ICONWARNING);
  } else {
    std::string us = r.data["userState"].str();
    std::wstring t = us == "online"    ? tr(L"en ligne dans le jeu")
                     : us == "active"  ? tr(L"actif (site/API), pas dans le jeu")
                     : us == "offline" ? tr(L"hors ligne")
                                       : W(us);
    std::wstring who = W(r.data["displayName"].str());
    std::wstring msg =
        trf(L"Session API valide{0}. L'API sert uniquement à changer le pseudo : il n'est pas nécessaire d'être dans "
            L"un monde VRChat.",
            {who.empty() ? std::wstring() : L" (" + who + L")"});
    msg += L"\n\n" + trf(L"Présence actuelle : {0}.", {t});
    msgBox(msg, MB_ICONINFORMATION);
  }
  loadAccounts();
}
static void actCheck2fa() {
  const js::Value* a = selAccount();
  if (!a)
    return;
  std::string id = (*a)["id"].str();
  if (msgBox(tr(L"Cette vérification interroge l'API VRChat (une seule requête). Si le compte utilise le code par "
                L"e-mail, VRChat enverra un e-mail. Continuer ?"),
             MB_ICONQUESTION | MB_YESNO) != IDYES)
    return;
  Result r = awaitCall([id] { return g_api->post("/accounts/" + id + "/check-2fa"); });
  if (!okResult(r))
    return;
  std::string m = r.data["method"].str();
  bool key = r.data["hasKey"].flag();
  std::wstring t = m == "totp"
                       ? (key ? tr(L"TOTP actif : la clé enregistrée sera utilisée automatiquement.")
                              : tr(L"TOTP actif, mais aucune clé OTP enregistrée : ajoutez-la avec « Modifier »."))
                   : m == "emailOtp" ? tr(L"Code par e-mail : une fenêtre vous demandera le code à chaque connexion.")
                   : m == "none"     ? tr(L"Aucune double authentification.")
                                     : tr(L"Méthode non prise en charge.");
  msgBox(t, (m == "totp" && !key) ? MB_ICONWARNING : MB_ICONINFORMATION);
  loadAccounts();
}
static void actName() {
  const js::Value* a = selAccount();
  if (!a)
    return;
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
    if (name.empty())
      return tr(L"Saisissez le nouveau pseudo.");
    js::Value b = js::Value::object();
    b.set("displayName", js::Value::string(U(name)));
    auto call = [id, b] {
      return awaitCall([id, b] { return g_api->post("/accounts/" + id + "/display-name", b); });
    };
    Result r = call();
    if (r.locked()) {
      handleLocked();
      return tr(L"Coffre verrouillé.");
    }
    if (r.ok && r.data["status"].str() == "needEmailCode") {
      if (!apiCodeFlow(id, nick, fm.hwnd))
        return tr(L"Code non validé : le pseudo n'a pas été changé.");
      r = call();
      if (!r.ok)
        return W(r.error);
      if (r.data["status"].str() == "needEmailCode")
        return tr(L"VRChat demande encore un code : réessayez.");
    }
    if (!r.ok)
      return W(r.error);
    *result = W(r.data["displayName"].str());
    return L"";
  };
  if (runForm(f, currentOwner())) {
    msgBox(trf(L"Pseudo VRChat changé : {0}", {*result}), MB_ICONINFORMATION);
    loadAccounts();
  }
}

// ---------- réglages ----------
struct SDef {
  const char* key;
  const wchar_t* label;
  int kind;
};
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
  if (!okResult(cur))
    return;
  Result scr = awaitCall([] { return g_api->get("/screens"); });
  std::vector<std::string> screenVals{"auto"};
  std::vector<std::wstring> screenOpts{tr(L"Automatique")};
  if (scr.ok)
    for (size_t i = 0; i < scr.data.size(); i++) {
      const js::Value& s = scr.data[i];
      screenVals.push_back(js::Value::numText(s["index"].num()));
      screenOpts.push_back(
          trf(L"Écran {0} ({1}×{2})", {std::to_wstring((int)s["index"].num() + 1), std::to_wstring((int)s["w"].num()),
                                       std::to_wstring((int)s["h"].num())}) +
          (s["primary"].flag() ? std::wstring(tr(L" — principal")) : std::wstring()));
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
    if (d.kind == FK_CHECK)
      x.checked = v.flag();
    else if (d.kind == FK_COMBO) {
      if (std::string(d.key) == "inputMode") {
        x.opts = {tr(L"Coller (rapide)"), tr(L"Taper touche par touche")};
        x.sel = v.str() == "type" ? 1 : 0;
      } else {
        x.opts = screenOpts;
        for (size_t i = 0; i < screenVals.size(); i++)
          if (screenVals[i] == curScreen)
            x.sel = (int)i;
      }
    } else
      x.value = W(v.str());
    f.fields.push_back(x);
  }
  f.onOk = [screenVals, newTheme, newLang](Form& fm) -> std::wstring {
    *newTheme = std::max(0, fm.sel("__theme"));
    *newLang = std::max(0, fm.sel("__lang")) - 1;
    js::Value b = js::Value::object();
    for (const SDef& d : kSettings) {
      std::string k = d.key;
      if (d.kind == FK_CHECK)
        b.set(k, js::Value::boolean(fm.checked(k)));
      else if (d.kind == FK_COMBO) {
        if (k == "inputMode")
          b.set(k, js::Value::string(fm.sel(k) == 1 ? "type" : "paste"));
        else {
          const std::string& sv = screenVals[(size_t)std::max(0, fm.sel(k))];
          b.set(k, sv == "auto" ? js::Value::string("auto") : js::Value::number(std::atof(sv.c_str())));
        }
      } else if (k == "userAgent" || k == "windowTitle") {
        b.set(k, js::Value::string(U(trim(fm.text(k)))));
      } else {
        std::wstring t = trim(fm.text(k));
        for (auto& c : t)
          if (c == L',')
            c = L'.';
        wchar_t* end = nullptr;
        double n = wcstod(t.c_str(), &end);
        if (t.empty() || *end)
          return trf(L"« {0} » doit être un nombre.", {tr(d.label)});
        b.set(k, js::Value::number(n));
      }
    }
    Result r = awaitCall([b] { return g_api->put("/settings", b); });
    if (r.locked()) {
      handleLocked();
      return tr(L"Coffre verrouillé.");
    }
    return r.ok ? L"" : W(r.error);
  };
  bool saved = runForm(f, currentOwner());
  if (saved && *newTheme != g_themeMode)
    setThemeMode(*newTheme);
  if (saved && *newLang != g_langPref)
    setLangPref(*newLang);
}

// ---------- barre d'arrêt (pendant la connexion dans le jeu) ----------
static const wchar_t* kMiniClass = L"VRCMini";
static HBRUSH g_miniBrush;
static LRESULT CALLBACK miniProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
    case WM_COMMAND:
      if (LOWORD(w) == IDC_MINI_STOP)
        postStop();
      return 0;
    case WM_DRAWITEM: {
      DRAWITEMSTRUCT* d = (DRAWITEMSTRUCT*)l;
      if (d->CtlType == ODT_BUTTON) {
        drawButton(d, RGB(28, 34, 58));
        return TRUE;
      }
      break;
    }
    case WM_CTLCOLORSTATIC:
      SetTextColor((HDC)w, RGB(240, 244, 255));
      SetBkMode((HDC)w, TRANSPARENT);
      return (LRESULT)g_miniBrush;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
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
  g_mini = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kMiniClass, L"", WS_POPUP, 0, 0, S(520),
                           S(48), nullptr, nullptr, g_inst, nullptr);
  g_miniText = CreateWindowExW(0, L"STATIC", tr(L"Connexion en cours…"),
                               WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, S(14), S(6), S(360),
                               S(36), g_mini, nullptr, g_inst, nullptr);
  mkButton(g_mini, tr(L"■  Arrêter (F9)"), BK_DANGER, S(378), S(8), S(130), S(32), IDC_MINI_STOP);
  applyFont(g_mini);
}
static void showMini(bool on, const std::wstring& text) {
  if (!g_mini)
    return;
  if (on) {
    SetWindowTextW(g_miniText, text.c_str());
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    int w = S(520);
    SetWindowPos(g_mini, HWND_TOPMOST, mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - w) / 2,
                 mi.rcWork.top + S(6), w, S(48), SWP_NOACTIVATE | SWP_SHOWWINDOW);
  } else {
    ShowWindow(g_mini, SW_HIDE);
  }
}

// ---------- fenêtre de calibration (pop-up guidé en bas à droite, toujours visible) ----------
static const wchar_t* kCalibClass = L"VRCCalib";
static HWND g_calib, g_calibList, g_calibLive;
static HBRUSH g_brCalibBanner;
static js::Value g_steps = js::Value::array();
static std::wstring g_calibResult;  // dernier résultat (calibration / test), vide = consigne par défaut
static bool g_calibResultOk = true;
enum { IDC_CAL_LIST = 3001, IDC_CAL_GO, IDC_CAL_TEST, IDC_CAL_RESET };

// Textes lisibles par étape (titre court, consigne, écran) dans les trois langues ; repli : texte du moteur.
struct StepTxt {
  const char* id;
  int grp;
  const wchar_t* title[3];
  const wchar_t* hint[3];
};
static const wchar_t* const kGroups[5][3] = {{L"Menu rapide", L"Quick menu", L"快捷菜单"},
                                             {L"Grand menu", L"Big menu", L"大菜单"},
                                             {L"Écran de connexion", L"Login screen", L"登录界面"},
                                             {L"Écran du code", L"Code screen", L"验证码界面"},
                                             {L"En jeu", L"In game", L"游戏中"}};
static const StepTxt kStepTxt[] = {
    {"gear",
     0,
     {L"Engrenage ⚙", L"Gear ⚙", L"齿轮 ⚙"},
     {L"Ouvrez le menu rapide (Échap) : l'engrenage est tout à droite de la barre du bas.",
      L"Open the quick menu (Esc): the gear is at the far right of the bottom bar.",
      L"打开快捷菜单（Esc）：齿轮位于底部栏最右侧。"}},
    {"expand",
     0,
     {L"Icône « agrandir »", L"“Expand” icon", L"“展开”图标"},
     {L"Dans le panneau « Paramètres » du menu rapide, en haut à droite.",
      L"In the “Settings” panel of the quick menu, top right.", L"在快捷菜单的“设置”面板右上角。"}},
    {"switchAccount",
     1,
     {L"« Changer de compte »", L"“Switch account”", L"“切换账号”"},
     {L"Grand menu, colonne PARAMÈTRES, premier bouton. Visez le centre du bouton.",
      L"Big menu, SETTINGS column, first button. Aim at the center of the button.",
      L"大菜单“设置”栏的第一个按钮。请对准按钮中心。"}},
    {"confirmLogout",
     1,
     {L"« OUI » (déconnexion)", L"“YES” (log out)", L"“是”（退出登录）"},
     {L"Après « Changer de compte », une confirmation apparaît. Visez le centre de « OUI » (pas « NON »).",
      L"After “Switch account”, a confirmation appears. Aim at the center of “YES” (not “NO”).",
      L"点击“切换账号”后会出现确认窗口。请对准“是”的中心（不是“否”）。"}},
    {"emailPassword",
     2,
     {L"« E-mail et mot de passe »", L"“Email and password”", L"“邮箱和密码”"},
     {L"Écran « Bienvenue sur VRChat » : bouton « E-mail et mot de passe ».",
      L"“Welcome to VRChat” screen: the “Email and password” button.", L"“欢迎来到 VRChat”界面：“邮箱和密码”按钮。"}},
    {"usernameField",
     2,
     {L"Champ « Nom d'utilisateur »", L"“Username” field", L"“用户名”输入框"},
     {L"Écran « Se connecter avec VRChat », champ vide (texte grisé visible).",
      L"“Log in with VRChat” screen, empty field (greyed placeholder visible).",
      L"“使用 VRChat 登录”界面，空输入框（可见灰色提示文字）。"}},
    {"passwordField",
     2,
     {L"Champ « Mot de passe »", L"“Password” field", L"“密码”输入框"},
     {L"Même écran, champ vide. Visez la partie gauche du champ, pas l'œil.",
      L"Same screen, empty field. Aim at the left part, not the eye icon.",
      L"同一界面，空输入框。请对准左侧，不要对准眼睛图标。"}},
    {"loginButton",
     2,
     {L"Bouton « Se connecter »", L"“Log in” button", L"“登录”按钮"},
     {L"Même écran, champs vides : le bouton vert est grisé. C'est normal.",
      L"Same screen, empty fields: the green button is greyed out. This is normal.",
      L"同一界面，输入框为空：绿色按钮为灰色，这是正常的。"}},
    {"codeField",
     3,
     {L"Champ du code 2FA", L"2FA code field", L"双重验证码输入框"},
     {L"Écran du code (TOTP ou e-mail), champ vide avec « 123456 » grisé.",
      L"Code screen (TOTP or email), empty field with greyed “123456”.",
      L"验证码界面（TOTP 或邮箱），空输入框，显示灰色“123456”。"}},
    {"codeSubmit",
     3,
     {L"Bouton de validation 2FA", L"2FA confirm button", L"双重验证确认按钮"},
     {L"Même écran, bouton « Vérifier » encore grisé.", L"Same screen, the “Verify” button is still greyed out.",
      L"同一界面，“验证”按钮仍为灰色。"}},
    {"formLabel",
     2,
     {L"Libellé « Nom d'utilisateur »", L"“Username” label", L"“用户名”标签"},
     {L"Écran de connexion : visez le texte « Nom d'utilisateur » au-dessus du champ.",
      L"Login screen: aim at the “Username” text above the field.", L"登录界面：对准输入框上方的“用户名”文字。"}},
    {"emailResend",
     3,
     {L"Lien « Renvoyer l'e-mail »", L"“Resend email” link", L"“重新发送邮件”链接"},
     {L"Écran du code reçu par e-mail : lien vert « Renvoyer l'e-mail » en bas du panneau.",
      L"Email code screen: the green “Resend email” link at the bottom of the panel.",
      L"邮箱验证码界面：面板底部绿色的“重新发送邮件”链接。"}},
    {"codeFieldFocused",
     3,
     {L"Champ du code actif", L"Active code field", L"已激活的验证码输入框"},
     {L"Écran du code TOTP : champ déjà actif (bordure verte, « 0 / 6 »). Visez le centre.",
      L"TOTP code screen: field already active (green border, “0 / 6”). Aim at the center.",
      L"TOTP 验证码界面：输入框已激活（绿色边框，“0 / 6”）。请对准中心。"}},
    {"totpOtherMethod",
     3,
     {L"Lien « autre méthode »", L"“Other method” link", L"“其他方式”链接"},
     {L"Écran du code TOTP : lien gris « Utiliser une autre méthode » en bas à gauche.",
      L"TOTP code screen: grey “Use another method” link at the bottom left.",
      L"TOTP 验证码界面：左下角灰色的“使用其他方式”链接。"}},
    {"inGameMarker",
     4,
     {L"Repère « en jeu »", L"“In game” marker", L"“游戏中”标记"},
     {L"Une fois connecté : un élément fixe du HUD (ex. icône micro en bas à gauche).",
      L"Once logged in: a fixed HUD element (e.g. the microphone icon at the bottom left).",
      L"登录后：HUD 上固定不变的元素（例如左下角的麦克风图标）。"}},
};
static const StepTxt* stepTxt(const std::string& id) {
  for (const StepTxt& t : kStepTxt)
    if (id == t.id)
      return &t;
  return nullptr;
}
static std::wstring stepTitle(const js::Value& s) {
  const StepTxt* t = stepTxt(s["id"].str());
  return t ? t->title[g_lang] : W(s["label"].str());
}
static std::wstring stepHint(const js::Value& s) {
  const StepTxt* t = stepTxt(s["id"].str());
  return t ? t->hint[g_lang] : W(s["hint"].str());
}
static std::wstring stepGroup(const js::Value& s) {
  const StepTxt* t = stepTxt(s["id"].str());
  return t ? kGroups[t->grp][g_lang] : L"";
}

static void showCalib();
static int calibSel() {
  return g_calibList ? (int)SendMessageW(g_calibList, LB_GETCURSEL, 0, 0) : -1;
}
static bool calibBusy() {
  return g_run.busy && (g_run.kind == "calibration" || g_run.kind == "test");
}
// Compte les étapes prêtes (calibrées ou modèle intégré) et les étapes obligatoires encore à calibrer.
static void calibCounts(int& ready, int& missingRequired) {
  ready = missingRequired = 0;
  for (size_t i = 0; i < g_steps.size(); i++) {
    std::string src = g_steps[i]["source"].str();
    if (src == "user" || src == "default")
      ready++;
    else if (!g_steps[i]["optional"].flag())
      missingRequired++;
  }
}
static void calibRefreshLive() {
  if (!g_calibLive)
    return;
  std::wstring t;
  if (g_run.busy && g_run.kind == "calibration")
    t = tr(L"Placez la souris AU CENTRE de l'élément dans VRChat, puis appuyez sur F8.");
  else if (g_run.busy && g_run.kind == "test")
    t = tr(L"Recherche de l'élément dans VRChat…");
  else if (!g_calibResult.empty())
    t = g_calibResult;
  else
    t = tr(L"Choisissez une étape dans la liste, puis suivez les 3 actions.");
  SetWindowTextW(g_calibLive, t.c_str());
  InvalidateRect(g_calib, nullptr, FALSE);
}
static void calibUpdateButtons() {
  if (!g_calib)
    return;
  bool busy = calibBusy();
  HWND go = GetDlgItem(g_calib, IDC_CAL_GO);
  if (go)
    SetWindowTextW(go, busy && g_run.kind == "calibration" ? tr(L"■  Annuler (F9)") : tr(L"Calibrer cette étape"));
  EnableWindow(GetDlgItem(g_calib, IDC_CAL_TEST), !busy);
  EnableWindow(GetDlgItem(g_calib, IDC_CAL_RESET), !busy);
  EnableWindow(go, !busy || g_run.kind == "calibration");
  calibRefreshLive();
}
static void calibFill() {
  int keep = calibSel();
  SendMessageW(g_calibList, WM_SETREDRAW, FALSE, 0);
  SendMessageW(g_calibList, LB_RESETCONTENT, 0, 0);
  for (size_t i = 0; i < g_steps.size(); i++)
    SendMessageW(g_calibList, LB_ADDSTRING, 0, (LPARAM)stepTitle(g_steps[i]).c_str());
  if (g_steps.size())
    SendMessageW(g_calibList, LB_SETCURSEL, keep >= 0 && (size_t)keep < g_steps.size() ? keep : 0, 0);
  SendMessageW(g_calibList, WM_SETREDRAW, TRUE, 0);
  InvalidateRect(g_calibList, nullptr, TRUE);
  InvalidateRect(g_calib, nullptr, FALSE);
  calibUpdateButtons();
}
static void calibReload() {
  if (g_locked)
    return;
  Result r = awaitCall([] { return g_api->get("/calibration"); });
  if (!okResult(r, true))
    return;
  g_steps = r.data;
  calibFill();
}
// Sélectionne la prochaine étape à faire après celle-ci (d'abord les obligatoires non calibrées, sinon l'étape
// suivante).
static void calibSelectNext(int from) {
  int n = (int)g_steps.size();
  for (int k = 1; k <= n; k++) {
    int i = (from + k) % n;
    if (g_steps[(size_t)i]["source"].str() == "" && !g_steps[(size_t)i]["optional"].flag()) {
      SendMessageW(g_calibList, LB_SETCURSEL, i, 0);
      return;
    }
  }
  if (from + 1 < n)
    SendMessageW(g_calibList, LB_SETCURSEL, from + 1, 0);
}
static void calibAction(int id) {
  int i = calibSel();
  if (i < 0 || (size_t)i >= g_steps.size())
    return;
  std::string step = g_steps[(size_t)i]["id"].str();
  Result r;
  g_calibResult.clear();
  if (id == IDC_CAL_GO) {
    if (calibBusy()) {
      awaitCall([] { return g_api->post("/automation/stop"); });
      return;
    }
    r = awaitCall([step] { return g_api->post("/calibration/" + step + "/start"); });
  } else if (id == IDC_CAL_TEST)
    r = awaitCall([step] { return g_api->post("/calibration/" + step + "/test"); });
  else {
    if (g_steps[(size_t)i]["source"].str() != "user") {
      msgBox(tr(L"Aucune calibration personnelle à supprimer pour cette étape."), MB_ICONINFORMATION);
      return;
    }
    r = awaitCall([step] { return g_api->del("/calibration/" + step); });
    calibReload();
  }
  okResult(r);
  calibUpdateButtons();
}
// Fin d'une calibration ou d'un test : on affiche le résultat et on passe à l'étape suivante après une calibration
// réussie.
static void calibDone(const js::Value& e) {
  showCalib();
  bool ok = e["ok"].flag();
  std::wstring msg = trDyn(W(e["message"].str()));
  if (msg.empty())
    msg = ok ? tr(L"Terminé.") : tr(L"Échec.");
  g_calibResultOk = ok;
  g_calibResult = (ok ? L"✔  " : L"✖  ") + msg;
  if (ok && !e["test"].flag())
    calibSelectNext(calibSel());
  calibFill();
}
static RECT calibRect(int l, int t, int r, int b) {
  return RECT{S(l), S(t), S(r), S(b)};
}
static void calibPaint(HWND h) {
  PAINTSTRUCT ps;
  HDC dc = BeginPaint(h, &ps);
  RECT cr;
  GetClientRect(h, &cr);
  HDC mdc = CreateCompatibleDC(dc);
  HBITMAP bmp = CreateCompatibleBitmap(dc, cr.right, cr.bottom);
  HGDIOBJ ob = SelectObject(mdc, bmp);
  FillRect(mdc, &cr, g_brCard);
  SetBkMode(mdc, TRANSPARENT);
  int ready, missing;
  calibCounts(ready, missing);
  int total = (int)g_steps.size(), sel = calibSel();
  // titre + progression
  SelectObject(mdc, g_fontBig);
  SetTextColor(mdc, T::text);
  RECT t1 = calibRect(16, 10, 300, 36);
  DrawTextW(mdc, tr(L"Calibration"), -1, &t1, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
  SelectObject(mdc, g_fontSmall);
  SetTextColor(mdc, missing ? T::warn : T::ok);
  std::wstring sum = trf(L"{0} sur {1} étapes prêtes", {std::to_wstring(ready), std::to_wstring(total)});
  if (missing)
    sum += L"  ·  " + trf(L"{0} obligatoire(s) à calibrer", {std::to_wstring(missing)});
  RECT t2 = calibRect(16, 38, 444, 54);
  DrawTextW(mdc, sum.c_str(), -1, &t2, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
  RECT bar = calibRect(16, 58, 444, 64);
  fillRoundRect(mdc, bar, S(3), T::border, T::border);
  if (total > 0 && ready > 0) {
    RECT fill = bar;
    fill.right = bar.left + std::max<int>(S(6), (bar.right - bar.left) * ready / total);
    fillRoundRect(mdc, fill, S(3), missing ? T::warn : T::ok, missing ? T::warn : T::ok);
  }
  // fiche de l'étape sélectionnée
  if (sel >= 0 && (size_t)sel < g_steps.size()) {
    const js::Value& st = g_steps[(size_t)sel];
    RECT card = calibRect(12, 282, 448, 424);
    fillRoundRect(mdc, card, S(8), T::bg, T::border);
    std::wstring cap = trf(L"Étape {0} sur {1}", {std::to_wstring(sel + 1), std::to_wstring(total)});
    std::wstring grp = stepGroup(st);
    if (!grp.empty())
      cap += L"  ·  " + grp;
    if (st["optional"].flag())
      cap += L"  ·  " + std::wstring(tr(L"optionnel"));
    SelectObject(mdc, g_fontSmall);
    SetTextColor(mdc, T::accent);
    RECT c1 = calibRect(24, 288, 436, 304);
    DrawTextW(mdc, cap.c_str(), -1, &c1, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(mdc, g_fontBold);
    SetTextColor(mdc, T::text);
    RECT c2 = calibRect(24, 306, 436, 326);
    DrawTextW(mdc, stepTitle(st).c_str(), -1, &c2, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(mdc, g_font);
    SetTextColor(mdc, T::sub);
    RECT c3 = calibRect(24, 328, 436, 372);
    DrawTextW(mdc, stepHint(st).c_str(), -1, &c3, DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX);
    // les 3 actions
    const wchar_t* acts[3] = {tr(L"Affichez dans VRChat l'écran décrit ci-dessus."),
                              tr(L"Cliquez sur « Calibrer cette étape »."),
                              tr(L"Placez la souris au centre de l'élément, puis appuyez sur F8.")};
    for (int k = 0; k < 3; k++) {
      int y = 376 + k * 15;
      aaEllipse(mdc, S(24), S(y) + S(1), S(24) + S(13), S(y) + S(14), T::accent);
      SelectObject(mdc, g_fontSmall);
      SetTextColor(mdc, RGB(255, 255, 255));
      wchar_t num[2] = {(wchar_t)(L'1' + k), 0};
      RECT nr = calibRect(24, y, 37, y + 15);
      DrawTextW(mdc, num, 1, &nr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
      SetTextColor(mdc, T::text);
      RECT ar = calibRect(44, y, 440, y + 15);
      DrawTextW(mdc, acts[k], -1, &ar, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
  }
  // bandeau d'état
  RECT ban = calibRect(12, 432, 448, 468);
  COLORREF bc =
      (!calibBusy() && !g_calibResult.empty() && !g_calibResultOk) ? mixColor(T::danger, T::card, 0.86) : T::accentSoft;
  fillRoundRect(mdc, ban, S(8), bc, bc);
  BitBlt(dc, 0, 0, cr.right, cr.bottom, mdc, 0, 0, SRCCOPY);
  SelectObject(mdc, ob);
  DeleteObject(bmp);
  DeleteDC(mdc);
  EndPaint(h, &ps);
}
static LRESULT CALLBACK calibProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
    case WM_COMMAND: {
      int id = LOWORD(w);
      if (id == IDC_CAL_LIST && HIWORD(w) == LBN_SELCHANGE) {
        g_calibResult.clear();
        calibRefreshLive();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
      }
      if (HIWORD(w) != BN_CLICKED)
        break;
      if (id == IDC_CAL_GO || id == IDC_CAL_TEST || id == IDC_CAL_RESET) {
        calibAction(id);
        return 0;
      }
      break;
    }
    case WM_MEASUREITEM: {
      MEASUREITEMSTRUCT* mi = (MEASUREITEMSTRUCT*)l;
      if (mi->CtlID == IDC_CAL_LIST) {
        mi->itemHeight = S(40);
        return TRUE;
      }
      break;
    }
    case WM_DRAWITEM: {
      DRAWITEMSTRUCT* d = (DRAWITEMSTRUCT*)l;
      if (d->CtlType == ODT_BUTTON) {
        drawButton(d, T::card);
        return TRUE;
      }
      if (d->CtlType == ODT_LISTBOX && d->itemID != (UINT)-1 && (size_t)d->itemID < g_steps.size()) {
        const js::Value& st = g_steps[(size_t)d->itemID];
        bool sel = (d->itemState & ODS_SELECTED) != 0;
        std::string src = st["source"].str();
        bool opt = st["optional"].flag();
        COLORREF dot = src == "user" ? T::ok : src == "default" ? T::info : opt ? T::idle : T::warn;
        std::wstring state = src == "user"      ? tr(L"✔ calibré")
                             : src == "default" ? tr(L"modèle intégré")
                             : opt              ? tr(L"optionnel")
                                                : tr(L"⚠ à calibrer");
        HDC dc = d->hDC;
        RECT r = d->rcItem;
        FillRect(dc, &r, g_brField);
        if (sel) {
          RECT rr = r;
          InflateRect(&rr, -S(3), -S(2));
          fillRoundRect(dc, rr, S(6), T::accentSoft, T::accentSoft);
        }
        aaEllipse(dc, r.left + S(12), r.top + (r.bottom - r.top) / 2 - S(5), r.left + S(22),
                  r.top + (r.bottom - r.top) / 2 + S(5), dot);
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, g_fontBold);
        SetTextColor(dc, T::text);
        RECT t = {r.left + S(32), r.top + S(4), r.right - S(8), r.top + S(21)};
        DrawTextW(dc, stepTitle(st).c_str(), -1, &t, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, g_fontSmall);
        SetTextColor(dc, src == "" && !opt ? T::warn : T::sub);
        std::wstring line2 = stepGroup(st) + L"  ·  " + state;
        RECT t2 = {r.left + S(32), r.top + S(21), r.right - S(8), r.bottom - S(3)};
        DrawTextW(dc, line2.c_str(), -1, &t2, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        return TRUE;
      }
      break;
    }
    case WM_PAINT:
      calibPaint(h);
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_CTLCOLORLISTBOX:
      SetTextColor((HDC)w, T::text);
      SetBkColor((HDC)w, T::field);
      return (LRESULT)g_brField;
    case WM_CTLCOLORSTATIC: {
      HDC dc = (HDC)w;
      if ((HWND)l == g_calibLive) {
        bool bad = !calibBusy() && !g_calibResult.empty() && !g_calibResultOk;
        COLORREF bc = bad ? mixColor(T::danger, T::card, 0.86) : T::accentSoft;
        if (g_brCalibBanner)
          DeleteObject(g_brCalibBanner);
        g_brCalibBanner = CreateSolidBrush(bc);
        SetTextColor(dc, bad ? T::danger : T::accent);
        SetBkColor(dc, bc);
        return (LRESULT)g_brCalibBanner;
      }
      SetTextColor(dc, T::text);
      SetBkMode(dc, TRANSPARENT);
      return (LRESULT)g_brCard;
    }
    case WM_CLOSE:
      ShowWindow(h, SW_HIDE);
      return 0;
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
    g_calib = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kCalibClass, tr(L"Calibration"),
                              WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, 0, 0, S(460), S(560), nullptr,
                              nullptr, g_inst, nullptr);
    auto mk = [&](const wchar_t* c, const wchar_t* t, DWORD st, DWORD ex, int x, int y, int w, int h, int id) {
      return CreateWindowExW(ex, c, t, WS_CHILD | WS_VISIBLE | st, S(x), S(y), S(w), S(h), g_calib, (HMENU)(INT_PTR)id,
                             g_inst, nullptr);
    };
    g_calibList = mk(L"LISTBOX", L"", LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP, 0, 12,
                     72, 436, 200, IDC_CAL_LIST);
    g_calibLive = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 22, 436, 416, 28, -1);
    mkButton(g_calib, tr(L"Calibrer cette étape"), BK_PRIMARY, S(12), S(478), S(232), S(36), IDC_CAL_GO);
    mkButton(g_calib, tr(L"Tester"), BK_SECONDARY, S(252), S(478), S(90), S(36), IDC_CAL_TEST);
    mkButton(g_calib, tr(L"Réinitialiser"), BK_SECONDARY, S(350), S(478), S(98), S(36), IDC_CAL_RESET);
    applyFont(g_calib);
    darkTitle(g_calib);
    themeCtl(g_calibList, L"DarkMode_Explorer");
    SendMessageW(g_calibLive, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
  }
  RECT wa;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
  RECT rc{0, 0, S(460), S(530)};
  AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
  int w = rc.right - rc.left, hh = rc.bottom - rc.top;
  SetWindowPos(g_calib, HWND_TOPMOST, wa.right - w - S(12), wa.bottom - hh - S(12), w, hh,
               SWP_SHOWWINDOW);  // en bas à droite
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
  if (!g_trayAdded)
    return;
  NOTIFYICONDATAW n = trayData();
  n.uFlags = NIF_ICON | NIF_TIP;
  n.hIcon = g_run.busy ? g_icoBusy : (anyConnected() ? g_icoOk : g_icoIdle);
  std::wstring tip = g_run.busy ? tr(L"VRC Account Manager — connexion en cours (F9 = arrêt)")
                     : g_locked ? tr(L"VRC Account Manager — coffre verrouillé")
                                : L"VRC Account Manager";
  wcsncpy(n.szTip, tip.c_str(), 127);
  Shell_NotifyIconW(NIM_MODIFY, &n);
}
static void notify(const std::wstring& title, const std::wstring& text, bool error) {
  if (!g_trayAdded)
    return;
  NOTIFYICONDATAW n = trayData();
  n.uFlags = NIF_INFO;
  wcsncpy(n.szInfoTitle, title.c_str(), 63);
  wcsncpy(n.szInfo, text.c_str(), 255);
  n.dwInfoFlags = error ? NIIF_WARNING : NIIF_INFO;
  Shell_NotifyIconW(NIM_MODIFY, &n);
}
static void removeTray() {
  if (!g_trayAdded)
    return;
  NOTIFYICONDATAW n = trayData();
  Shell_NotifyIconW(NIM_DELETE, &n);
  g_trayAdded = false;
}

// ---------- lancement avec Windows ----------
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool autostartOn() {
  HKEY k;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k) != ERROR_SUCCESS)
    return false;
  bool ok = RegQueryValueExW(k, L"VRCAccountManager", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
  RegCloseKey(k);
  return ok;
}
static void setAutostart(bool on) {
  HKEY k;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS)
    return;
  if (on) {
    wchar_t p[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, p, MAX_PATH * 2);
    std::wstring v = L"\"" + std::wstring(p) + L"\" --background";
    RegSetValueExW(k, L"VRCAccountManager", 0, REG_SZ, (const BYTE*)v.c_str(),
                   (DWORD)((v.size() + 1) * sizeof(wchar_t)));
  } else {
    RegDeleteValueW(k, L"VRCAccountManager");
  }
  RegCloseKey(k);
}
