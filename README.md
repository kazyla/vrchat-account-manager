# VRC Account Manager

**EN** · [FR](#fr) · [中文](#zh)

A native Windows (Win32/C++) desktop app to manage several VRChat accounts and log into the VRChat desktop client automatically (screen recognition + clicks, TOTP codes, API-confirmed presence, display-name change). **Personal use only.**

* Bitwarden-style 3-pane UI, light / dark / follow-Windows theme
* Languages: **English, Français, 简体中文** — follows the PC language by default, changeable in *Settings*
* Secrets (password, OTP key, session) are encrypted with **AES-256-GCM** under a master password; never written in clear text, never logged
* The hidden engine listens on `127.0.0.1` only; custom, identifiable User-Agent for the VRChat API
* Installer + uninstaller (registered in *Apps & features*, per-user, no admin rights)

## Architecture
| Folder | Content |
|---|---|
| `gui/` | C++17 Win32 interface (client of the engine API) |
| `engine/` | Node.js engine (vault, VRChat API, automation) packaged as a Node SEA `engine.exe` |
| `installer/` | `setup` / `uninstall` programs (own ZIP/inflate reader, no dependency) |
| `i18n/` | Translation tables (FR → EN/ZH) and generators |
| `res/` | Icons (`make_icons.py`) |

## Build (any OS, no Windows needed to compile)
```sh
pip install ziglang
cd engine && npm install && (cd tools/sea && npm install --force --os=win32) && (cd tools/nat && npm install --force --os=win32)
node tools/build.js win          # -> engine/dist/engine/engine.exe
cd .. && python3 scripts/build.py # -> dist/VRC-Account-Manager-Setup.exe, dist/uninstall.exe
```
See `engine/tools/build.js` for the exact Node version requirements.
> The GUI and installer are cross-compiled; they have been compile-checked but must be tested on a real Windows machine.

## Adding a language
Edit `i18n/table.py` (and `i18n/itable.py` for the installer): each row is `(French source, English, Chinese)`. Run `python3 scripts/build.py`. Strings with no entry stay in French. Engine log lines are still produced in French (error messages are translated when they match a table entry).

## Disclaimer
Unofficial, not affiliated with VRChat Inc. Automating the client may be restricted by the VRChat Terms of Service: use at your own risk.

---
<a id="fr"></a>
## Français
Application Windows native pour gérer plusieurs comptes VRChat et se connecter automatiquement dans le client (reconnaissance d'écran, TOTP, statut confirmé par l'API). Usage personnel. Langues : français, anglais, chinois (langue du PC par défaut, modifiable dans *Réglages*). Coffre chiffré AES-256-GCM, moteur local sur 127.0.0.1. Compilation : voir *Build* ci-dessus. Les données sont dans `%APPDATA%\vrc-account-manager\` (l'ancien dossier `gestionnaire-comptes-vrchat` est renommé automatiquement au premier lancement).

<a id="zh"></a>
## 简体中文
用于管理多个 VRChat 账号并自动登录游戏客户端的原生 Windows 应用（屏幕识别、TOTP、API 确认在线状态）。仅供个人使用。支持语言：简体中文、English、Français（默认跟随电脑语言，可在“设置”中更改）。保险库使用 AES-256-GCM 加密，引擎仅监听 127.0.0.1。构建方法见上方 *Build*。数据保存在 `%APPDATA%\vrc-account-manager\`（旧文件夹 `gestionnaire-comptes-vrchat` 会在首次启动时自动重命名）。
