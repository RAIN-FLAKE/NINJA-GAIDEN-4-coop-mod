# NINJA-GAIDEN-4-coop-mod

> A **research prototype** for a second playable character / co-op in *Ninja Gaiden 4* (Steam, build 22187166).
> Last updated: 2026-12-26 · **WORK IN PROGRESS — not a finished co-op mod.**

## Status in one line

We can spawn a second playable character (P2) inside a single-player level and have already decoupled P2's input from P1's shared input. **There is no real network co-op yet** (no Steam P2P gameplay sync, no save isolation, no combat sync). The latest probe, X11 0.22.0, has a known side effect in the item-use menu: hold Left Alt to open it, and the menu UI disappears after about one second (the slow motion and the selection logic remain).

## Playable Ayane — provenance and compatibility (IMPORTANT)

### Provenance

- Name: **Playable Ayane Overhaul V2.3.2** (commonly "Playable Ayane")
- Author: **2023PerfectDark**
- Nexus Mods: [ninjagaidenfour/mods/79](https://www.nexusmods.com/ninjagaidenfour/mods/79)
- GitHub Releases: [2023PerfectDark/NG4-Playable-Ayane-Releases](https://github.com/2023PerfectDark/NG4-Playable-Ayane-Releases) · [v2.3.2](https://github.com/2023PerfectDark/NG4-Playable-Ayane-Releases/releases/tag/v2.3.2)
- GitHub snapshot examined for static compatibility notes: `main` @ `62452f8e65396cc4538a563a86b0dd31e18715ed` (that GitHub repository has **no LICENSE file**; this repository does not redistribute any of its files)
- Ayane / Ninja Gaiden names and assets belong to Koei Tecmo / Team NINJA. This project is not affiliated with, or endorsed by, the mod author or Koei Tecmo.

### Compatibility — verified facts and boundaries

- **Different file entries, no overwrite**: Playable Ayane is installed as `DINPUT8.dll` (about 6,109,184 bytes in the v2.3.2 package). This project's entry is its own `WINMM.dll` proxy. This repository does not modify, re-package or distribute `DINPUT8.dll`, `seori_slot.dat`, or any Playable Ayane asset.
- **Do not share a hook site**. Playable Ayane's `DINPUT8.dll` fully replaces RVA `0x608730` (`weapon_input_update`) with its own `0x16BF60`. Our early probes X2–X5 crashed when trying to hook `0x608730`; this was a real conflict. **Never hook `0x608730`.** X6–X11 hook a different function (`0x6AFD70`).
- **Co-install test environment**: X11 0.22.0 was developed/tested with Playable Ayane 2.3.2 (and Seori unlock) installed. P2 cloning and the independent-input probes reached X11 in this environment.
- **Compatibility level: experimental co-install observed — NOT "fully compatible / verified".** Untested: all menu flows, death/revive, lock-on, long combat, all Seori modes, other mod combinations and versions.
- **Seori unlocker depends on Playable Ayane 2.3.2** (and involves `Assets\seori_slot.dat`); it also uses a different file entry. This project does not take it over; see `docs/` and `evidence/`.
- Playable Ayane exposes **no generic plugin interface**: its `DINPUT8.dll` has only 12 exports (DirectInput8Create and Ayane-specific bridge functions) and does not import the Steam API. Do not assume you can "just attach" a plugin to its DLL.

> Full attribution and third-party statements: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Where the project stands (2026-12-26)

### Done and self-tested

- **A · Managed WINMM entry**: the mod manager integrates the `ng4-steam-coop` / `native-proxy` module. Full self-test 2600 assertions / 157 checks passed. Enabling adds only a WINMM file to the 108-item baseline; disabling removes only it. The real game reached the title screen and the Insert panel could be shown (older package).
- **B · Steam lobby layer (B2)**: real Steam friend lobbies (CreateLobby/JoinLobby/invite/members/Ready/panel flow) are wired into WINMM. Standalone Steam self-test passed. **Second-account / two-machine verification and a real in-game WINMM re-test are still pending; P2P handshakes are not wired into WINMM yet.**
- **C · Insert overlay & flow state machine**: FlowDirector 206 assertions passed; `Ng4Coop.DevHost.exe` can display and drive the flow; the older package opened its panel in the real game with Insert.
- **P2 clone / independent-input probes (X1 → X11)**:
  - X1 0.12.0: cloned a P2 (Yakumo) in-level; HP 1/1; input owner=0
  - X6 0.17.1: entity binder succeeded, HP 4000/4000
  - X8–X10: hook `0x6AFD70` then clear P2 flags / analog values; **X10 0.21.0 achieved full independent input** (movement, attack, jump, weapon switching no longer follow P1)
  - **X11 0.22.0 (latest)**: X10 minus the `[0x60]` previous-copy clear; still clears `[0x48]` flags + vec1. Independent input still works; the item-menu UI issue remains
  - Latest package: `dist/Ng4P2ProbeX11-0.22.0.zip`, DLL SHA256 `C1A4A19B…0F97`, ZIP SHA256 `B10AE518…4214`
- **Static reverse engineering**: many RVAs / conclusions about the player object, input table and state machines (`docs/`, `evidence/`).

### Current blocker

- With X11, hold Left Alt to open the item menu: visible at ~250 ms; at ~1050 ms the menu UI disappears while slow motion and direction-based selection remain active (they should end together).
- Live CE memory reads found: the Item UI object at `HudManager+0x718` has a state field `+0x1c` that is 3 while visible and 0 after hiding; `+0x62` goes 1→0. The `HudManager+0x720` object stays at `1c=5 / 62=1` after the UI disappears (menu logic active). **These are companion values, not a sufficient gate** — writing them back (3/1), and HudManager+0x1818=2, did not restore the UI.
- Earlier lead `0x60` previous-copy: 547/240 breakpoint hits were all from the writer at 0x6AFEAB; no reader found. `0xE3A080` (No_Access display) had 0 hits during the menu → the earlier "menu locked via No_Access" lead is shelved.

### Not done

- Fix the X11 menu-UI issue (current objective)
- Real Steam P2P gameplay sync, two-account/two-machine verification, save isolation, combat/Boss sync, Bloodbath verification
- Lock-on separation, death flow, full Playable Ayane compatibility validation
- Anything that could be called "ready for real co-op"

## Repository layout

- `src/` — all C++ / C# sources (`Ng4Coop.Native`, `Ng4ModManager`, `Ng4P2ProbeX1..X11`, `Ng4SpawnB1..N1d`, `Ng4DiagA`, …)
- `scripts/`, `tests/` — build scripts and native tests
- `docs/` — full Chinese design / stage notes (stages A/B/C/D, incl. every X1–X11 note)
- `notes/` — `经验.md`, `记忆.md`, `工作日志.md`, `接手状态-2026-12-25.md`, …
- `evidence/` — static reverse-engineering evidence, static maps, live CE records
- `dist/` — historical ZIPs and the `Ng4Coop-0.1.0-ABC` verification folder
- `packaging/` — mod manifest sources

> Not included: the 15 GB `build/`, the 1.9 GB `交付/` hand-off archives, `参考项目/` (third-party clones) and `逆向/原始文件/` (raw game/Playable Ayane binaries) — to avoid copyright and huge-file problems.

## Reproducing / warning

- Windows + a legit Steam copy of Ninja Gaiden 4 (build 22187166). This repository contains **no game files and no Playable Ayane files**.
- Importable packages: `dist/Ng4Coop-0.1.0-ABC.zip` (earlier foundation) · latest P2 probe: `dist/Ng4P2ProbeX11-0.22.0.zip` (**research only — known menu UI side effect; memory-write experiments once froze/crashed the game**).
- P2 probe: enable only the probe package → enter a level → wait 2–3 s for `x11.override.enabled` → the P2 clone appears. **Back up your save; be prepared to lose progress.**
- Example build: `scripts/build-p2-probe-x11.ps1` (see script header; local clang++ toolchain required).

## License

- **Original code and docs: MIT** (see [LICENSE](LICENSE))
- **Third parties**: Playable Ayane (not redistributed; provenance/compatibility above), Steamworks SDK / `steam_api64.dll` (Valve, its own license), game/IP (Koei Tecmo). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

**中文：** [README.zh-CN.md](README.zh-CN.md) · **Status:** [STATUS.md](STATUS.md) · **Changelog:** [CHANGELOG.md](CHANGELOG.md)
