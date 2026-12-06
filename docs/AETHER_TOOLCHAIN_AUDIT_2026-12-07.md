# AetherPvP Toolchain Audit — 2026-12-07

Scope: inspect the linked account's available Aether-related repositories and compare native tooling, launcher compatibility, diagnostics, and XP-related code. This is a source review only; no APK build, native build, or device test was run.

## Confirmed repository landscape

- `BedrockTools`: primary native C++20 Android/LeviLauncher mod; fork of QYCottage/BedrockTools.
- `Aetherpvp-Android`: LeviLauncher Android fork; retains the Preloader/native-mod loading path.
- `Ferret-Compile`: Python ELF signature scanner; fork of Norlithic/Ferret-Compile.
- `BreezeSkills`: native-modding documentation reference.
- `OpenSunstead`: separate native client project with libhat signature scanning and MinHook dependencies; useful as a reference, not a drop-in dependency.
- `CaramelClient`: separate launcher/mod-loader implementation with explicit hook self-test and ABI-version diagnostics.
- `Baritone-bedrock`: separate client with a signature audit script; its audit script parses PE/COFF, not ELF, so it is not directly usable on Android `libminecraftpe.so`.
- `WClient`: proxy/packet-based client, not the same architecture as the native LeviLauncher mod.
- `cinnabar`: Rust desktop Bedrock client; not an Android native-mod base.
- `selaura`, `dll-oss`, `Xelo-Client`, `VoidClient`, `Gato-Client-Mobile`, `LuminaClient`, `CaramelClient`, `WClient`, `OpenSunstead`, and other forks were treated as code references, not code to copy wholesale.

## Ferret-Compile: verified issues

Inspected `ferret_compile.py`, `ferret/elf.py`, `ferret/scanner.py`, `ferret/mapping.py`, and the default mapping JSON.

1. **Default signature catalog is placeholder data.** For example, inventory and physics entries use patterns such as `00 ?? ?? ?? ?? ?? ?? ??`. They are not verified Minecraft signatures and must not be emitted as usable offsets.
2. **The output field named `virtual_address` is an ELF link-time virtual address.** It is calculated as `p_vaddr + (file_offset - p_offset)`. It is not automatically a process runtime address. A loaded PIE/shared object has a load bias; a runtime address requires the actual module base/load bias and correct mapping.
3. **The scanner searches the entire file.** It does not restrict candidates to executable `PT_LOAD` segments. A unique match in data, read-only constants, or other non-code bytes can be incorrectly presented as a function candidate.
4. **ELF parser validation is incomplete.** It does not validate ELF type, expected machine/ABI, program-header entry size, table bounds as a whole, or segment bounds/overlaps robustly. Truncated program-header tables can silently stop parsing.
5. **APK extraction is functional but basic.** It selects the requested ABI, but it should report package/library identity and hash so scan results can be tied to an exact binary.
6. **Pattern matching uses the first concrete byte as its anchor.** Correct for matching, but long signatures with a better later anchor can be scanned more efficiently by selecting the longest contiguous concrete run.
7. **No signature should be considered safe for hooks just because it is unique.** A usable result needs executable-segment validation, instruction-boundary/context validation, expected prologue/call-site checks, and a per-build provenance record.

### Recommended Ferret roadmap

- Rename output fields to `elf_virtual_address` and `file_offset`; do not call either a runtime address.
- Add ELF metadata output: class, endian, machine, e_type, build ID, PT_LOAD map, and SHA-256.
- Reject unexpected architecture/class and malformed header/segment tables.
- Scan executable PT_LOAD ranges by default; offer explicit opt-in scanning of non-executable segments for data references.
- Report all matches and ambiguity; never auto-select the first match.
- Add load-bias input only as a separate optional runtime-address calculation, clearly marked as user-supplied.
- Mark built-in placeholder catalogs as examples/disabled; don't populate them with guesses.
- Add automated tests using tiny synthetic ELF fixtures and known patterns before trusting it against Minecraft.

