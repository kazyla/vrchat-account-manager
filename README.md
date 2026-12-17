# VRC Account Manager

**EN** · [FR](#fr) · [中文](#zh)

A native Windows desktop app (C++17 / Win32) to manage several VRChat accounts and log into the VRChat desktop client automatically (screen recognition + clicks, TOTP codes, API-confirmed presence, display-name change). **Personal use only.**

* Bitwarden-style 3-pane UI, light / dark / follow-Windows theme
* Languages: **English, Français, 简体中文** — follows the PC language by default, changeable in *Settings*
* Secrets (password, OTP key, session) are encrypted with **AES-256-GCM** under a master password (scrypt); never written in clear text, never logged
* 100 % native: the engine is a DLL (`vamcore.dll`) loaded in-process — no Node.js, no local server, no open port
* Installer + uninstaller (per-user, no admin rights) and a portable version

## Layout
| Folder | Content |
|---|---|
| `src/core/` | Engine → `vamcore.dll`: vault, accounts, TOTP, VRChat API (WinHTTP), game automation (SendInput, screen capture, template matching), routes called by the GUI. `templates/` = built-in screen templates (embedded as resources) |
| `src/gui/` | Win32 interface → `VRC Account Manager.exe` (unity build from `main.cpp`); `core_client.hpp` loads the DLL |
| `src/common/` | `json.hpp`, shared by the engine and the GUI |
| `src/installer/` | `setup` / `uninstall` programs (own ZIP/inflate reader) |
| `i18n/` | Translation tables (FR → EN/ZH) and their generator `gen.py` |
| `assets/` | Icons and their generator `make_icons.py` |
| `scripts/` | `build.py` (full build), `test.py` (automated tests) |
| `tests/` | Engine API, old-vault compatibility (`fixtures/`), image recognition, ZIP reader |

## Build (any OS — only Python + `pip install ziglang`)
```sh
python3 scripts/build.py
# dist/VRC-Account-Manager/            VRC Account Manager.exe + vamcore.dll
# dist/VRC-Account-Manager-Setup.exe   installer
# dist/VRC-Account-Manager-Portable.zip
```

## Tests (Windows)
```sh
python3 scripts/test.py
```
Temporary data folders only (your real vault is never touched); no mouse/keyboard input is simulated.

## Data
`%APPDATA%\vrc-account-manager\` (`data\vault.enc`, `data\config.json`, `templates\`, `interface.ini`). Portable version: a `portable.txt` file next to the exe puts everything in `data\` beside it. Vaults created by the former Node.js versions (3.0.x) open unchanged.

## Adding a language
Edit `i18n/table.py` (and `i18n/itable.py` for the installer): each row is `(French source, English, Chinese)`, then rebuild. Strings with no entry stay in French.

## Disclaimer
Unofficial, not affiliated with VRChat Inc. Automating the client may be restricted by the VRChat Terms of Service: use at your own risk.

---
<a id="fr"></a>
## Français
Application Windows 100 % native (C++/Win32) pour gérer plusieurs comptes VRChat et se connecter automatiquement dans le client (reconnaissance d'écran, TOTP, statut confirmé par l'API). Usage personnel. Le moteur est une DLL (`vamcore.dll`) chargée dans l'application : plus de Node.js, aucun serveur local, aucun port ouvert. Coffre chiffré AES-256-GCM. Compilation : `python scripts/build.py` ; tests : `python scripts/test.py`. Données : `%APPDATA%\vrc-account-manager\` (ou `data\` à côté de l'exe en version portable). Les coffres des anciennes versions s'ouvrent tels quels.

<a id="zh"></a>
## 简体中文
用于管理多个 VRChat 账号并自动登录游戏客户端的纯原生 Windows 应用（C++/Win32；屏幕识别、TOTP、API 确认在线状态）。仅供个人使用。引擎为应用进程内加载的 DLL（`vamcore.dll`）：无需 Node.js，无本地服务器，无开放端口。保险库使用 AES-256-GCM 加密。构建：`python scripts/build.py`；测试：`python scripts/test.py`。数据保存在 `%APPDATA%\vrc-account-manager\`（便携版保存在 exe 旁的 `data\`）。旧版本的保险库可直接打开。

## Contributing
See [STYLE.md](STYLE.md) for code conventions. VS Code: accept the recommended extensions (`.vscode/`); *Run Build Task* / *Run Test Task* are preconfigured.
