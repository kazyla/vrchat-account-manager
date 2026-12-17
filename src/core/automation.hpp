// Moteur natif — automatisation du client VRChat (mode bureau, Windows) :
//   Échap → engrenage → agrandir → « Changer de compte » → « OUI » → « E-mail et mot de passe »
//   → identifiant / mot de passe → « Se connecter » → code 2FA → vérification.
// Repérage : reconnaissance d'image (modèles calibrés, sinon intégrés) ; coordonnées de secours en % de la fenêtre.
// Saisie   : presse-papiers + Ctrl+V (vidé aussitôt), repli sur la frappe caractère par caractère.
// Sécurité : arrêt d'urgence (bouton, F9, Échap maintenue, souris déplacée) ; secrets déchiffrés au dernier moment
//            et masqués dans le journal.
#pragma once
#include <optional>
#include "accounts.hpp"
#include "vision.hpp"
#include "winio.hpp"

namespace vam {
namespace automation {

/**
 * Éléments à repérer.
 *  box      : taille (px) de la capture à 1920 px de large, mise à l'échelle selon la fenêtre
 *  fallback : position de secours (% de la fenêtre) relevée sur des captures d'écran
 *  wait     : attente (ms) quand aucun modèle n'existe (le temps que l'écran apparaisse)
 *  animated : l'élément apparaît dans un panneau qui glisse ou zoome : on attend que sa position soit stable
 *  transparent : posé sur un fond translucide : on ne compare que sa silhouette (masque)
 *  maxDrift : écart maximal (px à 1920 de large) entre la position repérée et la position attendue (OUI / NON)
 */
struct Step {
  const char* id;
  const char* label;
  const char* hint;
  int boxW, boxH;
  bool hasFallback;
  double fx, fy;
  int wait;
  bool animated, transparent, optional;
  int maxDrift;
};
static const Step kSteps[] = {
    {"gear", "Engrenage ⚙ (barre du bas du menu rapide)",
     "Ouvrez le menu rapide (Échap) : l'engrenage est tout à droite de la barre du bas.", 44, 44, true, 60.3, 86.1,
     700, true, true, false, 0},
    {"expand", "Icône « agrandir » (panneau Paramètres)",
     "Dans le panneau « Paramètres » du menu rapide, en haut à droite.", 48, 48, true, 61.4, 27.4, 700, true, true,
     false, 0},
    {"switchAccount", "Bouton « Changer de compte »",
     "Grand menu, colonne PARAMÈTRES, premier bouton. Visez le centre du bouton.", 230, 44, true, 25.3, 20.7, 700,
     true, false, false, 0},
    {"confirmLogout", "Bouton « OUI » (confirmation « Êtes-vous sûr de vouloir vous déconnecter ? »)",
     "Après le clic sur « Changer de compte », une fenêtre de confirmation apparaît. Visez le centre du texte « OUI » "
     "(pas « NON »).",
     130, 46, true, 42.0, 56.8, 1000, true, false, false, 150},
    {"emailPassword", "Bouton « E-mail et mot de passe »", "Écran « Bienvenue sur VRChat ».", 340, 40, true, 49.9, 59.7,
     8000, true, false, false, 0},
    {"usernameField", "Champ « Nom d'utilisateur » (vide)",
     "Écran « Se connecter avec VRChat », champ vide (texte grisé visible).", 340, 40, true, 49.9, 44.8, 1200, false,
     false, false, 0},
    {"passwordField", "Champ « Mot de passe » (vide)", "Même écran, champ vide. Visez la partie gauche du champ, pas l'œil.",
     280, 40, true, 48.9, 53.7, 600, false, false, false, 0},
    {"loginButton", "Bouton vert « Se connecter » (grisé)",
     "Même écran, champs vides : le bouton est vert foncé (grisé). C'est normal.", 340, 40, true, 49.9, 62.5, 600,
     false, false, false, 0},
    {"codeField", "Champ du code de double authentification (vide)",
     "Écran du code (TOTP ou e-mail), champ vide avec « 123456 » grisé.", 340, 40, true, 49.9, 51.6, 5000, true, false,
     false, 0},
    {"codeSubmit", "Bouton de validation 2FA (grisé)", "Même écran, bouton « Vérifier » encore grisé.", 340, 40, true,
     49.9, 60.4, 600, false, false, false, 0},
    {"formLabel", "Libellé « Nom d'utilisateur » (optionnel, reconnaît le formulaire même rempli)",
     "Écran « Se connecter avec VRChat » : visez le texte « Nom d'utilisateur » au-dessus du champ.", 162, 20, true,
     44.4, 41.4, 0, true, true, true, 0},
    {"emailResend", "Lien « Renvoyer l'e-mail » (optionnel, identifie l'écran du code par e-mail)",
     "Écran du code reçu par e-mail : visez le lien vert « Renvoyer l'e-mail » en bas du panneau. Il n'existe que sur "
     "cet écran, ce qui évite de le confondre avec l'écran du code TOTP.",
     164, 22, true, 55.7, 66.5, 0, false, true, true, 0},
    {"codeFieldFocused", "Champ du code ACTIF et vide (optionnel, écran du code TOTP)",
     "Écran du code TOTP : le champ est déjà actif (bordure verte, curseur, compteur « 0 / 6 »). Visez le centre du "
     "champ.",
     368, 44, true, 49.9, 51.6, 0, true, false, true, 0},
    {"totpOtherMethod", "Lien « Utiliser une autre méthode » (optionnel, identifie l'écran du code TOTP)",
     "Écran du code TOTP : lien gris en bas à gauche du panneau. N'existe pas sur l'écran du code par e-mail.", 226, 22,
     true, 46.0, 66.6, 0, true, false, true, 0},
    {"inGameMarker", "Repère « en jeu » (optionnel)",
     "Une fois connecté, un élément fixe du HUD (ex. icône micro en bas à gauche). Sert à confirmer la réussite.", 50,
     50, false, 0, 0, 0, false, false, true, 0},
};

/** Écrans reconnus au démarrage : la séquence reprend là où le jeu se trouve déjà. */
static const char* const kPhases[] = {
    "en jeu, aucun menu reconnu",
    "menu rapide ouvert",
    "panneau « Paramètres » du menu rapide déjà ouvert",
    "grand menu « Paramètres » déjà ouvert",
    "confirmation « Êtes-vous sûr de vouloir vous déconnecter ? » déjà affichée",
    "écran « Bienvenue sur VRChat » déjà affiché",
    "formulaire de connexion déjà affiché",
    "écran du code de double authentification déjà affiché",
};
inline const std::vector<std::vector<std::string>>& phaseIds() {
  static const std::vector<std::vector<std::string>> p = {
      {},
      {"gear"},
      {"expand"},
      {"switchAccount"},
      {"confirmLogout"},
      {"emailPassword"},
      {"formLabel", "usernameField", "loginButton"},
      {"emailResend", "totpOtherMethod", "codeFieldFocused", "codeField"},
  };
  return p;
}
inline int menuPhase(const std::string& id) {
  return id == "gear" ? 1 : id == "expand" ? 2 : id == "switchAccount" ? 3 : 0;
}
/** Repères des écrans de connexion : s'il en reste un à l'écran, la connexion n'est pas terminée. */
static const char* const kLoginMarkers[] = {"totpOtherMethod", "codeFieldFocused", "codeField", "emailResend",
                                            "formLabel",       "loginButton",      "emailPassword"};

inline const Step* stepById(const std::string& id) {
  for (const Step& s : kSteps)
    if (id == s.id)
      return &s;
  return nullptr;
}
inline std::wstring tplPath(const std::string& id) {  // modèle calibré par l'utilisateur
  return paths().templates + L"\\" + W(id) + L".png";
}
struct TplInfo {
  bool ok = false;
  bool builtin = false;
  std::wstring file;  // vide pour un modèle intégré
};
/** Modèle à utiliser : calibré (prioritaire) ou intégré. */
inline TplInfo resolveTemplate(const std::string& id) {
  TplInfo t;
  if (!stepById(id))
    return t;
  if (fileExists(tplPath(id))) {
    t.ok = true;
    t.file = tplPath(id);
  } else if (image::hasBuiltin(id)) {
    t.ok = true;
    t.builtin = true;
  }
  return t;
}
inline bool hasTemplate(const std::string& id) {
  return resolveTemplate(id).ok;
}
template <class C>
inline std::vector<std::string> withTemplate(const C& ids) {
  std::vector<std::string> out;
  for (const auto& id : ids)
    if (hasTemplate(id))
      out.push_back(id);
  return out;
}

struct Point {
  double x = 0, y = 0;
};
struct Found {
  double score = 0;
  Point point;
};
struct Seen {
  std::string id;
  Point point;
  double score = 0;
};
struct Grab {
  vision::Gray gray;
  int left = 0, top = 0;
  double density = 1;
  win::Capture raw;
};

class Run {
 public:
  std::string kind, accountId;
  Value cfg;
  bool turbo;
  double speed;
  std::atomic<bool> aborted{false};
  std::string abortReason;
  std::mutex m;  // attentes interruptibles, code saisi
  std::condition_variable cv;
  // code demandé à l'utilisateur
  bool waitingCode = false, codeReady = false, canUseTotp = false;
  std::optional<std::string> code;  // nullopt = utiliser la clé TOTP enregistrée