## CaramelClient and OpenSunstead: useful design references

CaramelClient contains:
- A hook self-test report that distinguishes unresolved sites from resolved-but-failed round trips.
- A fail-closed diagnostic summary when no self-test is available.
- A separate ABI version check that rejects unavailable or mismatched loader ABI versions.
- JVM tests for report parsing and ABI compatibility logic.

These are good design patterns to adapt to Aether's own loader diagnostics. They do not prove that Caramel's native hook implementation is compatible with LeviLauncher or with the current Bedrock binary.

OpenSunstead vendors libhat and MinHook and has signature-scanning examples/tests. Its dependency stack and platform assumptions differ; use it for algorithm/reference study, not by copying its hook backend into the Android project.

Baritone-bedrock's `audit-minecraft-signatures.py` reads a PE .text section and is therefore a Windows PE scanner, not a usable Android ELF scanner. Its general idea of flagging zero/multiple matches is useful, but its parser cannot be reused for the uploaded .so.

## XP research result

WClient's `FakeXPModule.kt` is not a real XP pickup-speed implementation. It constructs an `EntityEventPacket` with `PLAYER_ADD_XP_LEVELS` and sends it through a client-bound session path. That is a client/proxy-side fake level event, not evidence of increased server-authoritative XP or faster orb collection. Do not port it into Aether or describe it as real XP gain.

For Aether's requested **Fast XP only** feature, keep the implementation gated until we identify a legitimate local input/use path and an observable XP-orb pickup path in the exact target build. In multiplayer, actual XP award and pickup acceptance are server-authoritative; a client-only HUD effect cannot increase actual XP.

## Current target-build gate

The uploaded `libminecraftpe.so` previously inspected has SHA-256 `3c24bf3a20471be41449f1e5cd9354c657995468e412d1631d9828b3f3824892` and an embedded `1.26.66.01_RC0` string. The user previously reported installed Minecraft `1.26.62.1`. This is an unresolved build identity mismatch. Do not certify signatures, component layouts, or offsets for 1.26.62.1 from this file until the source APK/version is confirmed.

## Repository hygiene

The current BedrockTools README states GPL-3.0 while the repository's LICENSE file contains MIT text and the GitHub repository metadata reports MIT. Resolve this contradiction deliberately before distribution; do not silently change the license without confirming the intended license and upstream obligations.

## Work status

- Source review only.
- No offsets were added.
- No placeholder signatures were promoted.
- No XP module was added.
- No compilation or device testing was performed, in accordance with the project's batch rule.


## Aether's current event surface: XP feasibility check

A second pass over the current work branch confirms:

- `GameModeActionEvent` reports `UseItem`, `UseItemOn`, `Interact`, and attack/build/destroy actions. It does not report which item was used, expose an item-use cooldown, or report an XP orb pickup.
- The current `GameHooks.cpp` detours wrap the game-mode functions and publish the action event after calling the original function. That is useful telemetry, but it is not a verified XP bottle cooldown control.
- The current event headers include attack and game-mode action events; no XP-orb-specific event or item-actor pickup event was found in the inspected source tree.
- `Actor::entityContext()` and the existing EnTT registry wrapper provide a possible future route for investigating entity component presence, but there is no verified XP-orb component declaration or actor-type predicate in this branch.

**Decision:** do not implement a Fast XP toggle yet. A legitimate first milestone would be read-only detection/telemetry: determine how the target build represents XP-orb actors, confirm their component/type metadata and lifetime, then observe a real pickup event without writing packets or claiming the XP amount changed. Bottle-use acceleration is a separate question and requires a verified local input/cooldown path. The WClient fake-level packet is not an acceptable substitute.

## Client Hit Registration review note

The current module subscribes to `AttackEvent` and renders the label `PREDICTED HIT` when the event has a non-null target. This is appropriately named as prediction rather than server confirmation. The module does not hold the target pointer after the callback. It still requires compilation and runtime lifecycle testing before it can be considered validated.
