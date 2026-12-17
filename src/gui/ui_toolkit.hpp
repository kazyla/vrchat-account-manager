#pragma once
// ===================== Partie 1 : bases (texte, polices, appels non bloquants, formulaires modaux)
// =====================
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wingdi.h>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "api.hpp"
#include "ids.h"

#define APP_NAME L"VRC Account Manager"
#define APP_VERSION L"3.1.0"

// ---------- texte ----------
static std::wstring W(const std::string& s) {
  if (s.empty())
    return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}
static std::string U(const std::wstring& w) {
  if (w.empty())
    return "";
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s((size_t)n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}
static std::wstring getText(HWND h) {
  int n = GetWindowTextLengthW(h);
  std::wstring s((size_t)n + 1, L'\0');
  GetWindowTextW(h, &s[0], n + 1);
  s.resize((size_t)n);
  return s;
}
static std::wstring trim(const std::wstring& s) {
  size_t a = s.find_first_not_of(L" \t\r\n"), b = s.find_last_not_of(L" \t\r\n");
  return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}

// ---------- état global ----------
static HINSTANCE g_inst;
static HWND g_main;
static Api* g_api;
static int g_dpi = 96;
static HFONT g_font, g_fontBold, g_fontBig, g_fontMono, g_fontCode, g_fontSmall, g_fontIcon;
static int S(int v) {
  return MulDiv(v, g_dpi, 96);
}

static int windowDpi(HWND h) {
  typedef UINT(WINAPI * Fn)(HWND);
  static Fn fn = (Fn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
  if (fn && h) {
    UINT d = fn(h);
    if (d)
      return (int)d;
  }
  HDC dc = GetDC(nullptr);
  int d = GetDeviceCaps(dc, LOGPIXELSX);
  ReleaseDC(nullptr, dc);
  return d ? d : 96;
}
static HFONT mkFont(const wchar_t* face, int pt, bool bold) {
  return CreateFontW(-MulDiv(pt, g_dpi, 72), 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                     DEFAULT_PITCH | FF_DONTCARE, face);
}
static void rebuildFonts() {
  HFONT* all[] = {&g_font, &g_fontBold, &g_fontBig, &g_fontMono, &g_fontCode, &g_fontSmall};
  for (HFONT* f : all)
    if (*f)
      DeleteObject(*f);
  g_font = mkFont(L"Segoe UI", 10, false);
  g_fontBold = mkFont(L"Segoe UI", 10, true);
  g_fontBig = mkFont(L"Segoe UI", 18, true);
  g_fontSmall = mkFont(L"Segoe UI", 9, false);
  g_fontMono = mkFont(L"Consolas", 10, false);
  g_fontCode = mkFont(L"Consolas", 28, true);
  if (g_fontIcon)
    DeleteObject(g_fontIcon);
  g_fontIcon =
      CreateFontW(-MulDiv(12, g_dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe MDL2 Assets");
}
static BOOL CALLBACK setFontCb(HWND h, LPARAM f) {
  SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE);
  return TRUE;
}
static void applyFont(HWND parent) {
  EnumChildWindows(parent, setFontCb, (LPARAM)g_font);
}

static COLORREF mixColor(COLORREF a, COLORREF b, double t) {
  return RGB((int)(GetRValue(a) * (1 - t) + GetRValue(b) * t), (int)(GetGValue(a) * (1 - t) + GetGValue(b) * t),
             (int)(GetBValue(a) * (1 - t) + GetBValue(b) * t));
}
// ---------- thème : palette claire / sombre (suit Windows par défaut), boutons à plat ----------
namespace T {
inline COLORREF bg, card, field, border, text, sub, accent, accentHover, accentDown, accentSoft, danger, ok, warn, info,
    idle, btnHover, btnDown, btnBorderHot, dangerHover, dangerDown, dangerBorder, disFill, disBorder, disText,
    disPrimary, sep;
}
static bool g_dark = false;
static int g_themeMode = 0;  // 0 = suivre Windows, 1 = clair, 2 = sombre
static HBRUSH g_brBg, g_brCard, g_brField;

static bool systemPrefersDark() {
  DWORD v = 1, sz = sizeof v;
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                   L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz) != ERROR_SUCCESS)
    return false;
  return v == 0;
}
static void applyThemeColors() {
  g_dark = g_themeMode == 2 || (g_themeMode == 0 && systemPrefersDark());
  if (!g_dark) {
    T::bg = RGB(240, 242, 246);
    T::card = RGB(255, 255, 255);
    T::field = RGB(255, 255, 255);
    T::border = RGB(218, 222, 232);
    T::text = RGB(27, 32, 41);
    T::sub = RGB(105, 114, 130);
    T::accent = RGB(23, 93, 220);
    T::accentHover = RGB(46, 115, 234);
    T::accentDown = RGB(16, 72, 170);
    T::accentSoft = RGB(222, 235, 253);
    T::danger = RGB(196, 48, 60);
    T::ok = RGB(30, 148, 82);
    T::warn = RGB(200, 128, 10);
    T::info = RGB(46, 118, 228);
    T::idle = RGB(150, 156, 170);
    T::btnHover = RGB(246, 247, 253);
    T::btnDown = RGB(228, 231, 241);
    T::btnBorderHot = RGB(190, 196, 214);
    T::dangerHover = RGB(253, 239, 240);
    T::dangerDown = RGB(250, 224, 227);
    T::dangerBorder = RGB(232, 168, 175);
    T::disFill = RGB(248, 249, 251);
    T::disBorder = RGB(234, 236, 242);
    T::disText = RGB(170, 175, 188);
    T::disPrimary = RGB(196, 200, 232);
    T::sep = RGB(238, 240, 245);
  } else {
    T::bg = RGB(22, 28, 38);
    T::card = RGB(31, 37, 48);
    T::field = RGB(22, 28, 38);
    T::border = RGB(50, 58, 73);
    T::text = RGB(240, 243, 248);
    T::sub = RGB(160, 170, 186);
    T::accent = RGB(106, 153, 240);
    T::accentHover = RGB(134, 174, 246);
    T::accentDown = RGB(84, 130, 218);
    T::accentSoft = RGB(30, 48, 86);
    T::danger = RGB(244, 112, 122);
    T::ok = RGB(70, 200, 128);
    T::warn = RGB(234, 172, 62);
    T::info = RGB(98, 162, 255);
    T::idle = RGB(128, 134, 150);
    T::btnHover = RGB(46, 50, 66);
    T::btnDown = RGB(58, 63, 82);
    T::btnBorderHot = RGB(86, 92, 114);
    T::dangerHover = RGB(66, 40, 46);
    T::dangerDown = RGB(80, 46, 54);
    T::dangerBorder = RGB(124, 66, 74);
    T::disFill = RGB(29, 32, 41);
    T::disBorder = RGB(42, 45, 58);
    T::disText = RGB(96, 102, 120);
    T::disPrimary = RGB(54, 60, 112);
    T::sep = RGB(46, 50, 64);
  }
  if (g_brBg)
    DeleteObject(g_brBg);
  if (g_brCard)
    DeleteObject(g_brCard);
  if (g_brField)
    DeleteObject(g_brField);
  g_brBg = CreateSolidBrush(T::bg);
  g_brCard = CreateSolidBrush(T::card);
  g_brField = CreateSolidBrush(T::field);
  // menus contextuels sombres (API non documentée, ignorée si absente)
  typedef int(WINAPI * PFNMODE)(int);
  typedef void(WINAPI * PFNFLUSH)();
  HMODULE ux = LoadLibraryW(L"uxtheme.dll");
  if (ux) {
    PFNMODE mode = (PFNMODE)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    PFNFLUSH flush = (PFNFLUSH)GetProcAddress(ux, MAKEINTRESOURCEA(136));
    if (mode)
      mode(g_dark ? 2 : 3);
    if (flush)
      flush();
  }
}
static void darkTitle(HWND h) {
  typedef HRESULT(WINAPI * Fn)(HWND, DWORD, LPCVOID, DWORD);
  static Fn fn = [] {
    HMODULE m = LoadLibraryW(L"dwmapi.dll");
    return m ? (Fn)GetProcAddress(m, "DwmSetWindowAttribute") : (Fn) nullptr;
  }();
  if (!fn)
    return;
  BOOL v = g_dark ? TRUE : FALSE;
  if (FAILED(fn(h, 20, &v, sizeof v)))
    fn(h, 19, &v, sizeof v);
}
// thème sombre des contrôles système (champs, listes déroulantes, barres de défilement)
static void themeCtl(HWND h, const wchar_t* darkName) {
  typedef HRESULT(WINAPI * Fn)(HWND, LPCWSTR, LPCWSTR);
  static Fn fn = [] {
    HMODULE m = LoadLibraryW(L"uxtheme.dll");
    return m ? (Fn)GetProcAddress(m, "SetWindowTheme") : (Fn) nullptr;
  }();
  if (fn)
    fn(h, g_dark ? darkName : nullptr, nullptr);
}

enum {
  BK_SECONDARY = 0,
  BK_PRIMARY = 1,
  BK_DANGER = 2,
  BK_HERO = 4,
  BK_CHECK = 100,
  BK_NAV = 200
};  // BK_CHECK / BK_CHECK+1 = case décochée / cochée
static HWND g_hot = nullptr;
static std::map<HWND, wchar_t> g_btnIcon;
static LRESULT CALLBACK btnSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
  if (m == WM_MOUSEMOVE && g_hot != h) {
    HWND old = g_hot;
    g_hot = h;
    TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
    TrackMouseEvent(&t);
    InvalidateRect(h, nullptr, FALSE);
    if (old)
      InvalidateRect(old, nullptr, FALSE);
  } else if (m == WM_MOUSELEAVE) {
    if (g_hot == h)
      g_hot = nullptr;
    InvalidateRect(h, nullptr, FALSE);
  } else if (m == WM_NCDESTROY) {
    if (g_hot == h)
      g_hot = nullptr;
    g_btnIcon.erase(h);
    RemoveWindowSubclass(h, btnSub, 1);
  }
  return DefSubclassProc(h, m, w, l);
}
static HWND mkButton(HWND parent, const std::wstring& t, int kind, int x, int y, int w, int h, int id,
                     wchar_t glyph = 0) {
  HWND b = CreateWindowExW(0, L"BUTTON", t.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, x, y, w, h,
                           parent, (HMENU)(INT_PTR)id, g_inst, nullptr);
  SetWindowLongPtrW(b, GWLP_USERDATA, kind);
  SetWindowSubclass(b, btnSub, 1, 0);
  SendMessageW(b, WM_SETFONT, (WPARAM)g_font, TRUE);
  if (glyph)
    g_btnIcon[b] = glyph;
  return b;
}
// ---------- formes lissées (anticrénelage par sur-échantillonnage 4x) ----------
// Dessine une ellipse (diam = 0) ou un rectangle arrondi (diam = diamètre des coins) dont les bords sont fondus avec le
// fond.
static void aaShape(HDC dc, RECT r, int diam, bool ellipse, COLORREF col) {
  int w = r.right - r.left, h = r.bottom - r.top;
  if (w <= 0 || h <= 0 || w > 700 || h > 300)
    return;
  const int K = 4, pad = 1, bw = w + 2 * pad, bh = h + 2 * pad;
  auto mkDib = [&](int cw, int ch, void** bits) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = cw;
    bi.bmiHeader.biHeight = -ch;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    return CreateDIBSection(dc, &bi, DIB_RGB_COLORS, bits, nullptr, 0);
  };
  void *pBig = nullptr, *pMask = nullptr, *pBg = nullptr;
  HBITMAP hBig = mkDib(bw * K, bh * K, &pBig), hMask = mkDib(bw, bh, &pMask), hBg = mkDib(bw, bh, &pBg);
  HDC mBig = CreateCompatibleDC(dc), mMask = CreateCompatibleDC(dc), mBg = CreateCompatibleDC(dc);
  if (!hBig || !hMask || !hBg || !mBig || !mMask || !mBg) {
    if (hBig)
      DeleteObject(hBig);
    if (hMask)
      DeleteObject(hMask);
    if (hBg)
      DeleteObject(hBg);
    if (mBig)
      DeleteDC(mBig);
    if (mMask)
      DeleteDC(mMask);
    if (mBg)
      DeleteDC(mBg);
    return;
  }
  HGDIOBJ o1 = SelectObject(mBig, hBig), o2 = SelectObject(mMask, hMask), o3 = SelectObject(mBg, hBg);
  memset(pBig, 0, (size_t)bw * K * bh * K * 4);
  HGDIOBJ ob = SelectObject(mBig, GetStockObject(WHITE_BRUSH)), op = SelectObject(mBig, GetStockObject(NULL_PEN));
  if (ellipse)
    Ellipse(mBig, pad * K, pad * K, (pad + w) * K + 1, (pad + h) * K + 1);
  else
    RoundRect(mBig, pad * K, pad * K, (pad + w) * K + 1, (pad + h) * K + 1, diam * K, diam * K);
  SelectObject(mBig, ob);
  SelectObject(mBig, op);
  SetStretchBltMode(mMask, HALFTONE);
  SetBrushOrgEx(mMask, 0, 0, nullptr);
  StretchBlt(mMask, 0, 0, bw, bh, mBig, 0, 0, bw * K, bh * K, SRCCOPY);
  BitBlt(mBg, 0, 0, bw, bh, dc, r.left - pad, r.top - pad, SRCCOPY);
  BYTE cr = GetRValue(col), cg = GetGValue(col), cb = GetBValue(col);
  BYTE* m = (BYTE*)pMask;
  BYTE* d = (BYTE*)pBg;
  for (int i = 0; i < bw * bh; i++, m += 4, d += 4) {
    int a = m[1];  // niveau de gris = couverture
    if (a == 0)
      continue;
    d[0] = (BYTE)((d[0] * (255 - a) + cb * a + 127) / 255);
    d[1] = (BYTE)((d[1] * (255 - a) + cg * a + 127) / 255);
    d[2] = (BYTE)((d[2] * (255 - a) + cr * a + 127) / 255);
  }
  BitBlt(dc, r.left - pad, r.top - pad, bw, bh, mBg, 0, 0, SRCCOPY);
  SelectObject(mBig, o1);
  SelectObject(mMask, o2);
  SelectObject(mBg, o3);
  DeleteObject(hBig);
  DeleteObject(hMask);
  DeleteObject(hBg);
  DeleteDC(mBig);
  DeleteDC(mMask);
  DeleteDC(mBg);
}
static void aaEllipse(HDC dc, int l, int t, int r, int b, COLORREF col) {
  aaShape(dc, RECT{l, t, r, b}, 0, true, col);
}
static void fillRoundRect(HDC dc, RECT r, int radius, COLORREF fill, COLORREF border) {
  if ((r.right - r.left) * (r.bottom - r.top) <= 60000 && r.right - r.left <= 700 &&
      r.bottom - r.top <= 300) {  // petites formes : bords lissés
    if (border != fill)
      aaShape(dc, r, radius * 2, false, border);
    RECT in = r;
    if (border != fill) {
      in.left++;
      in.top++;
      in.right--;
      in.bottom--;
    }
    aaShape(dc, in, std::max(0, radius * 2 - (border != fill ? 2 : 0)), false, fill);
    return;
  }
  HBRUSH b = CreateSolidBrush(fill);
  HPEN p = CreatePen(PS_SOLID, 1, border);
  HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
  RoundRect(dc, r.left, r.top, r.right, r.bottom, radius * 2, radius * 2);
  SelectObject(dc, ob);
  SelectObject(dc, op);
  DeleteObject(b);
  DeleteObject(p);
}
static void drawGlyph(HDC dc, wchar_t g, RECT r, COLORREF col) {
  SelectObject(dc, g_fontIcon ? g_fontIcon : g_font);
  SetTextColor(dc, col);
  wchar_t s[2] = {g, 0};
  DrawTextW(dc, s, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}
static void drawButton(DRAWITEMSTRUCT* d, COLORREF parentBg) {
  int kind = (int)GetWindowLongPtrW(d->hwndItem, GWLP_USERDATA);
  bool dis = (d->itemState & ODS_DISABLED) != 0, down = (d->itemState & ODS_SELECTED) != 0, hot = g_hot == d->hwndItem;
  HDC dc = d->hDC;
  RECT r = d->rcItem;
  HBRUSH bgb = CreateSolidBrush(parentBg);
  FillRect(dc, &r, bgb);
  DeleteObject(bgb);
  wchar_t buf[128];
  GetWindowTextW(d->hwndItem, buf, 128);
  SetBkMode(dc, TRANSPARENT);
  if (kind >= BK_NAV) {  // entrée de la barre latérale (kind+1 = sélectionnée), « texte\tcompteur »
    bool sel = kind == BK_NAV + 1;
    RECT rr2 = r;
    InflateRect(&rr2, -S(2), 0);
    if (sel || hot)
      fillRoundRect(dc, rr2, S(8), sel ? T::accentSoft : T::btnHover, sel ? T::accentSoft : T::btnHover);
    auto it = g_btnIcon.find(d->hwndItem);
    if (it != g_btnIcon.end())
      drawGlyph(dc, it->second, RECT{r.left + S(10), r.top, r.left + S(10) + S(26), r.bottom},
                sel ? T::accent : T::sub);
    std::wstring all = buf, cnt;
    size_t tab = all.find(L'\t');
    if (tab != std::wstring::npos) {
      cnt = all.substr(tab + 1);
      all = all.substr(0, tab);
    }
    SelectObject(dc, sel ? g_fontBold : g_font);
    SetTextColor(dc, sel ? T::accent : T::text);
    RECT tr{r.left + S(44), r.top, r.right - S(44), r.bottom};
    DrawTextW(dc, all.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (!cnt.empty()) {
      SelectObject(dc, g_fontSmall);
      SetTextColor(dc, T::sub);
      RECT cr{r.left, r.top, r.right - S(14), r.bottom};
      DrawTextW(dc, cnt.c_str(), -1, &cr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    return;
  }
  if (kind >= BK_CHECK) {  // case à cocher dessinée par nos soins (lisible en thème sombre)
    bool on = kind == BK_CHECK + 1;
    int bs = S(18);
    RECT box{r.left + S(2), (r.top + r.bottom) / 2 - bs / 2, r.left + S(2) + bs, (r.top + r.bottom) / 2 + bs / 2};
    fillRoundRect(dc, box, S(4), on ? T::accent : T::field, on ? T::accent : (hot ? T::btnBorderHot : T::border));
    if (on) {
      HPEN pen = CreatePen(PS_SOLID, std::max(2, S(2)), RGB(255, 255, 255));
      HGDIOBJ op = SelectObject(dc, pen);
      MoveToEx(dc, box.left + S(4), box.top + S(9), nullptr);
      LineTo(dc, box.left + S(8), box.top + S(13));
      LineTo(dc, box.left + S(14), box.top + S(5));
      SelectObject(dc, op);
      DeleteObject(pen);
    }
    SelectObject(dc, g_font);
    SetTextColor(dc, dis ? T::disText : T::text);
    RECT tr{box.right + S(10), r.top, r.right, r.bottom};
    DrawTextW(dc, buf, -1, &tr, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    return;
  }
  RECT rr = r;
  rr.right -= 1;
  rr.bottom -= 1;
  auto glyphIt = g_btnIcon.find(d->hwndItem);
  wchar_t glyph = glyphIt == g_btnIcon.end() ? 0 : glyphIt->second;
  if (kind == BK_HERO) {  // grand bouton principal : dégradé, icône ronde, deux lignes
    if (dis) {
      fillRoundRect(dc, rr, S(12), T::disPrimary, T::disPrimary);
    } else {
      HRGN rgn = CreateRoundRectRgn(rr.left, rr.top, rr.right + 1, rr.bottom + 1, S(24), S(24));
      SelectClipRgn(dc, rgn);
      COLORREF c1 = down ? T::accentDown : T::accentHover, c2 = down ? T::accentDown : T::accent;
      c2 = hot ? c2 : c2;
      TRIVERTEX v[2] = {{rr.left, rr.top, (COLOR16)(GetRValue(c1) << 8), (COLOR16)(GetGValue(c1) << 8),
                         (COLOR16)(GetBValue(c1) << 8), 0},
                        {rr.right, rr.bottom, (COLOR16)(GetRValue(c2) << 8), (COLOR16)(GetGValue(c2) << 8),
                         (COLOR16)(GetBValue(c2) << 8), 0}};
      GRADIENT_RECT gr{0, 1};
      GradientFill(dc, v, 2, &gr, 1, GRADIENT_FILL_RECT_V);
      SelectClipRgn(dc, nullptr);
      DeleteObject(rgn);
    }
    int cs = std::min<int>(S(40), (int)(rr.bottom - rr.top) - S(16)), cx = rr.left + S(16) + cs / 2,
        cy = (rr.top + rr.bottom) / 2;
    aaEllipse(dc, cx - cs / 2, cy - cs / 2, cx + cs / 2, cy + cs / 2,
              dis ? T::disPrimary : mixColor(T::accent, RGB(255, 255, 255), 0.22));
    if (glyph)
      drawGlyph(dc, glyph, RECT{cx - cs / 2, cy - cs / 2, cx + cs / 2, cy + cs / 2}, RGB(255, 255, 255));
    // texte sur deux lignes : « Se connecter » / « dans le jeu »
    std::wstring all = buf, l1 = all, l2;
    size_t sp = all.find(L'\n');
    if (sp != std::wstring::npos) {
      l1 = all.substr(0, sp);
      l2 = all.substr(sp + 1);
    }
    int tx = cx + cs / 2 + S(12);
    SelectObject(dc, g_fontBold);
    SetTextColor(dc, RGB(255, 255, 255));
    RECT t1{tx, rr.top, rr.right - S(8), (rr.top + rr.bottom) / 2 + (l2.empty() ? S(10) : S(2))};
    DrawTextW(dc, l1.c_str(), -1, &t1,
              DT_SINGLELINE | (l2.empty() ? DT_VCENTER : DT_BOTTOM) | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (!l2.empty()) {
      SelectObject(dc, g_fontSmall);
      SetTextColor(dc, RGB(226, 230, 255));
      RECT t2{tx, (rr.top + rr.bottom) / 2 + S(2), rr.right - S(8), rr.bottom};
      DrawTextW(dc, l2.c_str(), -1, &t2, DT_SINGLELINE | DT_TOP | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    return;
  }
  COLORREF fill, border, txt, ico;
  if (kind == BK_PRIMARY) {
    fill = border = down ? T::accentDown : hot ? T::accentHover : T::accent;
    txt = ico = RGB(255, 255, 255);
  } else if (kind == BK_DANGER) {
    fill = down ? T::dangerDown : hot ? T::dangerHover : T::card;
    border = T::dangerBorder;
    txt = ico = T::danger;
  } else {
    fill = down ? T::btnDown : hot ? T::btnHover : T::card;
    border = hot ? T::btnBorderHot : T::border;
    txt = T::text;
    ico = T::accent;
  }
  if (dis) {
    fill = kind == BK_PRIMARY ? T::disPrimary : T::disFill;
    border = kind == BK_PRIMARY ? fill : T::disBorder;
    txt = ico = kind == BK_PRIMARY ? RGB(255, 255, 255) : T::disText;
  }
  fillRoundRect(dc, rr, S(7), fill, border);
  if ((d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT) && !dis) {
    RECT f = rr;
    InflateRect(&f, -S(3), -S(3));
    HPEN fp = CreatePen(PS_SOLID, 1, kind == BK_PRIMARY ? RGB(255, 255, 255) : T::accent);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH)), op = SelectObject(dc, fp);
    RoundRect(dc, f.left, f.top, f.right, f.bottom, S(8), S(8));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(fp);
  }
  SelectObject(dc, kind == BK_PRIMARY ? g_fontBold : g_font);
  SetTextColor(dc, txt);
  RECT tr = r;
  if (down)
    OffsetRect(&tr, 0, 1);
  if (glyph && buf[0] == 0) {  // bouton-icône
    drawGlyph(dc, glyph, tr, ico);
  } else if (glyph) {  // icône à gauche, texte aligné à gauche
    RECT ir{tr.left + S(12), tr.top, tr.left + S(12) + S(24), tr.bottom};
    drawGlyph(dc, glyph, ir, ico);
    SelectObject(dc, kind == BK_PRIMARY ? g_fontBold : g_font);
    SetTextColor(dc, txt);
    tr.left += S(46);
    DrawTextW(dc, buf, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  } else {
    DrawTextW(dc, buf, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  }
}

static HWND currentOwner() {
  if (g_main && IsWindowVisible(g_main) && !IsIconic(g_main))
    return g_main;
  return nullptr;
}
static int msgBox(const std::wstring& text, UINT flags = MB_ICONINFORMATION, const wchar_t* title = APP_NAME) {
  HWND o = currentOwner();
  return MessageBoxW(o, trDyn(text).c_str(), title, flags | MB_SETFOREGROUND | (o ? 0 : MB_TOPMOST));
}
static void pumpOnce() {
  MSG m;
  while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
    if (m.message == WM_QUIT) {
      PostQuitMessage((int)m.wParam);
      return;
    }
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }
}

// ---------- appel API sans bloquer l'interface ----------
// L'appel part dans un thread ; pendant l'attente la fenêtre active est désactivée (pas de double clic)
// et les messages continuent d'être traités (la fenêtre ne « ne répond pas »).
static Result awaitCall(std::function<Result()> fn) {
  struct St {
    std::atomic<bool> done{false};
    Result r;
  };
  auto st = std::make_shared<St>();
  HWND top = GetActiveWindow();
  bool dis = top && IsWindowEnabled(top);
  if (dis)
    EnableWindow(top, FALSE);
  HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_APPSTARTING));
  std::thread([st, fn] {
    st->r = fn();
    st->done = true;
    if (g_main)
      PostMessageW(g_main, WM_NULL, 0, 0);
  }).detach();
  while (!st->done) {
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 40, QS_ALLINPUT);
    pumpOnce();
  }
  SetCursor(old);
  if (dis)
    EnableWindow(top, TRUE);
  return st->r;
}

// ---------- formulaires modaux ----------
enum { FK_TEXT, FK_PASS, FK_CHECK, FK_COMBO, FK_INFO };
struct Field {
  std::string key;
  std::wstring label;
  int kind = FK_TEXT;
  std::wstring value;
  std::vector<std::wstring> opts;
  int sel = 0;
  bool checked = false;
  HWND h = nullptr;
};
struct Form {
  std::wstring title, intro, okText = tr(L"OK"), cancelText = tr(L"Annuler");
  std::vector<Field> fields;
  std::vector<std::pair<int, std::wstring>> extra;  // boutons supplémentaires (id >= 100)
  std::function<std::wstring(Form&)> onOk;          // renvoie un message d'erreur ; vide = fermer
  std::function<void(Form&, int)> onExtra;
  std::function<void(Form&)> onCancel;
  bool noEscape = false, topmost = false, hideOk = false;
  int width = 470, labelW = 150;  // en dip
  // exécution
  HWND hwnd = nullptr, errH = nullptr;
  bool done = false, accepted = false;

  Field* f(const std::string& k) {
    for (auto& x : fields)
      if (x.key == k)
        return &x;
    return nullptr;
  }
  std::wstring text(const std::string& k) {
    Field* x = f(k);
    return x ? x->value : L"";
  }
  bool checked(const std::string& k) {
    Field* x = f(k);
    return x && x->checked;
  }
  int sel(const std::string& k) {
    Field* x = f(k);
    return x ? x->sel : 0;
  }
  void setError(const std::wstring& e) {
    if (errH)
      SetWindowTextW(errH, trDyn(e).c_str());
  }
  void close(bool ok) {
    accepted = ok;
    done = true;
    if (hwnd)
      PostMessageW(hwnd, WM_NULL, 0, 0);
  }
};

static const int ID_EXTRA0 = 100;
static const int ID_CHECK0 = 300;
static const wchar_t* kFormClass = L"VRCForm";

static void collect(Form* f) {
  for (auto& x : f->fields) {
    if (!x.h)
      continue;
    if (x.kind == FK_TEXT || x.kind == FK_PASS)
      x.value = getText(x.h);
    else if (x.kind == FK_CHECK)
      x.checked = GetWindowLongPtrW(x.h, GWLP_USERDATA) == BK_CHECK + 1;
    else if (x.kind == FK_COMBO)
      x.sel = (int)SendMessageW(x.h, CB_GETCURSEL, 0, 0);
  }
}

static LRESULT CALLBACK formProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  Form* f = (Form*)GetWindowLongPtrW(h, GWLP_USERDATA);
  switch (m) {
    case WM_COMMAND: {
      if (!f)
        break;
      int id = LOWORD(w);
      if (HIWORD(w) != BN_CLICKED)
        break;  // notifications des champs (EN_CHANGE...) : à ignorer
      if (id == IDOK) {
        collect(f);
        if (f->onOk) {
          std::wstring err = f->onOk(*f);
          if (!err.empty()) {
            f->setError(err);
            break;
          }
        }
        f->close(true);
      } else if (id == IDCANCEL) {
        if (f->onCancel)
          f->onCancel(*f);
        f->close(false);
      } else if (id >= ID_CHECK0 && id < ID_CHECK0 + 100) {
        HWND c = (HWND)l;
        LONG_PTR k = GetWindowLongPtrW(c, GWLP_USERDATA);
        SetWindowLongPtrW(c, GWLP_USERDATA, k == BK_CHECK + 1 ? BK_CHECK : BK_CHECK + 1);
        InvalidateRect(c, nullptr, FALSE);
      } else if (id >= ID_EXTRA0 && id < ID_EXTRA0 + 50 && f->onExtra) {
        collect(f);
        f->onExtra(*f, id);
      }
      return 0;
    }
    case WM_DRAWITEM: {
      DRAWITEMSTRUCT* d = (DRAWITEMSTRUCT*)l;
      if (d->CtlType == ODT_BUTTON) {
        drawButton(d, T::card);
        return TRUE;
      }
      break;
    }
    case WM_ERASEBKGND: {
      RECT r;
      GetClientRect(h, &r);
      FillRect((HDC)w, &r, g_brCard);
      return 1;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
      SetTextColor((HDC)w, T::text);
      SetBkColor((HDC)w, T::field);
      return (LRESULT)g_brField;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
      SetTextColor((HDC)w, (f && (HWND)l == f->errH) ? T::danger : T::text);
      SetBkMode((HDC)w, TRANSPARENT);
      return (LRESULT)g_brCard;
    }
    case WM_CLOSE:
      if (f) {
        if (f->noEscape)
          return 0;
        if (f->onCancel)
          f->onCancel(*f);
        f->close(false);
      }
      return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

static void registerFormClass() {
  WNDCLASSW wc{};
  wc.lpfnWndProc = formProc;
  wc.hInstance = g_inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = nullptr;
  wc.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(IDI_APP));
  wc.lpszClassName = kFormClass;
  RegisterClassW(&wc);
}

static int measureText(HWND ref, const std::wstring& t, int width) {
  HDC dc = GetDC(ref);
  HGDIOBJ old = SelectObject(dc, g_font);
  RECT r{0, 0, width, 0};
  DrawTextW(dc, t.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK);
  SelectObject(dc, old);
  ReleaseDC(ref, dc);
  return r.bottom - r.top;
}

static void forceForeground(HWND h) {
  HWND fg = GetForegroundWindow();
  DWORD me = GetCurrentThreadId(), other = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
  if (other && other != me)
    AttachThreadInput(me, other, TRUE);
  SetForegroundWindow(h);
  BringWindowToTop(h);
  if (other && other != me)
    AttachThreadInput(me, other, FALSE);
}

// Affiche le formulaire de façon modale ; renvoie true si validé.
static bool runForm(Form& f, HWND owner) {
  int W0 = S(f.width), pad = S(22), rowH = S(30), gap = S(10);
  DWORD ex = WS_EX_DLGMODALFRAME | (f.topmost ? WS_EX_TOPMOST : 0);
  f.hwnd = CreateWindowExW(ex, kFormClass, f.title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, 100, 100, owner,
                           nullptr, g_inst, nullptr);
  SetWindowLongPtrW(f.hwnd, GWLP_USERDATA, (LONG_PTR)&f);
  auto mk = [&](const wchar_t* cls, const std::wstring& txt, DWORD st, DWORD exs, int x, int y, int w, int h, int id) {
    return CreateWindowExW(exs, cls, txt.c_str(), WS_CHILD | WS_VISIBLE | st, x, y, w, h, f.hwnd, (HMENU)(INT_PTR)id,
                           g_inst, nullptr);
  };
  int y = pad, inner = W0 - 2 * pad;
  if (!f.intro.empty()) {
    int h = measureText(f.hwnd, f.intro, inner);
    mk(L"STATIC", f.intro, SS_LEFT, 0, pad, y, inner, h, -1);
    y += h + gap * 2;
  }
  int lw = S(f.labelW), cx = pad + lw, cw = W0 - pad - cx;
  for (auto& x : f.fields) {
    if (x.kind == FK_INFO) {
      int h = measureText(f.hwnd, x.label, inner);
      mk(L"STATIC", x.label, SS_LEFT, 0, pad, y, inner, h, -1);
      y += h + gap;
    } else if (x.kind == FK_CHECK) {
      x.h = mkButton(f.hwnd, x.label, BK_CHECK + (x.checked ? 1 : 0), cx, y, cw, rowH,
                     ID_CHECK0 + (int)(&x - &f.fields[0]));
      y += rowH + gap;
    } else {
      mk(L"STATIC", x.label, SS_LEFT | SS_CENTERIMAGE, 0, pad, y, lw - S(6), rowH, -1);
      if (x.kind == FK_COMBO) {
        x.h = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, cx, y, cw, S(200), -1);
        for (auto& o : x.opts)
          SendMessageW(x.h, CB_ADDSTRING, 0, (LPARAM)o.c_str());
        SendMessageW(x.h, CB_SETCURSEL, x.sel, 0);
      } else {
        x.h = mk(L"EDIT", x.value, ES_AUTOHSCROLL | WS_TABSTOP | (x.kind == FK_PASS ? ES_PASSWORD : 0),
                 WS_EX_CLIENTEDGE, cx, y, cw, rowH, -1);
      }
      y += rowH + gap;
    }
  }
  f.errH = mk(L"STATIC", L"", SS_LEFT, 0, pad, y, inner, S(36), -1);
  y += S(40);
  int bw = S(120), bh = S(36);
  int bx = W0 - pad - bw;
  int cw2 = bw + (f.cancelText.size() > 12 ? S(70) : 0);
  mkButton(f.hwnd, f.cancelText, BK_SECONDARY, bx - (cw2 - bw), y, cw2, bh, IDCANCEL);
  bx -= (cw2 - bw);
  if (!f.hideOk) {
    bx -= bw + S(10);
    mkButton(f.hwnd, f.okText, BK_PRIMARY, bx, y, bw, bh, IDOK);
  }
  int ex0 = pad;
  for (auto& e : f.extra) {
    int w2 = std::max(bw, S((int)e.second.size() * 8 + 28));
    mkButton(f.hwnd, e.second, BK_SECONDARY, ex0, y, w2, bh, e.first);
    ex0 += w2 + S(10);
  }
  y += bh + pad;
  applyFont(f.hwnd);
  darkTitle(f.hwnd);
  for (auto& x : f.fields)
    if (x.h && (x.kind == FK_TEXT || x.kind == FK_PASS || x.kind == FK_COMBO))
      themeCtl(x.h, L"DarkMode_CFD");
  RECT rc{0, 0, W0, y};
  AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, ex);
  int ww = rc.right - rc.left, hh = rc.bottom - rc.top;
  RECT or_{};
  HMONITOR mon = MonitorFromWindow(owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO mi{sizeof mi};
  GetMonitorInfoW(mon, &mi);
  if (owner && IsWindowVisible(owner))
    GetWindowRect(owner, &or_);
  else
    or_ = mi.rcWork;
  int px = or_.left + ((or_.right - or_.left) - ww) / 2, py = or_.top + ((or_.bottom - or_.top) - hh) / 2;
  px = std::max<int>(mi.rcWork.left, std::min<int>(px, mi.rcWork.right - ww));
  py = std::max<int>(mi.rcWork.top, std::min<int>(py, mi.rcWork.bottom - hh));
  SetWindowPos(f.hwnd, f.topmost ? HWND_TOPMOST : nullptr, px, py, ww, hh, SWP_NOACTIVATE);
  if (owner)
    EnableWindow(owner, FALSE);
  ShowWindow(f.hwnd, SW_SHOW);
  forceForeground(f.hwnd);
  for (auto& x : f.fields)
    if (x.h && (x.kind == FK_TEXT || x.kind == FK_PASS)) {
      SetFocus(x.h);
      SendMessageW(x.h, EM_SETSEL, 0, -1);
      break;
    }
  MSG m;
  while (!f.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
    if (m.message == WM_KEYDOWN && (m.hwnd == f.hwnd || IsChild(f.hwnd, m.hwnd))) {
      if (m.wParam == VK_ESCAPE) {
        if (!f.noEscape)
          SendMessageW(f.hwnd, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), (LPARAM)f.hwnd);
        continue;
      }
      if (m.wParam == VK_RETURN) {
        wchar_t cls[16] = L"";
        GetClassNameW(m.hwnd, cls, 16);
        if (_wcsicmp(cls, L"Button") == 0)
          SendMessageW(m.hwnd, BM_CLICK, 0, 0);
        else if (!f.hideOk)
          SendMessageW(f.hwnd, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), (LPARAM)f.hwnd);
        continue;
      }
    }
    if (!IsDialogMessageW(f.hwnd, &m)) {
      TranslateMessage(&m);
      DispatchMessageW(&m);
    }
  }
  if (!f.done)
    PostQuitMessage(0);  // WM_QUIT reçu : on le rejoue pour la boucle principale
  if (owner)
    EnableWindow(owner, TRUE);
  DestroyWindow(f.hwnd);
  f.hwnd = nullptr;
  if (owner)
    SetForegroundWindow(owner);
  return f.accepted;
}