  Run(const std::string& k, const std::string& acc) : kind(k), accountId(acc) {
    cfg = config::get();
    turbo = cfg["turbo"].type == Value::Bool ? cfg["turbo"].b : true;
    double sp = config::num(cfg, "speed");
    speed = std::min(10.0, std::max(0.25, std::isfinite(sp) && sp ? sp : 1.0));
    if (turbo)
      speed = std::max(speed, 6.0);
  }
  ~Run() { stopThreads(); }

  // ---------- contrôle ----------
  void abort(const std::string& reason) {
    {
      std::lock_guard<std::mutex> l(m);
      if (aborted)
        return;
      abortReason = reason.empty() ? "Arrêté." : reason;
      aborted = true;
    }
    cv.notify_all();
    parkCv_.notify_all();
  }
  std::string reason() {
    std::lock_guard<std::mutex> l(m);
    return abortReason;
  }
  void check() {
    if (aborted)
      throw AbortError(reason());
  }
  void waitMs(double ms) {
    if (ms <= 0)
      return;
    std::unique_lock<std::mutex> l(m);
    cv.wait_for(l, std::chrono::milliseconds((long long)ms), [this] { return aborted.load(); });
  }
  /** Attente interruptible, divisée par la vitesse sauf « raw » (attentes liées au jeu ou au temps réel). */
  void sleep(double ms, bool raw = false) {
    double real = raw ? ms : std::max(20.0, (double)jsRound(ms / speed));
    waitMs(real);
    check();
  }
  static void delay(double ms) {
    if (ms > 0)
      Sleep((DWORD)ms);
  }
  void pause() {
    if (turbo) {
      check();  // turbo : aucune pause entre les actions
      return;
    }
    sleep(config::num(cfg, "actionDelayMs"));
  }
  /** Intervalle entre deux recherches d'image : quasi nul en turbo. */
  void poll() {
    if (turbo)
      sleep(12, true);
    else
      sleep(config::num(cfg, "retryIntervalMs"));
  }
  /** Petite pause technique, accélérée par le réglage de vitesse. */
  void fast(double ms) { delay(std::max(turbo ? 2.0 : 10.0, (double)jsRound(ms / speed))); }

  // ---------- threads auxiliaires : rangement différé du curseur, surveillance (souris, Échap, F9) ----------
  void startThreads() {
    parker_ = std::thread([this] { parkLoop(); });
  }
  void startGuards() {
    escMs_ = config::num(cfg, "escLongPressMs");
    hookId_ = win::KeyHook::get().add([this](DWORD vk, bool down) {
      if (vk == VK_F9 && down)
        abort("Arrêt d'urgence (touche F9).");
      else if (vk == VK_ESCAPE) {
        if (down && !escDown_)
          escDown_ = tick();
        else if (!down)
          escDown_ = 0;
      }
    });
    if (!win::KeyHook::get().available()) {
      win::KeyHook::get().remove(hookId_);
      hookId_ = 0;
      log::warn(
          "Hook clavier indisponible : l'arrêt par Échap maintenue / F9 est désactivé (bouton « Arrêter » ou souris "
          "toujours actifs).");
    }
    bool watchMouse = config::flag(cfg, "stopOnMouseMove");
    guard_ = std::thread([this, watchMouse] {
      int n = 0;
      while (!guardStop_ && !aborted) {
        Sleep(50);
        uint64_t e = escDown_;
        if (e && tick() - e >= (uint64_t)escMs_)
          abort("Arrêt d'urgence (Échap maintenue).");
        if (watchMouse && ++n % 3 == 0)
          watchTick();
      }
    });
  }
  void stopThreads() {
    guardStop_ = true;
    {
      std::lock_guard<std::mutex> l(parkMx_);
      parkStop_ = true;
    }
    parkCv_.notify_all();
    if (guard_.joinable() && guard_.get_id() != std::this_thread::get_id())
      guard_.join();
    if (parker_.joinable() && parker_.get_id() != std::this_thread::get_id())
      parker_.join();
    if (hookId_) {
      win::KeyHook::get().remove(hookId_);
      hookId_ = 0;
    }
  }
  void cleanup() {
    stopThreads();
    if (usedClipboard_)
      win::Clipboard::get().clear();
  }

  /**
   * Détecte un mouvement HUMAIN : plusieurs déplacements successifs (au moins 3 lectures différentes en ~1,2 s) dont le
   * total dépasse le seuil. Un « saut » unique du curseur provoqué par le jeu n'arrête donc pas la séquence.
   */
  void watchTick() {
    if (aborted || suspended_ || busy_)
      return;
    POINT pos = win::cursor();
    if (busy_ || suspended_)
      return;
    std::lock_guard<std::mutex> l(stMx_);
    bool had = hasLast_;
    POINT prev = last_;
    last_ = pos;
    hasLast_ = true;
    if (!had)
      return;
    double step = std::hypot((double)pos.x - prev.x, (double)pos.y - prev.y);
    uint64_t now = tick();
    if (step > 3)
      moves_.push_back({now, step});
    moves_.erase(std::remove_if(moves_.begin(), moves_.end(), [&](const std::pair<uint64_t, double>& mv) {
                   return now - mv.first >= 1200;
                 }),
                 moves_.end());
    double total = 0;
    for (auto& mv : moves_)
      total += mv.second;
    if (moves_.size() >= 3 && total > config::num(cfg, "mouseMoveThresholdPx"))
      abort("Arrêt d'urgence : souris déplacée manuellement.");
  }
  /** Repart de la position actuelle (après une action du programme). */
  void rebase() {
    std::lock_guard<std::mutex> l(stMx_);
    last_ = win::cursor();
    hasLast_ = true;
    moves_.clear();
  }
  void suspend() { suspended_ = true; }
  void resume() {
    if (!turbo)
      fast(150);
    rebase();
    suspended_ = false;
  }

  // ---------- fenêtre et zone de référence ----------
  HWND focusVrchat() {
    std::string title = config::str(cfg, "windowTitle");
    HWND target = win::findWindowByTitle(title);
    if (!target)
      throw Error("Fenêtre « " + title +
                  " » introuvable : lancez VRChat en mode bureau (et vérifiez le titre exact dans les réglages).");
    auto isFocused = [&] { return win::foregroundTitle() == title; };
    auto waitFocus = [&] {
      for (int i = 0; i < 20; i++) {
        if (isFocused())
          return true;
        sleep(40, true);
      }
      return false;
    };
    if (isFocused())
      return target;  // déjà au premier plan : rien à attendre
    win::focusWindow(target, false);
    if (waitFocus())
      return target;
    win::focusWindow(target, true);
    if (!waitFocus())
      log::warn("Impossible de garantir le focus de VRChat : cliquez dans la fenêtre si la séquence échoue.");
    return target;
  }
  win::Rect computeRef(HWND h) {
    std::string screen = config::str(cfg, "screen");
    if (screen != "auto") {
      Value screens = win::listScreens();
      for (const Value& s : screens.a)
        if (js::Value::numText(s["index"].num()) == screen) {
          win::Rect r;
          r.left = s["x"].num();
          r.top = s["y"].num();
          r.width = s["w"].num();
          r.height = s["h"].num();
          return r;
        }
      log::warn("Écran " + screen + " introuvable, utilisation de la fenêtre VRChat.");
    }
    win::Rect r;
    if (win::clientRect(h, r) && r.width >= 400 && r.height >= 300 && r.left > -10000)
      return r;
    r.left = 0;
    r.top = 0;
    r.width = GetSystemMetrics(SM_CXSCREEN);
    r.height = GetSystemMetrics(SM_CYSCREEN);
    return r;
  }
  void prepare() {
    if (speed != 1)
      log::info("Vitesse : ×" + js::Value::numText(speed) + ".");
    if (kind == "login")
      win::Clipboard::get();  // prêt avant le premier collage
    log::info("Mise au premier plan de la fenêtre VRChat…");
    HWND h = focusVrchat();
    ref_ = computeRef(h);
    hasRef_ = true;
    density_ = 1;  // processus « DPI aware » : capture et souris en pixels physiques
    log::info("Zone de référence : " + js::Value::numText(ref_.width) + "×" + js::Value::numText(ref_.height) + " en (" +
              js::Value::numText(ref_.left) + ", " + js::Value::numText(ref_.top) + ").");
    if (std::abs(ref_.width / ref_.height - 16.0 / 9.0) > 0.05)
      log::warn("Format différent de 16:9 : les coordonnées de secours seront moins fiables.");
  }

