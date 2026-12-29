# Changelog

Dates are local (UTC+8). Version numbers match the ZIP filenames under `dist/`.

## 2026-12-29 — Ng4Coop Unified 0.1.0 → 0.9.9 (current: 0.9.9, protocol v7)

- **0.9.9** — M1: BlackboardManager::SendSignal (0xA1D960) world-signal sync over 244 call sites; ProgressCounter stage sync (StageSyncPacket 80B); P2 anti-door/wall-stuck guard. WINMM 1,388,032 B / ZIP 555,398 B.
- **0.7.0–0.9.8** — iterations: guest auto-entry/loadout flow, downed→spectate→5s revive (F12), cutscene skip sync, ui_menu_lock, save_guard, WorldGate, block_p2_camera, block_p2_lockon_ui, voice bank switch, live outfit/loadout sync, world signals/progress.
- **0.6.0** — real dual-machine fixes: no spawn on title screen; world-space movement + orientation; enemy position+HP sync (mode 2 host authoritative); new Insert lobby; protocol v3; 60 Hz.
- **0.5.0** — 2–4 player Steam P2P star (P2/P3/P4), bidirectional enemy HP/kill sync (auto mode 1), camera lock guard, anti-infinite-fall, F3/F5.
- **0.4.0** — enemy tracking via EmBaseImpl hooks (0x144790 / 0x144500 / 0x13E3F0), damage hooks, 60 Hz smoothing, F4 radar; EnemyBatchPacket/EnemyDamagePacket.
- **0.1.0–0.3.x** — single unified main project `src/Ng4Coop.Unified/`; 0x60B6C0 HUD guard root-cause fix for the X11 1-second item-menu bug; hotkeys F7–F11.
- Synced all sources, scripts, tests, docs, dist and packaging from the Gemini-maintained `多人联机项目/`; no source files modified.
- New README pair (EN/ZH) and STATUS for 0.9.9; docs index.

## 2026-12-26

- Docs update: Playable Ayane emphasis — it adds two playable characters (Ayane + Seori), so **four-player co-op can have four distinct characters**; status timestamp 2026-12-26: **Seori is not officially playable yet** (self-made Seori Mode Unlocker 0.1.0 proto bypasses Playable Ayane limits; not 2023PerfectDark official). Added docs/Seori-Mode-Unlocker-0.1.0-proto-原理与说明.md. No Playable Ayane binaries redistributed (their repo snapshot has no LICENSE).
- **CE live investigation** (Cheat Engine bridge, @tindalosko/dsh-cheatengine 0.5.2; portable CE 7.5 at C:\Users\FLAKE\ce-portable-7.5).
  - Confirmed no reader of the P2 `[0x60]` previous-copy buffer (all 547/240 hits = writer 0x6AFEAB).
  - `0xE3A080` No_Access display: 0 hits during menu → shelved the old No_Access lead.
  - Found HudManager (0x45D65872800), Item objects at +0x718 / +0x720, and the visibility state correlation (obj1 +0x1c 0→3→0 etc; obj2 +0x1c 0→3→5).
  - Tested writing state fields back (all failed to restore UI); game later froze and crashed. **Live memory manipulation paused.**
- Added consolidated repository `NINJA-GAIDEN-4-coop-mod/` with this README pair, MIT license, third-party notice, status and archived evidence.

## 2026-12-25 (P2 probes; X series)

- **X11 0.22.0** (`Ng4P2ProbeX11-0.22.0.zip`) — X10 without clearing `[0x60]`; keep `[0x48]` + vec1 clears. Independent input remains. **Known side effect: item menu UI vanishes after ~1 s while slow-motion/selection logic persists.**
- **X10 0.21.0** — X9 but only clears vec1 analog floats (0x78/0x80/0x84), keeps vec2 → independent input maintained, menu side effect still present.
- **X9 0.20.0** — clears flags + vec1 + vec2 → full independent input achieved; menu side effect.
- **X8 0.19.0** — hook `0x6AFD70`, clear P2 `[0x48]` current + `[0x60]` previous-copy flags; attack/jump/weapon independent, movement still shared; menu issue observed.
- **X7 0.18.0** — tried P2's own EntityId in binder → crashed (0xc0000005); invalid.
- **X6 0.17.1 / 0.17.0** — binder 0x613860 with wrapper 0x1288A40 identity; HP 4000; canary; action flags snapshot; menu normal (later superseded).
- **X1 0.12.0** — first success: clone Yakumo in-level, HP 1/1, input owner=0.
- X2–X5 — attempts around `0x608730` conflicted with Playable Ayane's DINPUT8 hook → crashes / trampoline fixes. Never hook 0x608730 again.
- Also in this period: `Ng4SpawnB1..B10` (spawn/transform/input), `Ng4SpawnN1..N1d` (native NPC path), `Ng4ReadonlyDiagA1..A1.5`.

## 2026-12-24 (foundation / A-B-C)

- `Ng4Coop-0.1.0-ABC.zip`: managed WINMM 39-export proxy, Steam lobby layer (B2), Insert overlay + FlowDirector 206 assertions, DevHost.
- Self-test 2600 assertions / 157 checks passed; real game reached title screen and Insert panel (older package).
- Two-account/two-machine verification and Steam P2P gameplay sync: NOT done.

## 2026-12-24 and earlier

- Initial feasibility, static recon, WINMM entry design, architecture docs.
