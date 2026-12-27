# Save editor web API contract (v2)

Internal contract between the HTTP server (`main.cpp`, `campaign.cpp` JSON) and the
browser UI (`web_ui.cpp`). Keep it in sync when either side changes.

## Existing endpoints (v1, keep working)

- `GET /` -> the browser UI from `savedit::web_ui_html()`.
- `POST /api/inspect` body = raw `.sav` bytes -> JSON report (see below).
- `POST /api/apply` body = raw `.sav` bytes + `X-Treasury` / `X-Faction-Status` /
  `X-Owner` / `X-Turn` / `X-World-Year` / `X-World-Season` / `X-Target` /
  `X-Char-Age` / `X-Char-Pos` headers -> edited `.sav` bytes.
  Kept for compatibility; new UI code uses `/api/apply-json`.

## New endpoints (v2)

### Update endpoints (local, manual)

- `GET /api/version` -> `{"name":"REX/M2EX Save Editor","version":"0.2.0"}`.
- `GET /api/update/check` -> the release check JSON:
  `ok`, `current_version`, `latest_version`, `available`, `tag`,
  `release_url`, `asset_name`, `asset_url`, `checksum_url`, `notes`, `error`.
- `GET /api/update/startup` -> `{"ran":bool,"mode":"off"|"check","check":<check JSON>|null}`
  for the opt-in startup check result cached by the server; no install happens
  from this path.
- `GET /api/settings` -> `{"auto_update":"off"|"check"}`.
- `POST /api/settings` body `{"auto_update":"check"|"off"}` -> persists the
  startup-check preference in the editor config (`auto_update` key); returns
  `{"ok":true,"auto_update":"..."}` or `{"error":"..."}`.
- `POST /api/update/apply` -> download + SHA-256 verify + install/stage JSON:
  `ok`, `available`, `installed`, `downloaded`, `restart_required`,
  `current_version`, `latest_version`, `message`, `path`, `backup`, `error`.
  On Windows a running executable is staged as `<name>.new.exe`; on Linux the
  verified file replaces the executable by rename and the editor must restart.
  These endpoints are only called by the manual update controls.

The update check and startup notification use `curl` and the GitHub Releases
API; setting `SAVEDIT_UPDATE_API_URL` overrides the API URL for mirrors/tests.
The startup check is opt-in (`auto_update = check` in the editor config, the
`--auto-update` CLI flag, or the Overview checkbox), skips
`--version`/`--help`/`--check-updates`/`--update`/`--set-auto-update`, and only
notifies; it never installs an update by itself.

### `POST /api/report`

Body: JSON

```json
{ "save_b64": "<base64 save bytes>", "data_dir": "/optional/install/data",
  "data_dirs": ["/mod/data", "/install/data"],
  "save_path": "/optional/server-local/path.sav" }
```

When `save_path` is given instead of `save_b64`, the server reads the save from
that local path and auto-detects the data directories next to its `saves`
folder unless an explicit `data_dir`/`data_dirs` is supplied.

Response: the same JSON report as `/api/inspect`, plus `checks` (see below).
The top-level header also carries `edition_known`, `edition_id` and `edition`
(exact class-version-set match; unregistered sets are reported as unknown).
For an unknown set it adds `edition_nearest_id`, `edition_nearest` and
`edition_differences` (for example `["RESOURCE_MANAGER 5!=3"]`).

M2EX campaign reports also expose `load_check` preference flags
(`validated_savegame`, `validated_data`, `validate_data`,
`allow_validation_failures`, `save_prefs`, `data_hash_check` =
`"disabled"` or `"required-not-evaluated"`); full data-hash evaluation is
Phase 2. M2EX faction reports carry `culture`, `religion`,
`character_records` and `records[]` (every family record: internal
name/surname, `console_name`, `display_name`, age, `on_map`,
`character_index`, leader/heir flags); characters carry `surname`,
`console_name`, `display_name` and faction leader/heir flags. REX characters
also carry `console_name`/`display_name`. `data_files.names` reports whether
`text/english/names.txt` (or `text/names.txt`) was loaded; the mapping turns
internal `El_Cid` into in-game `El Cid`, falling back to the internal label
when names data is absent.