  // ---------- souris / clavier ----------
  /** Le jeu lit la position de la souris à l'image SUIVANTE : on laisse le curseur en place un moment. */
  void holdAfterRelease() {
    double hold = config::num(cfg, "holdMs");
    double wait = (std::isfinite(hold) ? std::max(0.0, hold) : 0) - (double)(tick() - lastRelease_);
    if (wait > 0)
      delay(wait);
  }
  void cancelPark() {
    std::lock_guard<std::mutex> l(parkMx_);
    parkDue_ = 0;
  }
  void moveTo(Point p) {
    cancelPark();
    std::lock_guard<std::mutex> l(mouseMx_);
    holdAfterRelease();
    busy_ = true;
    win::mouseMove(p.x, p.y);
    busy_ = false;
  }
  /** Zone neutre (haut gauche de la fenêtre, à l'intérieur) où le curseur ne masque aucun élément. */
  Point parkPoint() { return {ref_.left + ref_.width * 0.015, ref_.top + ref_.height * 0.04}; }
  void park() {
    moveTo(parkPoint());
    if (!turbo)
      fast(150);
  }
  /** Range le curseur après « parkDelayMs », sans bloquer la séquence ; annulé si une autre action commence avant. */
  void schedulePark() {
    double ms = config::num(cfg, "parkDelayMs");
    {
      std::lock_guard<std::mutex> l(parkMx_);
      parkDue_ = tick() + (uint64_t)std::max(0.0, std::isfinite(ms) ? ms : 0) + 1;
    }
    parkCv_.notify_all();
  }
  void parkLoop() {
    std::unique_lock<std::mutex> l(parkMx_);
    while (!parkStop_) {
      if (!parkDue_) {
        parkCv_.wait(l);
        continue;
      }
      uint64_t now = tick();
      if (now + 1 < parkDue_) {
        parkCv_.wait_for(l, std::chrono::milliseconds(parkDue_ - now - 1));
        continue;
      }
      parkDue_ = 0;
      l.unlock();
      if (!aborted && hasRef_) {
        std::lock_guard<std::mutex> ml(mouseMx_);
        holdAfterRelease();
        Point q = parkPoint();
        busy_ = true;
        win::mouseMove(q.x, q.y);
        busy_ = false;
        if (!suspended_) {
          std::lock_guard<std::mutex> sl(stMx_);
          last_ = POINT{(LONG)jsRound(q.x), (LONG)jsRound(q.y)};
          hasLast_ = true;
          moves_.clear();
        }
      }
      l.lock();
    }
  }
  void click(Point p, bool doPark = true) {
    check();
    cancelPark();
    // Turbo : 5 ms (réglable) entre déplacement, appui et relâchement. Sinon : pauses plus longues, plus prudentes.
    double gap = turbo ? config::num(cfg, "clickDelayMs") : std::max(10.0, (double)jsRound(90 / speed));
    {
      std::lock_guard<std::mutex> l(mouseMx_);
      holdAfterRelease();  // le clic précédent doit avoir été traité par le jeu avant de bouger
      busy_ = true;
      win::mouseMove(p.x, p.y);
      delay(gap);
      win::mouseButton(true);
      delay(gap);
      win::mouseButton(false);
      lastRelease_ = tick();
      busy_ = false;
    }
    if (doPark && hasRef_)
      schedulePark();
    if (!suspended_) {
      if (!turbo)
        fast(150);
      rebase();
    }
    check();
  }
  void tapKey(WORD vk) { win::tap(vk); }
  void hotkey(WORD a, WORD b) {
    win::key(a, true);
    win::key(b, true);
    delay(turbo ? 5 : std::max(10.0, (double)jsRound(40 / speed)));
    win::key(b, false);
    win::key(a, false);
  }

  // ---------- vision ----------
  Grab grab(const win::Rect& rect) {
    RECT vs = win::virtualScreen();
    Grab g;
    int left = std::max<int>(vs.left, (int)jsRound(rect.left));
    int top = std::max<int>(vs.top, (int)jsRound(rect.top));
    int width = std::max<int>(1, std::min<int>((int)jsRound(rect.width), vs.right - left));
    int height = std::max<int>(1, std::min<int>((int)jsRound(rect.height), vs.bottom - top));
    if (!win::grab(left, top, width, height, g.raw))
      throw Error("Capture d'écran impossible.");
    g.gray = vision::grayFromRaw(g.raw.bgra.data(), width, height, 4, true);
    g.left = left;
    g.top = top;
    g.density = 1;
    return g;
  }
  /** Charge le modèle (calibré ou intégré, ce dernier étant adapté à la taille réelle de la fenêtre). */
  vision::TemplatePtr loadTpl(const std::string& id) {
    TplInfo r = resolveTemplate(id);
    if (!r.ok)
      return nullptr;
    double scale = r.builtin ? (ref_.width * density_) / 1920 : 1;
    return vision::loadTemplate(r.file, id, scale, stepById(id)->transparent);
  }
  /** Seuil : un modèle intégré redimensionné est un peu moins net qu'un modèle calibré (tolérance de 0,05). */
  double thresholdFor(const std::string& id) {
    TplInfo r = resolveTemplate(id);
    double conf = config::num(cfg, "confidence");
    bool scaled = r.ok && r.builtin && std::abs((ref_.width * density_) / 1920 - 1) > 0.01;
    return scaled ? std::max(0.6, conf - 0.05) : conf;
  }
  /** Position « théorique » (calibration ou % de secours), corrigée du décalage appris. */
  std::optional<Point> expectedCenter(const std::string& id) {
    auto c = rawCenter(id);
    if (!c)
      return std::nullopt;
    return Point{c->x + shiftDx_, c->y + shiftDy_};
  }
  /** Mémorise l'écart entre la position vue d'un élément et sa position théorique (moyenne glissante, borné). */
  void learnShift(const std::string& id, const Point& p) {
    auto raw = rawCenter(id);
    if (!raw)
      return;
    double dx = p.x - raw->x, dy = p.y - raw->y;
    if (std::hypot(dx, dy) > 90)
      return;  // trop loin : probablement une fausse détection
    double k = std::min(shiftN_, 4);
    shiftDx_ = (shiftDx_ * k + dx) / (k + 1);
    shiftDy_ = (shiftDy_ * k + dy) / (k + 1);
    shiftN_++;
  }
  std::optional<Point> rawCenter(const std::string& id) {
    const Value& cal = cfg["calibration"][id];
    const Step* st = stepById(id);
    double px, py;
    if (cal.isObject()) {
      px = cal["xPct"].num(NAN);
      py = cal["yPct"].num(NAN);
    } else if (st && st->hasFallback) {
      px = st->fx;
      py = st->fy;
    } else
      return std::nullopt;
    return Point{ref_.left + (px / 100) * ref_.width, ref_.top + (py / 100) * ref_.height};
  }
  /** Position d'un élément déduite d'un élément voisin déjà repéré (même panneau, mêmes écarts). */
  std::optional<Point> derive(const std::string& id, const std::string& anchorId, const std::optional<Point>& anchor) {
    auto e = expectedCenter(id);
    auto a = expectedCenter(anchorId);
    if (!e || !a || !anchor)
      return std::nullopt;
    return Point{anchor->x + (e->x - a->x), anchor->y + (e->y - a->y)};
  }
  std::optional<Point> fallbackPoint(const std::string& id) { return expectedCenter(id); }

