# Attribution and third-party notices

This repository is the public, standalone **REX/M2EX Save Editor** by
`unlimited-fun-ship-it`. It is unofficial fan tooling and is not affiliated
with or endorsed by Creative Assembly, SEGA, or the REX/M2EX teams.

## REX/M2EX engine source

- **Project:** M2TW/RTW engine work (REX/M2EX), <https://github.com/Pannoniae/m2tw>
- **Use here:** consulted as a reference for save format, class/version layout,
  data-file order, checksum arithmetic and engine behaviour. The editor's
  parser, writers, codec and UI are independent implementations.
- **Not included:** no engine source code, assets, game data or binaries are
  present in this repository.
- No affiliation with or endorsement by the engine project is claimed.

## m2sav (Med2 Save Parser)

- **Project:** Med2 Save Parser / m2sav by Myarta with Claude,
  <https://github.com/grommit/m2sav-release> (releases only; source is not
  published).
- **Use here:** read-only parity oracle and behaviour/cli reference during
  development. No m2sav source, binaries, release files or documentation text
  are included in this repository. No m2sav reuse license was found; this
  project does not redistribute m2sav.
- m2sav is a separate tool by its own author; this project is not affiliated
  with or endorsed by it.

## Game names and content

- REX, M2EX, Rome: Total War and Medieval II: Total War, and their code, data and
  assets, belong to their respective rightsholders (Creative Assembly / SEGA
  and the REX/M2EX teams). This repository ships no game source, game data,
  game assets, save files or mod files.
- The editor reads and writes user-supplied save files. Users are responsible
  for using copies they are lawfully entitled to use.

## Build tools and libraries

- Build requirements: CMake 3.16+, a C++17 compiler; Windows cross-builds
  optionally use mingw-w64 and the system `ws2_32` socket library.
- No third-party source libraries are vendored. The LZO1X decompressor and
  literal-only encoder are implemented in-tree.
- Any compiler, CMake installation or other build tool keeps its own license.

## Privacy

This repository contains no usernames, home paths, personal email addresses,
credentials, game saves, game data or private fixtures. Development test
fixtures and oracle captures are kept outside this repository. The public
author identity is `unlimited-fun-ship-it`.

## External tools used at runtime (optional)

- Update checking/downloading invokes the system `curl` command; curl is not
  bundled and keeps its own license. GitHub Releases and the GitHub API host the
  release metadata and binaries.
- No update is downloaded or installed unless the user runs `--update`, or
  presses **Update now** in the UI; update checks also only run on request.

## License

The editor's own work is licensed under CC BY-NC-SA 4.0 plus the source
availability requirement. See `LICENSE.md`.
