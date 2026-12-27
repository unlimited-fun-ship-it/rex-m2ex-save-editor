# REX/M2EX Save Editor

An unofficial, standalone campaign save editor for **REX** and **M2EX** saves.
It is a self-contained C++17 tool: it does **not** launch, link against, or
require REX/M2EX, and it serves a local browser UI so the same binary works on
Windows and Linux without a GUI toolkit. The game does not need to be installed;
an optional game data directory resolves display names, trait/building/unit
names, map regions and other tables.

**Unofficial fan tooling** — not affiliated with or endorsed by Creative
Assembly, SEGA, or the REX/M2EX teams. No game source, game data, game assets,
save files or m2sav binaries are included. See [LICENSE.md](LICENSE.md) and
[ATTRIBUTION.md](ATTRIBUTION.md).

**Version:** 0.2.2 (see `--version`; release binaries are attached to GitHub Releases).
Questions and discussion: <https://github.com/unlimited-fun-ship-it/rex-m2ex-save-editor/discussions>

## Features

- **Read** M2EX and REX campaign saves: wrapper/header, version registry, V3
  metadata, turn/year/season, factions, settlements, characters and family
  records, armies and units, agents, map regions, diplomacy and messages.
- **Browser UI** with Overview, Realm, Settlements, Characters, Armies, Foreign
  armies, Agents, Problems, Diplomacy, Messages, Script and Export tabs.
- **CLI** for reports, diagnostics and read views. Run `save_editor_gui --help`
  for the full list. Examples:
  - `--report-v2 <save>` — JSON report
  - `--scan <save> [--notes]` — diagnostics summary
  - `--factions`, `--settlements`, `--armies`, `--characters`, `--records`,
    `--agents` — JSON read views (optional `--faction`)
  - `--foreign-armies <save> <faction>` — other factions' armies in a faction's
    regions
  - `--diplomacy <save> [--tsv|--json]`, `--messages <save>
    [--tsv|--json|--text|--missions]`
  - `--character <save> <name>` — console/in-game name lookup
  - `--script <save> [--out <file>] [--script-lines A-B] [--script-grep text]`
  - `--data-hash <save>`, `--check-antitraits <file|mod-folder>`
  - `--tree`, `--decode`, `--links`, `--roundtrip`, `--hex` — low-level
    inspection
  - `--version`, `--check-updates [--json]`, `--update [--json]` — manual
    release checking and verified update download/install
  - `--auto-update` / `--set-auto-update <off|check>` — opt-in startup check
    that notifies (does not install by itself)
- **Diagnostics** (server `checks[]`, Problems tab): walls/level, ancillary
  limit, unique ancillary, missing trait/ancillary definitions, shared
  anti-trait notes, dead leader/heir, one-sided stances, data-hash notes and
  script decode failures. Existing consistency checks are preserved.
- **Data services:** `text/english/names.txt` display names, tolerant
  `descr_campaign_db.xml`, guild definitions, `export_descr_guilds.txt`,
  AntiTrait rules, map regions, cached script decode/re-encode, data-hash and
  diplomacy/message read models.
- **Edit** support:
  - current M2EX `WORLD 15` and REX `WORLD 38`: partial fixed-width edits only
    (turn, year, season, faction gold, settlement population, character age);
  - older M2EX `WORLD 13` and REX `WORLD 35`: the wider edit surface (treasury,
    status, ownership transfer, settlement level/type/population/buildings,
    character position/age/traits/ancillaries, army units, turns-per-year, ...);
  - unknown/current-newer class sets are read-only with nearest/diff reporting;
    edits requiring unsupported structures are refused.
- **Safety:** reads and edits go through validation; a failed write never leaves
  a partial output file. The original save is never modified in place.

## More works

