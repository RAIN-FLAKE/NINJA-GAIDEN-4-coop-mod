# Ng4DiagA — Stage-A read-only diagnostic module

This directory is a standalone diagnostic payload. It does **not** link the
Steam room, UI, overlay, or any existing Ng4Coop logic. `WINMM.dll` is only the
manager-installed loader/forwarder; one worker thread runs the diagnostic.

## Files

| File | Role |
|---|---|
| `winmm_diag.cpp` | WINMM exports → system `winmm.dll`; creates the diagnostic worker; no game logic |
| `diag_core.hpp/.cpp` | AOB gate, three reversible trampoline observers, rate-limited logging, final-stage exception line |
| `aob_scan.hpp/.cpp` | Pure wildcard AOB scanner shared with the offline self-test |
| `aob_table.inc` | Generated from the verified JSON ledgers (14 main + 2 aux rules) |

Build scripts: [`../../scripts/build-readonly-diag-a1.ps1`](../../scripts/build-readonly-diag-a1.ps1)
for the original all-14 gate (A1.0), and
[`../../scripts/build-readonly-diag-a11.ps1`](../../scripts/build-readonly-diag-a11.ps1)
and
[`../../scripts/build-readonly-diag-a12.ps1`](../../scripts/build-readonly-diag-a12.ps1)
for the A1.1/A1.2 core gate. A1.2 uses the live-validated padding-independent AOBs
and captures up to 24 backtrace frames, thread ids and the registered entity vtable.
[`../../scripts/build-readonly-diag-a13.ps1`](../../scripts/build-readonly-diag-a13.ps1)
extends that to 48 frames and adds entity/behavior vtable RVAs to `pm.state`.
[`../../scripts/build-readonly-diag-a14.ps1`](../../scripts/build-readonly-diag-a14.ps1)
adds the fourth read-only hook at Entity allocator `0x12da350` and logs
`entity.alloc` (caller/backtrace/args/returned Entity and vtable) plus `alloc_match`.
A1.4 has 14 main + 3 auxiliary AOBs (17, required 6).
[`../../scripts/build-readonly-diag-a15.ps1`](../../scripts/build-readonly-diag-a15.ps1)
adds the 65536-entry allocation history ring; on a PM state change it reports
`pm.alloc_match ... found=1 alloc_seq=... alloc_caller_rva=...`.

## What is patched

In A1.0, only all 14 main AOBs plus both auxiliary resolution AOBs being unique
opened the gate.  A1.0's real-game log showed 12/14 because two advisory
entries were already modified by the otherwise enabled Playable Ayane/Seori
environment.  A1.1 therefore requires only the three main entries actually
hooked here plus both auxiliary helpers (5 required rules); the other 11 are
still scanned/logged, and each miss gets a 64-byte `aob.probe` dump.  A
required miss still aborts with zero hooks.  Required passes may show
`gate=PASS_WITH_ADVISORY`.

Only after the gate passes, the following function entries get a 14-byte
absolute jump to the diagnostic detour. Original bytes are saved and copied
into a separate trampoline which calls the original function. These are
read-only observers: no game object, field, component, slot, HP, input or
state is written. Code-page bytes must be temporarily changed to install the
non-destructive hook; this is the only write and it is reverted on install
failure.  See `../../文档/阶段A-只读诊断Mod-A1.1-说明.md` for the A1.1 outcome
and rerun steps.

| Hook | RVA | Stolen bytes | What it reads |
|---|---:|---:|---|
| `PlayerManager::update` | `0x62D460` | 18 | `[self+0x2238/+0x2240]`, controlled `Pl0000*`, vtable, stack backtrace |
| Entity slot registration core | `0x1B54BF0` | 16 | immediate caller RVA, backtrace, new Entity*, store, slot/token after the original call |
| `Pl0000` single-instance factory (optional) | `0x6151B0` | 15 | caller RVA, backtrace, out holder, returned `Pl0000*`, vtable |

No `VirtualAlloc` or other call is made to turn on anti-debug; no thread
suspension, no memory scan of data, no INI/file edits. Pointers are read only
after `VirtualQuery` says the exact range is committed and readable.

## Log

Fixed path: `<game dir>\Ng4Coop\ng4-diag-a1.log` (append, UTF-8, every line
flushed via `FlushFileBuffers`).

Expected lines:

* `aob.rule kind=main ... hits=1 first_rva=<expected> status=OK` (14 lines)
* `aob.rule kind=aux ...` (2 helper rules)
* `aob.summary main_unique=14/14 aux_unique=2/2 required_unique=5/5 all_unique=1 gate=PASS`
  (A1.1 with two existing-mod misses: `main_unique=12/14 ... gate=PASS_WITH_ADVISORY`)
* 3 × `hook.install ... status=OK`, then `hook.ready count=3 observe_only=1 object_writes=0`
* `pm.enter`, `pm.state` with `entity_id_store`, `entity_id_token`, `entity`, `behavior`, `pl0000`, `vtable_rva=0x216e688`, `vtable_ok=1`
* `entity.enter`, `entity.register` with `caller_rva`, `backtrace`, `entity`, `slot`, `token`, `index`, `generation`, `active`, `slot_entity_ok`
* `entity.callers` (every 10 s): per-caller counts
* `pl0000.factory` when the optional factory hook actually fires
* `diag.summary` every 10 s with totals

If a required AOB is missing/non-unique, the module logs every `aob.rule`, then
`aob.summary ... gate=FAIL`, then
`hook.abort reason=required_aob_not_unique hooks_installed=0 ready=0` and
returns without installing any hook.  If only advisory rules miss, A1.1 logs
`aob.probe ... first_bytes=...` for each miss and continues with
`gate=PASS_WITH_ADVISORY`. See the two `文档/阶段A-只读诊断Mod-A1*.md` guides.
