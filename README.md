# NINJA-GAIDEN-4-coop-mod

**A multiplayer research project for *Ninja Gaiden 4* (Steam build 22187166).**

> **Status snapshot: 2026-12-29 — latest: `Ng4Coop Unified 0.9.9` (protocol v7)**
> Main project: `src/Ng4Coop.Unified/` → `dist/Ng4CoopUnified-0.9.9.zip`
> Earlier X1–X11 probes and A/B/C stage documents remain as historical evidence.

## Current status (TL;DR)

- **Unified main line**: `src/Ng4Coop.Unified/` is the one main project (no more X12/X13 copies). A single WINMM.dll combines the 39-export proxy, Insert overlay, Steam lobby, SteamNetworkingSockets P2P transport, and the P2 runtime.
- **2–4 player Steam P2P star topology**: host listens and accepts up to 3 friends; guests auto-connect from the Steam lobby. No public IP / port forwarding needed.
- **P2/P3/P4 local characters**: B5 transform copy + X6 binder/HP; one independent slot per remote player; P2 input/vec isolation (F7: 0/1/2/3, default 2 = X11 style); F9 single-player mirror test; F8 manual spawn.
- **The X11 1-second item-menu bug was root-caused and fixed in 0.1.0**: skip `0x60B6C0` (player_item_hud_update) for P2..P4, so P2 no longer calls `0xE2E280(HudManager,0)` which used to close P1's menu. (See the old CE notes in `docs/实机CE调查-2026-12-26.md` for history.)
- **Combat sync**: EmBaseImpl tracking (0x144790 / 0x144500 / 0x13E3F0), enemy HP/damage/kill, boss extra bars, F4 enemy radar; after a real room connects, mode 1 (bidirectional HP/kill) is enabled automatically; F3 cycles 0/1/2.
- **World/level sync (0.9.9 M1, protocol v7)**: `BlackboardManager::SendSignal` (0xA1D960; 244 call sites: doors, switches, elevators, interactions, arena gates) reliable broadcast/playback; `ProgressCounter` (0xC0A3F0/0xC0A390/0x9A04D0) level-progress sync; P2 anti-door/wall-stuck protection.
- **Also implemented**: camera lock guard (`block_p2_camera`), lock-on UI guard, native menu gate (`ui_menu_lock`), guest save-write guard (`save_guard`), WorldGate auto-pause on level entry (F2 releases), guest auto-entry/loadout flow, downed→spectate→5s revive (F12 test), cutscene skip sync, voice bank switch, live outfit/loadout sync.
- **Tests**: `tests/native/unified_tests.cpp`, `flow_tests`, `Ng4Coop.LocalPeerSim.exe`; build outputs kept.
- **Still missing / to verify**: no recorded full in-game verification for the latest 0.9.9 in this repo; advanced content (full story adaptation, all modes, unofficial Seori) remains experimental. Not an official stable co-op mod.

## Latest release 0.9.9 — download & hashes

- `dist/Ng4CoopUnified-0.9.9.zip` — **555,398 B** — SHA-256 `501762F278BBF5B4B180E34CD827D5BB5602C594C40AD774DAAC1FE3402E0FEE`
- contained `WINMM.dll` 1,388,032 B — SHA-256 `2DD7026DECD62C3CF6C322A1635764B1CF9C0DC2931F5BE861068F8E23AD2705`
- `dist/Ng4CoopUnified-0.9.9-tools/Ng4Coop.LocalPeerSim.exe`
- Build record: `dist/Ng4CoopUnified-0.9.9.build-info.json`

## Quick start (read the risks first)

1. In your C# mod manager enable **only `Ng4CoopUnified-0.9.9.zip`** (disable old `ng4-steam-coop` / `ng4-p2-probe-x11`; never install two WINMM co-op mods). Keep Playable Ayane and other mods as they are.
2. **All players must use the same version** (protocol v7; old versions are incompatible).
3. All players start the game and are online on Steam. Host presses **Insert** → Create room → Invite, or share the Lobby ID. Join → Steam P2P is set up automatically.
4. Both sides enter the same level. Since 0.6.0 a teammate is spawned only after both are truly in a playable level (the title-screen background Pl0000 is no longer mistaken for a peer).
5. Config: first launch creates `<game dir>\Ng4Coop\ng4coop-unified.ini`; F11 hot-reloads.

### Hotkeys (0.9.9)

| Key | Action |
|---|---|
| **Insert** | Steam lobby / co-op panel (host auto-listens; guest auto-connects) |
| **F2** | World sync pause gate (WorldGate) toggle: freeze / release |
| **F3** | Enemy sync mode: 0=observe / 1=HP+kill bidir / 2=HP+position |
| **F4** | Enemy radar HUD |
| **F5** | Local UDP loopback test (keep off when with friends) |
| **F6** | Drive mode: input injection (with animation) ↔ pure position copy |
| **F7** | P2 input isolation: 0=off / 1=flags only / 2=flags+vec1 / 3=all |
| **F8** | Manually spawn P2 |
| **F9** | Single-player mirror test (~0.2 s / 2 m follow) |
| **F10** | **HUD guard toggle** (default on = item menu works; off = control) |
| **F11** | Hot-reload `ng4coop-unified.ini` |
| **F12** | Simulate downed→spectate→5 s revive (in-level only) |
| **Home** | Host Rally (gather peers) |