The Overview page has a **More from this Author** panel listing the other
unofficial REX/M2EX tools and guides by the same author, plus
[all public projects](https://github.com/unlimited-fun-ship-it?tab=repositories).
The list is hardcoded and offline; see [MORE_WORKS.md](MORE_WORKS.md).

## Updates (manual install + optional startup check)

The editor is offline by default. Updates come from GitHub Releases:

- `--check-updates` (or **Check for updates** in the Overview page) asks GitHub
  Releases for the latest release and shows whether a newer version exists.
- `--update` (or **Update now**) downloads the platform binary and the release's
  `SHA256SUMS`, verifies the SHA-256, and tries to replace the executable. On
  Linux the replacement is an atomic-ish rename and a restart is required. On
  Windows a running executable cannot be replaced in place, so the verified
  download is left as `<name>.new.exe`; close the editor and replace the old file
  yourself. `--update-target <path>` is for tests or installing elsewhere.
- **Opt-in startup check:** `--auto-update` checks once at startup and notifies
  you — stderr for CLI commands, or a notice in the Overview page for the GUI
  server — without installing anything. `--auto-update=off` /
  `--no-auto-update` suppresses it for that run. `--set-auto-update check|off`
  persists the preference (`auto_update = check|off`) in the editor config.
  The Overview page has the same checkbox: **Check for updates on startup and
  notify me**; it applies at the next editor start. The startup check only
  notifies; installing still needs **Update now** or `--update`.
- The startup check is skipped for `--version`, `--help`, `--check-updates`,
  `--update` and `--set-auto-update`.
- Update checks use the system `curl` command (`curl.exe` on Windows 10/11;
  install `curl` on Linux if missing) to talk to
  `https://api.github.com/repos/unlimited-fun-ship-it/rex-m2ex-save-editor/releases/latest`.
  `SAVEDIT_UPDATE_API_URL` points at a mirror/test server.
- Releases are built by the workflow in `.github/workflows/release.yml` when a
  `v*` tag is pushed. Assets:
  `rex-m2ex-save-editor-linux-x86_64`,
  `rex-m2ex-save-editor-windows-x86_64.exe`, and `SHA256SUMS`.

The SHA-256 check detects corrupted or mismatched downloads; it is not a
cryptographic signature of the release. GitHub HTTPS is the trust channel.

## Version support

- M2EX `WORLD 15` and REX `WORLD 38` (current target builds) are parsed and
  support the fixed-width edit subset.
- Older M2EX `WORLD 13` and REX `WORLD 35` remain fully editable.
- The historical M2EX edition tables (6 Nov, 4/8/15/22/24 Dec, Pontus #2,
  25/26 Dec) are registered for version detection; unknown class sets are
  read-only.
- Legacy `kingdoms.exe` support is out of scope for this tool.

## Source layout

```text
src/app/        main.cpp, web_ui.*, base64.*, json_min.*
src/core/       save_format.*, stream.*, checksum.*, auto_data.*
src/campaign/   campaign.*, campaign_v2.*, world_m2.*, data_files.*,
                editions.*, v3_metadata.*
src/rex/        world_rex.*, world_rex_edit.*
src/read/       data_hash.*, campaign_script.*, lzo1x.*, diplomacy.*,
                diplomacy_rex.cpp, messages.*, save_sections.*
src/inspect/    lowlevel.*
docs/           WEB_API.md
scripts/        build_all.sh
```

## Build

Requirements: CMake 3.16+, a C++17 compiler. On Windows, either build with
CMake + MSVC/mingw, or cross-compile with mingw-w64; the only platform library
is `ws2_32` (winsock) on Windows and threads on Linux.

```bash
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel
./build-release/save_editor_gui
```

Or use the convenience script:

```bash
./scripts/build_all.sh          # Linux CMake build + optional mingw Windows cross-build
```

The binary is `save_editor_gui` (Linux) / `save_editor_gui.exe` (Windows). Run
it with a save path or launch the server and open the printed local URL:

```bash
./save_editor_gui --no-browser --port 8765
```

## Using the editor

- **Browser UI:** launch the server and open `http://127.0.0.1:8765/` (or let it
  open a browser). Load a save from the page. The Problems tab scans checks;
  the Script tab shows the cached script text; other tabs show the read views
  and allow staging edits in Export.
- **Data directory:** pass `--data-dir <path>` or `--data-dirs <d1;d2>`; a save
  inside an install/mod `saves/` tree is auto-detected. The editor can also read
  an editor-owned config at `$XDG_CONFIG_HOME/m2tw-save-editor/config`
  (Windows: `%APPDATA%/m2tw-save-editor/config`) with `m2tw_root` and
  `m2ex_root`; override the config path with `M2TW_SAVE_EDITOR_CONFIG`. Explicit
  `--data-dir` always wins. Without data the tool still reads numeric ids.
- **CLI editing:** `--edit <save> --out <out>` for the older full edit surface
  and `--apply-json` for the v2 edit schema; see `--help` and [docs/WEB_API.md](docs/WEB_API.md).
  Current-layout structural edits are refused by design.

## Web API

The local server exposes `POST /api/report`, `POST /api/apply-json`,
`POST /api/convert`, `POST /api/detect-data`, and the legacy
`/api/inspect`/`/api/apply` endpoints. See [docs/WEB_API.md](docs/WEB_API.md) for the
report object, edit schema and examples.

## Scope and known limitations

- No game data, save files, game source, engine source, test fixtures or m2sav
  binaries are included. Development tests and oracle captures were kept in the
  private development workspace because they depend on local saves, game
  installs and the m2sav oracle; this public repository contains the editor
  source and documentation only.
- Script text is decoded and can be re-encoded as a valid literal-only LZO1X
  stream, but the script **state** (counters, active monitors, commands) and
  script swap are not implemented; there is no Counters tab/`--counters`.
- Data hashing reports the 14 hashed files, stored checksum/seed sum and the
  unit-checksum boundary; the engine's unit-DB checksum is not recomputed, so an
  exact match needs a supplied engine checksum. Strip-validation is not
  implemented.
- REX lacks the M2EX-style event-log walk and map-region fields, so REX messages
  are refused and REX Foreign armies/low-level tree/decode/links/roundtrip are
  not supported.
- Low-level `tree`/`decode`/`links`/`roundtrip` cover the parsed model subset;
  `roundtrip` is an honest identity/insertion probe, not a field-level
  re-serialiser. `decode` and `links` report the classes/pointer fields the
  parser retains.
- Some m2sav diagnostics notes (limit reached, no-aging, ExcludeCultures, extra
  temples/guilds) and one-per-faction titles are not implemented; a few UI
  mission/diplomacy table paths are not exercised by supported fixtures.
- Read views and edit refusal messages are designed to degrade cleanly when
  data files or map/script blocks are missing.

## License and attribution

The editor's own source and documentation are licensed under **CC BY-NC-SA 4.0
plus a source-availability requirement** — see [LICENSE.md](LICENSE.md). Credits
for the REX/M2EX engine source reference, the m2sav read-parity oracle and game
rights are in [ATTRIBUTION.md](ATTRIBUTION.md). This repository is unofficial and
not affiliated with or endorsed by Creative Assembly, SEGA, or the REX/M2EX
teams.