  /** Une recherche d'image : autour de la position attendue (rapide), puis dans toute la zone. */
  std::optional<Found> findOnce(const std::string& id, const Point* nearP = nullptr, double threshold = -1,
                                double radius = -1, bool full = true) {
    if (radius < 0)
      radius = turbo ? 110 : 260;
    vision::TemplatePtr tpl = loadTpl(id);
    if (!tpl)
      return std::nullopt;
    if (threshold < 0)
      threshold = thresholdFor(id);
    std::vector<win::Rect> regions;
    std::optional<Point> center = nearP ? std::optional<Point>(*nearP) : expectedCenter(id);
    if (center) {
      double hw = tpl->w / density_ / 2 + radius, hh = tpl->h / density_ / 2 + radius;
      double left = std::max(ref_.left, center->x - hw), top = std::max(ref_.top, center->y - hh);
      double right = std::min(ref_.left + ref_.width, center->x + hw);
      double bottom = std::min(ref_.top + ref_.height, center->y + hh);
      win::Rect r;
      r.left = left;
      r.top = top;
      r.width = right - left;
      r.height = bottom - top;
      regions.push_back(r);
    }
    if (!nearP && (full || regions.empty()))
      regions.push_back(ref_);
    double bestScore = -1;
    const Step* st = stepById(id);
    for (const win::Rect& r : regions) {
      check();
      if (r.width < 1 || r.height < 1)
        continue;
      Grab g = grab(r);
      if (g.gray.w < tpl->w || g.gray.h < tpl->h)
        continue;
      vision::Match mt;
      bool got = vision::find(g.gray, *tpl, mt);
      if (got && mt.score > bestScore)
        bestScore = mt.score;
      if (got && mt.score >= threshold) {
        Point px{g.left + (mt.x + tpl->w / 2.0) / g.density, g.top + (mt.y + tpl->h / 2.0) / g.density};
        if (st && st->maxDrift) {
          auto exp = expectedCenter(id);
          if (exp && std::hypot(px.x - exp->x, px.y - exp->y) > st->maxDrift * (ref_.width / 1920))
            continue;  // trop loin : probablement un bouton voisin
        }
        return Found{mt.score, px};
      }
    }
    lastScore_[id] = bestScore;
    return std::nullopt;
  }

  /** Éléments animés : on ne valide la position que lorsqu'elle est identique (±2 px) sur deux lectures (800 ms max). */
  Point settle(const std::string& id, Point point) {
    const Step* st = stepById(id);
    double gap = config::num(cfg, "settleMs");
    if (!st || !st->animated || !(gap > 0) || !hasTemplate(id))
      return point;
    Point last = point;
    int lost = 0;
    uint64_t t0 = tick();
    while (tick() - t0 < 800) {
      sleep(gap, true);
      auto mt = findOnce(id, &last, -1, 90);
      if (!mt) {
        if (++lost > 8)
          break;  // élément perdu (zoom en cours) : on garde la dernière position
        continue;
      }
      double d = std::hypot(mt->point.x - last.x, mt->point.y - last.y);
      last = mt->point;
      if (d <= 2)
        return last;  // stable
    }
    return last;
  }

  /** Attend qu'un élément apparaisse, puis retourne le point à cliquer ; sinon coordonnées de secours. */
  std::optional<Point> locate(const std::string& id, double timeout = -1, bool fallback = true) {
    if (timeout < 0)
      timeout = config::num(cfg, "stepTimeoutMs");
    const Step* st = stepById(id);
    TplInfo info = resolveTemplate(id);
    if (info.ok && info.builtin)
      timeout = std::min(timeout, 5000.0);  // modèle intégré : on n'attend pas 15 s avant le plan B
    if (info.ok) {
      uint64_t t0 = tick();
      int attempt = 0;
      for (;;) {
        check();
        auto mt = findOnce(id, nullptr, -1, -1, attempt++ % 3 == 0);  // recherche plein écran : 1 fois sur 3
        if (mt) {
          log::info("« " + id + " » repéré à l'écran (confiance " + fixed2(mt->score) + ").");
          Point s = settle(id, mt->point);
          learnShift(id, s);
          return s;
        }
        if ((double)(tick() - t0) >= timeout)
          break;
        poll();
      }
      double best = lastScore_.count(id) ? lastScore_[id] : -1;
      log::warn("« " + id + " » introuvable par image après " + itos(jsRound(timeout / 1000)) + " s" +
                (best > 0 ? " (meilleur score " + fixed2(best) + ")" : "") + ".");
    } else if (st && !st->optional) {
      double w = st->wait ? st->wait : 600;
      sleep(w, w >= 3000);  // les longues attentes de transition ne sont pas accélérées
    }
    if (!fallback)
      return std::nullopt;
    auto fb = fallbackPoint(id);
    if (!fb)
      throw Error("Élément « " + id + " » introuvable et aucune coordonnée de secours.");
    log::warn("Coordonnées de secours utilisées pour « " + id + " » (" +
              (hasTemplate(id) ? "image non trouvée" : "aucun modèle calibré") + ").");
    return fb;
  }

  /** Attend l'apparition de l'un des éléments (parmi ceux qui ont un modèle). */
  std::optional<Seen> waitForAny(const std::vector<std::string>& ids, double timeout) {
    std::vector<std::string> usable = withTemplate(ids);
    if (usable.empty())
      return std::nullopt;
    uint64_t t0 = tick();
    int attempt = 0;
    for (;;) {
      for (const std::string& id : usable) {
        check();
        // Écran qui va apparaître : recherches locales très rapides, large seulement de temps en temps.
        auto mt = findOnce(id, nullptr, -1, -1, attempt > 0 && attempt % 6 == 0);
        if (mt) {
          Point p = settle(id, mt->point);
          learnShift(id, p);
          return Seen{id, p, mt->score};
        }
      }
      attempt++;
      if ((double)(tick() - t0) >= timeout)
        return std::nullopt;
      poll();
    }
  }

  // ---------- saisie de texte ----------
  /** Image (niveaux de gris) de la zone d'un champ, pour comparer son aspect avant / après la saisie. */
  std::optional<vision::Gray> snapshot(Point p, double w = 340, double h = 40) {
    try {
      win::Rect r;
      r.left = p.x - w / 2;
      r.top = p.y - h / 2;
      r.width = w;
      r.height = h;
      return grab(r).gray;
    } catch (const AbortError&) {
      throw;
    } catch (...) {
      return std::nullopt;
    }
  }
  /** Attend que le champ change d'aspect par rapport à `before` (texte apparu). */
  bool waitFieldChanged(const std::optional<vision::Gray>& before, Point p, double maxMs = 400) {
    if (!before) {
      fast(60);
      return true;  // impossible de vérifier
    }
    uint64_t t0 = tick();
    for (;;) {
      check();
      auto after = snapshot(p, before->w / density_, before->h / density_);
      if (!after || after->w != before->w || after->h != before->h)
        return true;  // zone illisible : on ne bloque pas
      double sum = 0;
      for (size_t i = 0; i < before->data.size(); i++)
        sum += std::abs(before->data[i] - after->data[i]);
      if (sum / before->data.size() > 2)
        return true;  // mesuré : 6 chiffres ≈ 8, curseur clignotant ≈ 0
      if ((double)(tick() - t0) >= maxMs)
        return false;
      delay(15);
    }
  }
  void typeText(const std::string& value, double perKey) {
    std::wstring w = W(value);
    for (wchar_t c : w) {
      win::typeChar(c);
      delay(perKey);
    }
    SecureZeroMemory(&w[0], w.size() * sizeof(wchar_t));
  }
  /** Remplit un champ. `focused` = le champ est déjà actif : on colle sans cliquer (sinon clic puis nouvel essai). */
  void fillField(const std::string& stepId, Point point, const std::string& value, const std::string& label,
                 bool focused = false) {
    (void)stepId;
    log::info("Saisie : " + label + (focused ? " (champ déjà actif)" : "") + "…");
    std::string mode = config::str(cfg, "inputMode");
    bool needClick = !focused;
    win::Clipboard& cb = win::Clipboard::get();
    if (mode == "paste") {
      for (int attempt = 0; attempt < 2; attempt++) {
        if (needClick) {
          auto pre = snapshot(point);
          click(point);
          pause();
          // Le clic active le champ à l'image suivante du jeu : on attend ce changement AVANT de prendre la
          // référence, sinon il serait pris pour le texte collé.
          if (pre)
            waitFieldChanged(pre, point, 120);
        }
        if (attempt == 1) {
          // 2e essai : on vide le champ et on laisse au jeu le temps de le rafraîchir.
          hotkey(VK_LCONTROL, 'A');
          tapKey(VK_BACK);
          delay(turbo ? 150 : 250);
        }
        auto before = snapshot(point);  // aspect du champ juste avant le collage
        usedClipboard_ = true;
        bool okClip = cb.set(value);
        if (okClip) {
          if (attempt == 0)
            hotkey(VK_LCONTROL, 'A');  // remplace un texte déjà présent
          hotkey(VK_LCONTROL, 'V');
        }
        cb.clearSoon(1500);  // filet de sécurité ; vidé dès que le collage est constaté (ci-dessous)
        if (!okClip) {
          log::warn("Presse-papiers indisponible (accès refusé) : frappe caractère par caractère.");
          mode = "type";
          needClick = true;
          break;
        }
        if (waitFieldChanged(before, point, attempt == 0 ? 400 : 600)) {
          cb.clearSoon(150);  // le jeu a lu le presse-papiers : vidé juste après
          pause();
          return;
        }
        if (attempt == 0) {
          log::warn(
              "Rien n'a changé à l'écran : champ pas encore actif ou texte identique déjà présent, nouvel essai avec "
              "vidage du champ.");
          needClick = true;
          continue;
        }
        log::warn("Le collage semble n'avoir rien saisi : repli sur la frappe.");
        mode = "type";
        break;
      }
    }
    // Frappe caractère par caractère (repli, ou mode choisi dans les réglages)
    double perKey = (double)jsRound(config::num(cfg, "typingDelayMs") / speed);
    click(point);
    hotkey(VK_LCONTROL, 'A');
    tapKey(VK_BACK);
    delay(perKey);
    typeText(value, perKey);
    pause();
  }

