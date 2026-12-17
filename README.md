# VRC Account Manager

**EN** · [FR](#fr) · [中文](#zh)

A native Windows desktop app (C++17 / Win32) to manage several VRChat accounts and log into the VRChat desktop client automatically (screen recognition + clicks, TOTP codes, API-confirmed presence, display-name change). **Personal use only.**

* 100 % native C++: the engine is a DLL (`vamcore.dll`) loaded in-process — no Node.js, no local server, no open port
* Secrets (password, OTP key, session) encrypted with **AES-256-GCM** under a master password (scrypt); never written in clear text, never logged
* Languages: English, Français, 简体中文 · light / dark theme · installer, uninstaller and portable version

## Source layout
| Folder | Content |
|---|---|
| `src/core/` | Engine → `vamcore.dll`: vault, accounts, TOTP, VRChat API (WinHTTP), game automation (SendInput, screen capture, template matching). `templates/` = built-in screen templates |
| `src/gui/` | Win32 interface → `VRC Account Manager.exe` (unity build from `main.cpp`) |
| `src/common/` | `json.hpp`, shared by the engine and the interface |
| `src/installer/` | `setup` / `uninstall` programs (own ZIP reader) |
| `assets/` | Icons |

## Build
Any OS, with Python and `pip install ziglang`:
```sh
cd src/core && python -m ziglang c++ -target x86_64-windows-gnu -std=c++17 -O2 -shared -s vamcore.cpp vamcore.rc -o vamcore.dll -lbcrypt -lwinhttp -lole32 -lwindowscodecs -luser32 -lgdi32 -lshell32 -ladvapi32 -luuid
cd ../gui && python -m ziglang c++ -target x86_64-windows-gnu -std=c++17 -O2 -municode -Wl,--subsystem,windows -static -s main.cpp app.rc -o "VRC Account Manager.exe" -lcomctl32 -lshell32 -luser32 -lgdi32 -ladvapi32 -lcomdlg32 -lole32 -lmsimg32
```
Put `vamcore.dll` next to `VRC Account Manager.exe`. Data: `%APPDATA%\vrc-account-manager\` (or `data\` beside the exe if a `portable.txt` file is present).

## Disclaimer
Unofficial, not affiliated with VRChat Inc. Automating the client may be restricted by the VRChat Terms of Service: use at your own risk.

---
<a id="fr"></a>
## Français
Application Windows 100 % native (C++/Win32) pour gérer plusieurs comptes VRChat et se connecter automatiquement dans le client (reconnaissance d'écran, TOTP, statut confirmé par l'API). Usage personnel. Le moteur est une DLL (`vamcore.dll`) chargée dans l'application : aucun Node.js, aucun serveur local, aucun port ouvert. Coffre chiffré AES-256-GCM. Compilation : voir *Build* ci-dessus.

<a id="zh"></a>
## 简体中文
用于管理多个 VRChat 账号并自动登录游戏客户端的纯原生 Windows 应用（C++/Win32）。仅供个人使用。引擎为进程内加载的 DLL（`vamcore.dll`）：无需 Node.js，无本地服务器，无开放端口。保险库使用 AES-256-GCM 加密。构建方法见上方 *Build*。
