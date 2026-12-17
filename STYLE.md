# Code conventions / Conventions de code

Formatting is automated: run the tools instead of formatting by hand. / Le formatage est automatique : lancez les outils.

| Language | Formatter | Linter | Config |
|---|---|---|---|
| C++17 (`src/`, `tests/`) | `clang-format` (Google base, 2 spaces, 120 columns) | compiler `-Wall` (the build must stay warning-free) | `.clang-format` |
| Python (`scripts/`, `i18n/`, `assets/`) | `black` (100 columns) | `ruff` | `pyproject.toml` |

```sh
clang-format -i src/*/*.cpp src/*/*.hpp tests/*.cpp
black scripts assets i18n/gen.py && ruff check scripts assets i18n
```

## Naming
* C++: types `PascalCase`; functions and variables `camelCase`; constants `kPascalCase`; globals `g_camelCase`; macros / enum values `UPPER_SNAKE_CASE`. Engine code lives in `namespace vam` (one sub-namespace per module).
* Python: `snake_case`, `UPPER_SNAKE_CASE` for constants, docstrings on modules and public functions.

## Structure
* `src/core/vamcore.cpp` is the only engine translation unit: it includes `router.hpp`, which pulls in every module (header-only). It exports a small C API (`vam_start`, `vam_request`, `vam_free`, `vam_subscribe`, `vam_unsubscribe`, `vam_stop`).
* `src/gui/main.cpp` includes the GUI headers in order (`i18n.hpp`, `ui_toolkit.hpp`, `app_state.hpp`, `dialogs.hpp`, `main_window.hpp`): one translation unit (unity build), each header starts with `#pragma once`.
* Engine locks: `dataMutex()` guards vault / accounts / config and is never held during a network call; module-local locks are never held while emitting an event.
* `src/gui/i18n_table.hpp` and `src/installer/i18n_inst_table.hpp` are generated: edit `i18n/table.py` / `i18n/itable.py` (run by `scripts/build.py`).
* Comments and user-facing source strings are written in French (the French text is the translation key); engine messages must match the translation table exactly.

## Rules
* Never log or write secrets (password, OTP key, session) in clear text; wipe them from memory after use.
* Every user-visible string goes through `tr()` / `trf()` (or `trDyn()` for engine messages) and has an entry in the translation tables.
* The vault format must stay compatible (`tests/fixtures/node-vault` is a vault written by an older version).
* No generated file, binary, real vault or personal setting is committed (see `.gitignore`).
