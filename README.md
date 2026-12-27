# Kenoporos

Kenoporos is a data-driven, terminal-based, turn-based tactical roguelike about running a debt-ridden charter company on a hostile frontier world.
Manage a roster of mercenaries, outposts, and a portfolio of equities while sweeping outland sectors for salvage and intel.
Pay an escalating rent to orbital creditors or buy out the sector's controlling company to control your own sovereignty. 

## Running a Release Build

1. Download and extract the release zip.
2. Run `Kenoporos_Terminal.exe` on Windows (or `./Kenoporos_Terminal` on Linux).
3. Keep your terminal window at least **100x30** characters. The UI pauses and prompts you to resize if the window is smaller.

Saves, manifests, keybindings, and user settings are stored in `Documents/Opensage/Kenoporos/`.

## Building from Source

Kenoporos is written in C11 and built with CMake (3.21+). The only external dependency is **Lua 5.3** (audio is handled by the bundled `miniaudio.h`).

### Linux (Debian / Ubuntu)
```bash
sudo apt install cmake build-essential liblua5.3-dev
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

### Windows (vcpkg / MinGW)
```bash
vcpkg install lua
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=[path_to_vcpkg]/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

### Build Options
- **No-audio build:** Pass `-DENABLE_AUDIO=OFF` to compile without `audio_engine.c` and omit `data/audio/` from the release archive.
- **Release archive:** Run `cmake --build build --target release` (or `make release` inside your build directory) to stage and zip a release package.

## Modding

Core game data lives in `data/` as JSON and can be modified or extended without recompiling.

- Place mods in `mods/<mod_name>/` with a `mod.json` metadata file.
- Enable, disable, and reorder mods in-game under **The Grand Archives (Mods)** (saved to `user_load_order.json`).
- Set `"total_conversion": true` in `mod.json` to replace base `data/` files instead of merging on top of them.
- Use the Esc menu or the hot-reload keybind to reload JSON and Lua scripts at runtime.
- Lua scripts go in `scripts/mod_logic.lua` (or a `"scripts"` array in `mod.json`) and run in a sandboxed Lua 5.3 VM with an instruction-count limit.

### Limits & Conventions
- **IDs:** Increment `"id"` when adding entries to any JSON array. Memory scales dynamically up to the engine hard cap (`2000`).
- **String caps:** `"name"` max 50 chars, `"description"` / `"desc"` max 128 chars, event `"prompt"` max 256 chars.
- **Combat grid:** Default is 4 slots (`0-3`) per side, configurable up to 8 via `combat_slots` in `config.json`. `valid_launch` and `valid_target` use `1` (valid) / `0` (invalid) arrays.

### JSON Reference

**Skills (`data/skills.json`)**
- `effect_type` maps to status IDs defined in `data/status_effects.json` (`0` = none).

**Enemy AI Priority (`data/enemies.json` -> `target_priority`)**
- `"random"` — equal weight across valid targets
- `"frontline"` — front half of the party
- `"backline"` — rear half of the party
- `"lowest_hp"` — lowest current HP
- `"highest_stress"` — highest current Dread

**Outpost Facility Effects (`data/facilities.json` -> `effect_type`)**
- `2` — Augur / Telemetry (scouts grid nodes, reduces or removes ambush chance)
- `3` — Production (adds `target_item_id` to HQ Depot after each run)
- `4` — Medicae heal cost discount
- `5` — Pre-flight supply (loads `target_item_id` into ship cargo on embark)
- `6` — Sector tariff reduction
- `7` — Passive Dread relief for reserve roster
- `8` — Chancery Confessional (Lvl 1 purges negative quirks, Lvl 2 rerolls positive quirks)
- `9` — Recruitment cost discount
- `10` — Wind-Sale carrying fee discount

**Reliquaries (`data/reliquaries.json` -> `rarity`)**
- `0-3` — Standard tiers (Common to Very Rare)
- `4` — Holy (requires 1 Classified Intel Drive to decrypt, evolves via `awakened_id`)
- `5` — Unholy (requires 1 Classified Intel Drive to decrypt, evolves via `corrupted_id`)
- Holy and Unholy relics cannot be equipped on the same unit.

### Example: Adding a Class
1. Add 4 skills in `skills.json` with new sequential IDs.
2. Add the class in `classes.json` and point `"skills"` to those 4 IDs.
3. Launch `Kenoporos_Terminal` (or hot-reload) and draft from the Factorium.

## License & Credits

See `LICENSE` for licensing and third-party library notices, and `CREDITS.md` for attribution.