## Playable Ayane — provenance and compatibility (IMPORTANT)

### Why it matters: **two new playable characters → four distinct characters in four-player co-op** (emphasis)

**Playable Ayane adds two new playable characters to Ninja Gaiden 4 (Ayane and Seori). Even without new movesets, that is a clear positive for co-op: this project aims to make four-player sessions with four distinct characters possible.** That is the main reason it is our highest-priority co-installation / compatibility partner.

> **Status timestamp: 2026-12-26.** **Seori is not officially playable yet**: Playable Ayane 2.3.2 itself does not unlock Seori in every mode. "Generally playable" today is a **self-made `Seori Mode Unlocker 0.1.0 proto`** bypassing Playable Ayane's restrictions — not an official Seori adaptation by 2023PerfectDark. Story scripts, cutscenes and forced-character sections may still break.

### Provenance

- **Playable Ayane Overhaul V2.3.2**, author **2023PerfectDark**
- Nexus Mods: https://www.nexusmods.com/ninjagaidenfour/mods/79
- GitHub Releases: https://github.com/2023PerfectDark/NG4-Playable-Ayane-Releases (v2.3.2; snapshot `main` @ `62452f8e65396cc4538a563a86b0dd31e18715ed`)
- That GitHub snapshot has **no LICENSE file** → this repo **does not redistribute** its `DINPUT8.dll`, `seori_slot.dat` or any assets.
- Ayane / Ninja Gaiden rights: Koei Tecmo / Team NINJA. No affiliation or endorsement.

### Compatibility facts

- **Different entries, no overwrite**: Playable Ayane uses `DINPUT8.dll` (v2.3.2 package 6,109,184 B); this project uses its own `WINMM.dll`. It never changes `DINPUT8.dll`/`seori_slot.dat`.
- **Never hook 0x608730**: Playable Ayane's DINPUT8 fully replaces RVA `0x608730` (`weapon_input_update`) with its `0x16BF60`. X2–X5 crashed trying to hook it; X6–X11 moved to `0x6AFD70`; Unified uses 0x62D460 / 0x6AFD70 / 0x60B6C0 / 0x613950 / 0x60C650 etc and **never 0x608730**.
- X11 and the Unified main line were developed/tested with Playable Ayane 2.3.2 + Seori unlock installed.
- **Compatibility level: experimental co-install observed — NOT "fully verified".** Untested: all menu flows, death/revive, long combat, all Seori modes, other mod combinations.
- **Seori Mode Unlocker 0.1.0 proto (self-made)**: 14 static DINPUT8 patches / 137 bytes + 14 idle MotionList UIDs in `seori_slot.dat`; depends on Playable Ayane 2.3.2 + build 22187166. See `docs/Seori-Mode-Unlocker-0.1.0-proto-原理与说明.md`. **No patched DINPUT8 or seori_slot.dat is bundled here.**

## Repository layout

```
README.md / README.zh-CN.md   English / Chinese README
LICENSE                        MIT (original code & docs only)
THIRD_PARTY_NOTICES.md         Playable Ayane / Steamworks and other third-party notices
STATUS.md / CHANGELOG.md       Status snapshot / version log
docs/                          all stage docs (newest: 统一主线与HUD根因修复-2026-12-28.md, 0.6.0 roadmap, ...)
  README.md                    docs index (start here)
evidence/                      static reverse-engineering evidence, maps, CE records (historical)
notes/                         lessons, memory, work log
src/Ng4Coop.Unified/           ★ the one main project (0.9.9)
src/Ng4Coop.Native/            earlier framework + shared room backend
src/Ng4P2ProbeX1..X11/         historical probes (superseded by Unified)
src/Ng4SpawnB1..N1d/, Ng4DiagA/  historical branches
scripts/ tests/ packaging/     build scripts, native tests, mod manifests
dist/                          all release ZIPs (latest: Ng4CoopUnified-0.9.9.zip)
artifacts/                     screenshots / logs / gate-test records
Not bundled: build/ 交付/ 参考项目/ 逆向/原始文件/ (size / copyright)
```

> `文档/` and `研究/证据/` are compatibility copies of the original paths (for old relative links); identical content also lives in `docs/` and `evidence/`.

## License

- **Original code and docs: MIT** ([LICENSE](LICENSE))
- **Third parties**: Playable Ayane (not bundled), Steamworks SDK / steamapi_64.dll (Valve), Koei Tecmo game/IP — see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
