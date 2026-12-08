# AetherPvP feature status — 2026-12-08

Branch: `aetherpvp/planned-hacks-batch-2`
Repository: `idkuunmeud-lab/BedrockTools`

This is a source audit, not a build or runtime certification. "Implemented" means code and registration exist. "Plausible" means the local code path is coherent against existing BedrockTools abstractions, but still needs a build and target-device test. "Unverified" means important native ABI, input mapping, server behavior, or target-version assumptions remain unresolved.

## New / specifically designed PvP and movement features

| Feature | Source status | Assessment |
|---|---|---|
| AutoJump | Implemented and registered; holds the native JumpDown input through LocalPlayerPreTickEvent. | Plausible local behavior; MoveInput accessor already exists. Needs touch-control and in-game validation. |
| AutoSneak | Implemented and registered; holds native SneakDown input through LocalPlayerPreTickEvent. | Plausible local behavior; needs touch-control and edge-case validation. |
| WTap | Implemented and registered; after a player AttackEvent, clears SprintDown for 1–4 local pre-ticks. | Plausible local input behavior; exact sprint reset effect is server/game-mode dependent and untested on touch. |
| Aim Assist | Implemented; nearby-player selection and turn-delta hook with configurable range/FOV/strength. | Unverified: native turn-hook signature, hook timing, and Android target-build ABI need testing. |
| Melee Aimbot | Implemented as the Aimbot module; selects a player target and calls the native head-rotation setter, with range/FOV and approximate solid-block visibility checks. | Unverified: native signatures, actor-list ABI/lifetime, rotation setter, and visibility approximation. |
| Bow Aimbot | Implemented using shared projectile-aim code, held-item identification, target-motion samples and a ballistic estimate. | Unverified: item-stack offsets/vtable, launch physics, target lead, and rotation ABI. Assumes a fully charged bow/crossbow; exact charge is not exposed. |
| Projectile Aimbot | Implemented for pearls, snowballs, eggs and tridents with approximate ballistic aiming and target-motion lead. | Unverified: item-stack ABI and projectile physics. No entity collision or line-of-sight model. |
| TriggerBot | Implemented; checks stored HitResult for a player and uses GameModeAttackInternal with delay/range gates. | High-risk ABI dependency: HitResultGetEntity signature, hit-result freshness, GameMode context lifetime and attack ABI are unverified. |
| AutoClicker | Implemented; repeats attacks while native BlockSelectDown is held, using the same attack path. | Unverified: touch/mouse mapping for BlockSelectDown, HitResult freshness and attack ABI. |
| KillAura | Implemented; nearest visible-player selection, approximate solid-block line-of-sight, range/delay and native attack call. | Unverified: actor enumeration, GameMode lifetime, attack ABI and LOS sampling on the exact build. |
| Client Hit Registration | Implemented as local HUD feedback: displays PREDICTED HIT after a local AttackEvent. | Plausible visual feedback only. It is not server-confirmed hit registration and cannot prove damage was accepted. |

## Existing features present in the Aether hub / registry

These are present in the current branch but are not all newly designed in this work batch: Freecam, Zoom, Hitbox, Block ESP, Projectile Trajectory Preview, Chunk Border, View Model, Swing Modifier, Low Graphics Profile, and numerous HUD/utility modules.

Important distinctions:
- Freecam is implemented under `FreelookModule` but its user-facing module name is "Freecam".
- Projectile Trajectory Preview is a visual estimate, not a projectile-aim module.
- FPS Unlocker is intentionally disabled/no-op pending a safe host-coordinated frame-pacing API.
- Motion Blur and Colored Lights are renderer-sensitive and have not been validated against the user's exact installed build.
- Low Graphics Profile currently snapshots module states and can overwrite changes made while the profile is active.

## Designed/researched, but not implemented

| Candidate | Why it is not implemented yet |
|---|---|
| Criticals | No verified grounded/fall-distance state and attack timing path. |
| AutoTool | No verified safe selected-slot mutation and tool-effectiveness API. |
| AntiKnockback | StateVectorComponent velocity layout/setter is not confirmed for the exact Android binary; server authority also matters. |
| FastPlace | Item-use events are observable, but no verified placement-cooldown control/setter exists. |
| AutoTotem | Inventory reads exist, but safe inventory/offhand swap transaction ABI is not verified. |
| Item ESP | Client item-actor classification, stack accessor and safe renderer integration are not verified. |
| Pearl Cooldown | No verified generic launch event or server cooldown source; server behavior may be plugin-specific. |
| Fast XP | No verified client-side XP-orb pickup-radius or award-cadence control. XP bottle use and XP orb pickup are distinct; multiplayer XP awards remain server-authoritative. |
| Stable FPS Unlocker | Existing implementation is deliberately disabled because the old EGL swap-interval override and callback sleep caused unstable frame pacing. A host-owned pacing API is needed. |

## Compatibility blocker

The user reported Minecraft Bedrock Android 1.26.62.1, but the previously uploaded `libminecraftpe.so` contains an embedded `1.26.66.01_RC0` version string. That mismatch means the current native signatures and offsets have not been established against the confirmed installed binary. Do not describe native combat modules as working until the exact target library is reconciled and runtime-tested.

## Verification state

- Source files and registrations reviewed on `aetherpvp/planned-hacks-batch-2`.
- The two movement modules and the combat modules are registered in `ModuleRegistry.cpp`; the 41-entry AetherGold feature hub maps to registered module IDs.
- Recent source-level cleanup tracks/unsubscribes the Motion Blur and Colored Lights ClientInstanceUpdateEvent listeners.
- The rendering research document's escaped list newline was corrected.
- No compilation, APK build, Minecraft launch, server test, or target-device runtime validation was performed.
- Draft PR #2 remains unmerged. Do not call any module "verified working" yet.