  // ---------- code saisi par l'utilisateur dans l'interface ----------
  /** Demande un code : résout avec le code (6 chiffres) ou nullopt pour utiliser la clé TOTP enregistrée. */
  std::optional<std::string> askCode(const std::string& k, bool hasTotp) {
    suspend();
    log::warn(k == "email"
                  ? "VRChat attend un code reçu par e-mail : saisissez-le dans l'interface."
                  : "VRChat attend un code de double authentification mais aucune clé OTP n'est enregistrée : "
                    "saisissez le code dans l'interface.");
    {
      std::lock_guard<std::mutex> l(m);
      canUseTotp = hasTotp;
      waitingCode = true;
      codeReady = false;
      code.reset();
    }
    log::emitEvent("need-code", Value::object()
                                    .set("kind", S(k))
                                    .set("hasTotp", B(hasTotp))
                                    .set("accountId", accountId.empty() ? Value() : S(accountId)));
    std::unique_lock<std::mutex> l(m);
    bool got = cv.wait_for(l, std::chrono::minutes(10), [this] { return codeReady || aborted.load(); });
    waitingCode = false;
    if (aborted)
      throw AbortError(abortReason);
    if (!got)
      throw Error("Aucun code saisi après 10 minutes.");
    std::optional<std::string> c = code;
    code.reset();
    return c;
  }
  void submitCode(const std::optional<std::string>& c) {
    {
      std::lock_guard<std::mutex> l(m);
      code = c;
      codeReady = true;
    }
    cv.notify_all();
  }

  // ---------- séquence de connexion ----------
  /** Cherche un modèle dans une capture déjà prise, autour de sa position habituelle. */
  std::optional<Found> matchInGrab(const Grab& g, const std::string& id, double radius = 160) {
    vision::TemplatePtr tpl = loadTpl(id);
    if (!tpl)
      return std::nullopt;
    const vision::Gray* sub = &g.gray;
    vision::Gray cropped;
    int offX = 0, offY = 0;
    auto center = expectedCenter(id);
    if (center) {
      double d = g.density;
      double cx = (center->x - g.left) * d, cy = (center->y - g.top) * d;
      double hw = tpl->w / 2.0 + radius * d, hh = tpl->h / 2.0 + radius * d;
      int x0 = std::max(0, (int)std::floor(cx - hw)), y0 = std::max(0, (int)std::floor(cy - hh));
      int x1 = std::min(g.gray.w, (int)std::ceil(cx + hw)), y1 = std::min(g.gray.h, (int)std::ceil(cy + hh));
      if (x1 - x0 < tpl->w || y1 - y0 < tpl->h)
        return std::nullopt;
      cropped = vision::crop(g.gray, x0, y0, x1 - x0, y1 - y0);
      sub = &cropped;
      offX = x0;
      offY = y0;
    }
    vision::Match mt;
    if (!vision::find(*sub, *tpl, mt) || mt.score < thresholdFor(id))
      return std::nullopt;
    return Found{mt.score, Point{g.left + (offX + mt.x + tpl->w / 2.0) / g.density,
                                 g.top + (offY + mt.y + tpl->h / 2.0) / g.density}};
  }

  struct Phase {
    int phase = 0;
    bool blind = false;
    std::string id;
    Point point;
  };
  /** Reconnaît l'écran affiché (une seule capture), de l'étape la plus avancée à la moins avancée. */
  Phase detectPhase() {
    Phase res;
    bool any = false;
    for (auto& grp : phaseIds())
      for (auto& id : grp)
        if (hasTemplate(id))
          any = true;
    if (!any) {
      res.blind = true;
      return res;
    }
    Grab g = grab(ref_);
    for (int phase = (int)phaseIds().size() - 1; phase >= 1; phase--) {
      for (const std::string& id : phaseIds()[(size_t)phase]) {
        if (!hasTemplate(id))
          continue;
        check();
        auto mt = matchInGrab(g, id);
        if (mt) {
          learnShift(id, mt->point);
          res.phase = phase;
          res.id = id;
          res.point = mt->point;
          return res;
        }
      }
    }
    return res;
  }

  typedef std::map<std::string, Point> Known;
  static std::optional<Point> known(const Known& k, const std::string& id) {
    auto it = k.find(id);
    if (it == k.end())
      return std::nullopt;
    return it->second;
  }

  /** Ouvre le menu rapide avec Échap, en tenant compte d'un menu déjà ouvert (Échap le fermerait). */
  int openQuickMenu(Known& kn) {
    std::vector<std::string> watch = {"switchAccount", "expand", "gear"};
    bool canDetect = !withTemplate(watch).empty();
    for (int attempt = 1; attempt <= 2; attempt++) {
      log::info(attempt == 1 ? "Ouverture du menu rapide (Échap)…" : "Nouvel appui sur Échap…");
      tapKey(VK_ESCAPE);
      sleep(800);
      if (!canDetect)
        return 0;  // aucun modèle : on continue à l'aveugle
      auto found = waitForAny(watch, 3500);
      if (found) {
        kn[found->id] = found->point;
        log::info(std::string("Menu reconnu : ") + kPhases[menuPhase(found->id)] + ".");
        return menuPhase(found->id);
      }
      if (!hasTemplate("gear")) {
        log::warn(
            "Menu rapide non reconnaissable (modèle « engrenage » non calibré) : poursuite avec les coordonnées de "
            "secours.");
        return 0;  // un 2e Échap risquerait de refermer un menu bien ouvert
      }
      if (attempt == 1)
        log::warn(
            "Aucun menu reconnu (peut-être était-il déjà ouvert et Échap l'a fermé, ou sur un autre onglet) : nouvel "
            "essai.");
    }
    log::warn("Menu non reconnu : poursuite avec les coordonnées de secours.");
    return 0;
  }

  /**
   * Clique sur `stepId` puis vérifie que l'écran suivant apparaît ; sinon reclique (si l'élément est toujours là),
   * jusqu'à `tries` fois. Retourne l'élément suivant reconnu, ou rien.
   */
  std::optional<Seen> advance(const char* label, const std::string& stepId, const std::vector<std::string>& nextIds,
                              std::optional<Point> point, double settleMs = 3000, int tries = 3,
                              bool suspendAfter = false) {
    if (label)
      log::info(label);
    std::optional<Point> p = point ? point : locate(stepId);
    std::vector<std::string> watch = withTemplate(nextIds);
    for (int attempt = 1; attempt <= tries; attempt++) {
      if (suspendAfter)
        suspend();  // l'écran va changer : le jeu peut déplacer le curseur
      click(*p);
      if (watch.empty()) {
        pause();
        return std::nullopt;  // pas de modèle pour vérifier la suite
      }
      auto found = waitForAny(watch, settleMs);
      if (found) {
        fast(120);
        return found;
      }
      std::optional<Found> still = hasTemplate(stepId) ? findOnce(stepId) : std::nullopt;
      if (!still)
        return std::nullopt;  // l'écran a changé mais la suite n'est pas reconnue
      if (attempt < tries) {
        log::warn("Pas de réaction au clic sur « " + stepId + " » (essai " + itos(attempt) + "/" + itos(tries) +
                  ") : nouveau clic.");
        p = still->point;
      }
    }
    return std::nullopt;
  }

