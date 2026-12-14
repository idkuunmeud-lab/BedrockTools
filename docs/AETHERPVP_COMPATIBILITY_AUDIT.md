# AetherPvP / BedrockTools Compatibility Audit

Updated: 2026-12-04

## Target and boundary

Target is the existing BedrockTools Android ARM64 native module host loaded by LeviLauncher. This audit does not introduce or replace a launcher. Runtime compatibility must be verified against the exact installed Minecraft Bedrock build; a successful Android compile is not proof that a signature, offset, vtable slot, or patch is valid in-game.

## Current BedrockTools module inventory

The current registry already contains a broad set of native modules. The Gold Aether PvP hub is intended to expose existing modules rather than duplicate their implementations.

| Module group | Existing modules | Integration assessment |
|---|---|---|
| Combat / PvP hacks and HUD | Aim Assist, Hitbox boxes/tracers, Target Info, FPS Display, Ping Counter, Inventory Supply, ArmorHUD, PotionHUD, Totem Counter, Keystrokes, Third Person Nametag, Arrow Counter, Reach Counter, Combo Display | Already present in the BedrockTools registry. HUD-only modules are structurally compatible with the current host; inventory identifiers, ping source, attack event semantics, and native patch signatures still need live validation. |
| Utility HUD | Player Coords, Speed Display, Session Timer, Compass, Tablist, Break Indicator | Already present in the registry. Mostly event/HUD integrations; validate data sources and menu visibility in-game. |
| Visual / performance | Low Graphics Profile, Fullbright, Motion Blur, No Fog, Colored Lights, Light Overlay, Map Preview, Chunk Border, Connected Glass, ViewModel, Zoom, Freelook, Cinematic Camera | Already present. Renderer and camera modules are more version-sensitive than simple HUD overlays. Do not enable unverified renderer hooks by default. |
| Other QoL | Chat Timestamps, No Disconnect, No Touch Border, Quick Loot, Auto Sprint, Weather/Time Changer, Nick, AutoGG, Hive utilities, Shulker Preview, etc. | Already present, but each needs an individual behavior and server-compatibility review before being promoted into the Aether hub. |

## Concrete fixes from this audit

- FPS Unlocker previously forced `eglSwapInterval(display, 0)` and slept inside the frame callback. That is not a display-synchronized frame limiter and can cause tearing, irregular pacing, and large apparent FPS drops. It has been changed to fail closed: it no longer overrides the swap interval or sleeps in the callback. A proper frame-pacing implementation remains future work.
- Gold Aether PvP now includes the existing Third Person Nametag and additional registered HUD modules. The Gold Aether PvP feature hub currently exposes 30 registered module toggles; its array size is checked against the entries.
- Third Person Nametag currently applies a four-byte AArch64 NOP patch at a resolved signature. This is inherently build-sensitive. Do not treat it as verified until the signature and restore path are checked on the target game version.

## External candidate assessment

| Candidate | Public source findings | BedrockTools compatibility |
|---|---|---|
| Xelo-Client | Android ARM64 native loader and JNI modules; GPL-3.0. Its FPS counter hooks `eglSwapBuffers` and measures a one-second window. Its nametag wrapper calls a native patch/unpatch pair. | Platform is relevant, but its loader, hook backend, module ABI, and game signatures are not drop-in compatible. GPL-3.0 obligations must be resolved before any code reuse. Use only as a research reference for now. |
| Selaura | README explicitly targets Android 9+ ARM64 as well as Windows; GPL-3.0; has a separate event, hook, and game SDK architecture. | Potentially useful source of ideas, but not a drop-in module. GPL-3.0 is not compatible with silently copying into this repository; a deliberate licensing decision would be required. |
| CaramelClient | Android 9+, ARM64, C++ native modding backend and SweetLoader integration; Apache-2.0. It is a launcher/backend project rather than a BedrockTools feature module. | Useful for studying runtime capability reporting and defensive backend checks. Not a direct module import; preserve Apache notices if any code is ever reused. |
| Baritone-bedrock | C++ navigation/pathfinding implementation, Windows-focused build and hooks; LGPL-3.0. | Core algorithms may be portable, but game access, movement integration, platform hooks, and license obligations require a separate port. Not safe to drop into Android BedrockTools as-is. |
| OpenSunstead | MIT-licensed, Windows/DirectX-oriented client/UI source. | UI/logic concepts may be portable, but DirectX and Windows hooks are not Android Bedrock runtime modules. |
| AetherPvP-v3.1 | Private repository currently contains only README.md and workflow metadata; no importable module source was found. | No modules can be ported from this repository until source files are added. |

