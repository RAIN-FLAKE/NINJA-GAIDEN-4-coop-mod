# NINJA-GAIDEN-4-coop-mod

> A **research prototype** for a second playable character / co-op in *Ninja Gaiden 4* (Steam, build 22187166).
> Last updated: 2026-12-26 · **WORK IN PROGRESS — not a finished co-op mod.**

## Status in one line

We can spawn a second playable character (P2) inside a single-player level and have already decoupled P2's input from P1's shared input. **There is no real network co-op yet** (no Steam P2P gameplay sync, no save isolation, no combat sync). The latest probe, X11 0.22.0, has a known side effect in the item-use menu: hold Left Alt to open it, and the menu UI disappears after about one second (the slow motion and the selection logic remain).

## Playable Ayane — provenance and compatibility (IMPORTANT)

### Why it matters: **two new playable characters → four distinct characters in four-player co-op** (emphasis)

**Playable Ayane adds two new playable characters to Ninja Gaiden 4 (Ayane and Seori). Even if they come without new movesets, that is a clear positive for the co-op experience: this project aims to make it possible for a four-player session to have four distinct characters, with no repeats.** That is the main reason Playable Ayane is our highest-priority co-installation / compatibility partner.

> **Status timestamp: 2026-12-26.** **Seori is not officially playable yet**: Playable Ayane 2.3.2 itself does not unlock Seori as a selectable character in all modes. What "generally playable" means today is a **self-made `Seori Mode Unlocker 0.1.0 proto`** that bypasses Playable Ayane's restrictions (not an official Seori adaptation by 2023PerfectDark). Story scripts, cutscenes and forced-character sections may still break after selection; see the mechanism below and `docs/Seori-Mode-Unlocker-0.1.0-proto-原理与说明.md`.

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


### Seori Mode Unlocker 0.1.0 proto — mechanism of the self-made unlock (2026-12-26)

**Note: this is a prototype by this project's maintainers — not an official feature of the Playable Ayane author.** It depends on Playable Ayane **2.3.2** and game build **22187166**; it only removes the "can be selected" gate, not a full story adaptation.

- **Static DINPUT8.dll patch**: fixed-length static patches on the original Playable Ayane 2.3.2 `DINPUT8.dll` (6,109,184 bytes, SHA-256 `d502495c…c7dcc78b`) — **14 patches / 137 changed bytes** (patched SHA-256 `b93c8df3…74d77675`).
  - A/B: NOP the availability-condition jumps for the Seori row in the two character-select UIs
  - D: character-select predicate (index 3 / `ecx==3`) returns true
  - E: confirmation entry skips the `g58` check
  - C: after confirm, index 3 follows the regular roster lookup path
  - F: in normal training, `BattleSimulation rouge=0` used to clear the Seori availability flag via `xchg [g58],r12b` → 7 NOPs keep the pre-entry value
  - G: the Seori-only `phase=1` confirmation callback's `je` was changed to 6 NOPs, ignoring the boolean return to enter phase 2
  - H: the expected SHA-256 string for `seori_slot.dat` in the startup integrity check is changed to the patched hash (otherwise startup marks it invalid and falls back to Yakumo)
- **Idle-motion diff on `Assets/seori_slot.dat`**: the original 14 idle keys all point to Seori NPC's original idle (bad pose); `seori-idle-motionmap` remaps the 14 MotionList UIDs to Ayane's per-weapon idles (≈4 KB diff JSON; the base file is 278,145,631 bytes — it is not a full .dat rewrite).
- **Manager form**: two modules — `dinput8-seori-unlock` (supersede-file, replaces Playable's full DINPUT8.dll) and `seori-idle-motionmap` (delta-supersede-file on `seori_slot.dat`). While the unlocker is enabled, Playable's two entries are skipped; the other 102 files are unchanged.
- **Why docs only here**: the Playable Ayane GitHub snapshot has **no LICENSE file** → redistribution of its modified files cannot be presumed. This repository contains **no** Playable original or patched `DINPUT8.dll` / `seori_slot.dat`; only the mechanism notes of our own unlocker.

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