  Value loginSequence(const Value& acc) {
    startGuards();
    prepare();
    park();
    resume();

    // 0. Où en est le jeu ? On reprend à l'étape correspondante.
    Known kn;
    Phase det = detectPhase();
    int phase = det.phase;
    if (!det.id.empty())
      kn[det.id] = det.point;
    if (det.blind)
      log::warn(
          "Aucun modèle calibré : séquence complète avec les coordonnées de secours (calibrez pour une séquence plus "
          "fiable).");
    else
      log::info(std::string("État détecté : ") + kPhases[phase] + ".");

    // 1. Menu rapide
    if (phase == 0)
      phase = openQuickMenu(kn);

    // 2-4. Engrenage → agrandir → Changer de compte
    if (phase <= 1) {
      auto f = advance("Clic sur l'engrenage (Paramètres)…", "gear", {"expand"}, known(kn, "gear"));
      if (f)
        kn[f->id] = f->point;
    }
    if (phase <= 2) {
      auto f = advance("Clic sur « Agrandir »…", "expand", {"switchAccount"}, known(kn, "expand"));
      if (f)
        kn[f->id] = f->point;
    }
    if (phase <= 3) {
      bool conf = hasTemplate("confirmLogout");
      // Sans modèle de la confirmation, un 2e clic (ailleurs que sur la fenêtre) risquerait de la fermer.
      auto f = advance("Clic sur « Changer de compte »…", "switchAccount",
                       conf ? std::vector<std::string>{"confirmLogout", "emailPassword"} : std::vector<std::string>{},
                       known(kn, "switchAccount"), 1500, conf ? 2 : 1);
      if (f)
        kn[f->id] = f->point;
    }

    double stepTimeout = config::num(cfg, "stepTimeoutMs");
    // 4b. Confirmation « Êtes-vous sûr de vouloir vous déconnecter ? » → OUI
    if (phase <= 4 && !kn.count("emailPassword")) {
      std::optional<Point> p = known(kn, "confirmLogout");
      if (!p)
        p = locate("confirmLogout", phase <= 3 ? 4000 : stepTimeout);
      auto f = advance("Confirmation de la déconnexion : clic sur « OUI »…", "confirmLogout", {"emailPassword"}, p,
                       std::max(stepTimeout, 45000.0), 1, true);  // chargement de l'écran de connexion
      if (f)
        kn[f->id] = f->point;
    }

    // 5. Écran « Bienvenue sur VRChat »
    if (phase <= 5) {
      log::info("Écran « Bienvenue sur VRChat » : choix « E-mail et mot de passe »…");
      std::optional<Point> p = known(kn, "emailPassword");
      if (!p)
        p = locate("emailPassword", phase <= 4 ? 3000 : stepTimeout);
      auto f = advance(nullptr, "emailPassword", {"formLabel", "usernameField"}, p, 4000);
      if (f)
        kn[f->id] = f->point;
      park();
      resume();
    }

    // 6. Formulaire identifiant / mot de passe
    if (phase <= 6) {
      log::info("Formulaire « Se connecter avec VRChat »…");
      bool onForm = phase == 6 || kn.count("formLabel");
      std::string anchorId;
      for (const char* id : {"usernameField", "formLabel", "loginButton"})
        if (kn.count(id)) {
          anchorId = id;
          break;
        }
      std::optional<Point> userP, passP, loginP;
      if (turbo && !anchorId.empty()) {
        // Turbo : le formulaire est reconnu, ses éléments en sont déduits (aucune recherche supplémentaire).
        userP = kn.count("usernameField") ? known(kn, "usernameField")
                                          : derive("usernameField", anchorId, known(kn, anchorId));
        passP = derive("passwordField", anchorId, known(kn, anchorId));
        loginP = derive("loginButton", anchorId, known(kn, anchorId));
      } else {
        userP = kn.count("usernameField") ? known(kn, "usernameField") : locate("usernameField", onForm ? 0 : -1);
        passP = locate("passwordField", onForm ? 0 : 5000);
        loginP = locate("loginButton", onForm ? 0 : 1500);  // repéré tant qu'il est grisé
      }
      if (!userP || !passP || !loginP)
        throw Error("Élément du formulaire introuvable et aucune coordonnée de secours.");
      fillField("usernameField", *userP, acc["username"].str(), "identifiant");
      std::string password = accounts::getPassword(acc["id"].str());  // déchiffré uniquement ici
      log::addSecret(password);
      try {
        fillField("passwordField", *passP, password, "mot de passe");
      } catch (...) {
        wipe(password);
        throw;
      }
      wipe(password);
      log::info("Clic sur « Se connecter »…");
      click(*loginP);
      suspend();
    }

    // 7. Double authentification (ou connexion directe)
    std::string stage;
    std::optional<Point> codeP;
    int emailScreen = -1;  // -1 = pas encore vérifié
    const std::vector<std::string> codeIds = {"codeFieldFocused", "totpOtherMethod", "codeField"};
    auto fromCodeScreen = [&](const std::string& id, Point point) -> std::optional<Point> {
      if (id == "emailResend") {
        emailScreen = 1;
        return derive("codeField", "emailResend", point);
      }
      if (id == "totpOtherMethod") {
        emailScreen = 0;  // ce lien n'existe que sur l'écran du code TOTP
        return derive("codeField", "totpOtherMethod", point);
      }
      return point;  // champ du code (actif ou non) : son centre
    };
    std::vector<std::string> codeOrGame = codeIds;
    codeOrGame.push_back("inGameMarker");
    std::string method2fa = acc["twoFactor"]["method"].str();
    bool hasTotp = truthy(acc["hasTotp"]);
    if (phase == 7) {
      log::warn(
          "L'écran du code est déjà affiché : on suppose qu'il correspond à ce compte (sinon, revenez en arrière avec "
          "la flèche du panneau et relancez).");
      stage = "code";
      codeP = fromCodeScreen(det.id, det.point);
    } else if (!withTemplate(codeOrGame).empty()) {
      log::info("Attente de l'écran de double authentification…");
      auto found = waitForAny(codeOrGame, 8000);
      auto onLoginForm = [&] {
        Point* none = nullptr;
        return (hasTemplate("formLabel") && findOnce("formLabel", none, -1, -1, false)) ||
               (hasTemplate("loginButton") && findOnce("loginButton", none, -1, -1, false));
      };
      if (!found && onLoginForm())
        found = waitForAny(codeOrGame, 27000);  // réseau lent : on attend encore
      if (found) {
        if (found->id == "inGameMarker")
          stage = "ingame";
        else {
          stage = "code";
          codeP = fromCodeScreen(found->id, found->point);
        }
      } else if (onLoginForm()) {
        throw Error(
            "Toujours sur l'écran de connexion : identifiant ou mot de passe refusé, ou erreur affichée par VRChat.");
      } else {
        // Le formulaire a disparu mais l'écran suivant n'est reconnu par aucun modèle (autre langue, autre thème…).
        if (method2fa == "none") {
          stage = "ingame";
        } else if (hasTotp || method2fa == "totp" || method2fa == "emailOtp") {
          log::warn(
              "Écran du code non reconnu par image : coordonnées de secours (calibrez « champ du code » pour plus de "
              "fiabilité).");
          stage = "code";
          codeP = fallbackPoint("codeField");
        } else {
          log::warn("Écran suivant non reconnu et type de double authentification inconnu : connexion non vérifiable.");
          stage = "unknown";
        }
      }
    } else {
      sleep(5000, true);
      stage = hasTotp ? "code" : "unknown";
      if (stage == "unknown")
        log::warn("Aucun modèle de repérage 2FA / en jeu : connexion non vérifiable.");
    }

    if (stage == "code") {
      if (!codeP) {
        codeP = locate("codeFieldFocused", 0, false);
        if (!codeP)
          codeP = locate("codeField", 6000);
      }
      std::optional<Point> submitP = turbo ? derive("codeSubmit", "codeField", codeP) : std::nullopt;
      if (!submitP)
        submitP = locate("codeSubmit", 1500);
      resume();

      // Quel code VRChat attend-il ? On le lit sur l'ÉCRAN (le lien « Renvoyer l'e-mail » n'existe que sur l'écran du
      // code par e-mail), jamais d'après le libellé « Code de vérification », commun aux deux écrans.
      if (emailScreen < 0) {
        Point* none = nullptr;
        emailScreen = hasTemplate("emailResend") && findOnce("emailResend", none, -1, 60, false) ? 1 : 0;
      }
      std::string method = emailScreen == 1 ? "email" : hasTotp ? "totp" : "manual";
      if (method == "totp")
        log::info("Écran du code TOTP : le code est généré automatiquement, aucune saisie de votre part.");
      else if (hasTotp)
        log::warn("VRChat demande un code envoyé par e-mail (et non le TOTP) pour ce compte.");

      std::optional<std::string> theCode;
      bool focused = true;  // en passant au code, le champ est déjà en mode écriture
      if (method != "totp") {
        focused = false;  // retour du navigateur : le focus du champ n'est plus garanti
        theCode = askCode(method == "email" ? "email" : "totp-missing", hasTotp);
        log::emitEvent("code-received", Value::object());
        log::info("Retour sur la fenêtre VRChat…");
        focusVrchat();
        park();  // le curseur est resté là où vous l'avez laissé : on le range
        resume();
      }
      if (!theCode) {
        // Code TOTP généré au dernier moment (attente du suivant s'il reste trop peu de temps).
        Value params = accounts::getTotpParams(acc["id"].str());
        if (params.isNull())
          throw Error("Aucune clé OTP enregistrée pour ce compte : ajoutez-la (bouton « Modifier »).");
        totp::Code t = totp::fresh(
            params, (int)config::num(cfg, "totpMinRemainingSec"),
            [](int r) { log::info("Le code TOTP expire dans " + itos(r) + " s : attente du suivant…"); },
            [this](int ms) { sleep(ms, true); });  // temps réel : jamais accéléré
        theCode = t.code;
      }
      if (!codeP || !submitP)
        throw Error("Champ du code introuvable et aucune coordonnée de secours.");
      log::addSecret(*theCode);
      fillField("codeField", *codeP, *theCode, "code de double authentification", focused);
      log::info("Validation du code…");
      click(*submitP);
      suspend();
      wipe(*theCode);
    }

    // 8. Vérification
    return verifyLogin(stage == "unknown");
  }

