# CondGuard v1.0.0

A **zero-ESP**, **zero-trampoline**, clean-room, **GPL-3.0-or-later** SKSE64 plugin for Skyrim SE/AE/VR that eliminates redundant same-frame evaluations of expensive native `SCRIPT_FUNCTION` condition functions—built specifically with mega-modlists like **Journals of Jyggalag (JOJ)** in mind.

## Why CondGuard? (Motivated by JOJ Profiling)

Inspecting JOJ's real modlist and session logs (`3,980` enabled mods, `4,002` plugins, `327` active SKSE DLLs) showed extreme condition-evaluation pressure:
- **120 KID INIs** adding dozens of keywords per form
- **126 SPID INIs** distributing **45+ perks** and **17+ constant-effect ability spells** to ordinary NPCs
- **149 FLM INIs** populating **197+ mega-FormLists**
- Thousands of `ConstructibleObject` crafting recipes and dialogue/AI conditions causing noticeable menu hitches (e.g., `221 ms`–`892 ms` recorded in `SPS.log`)

While `LoadAccel` accelerates startup source-file lists & large refs, `InventoryLagFix` targets worn-item/item-list builders, and `SkyrimCPUOptimizations` targets culling/math/locks, **nothing in JOJ accelerates `RE::SCRIPT_FUNCTION::conditionFunction`**. Adding an `.esp`/`.esl` to a 4,002-plugin load order adds zero value, so CondGuard is a pure DLL using **0 trampoline bytes**.

## How It Works

1. **Zero-Trampoline Hooking (SE / AE / VR Safe):**
   - Swaps `conditionFunction` pointers resolved by name via `RE::SCRIPT_FUNCTION::LocateScriptCommand(...)` at `kDataLoaded` (so any plugin hooking in `kPostLoad`, such as `CraftingPullFromContainer`, chains cleanly beneath us).
   - Hooks `BGSListForm` vtable slots `0x05` (`ClearData`), `0x0F` (`LoadGame`), and `0x12` (`Revert`) via `write_vfunc`.
   - Zero trampoline allocation, zero hardcoded instruction offsets.
2. **Lock-Free, Zero-Allocation Hot Path:**
   - Fixed-size `thread_local` 2-way set-associative flat table (`2048` sets × `2` ways = `4096` slots, ~192 KB per active thread).
   - Validated in O(1) by `(funcId, subject, param1, param2, frameStamp, combinedEpoch)`.
   - Never caches if `preCallEpoch != postCallEpoch` (guards against re-entrant/concurrent mutations during the vanilla call).
3. **Instant Domain-Scoped Event Invalidation:**
   - 9 atomic domain epochs (`Structural`, `Inventory`, `Equip`, `Magic`, `Quest`, `List`, `Perk`, `Spell`, `Faction`) + 1 global epoch bumped synchronously by 14 SE/AE/VR-safe `ScriptEventSourceHolder` sinks, 2 `UI` menu sinks, and the 3 `BGSListForm` mutator hooks.
   - Example: picking up an item bumps `Inventory`/`Equip` only—`HasPerk`, `HasKeyword`, `IsInList`, and `GetStage` stay warm!
4. **Per-Function Self-Calibration & Auto-Disable:**
   - First `uCalibrationSamples` (`32`) hits per function are shadow-verified against vanilla using **exact bitwise `double` comparison** (`std::bit_cast<std::uint64_t>`).
   - Post-calibration spot checks run 1 in every `uVerifyEveryN` (`512`) hits.
   - If a function mismatches `uMaxMismatchesPerFunction` (`2`) times (or once during calibration), **only that function** auto-disables while the other 18 keep running.
5. **100% Lossless:** Every cached `(bool, double)` value comes directly from vanilla's own `conditionFunction`. Never alters visuals, gameplay, perks, magic, crafting recipes, or dialogue.

## Hooked Condition Functions (19)

| Domain | Functions |
|---|---|
| `Inventory` | `GetItemCount` |
| `List` | `IsInList` |
| `Equip` | `WornHasKeyword`, `WornApparelHasKeywordCount`, `GetEquipped` |
| `Magic` | `HasMagicEffect`, `HasMagicEffectKeyword` |
| `Perk` | `HasPerk` |
| `Spell` | `HasSpell` |
| `Faction` | `GetInFaction`, `GetFactionRank` |
| `Quest` | `GetStage`, `GetStageDone`, `GetQuestRunning` |
| `Structural` | `HasKeyword`, `GetIsRace`, `GetIsSex`, `GetIsID`, `GetIsClass` |

## Compatibility

- **Runtimes:** Multi-runtime SE 1.5.97 / AE 1.6.x / VR 1.4.15 via Address Library (0 trampoline bytes, VR-safe event sinks).
- **Coexists cleanly with:** `PathGuard`, `LoadAccel`, `InventoryLagFix`, `CraftingPullFromContainer`, `SkyrimCPUOptimizations`, `SPS`, `CRDW`, `MipGuard`, `ShadowGuard`, `CrowdGuard`, `SSE Engine Fixes`, `TrampolineGuard`.
- **Verification Status:** Built, unit/concurrency/benchmark-tested, and `dumpbin`-verified offline. **Not yet tested inside a live Skyrim process**—please check `CondGuard.log` on first launch using the guide below.

## Installation

1. Install `CondGuard-1.0.0.zip` in Mod Organizer 2 or Vortex (`Data`-shaped archive root).
2. Ensure **SKSE64** and **Address Library for SKSE Plugins** are enabled.
3. Launch Skyrim through SKSE.

## Quick In-Game Verification & A/B Test Guide

1. Confirm `CondGuard.dll` reports `loaded correctly` in `skse64.log`.
2. Open `CondGuard.log` in the same `SKSE\` folder and verify:
   - `Installed 19/19 condition hooks + 3 BGSListForm vtable hooks (0 trampoline bytes)`
   - `[kPostLoadGame]` / `[kSaveGame]` summaries show `mismatches=0`, per-function hit rates (`%`), `avgMiss` (µs), and `estSaved` (ms).
3. Optional diagnostic run: set `sMode = Diagnostic` for one launch to confirm `mismatches=0` across your full load order with zero short-circuiting.
4. Optional A/B test: compare forge/alchemy/enchanting/barter menu open responsiveness and combat frame times between `sMode = Disabled` and `sMode = Active`.

## License

Free software licensed under the **GNU General Public License v3.0 or later** (`GPL-3.0-or-later`). See `LICENSE` for the full text.