M2EX reports include `campaign.diplomacy` and `campaign.messages` (exact
`diplomacy_json` / `messages_json` output; present when the section parses;
REX reports carry diplomacy but no messages). `--diplomacy`/`--messages` expose
the same models; report checks gain `stance` one-sided warnings.

M2EX reports include `data_hash` (P2-07): status
(`not-applicable`/`not-evaluated`/`indeterminate`/`match`/`mismatch`), save
flags, stored data checksum, 14 file checksums in engine order, unit-checksum
boundary and notes. It is additive and does not change `load_check`.

M2EX characters and records carry `death_year` and `is_alive` (0 == alive);
armies carry `is_navy`/`in_garrison` and `region`; all are additive fields.

`checks[]` entries have `code`, `severity` (`error`/`warning`/`note`),
`message` and `indices`. Existing codes remain; Phase 2 diagnostics add
`walls_vs_level`, `ancillary_limit`, `unique_ancillary`, `missing_definition`,
`anti_trait` (note), `dead_leader_heir`, `stance`, `data_hash` and
`building_chain_duplicate`. The diagnostics and known gaps are summarised in the
README.

M2EX reports also expose `guilds[]` (from `export_descr_guilds.txt`, engine load
order), `campaign_db` (tag -> value from the tolerant `descr_campaign_db.xml`
reader; 180 values on the local install), `map_regions` (`loaded`, `width`,
`height`, `regions[]` from `map_regions.tga` + `descr_regions.txt`) and the
matching `data_files.guilds` / `data_files.campaign_db` /
`data_files.map_regions` flags. Settlements, characters and armies carry a
`region` name (empty when map data is absent or the position is at sea);
armies also expose `is_navy` and `in_garrison`. REX reports carry the same
`data_files` flags.

### `POST /api/convert`

Body: JSON

```json
{ "save_b64": "...", "target": "v2" | "v3",
  "data_dir": "/dir", "data_dirs": ["/mod/data", "/install/data"],
  "save_path": "/local/path.sav", "filename": "converted.sav" }
```

Converts the container between V2 and V3 (`target` required). V2 -> V3 writes a
metadata block (custom offices + role overlay from `descr_offices_ex.txt` /
`descr_engine_variants_records_ex.txt` when the data dirs are known; empty
block + warning otherwise) and sets `world_marker_bias`; V3 -> V2 drops the
block and rebases the world marker words (M2EX also refreshes its checksum).
The result is re-parsed and marker/checksum-validated before it is returned.
Response: `application/octet-stream` + `X-Save-Filename`; errors are `400`
JSON `{"error": "..."}`.

### `POST /api/detect-data`

Body: JSON `{ "path": "<save file or install path>" }` -> JSON
`{ "dirs": ["<mod data>", "<install data>"], "save_root": "...", "save_path": "...",
"notes": ["..."] }` (overlay order: mod first, base install last). Never fails
for a syntactically valid path - empty `dirs` with notes when nothing is found.

### `POST /api/apply-json`

The same `save_path` / `data_dir` / `data_dirs` request fields are accepted as
for `/api/report` (in addition to `save_b64` + `edits`).

Body: JSON

```json
{
  "save_b64": "<base64 save bytes>",
  "filename": "edited.sav",
  "data_dir": "/optional/install/data",
  "edits": { ...see Edit schema... }
}
```

Response: `application/octet-stream` edited save bytes; filename in
`X-Save-Filename`. Errors: `400` with `{"error": "..."}` JSON.

## Report JSON (campaign object)

Stable keys from v1: `supported`, `engine`, `world_version`, `reason`,
`marker_scan_count`, `turn_number{value,offset}`, `year{...}`, `season{...}`,
`turns_per_year`, `turn_in_year`, `factions_block`, `data_checksum`,
`checksum`, `factions[]`, `settlements[]`, `warnings[]`, and with layout enabled
`sections[]` / `markers[]`.

Additions in v2 (all additive; UI must tolerate their absence):

- `factions[i]`: unchanged + optional `faction_key` (string, e.g. `england`) when
  the faction name maps to a resource id, `capital_settlement` (index or -1).