## Compatibility rules for future integrations

1. Prefer modules using BedrockTools' existing `Module`, event bus, HUD draw commands, config manager, and resolved signature catalog.
2. Do not import another project's launcher, hook engine, or native ABI wholesale.
3. Require exact Minecraft-version signature/offset validation before enabling native patches or renderer hooks.
4. Fail closed when required symbols, objects, or runtime capabilities are unavailable.
5. Separate build compatibility from runtime compatibility and in-game testing.
6. Respect each upstream project's license and retain required attribution/notices.
7. Keep AetherPvP focused on server-play hacks and PvP modules: aim assistance, target awareness, movement and visual features. Do not bypass anti-cheat protections, access credentials/sessions, or attack server infrastructure. Validate gameplay behavior on the target Bedrock build.

## Current status

This document records source-level compatibility findings. It is not a claim that every listed module has been tested in Minecraft. The next validation stage is an Android build of the current changes, followed by in-game checks on the user's exact Bedrock version and device.

## New module batch — 2026-12-13

### Smart AutoMine

A first source implementation is present on the `aethergold-auto-modules` branch:

- Adds a cancellable `BlockBreakAttemptEvent` published before the native start-destroy-block call.
- Checks the targeted block against a conservative list of known unbreakable survival blocks.
- Checks the six face-adjacent blocks for lava and cancels the mining attempt when found.
- Registers the module and exposes it in the Gold Aether PvP hub.
- Shows a short on-screen reason when an attempt is blocked.

This is source-level work only. It has not been compiled or tested in-game. The block lookup signature and object layout must be verified against the exact installed Minecraft binary before treating it as runtime-safe. The lava check only covers the six directly adjacent blocks; it is not a general hazard/path predictor.

### AutoTotem — active work; transfer backend not verified

The branch now has inventory-side detection groundwork: `InventoryAccess::findFirstSlot` locates the first matching main-inventory stack, and `offhandContains` checks the offhand. These are read-only helpers; they do not move items.

The native multiplayer path must be a server-authoritative inventory operation. Bedrock's ItemStackRequest flow requires a correctly formed request/action, request ID handling, and authoritative response handling. This repository currently exposes generic packet creation/sending signatures, but `Packet.hpp` only provides a generic payload pointer: there are no typed ItemStackRequest/action/response definitions or verified constructors in this SDK. Sending a guessed packet layout would risk inventory desynchronization or item loss, so it is intentionally not implemented.

Two public native approaches were inspected and rejected as drop-in implementations: the `potatoClient` AutoTotem uses direct container mutation on a server-player tick and explicitly limits itself to singleplayer; the Perlin project implements protocol-side inventory state in a separate client/proxy architecture, not this in-process Android module ABI. Neither establishes a safe multiplayer call for this target build. The available container-slot selection hook is not an offhand inventory transaction. I also traced the existing `ContainerScreenControllerHandleAutoPlace` helper used by Quick Loot: it requires a live container-screen controller and is invoked in response to a UI slot selection. It therefore cannot serve as a background AutoTotem transfer while the player is in normal PvP gameplay. Do not raw-copy ItemStack objects or reuse offsets/signatures from another build.

Next implementation gate: establish the exact target-build ItemStackRequest API or a verified native client inventory-move function, including slot/container mapping and response semantics. Until then, AutoTotem must remain unimplemented rather than pretend to work.

### Fast XP — dropped from the current module scope

Fast XP is no longer part of this module batch and will not be implemented unless explicitly requested again.

### Build and validation status

No Android compile or `.levipack` packaging has been run for this batch. Do not treat the branch as a tested release. The next safe step is source review and exact-version dependency validation, then a single build when the planned batch is ready.