  Value verifyLogin(bool unverifiable) {
    std::vector<std::string> any = withTemplate(std::vector<std::string>{"codeField", "loginButton", "inGameMarker"});
    if (unverifiable || any.empty()) {
      sleep(6000, true);
      return Value::object()
          .set("ok", B(true))
          .set("verified", B(false))
          .set("message", S("Séquence terminée (réussite non vérifiable : calibrez « Repère en jeu »)."));
    }
    log::info("Vérification de la connexion…");
    uint64_t t0 = tick();
    int gone = 0;
    Point* none = nullptr;
    std::vector<std::string> markers = withTemplate(std::vector<std::string>(std::begin(kLoginMarkers),
                                                                             std::end(kLoginMarkers)));
    while (tick() - t0 < 60000) {
      sleep(1200);
      if (hasTemplate("inGameMarker") && findOnce("inGameMarker", none, -1, -1, false))
        return Value::object()
            .set("ok", B(true))
            .set("verified", B(true))
            .set("message", S("Connexion réussie : retour en jeu."));
      // Encore sur l'un des écrans de connexion ?
      bool stillOnLogin = false;
      for (const std::string& id : markers)
        if (findOnce(id, none, -1, -1, false))
          stillOnLogin = true;
      if (stillOnLogin) {
        gone = 0;
        if (tick() - t0 > 9000)
          throw Error("L'écran de connexion est toujours affiché : code refusé ou connexion échouée.");
      } else if (!hasTemplate("inGameMarker") && ++gone >= 4) {
        return Value::object()
            .set("ok", B(true))
            .set("verified", B(true))
            .set("message", S("Connexion réussie : les écrans de connexion ont disparu."));
      }
    }
    throw Error("Délai dépassé : retour en jeu non confirmé.");
  }

  // ---------- calibration ----------
  void calibrateStep(const Step& step) {
    prepare();
    log::info(std::string("Calibration de « ") + step.label + " ». " + step.hint);
    log::warn("Placez la souris AU CENTRE de l'élément dans VRChat, puis appuyez sur F8 (bouton « Arrêter » pour annuler).");
    std::atomic<bool> f8{false};
    int id = win::KeyHook::get().add([&](DWORD vk, bool down) {
      if (vk == VK_F8 && down) {
        f8 = true;
        cv.notify_all();
      }
    });
    if (win::KeyHook::get().available()) {
      {
        std::unique_lock<std::mutex> l(m);
        cv.wait_for(l, std::chrono::minutes(3), [&] { return f8.load() || aborted.load(); });
      }
      win::KeyHook::get().remove(id);
      check();
      if (!f8)
        throw Error("Aucune touche F8 détectée (délai de 3 minutes).");
    } else {
      win::KeyHook::get().remove(id);
      log::warn("Hook clavier indisponible : enregistrement automatique dans 8 secondes.");
      for (int i = 8; i > 0; i--)
        sleep(1000, true);
    }
    POINT pos = win::cursor();
    double scale = ref_.width / 1920;
    int w = (int)jsRound(step.boxW * scale), h = (int)jsRound(step.boxH * scale);
    double left = std::min(std::max(ref_.left, (double)jsRound(pos.x - w / 2.0)), ref_.left + ref_.width - w);
    double top = std::min(std::max(ref_.top, (double)jsRound(pos.y - h / 2.0)), ref_.top + ref_.height - h);
    // Le curseur dessiné par VRChat ne doit pas apparaître dans le modèle : on l'écarte avant la capture.
    moveTo({ref_.left + 8, ref_.top + 8});
    sleep(500);
    win::Rect r;
    r.left = left;
    r.top = top;
    r.width = w;
    r.height = h;
    Grab g = grab(r);
    makeDirs(paths().templates);
    if (!image::savePng(tplPath(step.id), g.raw.w, g.raw.h, g.raw.bgra))
      throw Error("Impossible d'enregistrer l'image du modèle.");
    moveTo({(double)pos.x, (double)pos.y});
    config::setCalibration(step.id, Value::object()
                                        .set("xPct", N(jsRound((pos.x - ref_.left) / ref_.width * 1e4) / 100.0))
                                        .set("yPct", N(jsRound((pos.y - ref_.top) / ref_.height * 1e4) / 100.0))
                                        .set("density", N(g.density))
                                        .set("refW", N(ref_.width))
                                        .set("refH", N(ref_.height))
                                        .set("capturedAt", N(nowMs())));
    log::ok(std::string("« ") + step.label + " » calibré (position " + itos(jsRound(pos.x - ref_.left)) + ", " +
            itos(jsRound(pos.y - ref_.top)) + " dans la fenêtre ; image " + itos(g.raw.w) + "×" + itos(g.raw.h) +
            ").");
  }

  bool testStep(const Step& step) {
    prepare();
    if (!hasTemplate(step.id))
      throw Error("Aucun modèle calibré pour cet élément.");
    sleep(600);
    auto mt = findOnce(step.id);
    if (mt)
      log::ok(std::string("Test « ") + step.id + " » : trouvé en (" + itos(jsRound(mt->point.x)) + ", " +
              itos(jsRound(mt->point.y)) + "), confiance " + fixed2(mt->score) + ".");
    else
      log::warn(std::string("Test « ") + step.id + " » : non trouvé (meilleur score " +
                fixed2(lastScore_.count(step.id) ? lastScore_[step.id] : 0) + ", seuil " +
                js::Value::numText(config::num(cfg, "confidence")) + "). L'élément doit être visible à l'écran.");
    return mt.has_value();
  }