- `factions[i].characters[j]`:
  - `kind`: `"general" | "captain" | "admiral" | "spy" | "diplomat" |
    "assassin" | "priest" | "merchant" | "princess" | "inquisitor" | "witch" |
    "heretic" | "unknown"` (from the saved character type word),
  - `army_index`: index into `factions[i].armies` or -1,
  - `traits`: `[{"id": 12, "points": 40, "level": 2, "name": "GoodCommander"}]`.
    M2 saves trait *points*, not a level: `level` is derived from the
    `export_descr_character_traits.txt` thresholds and is `-1` (unknown) when no
    `data_dir` is supplied; `points` is authoritative and always present.
  - `ancillaries`: `[{"id": 3, "name": "Drillmaster"}]` (`name` optional, from
    `export_descr_ancillaries.txt`).
- `factions[i].armies[j]`: add `sx`, `sy`, `tile` `[x, y]` (world tile of the
  army's saved position), `is_general` (bool), and `unit_details`:
  `[{"id": 12, "count": 40, "name": "Peasants"}]` (`name` optional, from
  `export_descr_unit.txt`).
- `settlements[i]`: add `population` (value + offset), `buildings`:
  `[{"id": 5, "level": 2, "name": "town_watch"}]`. The save stores the building
  as a name string, so `name` is always reported; `id` is the database index and
  is `-1` when no `data_dir` resolves `export_descr_buildings.txt`.
  Also `type_name` (derived label such as `"town"`, `"large_town"`,
  `"minor_city"`, `"castle"`, `"fortress"`, ...), `has_walls` (bool, best
  effort) and `fortification_level` (int, best effort).
- New top-level `agents`: flattened list of non-military characters:
  `[{"faction": 0, "character": 4, "kind": "spy", "name": "...", "sx": 1, "sy": 2}]`.
- New top-level `checks`: `[{"code": "...", "severity": "error"|"warning",
  "message": "...", "indices": {...}}]`.
  Required codes:
  - `army_on_foreign_settlement`: an army/general stands on a settlement tile it
    does not own (the engine's residence invariant); `indices:{army,settlement,
    faction}`. Note: an armed garrison of a *different* faction occupying a
    settlement is exactly this class of violation and is reported as a warning
    plus an error per case.
  - `character_on_settlement_without_army`: character on a settlement tile with
    no army/garrison link (warning).
  - `settlement_owner_mismatch`: settlement owner pointer disagrees with the
    owner faction's settlement list.
- `data_files`: `{"traits": bool, "ancillaries": bool, "buildings": bool,
  "units": bool}` - which name tables were resolved from the data dirs.
- `data_dirs`: effective ordered data-directory overlay (mod data first);
  `data_dirs_source`: `"auto"` when derived from the save path, `"explicit"`
  when the caller supplied `data_dir`/`data_dirs`; `data_dir_notes`:
  human-readable detection trace/warnings.
- `convert_targets`: `["v2","v3"]` when the save's container can be converted
  (all supported M2EX and REX save reports).

## Edit JSON schema (`edits`, all lists optional)

```json
{
  "turn": 3,
  "year": 1082,
  "season": 1,
  "turns_per_year": 2,
  "target": "keep",
  "factions":       [{"index": 0, "gold": 1000, "status": 0}],
  "settlements":    [{"index": 0, "owner": 1, "population": 2000, "level": 3,
                      "castle": false,
                      "buildings": [{"id": 5, "level": 2, "remove": false}]}],
  "characters":     [{"faction": 0, "index": 1, "age": 34, "sx": 109, "sy": 158,
                      "traits": [{"id": 12, "level": 2, "points": 40,
                                  "remove": false}],
                      "ancillaries": [{"id": 3, "remove": false}]}],
  "armies":         [{"faction": 0, "index": 2,
                      "units": [{"id": 12, "count": 40, "remove": false}]}],
  "convert":        {"to": "v3"}
}
```

Rules:
- `target`: `"keep"` (default), `"v2"`, `"v3"`. `convert.to` equivalent.
- Trait edits: `points` patches the raw saved trait points (always supported);
  `level` converts a level to points through the trait DB, so it requires
  `data_dir`; `remove: true` deletes the trait; a trait not present is appended.
- Ancillary edits: `remove: true` deletes; otherwise appended if absent.
- Building edits: `level` patches an existing building level. The engine-specific
  building handle is `id` (M2EX database id) or `name` (REX building chain name);
  REX also accepts the `settlements[].buildings[]` array index as `id`. Adding
  or removing a building is refused when the engine state cannot be kept
  consistent (M2EX: queue/damage/data table; REX: non-empty queues, missing
  BUILDING coverage, core building). `remove: true` deletes.
- Unit edits: `count` patches the unit count (by slot `id` or existing unit
  `name`). REX supports `"add": true` with a unit `name`/type and `count`, and
  `"remove": true` for a removable unit; M2EX refuses unit add/remove. Unsafe
  requests are refused with a clear error rather than producing a save the
  engine would reject.
- `turns_per_year` is a structural edit (the save follows it with a
  season-sequence array), validated to 1..32.
- Unknown indices produce a `400` JSON error; no partial output file is written.
- Engine scope: both M2EX and REX saves are editable through this API, including
  converter-produced REX V3 saves (edited in place; the container and metadata
  block are preserved and the biased markers are rewritten correctly). **Current
  class layouts have a partial fixed-width scope only:** M2EX `WORLD 14/15` and
  REX `WORLD 36–38` allow turn, year, season, faction gold, settlement
  population and character age; faction status, position/trait/ancillary,
  settlement owner/level/castle/building, turns_per_year and unit edits are
  refused until validated. REX stores the year as a whole number. Verified
  writers remain M2EX `WORLD 13` and REX `WORLD 35`. Unregistered
  current-layout class sets are read-only and their edit requests are refused;
  old baseline unregistered hybrids (M2EX `WORLD 13` / REX `WORLD 35`) keep
  pre-Phase-1 edit compatibility. REX supports the
  fixed-width fields, trait/ancillary add-remove, settlement
  population/level/ownership, building level/add/remove and unit
  count/add/remove, plus V2<->V3 container conversion via `/api/convert`.
  REX building add/remove refuses core/damaged buildings and settlements whose
  construction/recruitment queues are not proven empty; unit add uses
  `"add": true` to append a duplicate type; unit remove refuses the army's last
  unit, a named general's unit and a character bodyguard. Castle edits remain
  M2EX-only and are refused for REX.
- Capability advertisement: every supported v2 campaign report carries
  capability flags. Verified edit layouts advertise `"editable": true,
  "edits_supported": true, "read_only": false` plus `"edit_scope": "full"`
  (M2EX `WORLD 13`) or `"partial"` + `"edit_notes"` (REX `WORLD 35` and current
  M2EX/REX fixed-width subsets); read-only layouts advertise
  `"editable": false, "edits_supported": false, "read_only": true`.
  Reports also carry `"convert_targets": ["v2","v3"]`. The UI uses these to
  enable/disable its edit controls; unsupported/desync reports carry no flags
  and stay read-only.
  Converter-produced REX V3 reports advertise the same partial-edit capability
  as native V2 REX saves (they are edited in place, keeping the metadata block
  and bias).
- Units may be addressed by `name` or by the `id` reported in
  `unit_details[]` on both engines; `--verify` on a REX save appends
  `rex parse`/`rex markers` lines and exits 0 when the walk and markers pass.

## Implementation notes (M2EX v2, current)

- `campaign.v2` is `true` on the v2 report path and absent from the v1 report.
  REX/unsupported saves also emit `v2:true` with `supported:false`,
  `engine:"rex"`, a `reason` and empty `checks`/`agents` arrays (stable shape).
- Additional additive fields implemented beyond this contract and safe to
  ignore: `factions[].faction_key`, `capital_settlement`; `characters[].in_garrison`
  plus `traits[]/ancillaries[]` `offset`/`size`; `buildings[]` `level_name`,
  `offset`, `size`; `armies[].unit_details[]` `offset`/`size`/`count_offset`;
  `settlements[].buildings[].level_name`.
- Accepted refusals (HTTP 400 JSON, no output): unit add/remove and unit type
  change; building add/remove with queues or damage; building/ancillary/unit
  additions without a data directory; trait level without a data directory;
  out-of-range values/indices.