 private:
  win::Rect ref_;
  bool hasRef_ = false;
  double density_ = 1;
  double shiftDx_ = 0, shiftDy_ = 0;
  int shiftN_ = 0;
  std::map<std::string, double> lastScore_;
  // souris
  std::mutex mouseMx_;
  std::atomic<bool> busy_{false}, suspended_{true};
  std::atomic<uint64_t> lastRelease_{0};
  // rangement différé
  std::mutex parkMx_;
  std::condition_variable parkCv_;
  uint64_t parkDue_ = 0;
  bool parkStop_ = false;
  std::thread parker_;
  // surveillance
  std::thread guard_;
  std::atomic<bool> guardStop_{false};
  std::atomic<uint64_t> escDown_{0};
  double escMs_ = 1000;
  int hookId_ = 0;
  std::mutex stMx_;
  POINT last_{0, 0};
  bool hasLast_ = false;
  std::vector<std::pair<uint64_t, double>> moves_;
  bool usedClipboard_ = false;
};

// ---------- API du module ----------
struct Current {
  std::mutex m;
  std::shared_ptr<Run> run;
};
inline Current& cur() {
  static Current c;
  return c;
}

inline Value status() {
  std::lock_guard<std::mutex> l(cur().m);
  auto& r = cur().run;
  if (!r)
    return Value::object().set("busy", B(false));
  return Value::object()
      .set("busy", B(true))
      .set("kind", S(r->kind))
      .set("accountId", r->accountId.empty() ? Value() : S(r->accountId));
}
inline void emitStatus() {
  log::emitEvent("status", status());
}

inline void launch(std::shared_ptr<Run> run, std::function<Value()> work, const std::string& doneEvent,
                   const Value& extra) {
  {
    std::lock_guard<std::mutex> l(cur().m);
    cur().run = run;
  }
  emitStatus();
  std::thread([run, work, doneEvent, extra] {
    image::ComInit com;
    Value result;
    run->startThreads();
    try {
      result = work();
    } catch (const AbortError& e) {
      log::warn(std::string("Arrêté : ") + e.what());
      result = Value::object().set("ok", B(false)).set("message", S(e.what())).set("aborted", B(true));
    } catch (const std::exception& e) {
      log::error(e.what());
      result = Value::object().set("ok", B(false)).set("message", S(e.what())).set("aborted", B(false));
    } catch (...) {
      log::error("Erreur inconnue.");
      result = Value::object().set("ok", B(false)).set("message", S("Erreur inconnue.")).set("aborted", B(false));
    }
    run->cleanup();
    {
      std::lock_guard<std::mutex> l(cur().m);
      if (cur().run == run)
        cur().run.reset();
    }
    log::clearSecrets();
    emitStatus();
    if (truthy(result["ok"]))
      log::ok(truthy(result["message"]) ? result["message"].str() : "Terminé.");
    Value payload = extra;
    for (auto& kv : result.o)
      payload.set(kv.first, kv.second);
    log::emitEvent(doneEvent, payload);
  }).detach();
}

inline void ensureFree() {
  std::lock_guard<std::mutex> l(cur().m);
  if (cur().run)
    throw Error("Une automatisation est déjà en cours : arrêtez-la d'abord.");
}

/** Lance la connexion dans le jeu (asynchrone : suivre le journal / les événements). */
inline void startGameLogin(const std::string& accountId) {
  ensureFree();
  Value a = accounts::raw(accountId);
  Value v = accounts::view(a);
  // Pré-contrôle : on échoue tout de suite plutôt que de bloquer la séquence au milieu.
  std::string known2fa = a["twoFactor"]["method"].str();
  if (known2fa == "totp" && !truthy(v["hasTotp"]))
    throw Error(
        "VRChat demande un code TOTP pour ce compte, mais aucune clé OTP n'est enregistrée : ajoutez-la (bouton « "
        "Modifier ») avant de lancer la connexion.");
  auto run = std::make_shared<Run>("login", accountId);
  log::info("=== Connexion dans le jeu : « " + a["nickname"].str() + " » ===");
  if (known2fa == "totp")
    log::info("Double authentification connue : TOTP, code généré automatiquement.");
  else if (known2fa == "emailOtp")
    log::info("Double authentification connue : code reçu par e-mail (une fenêtre vous le demandera).");
  else if (truthy(v["hasTotp"]))
    log::info("Clé OTP enregistrée : elle sera utilisée si VRChat demande un code TOTP.");
  launch(
      run,
      [run, v, accountId]() -> Value {
        try {
          Value res = run->loginSequence(v);
          accounts::setMeta(accountId,
                            Value::object().set("lastGameLogin", Value::object()
                                                                     .set("at", N(nowMs()))
                                                                     .set("ok", B(true))
                                                                     .set("message", res["message"])));
          return res;
        } catch (const std::exception& e) {
          try {
            accounts::setMeta(accountId,
                              Value::object().set("lastGameLogin", Value::object()
                                                                       .set("at", N(nowMs()))
                                                                       .set("ok", B(false))
                                                                       .set("message", S(e.what()))));
          } catch (...) {
            /* compte supprimé entre-temps */
          }
          throw;
        }
      },
      "automation-done", Value::object().set("accountId", S(accountId)).set("kind", S("login")));
}

inline void startCalibration(const std::string& stepId) {
  ensureFree();
  const Step* step = stepById(stepId);
  if (!step)
    throw Error("Étape inconnue.");
  auto run = std::make_shared<Run>("calibration", "");
  launch(
      run,
      [run, step]() -> Value {
        run->calibrateStep(*step);
        return Value::object().set("ok", B(true)).set("message", S("Calibration enregistrée."));
      },
      "calibration-done", Value::object().set("stepId", S(stepId)));
}

inline void startTest(const std::string& stepId) {
  ensureFree();
  const Step* step = stepById(stepId);
  if (!step)
    throw Error("Étape inconnue.");
  auto run = std::make_shared<Run>("test", "");
  launch(
      run,
      [run, step]() -> Value {
        bool found = run->testStep(*step);
        return Value::object().set("ok", B(found)).set("message", S(found ? "Élément repéré." : "Élément non repéré."));
      },
      "calibration-done", Value::object().set("stepId", S(stepId)).set("test", B(true)));
}

inline void stop() {
  std::shared_ptr<Run> r;
  {
    std::lock_guard<std::mutex> l(cur().m);
    r = cur().run;
  }
  if (r)
    r->abort("Arrêt demandé depuis l'interface.");
}

/** Fournit à la séquence en attente soit le code saisi (6 chiffres), soit l'ordre d'utiliser la clé TOTP. */
inline void submitCode(const Value& codeV, bool useTotp) {
  std::shared_ptr<Run> r;
  {
    std::lock_guard<std::mutex> l(cur().m);
    r = cur().run;
  }
  bool waiting = false, canTotp = false;
  if (r) {
    std::lock_guard<std::mutex> l(r->m);
    waiting = r->waitingCode && !r->codeReady;
    canTotp = r->canUseTotp;
  }
  if (!waiting)
    throw Error("Aucun code n'est attendu pour le moment.");
  if (useTotp) {
    if (!canTotp)
      throw Error("Aucune clé OTP n'est enregistrée pour ce compte.");
    r->submitCode(std::nullopt);
    return;
  }
  std::string clean;
  for (char c : (codeV.isNull() ? std::string() : codeV.str()))
    if (!isSpaceW((wchar_t)(unsigned char)c))
      clean += c;
  bool six = clean.size() == 6;
  for (char c : clean)
    if (c < '0' || c > '9')
      six = false;
  if (!six)
    throw Error("Le code doit contenir 6 chiffres.");
  r->submitCode(clean);
}

/** Liste des étapes avec l'état de calibration (pour l'interface). */
inline Value calibrationInfo() {
  Value cal = config::get()["calibration"];
  Value out = Value::array();
  for (const Step& s : kSteps) {
    TplInfo t = resolveTemplate(s.id);
    const Value& c = cal[s.id];
    Value fb;
    if (c.isObject())
      fb = Value::array().push(c["xPct"]).push(c["yPct"]);
    else if (s.hasFallback)
      fb = Value::array().push(N(s.fx)).push(N(s.fy));
    out.push(Value::object()
                 .set("id", S(s.id))
                 .set("label", S(s.label))
                 .set("hint", S(s.hint))
                 .set("optional", B(s.optional))
                 .set("hasTemplate", B(t.ok))
                 .set("source", t.ok ? S(t.builtin ? "default" : "user") : Value())
                 .set("calibratedAt", c.isObject() ? c["capturedAt"] : Value())
                 .set("fallback", fb));
  }
  return out;
}

inline void deleteTemplate(const std::string& stepId) {
  if (!stepById(stepId))
    throw Error("Étape inconnue.");
  DeleteFileW(tplPath(stepId).c_str());
  config::clearCalibration(stepId);
}

}  // namespace automation
}  // namespace vam
