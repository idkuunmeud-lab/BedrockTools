# AetherPvP Batch 2 — API and implementation audit

Branch: `aetherpvp/planned-hacks-batch-2`

This document records verified integration points and blockers before feature implementation. It is deliberately not a feature stub list: a module is not registered until its game-side behavior can be implemented against a verified API.

## Verified reusable APIs

- Player targeting: `ActorFetchNearbyActorsSorted`, `ActorIsPlayer`, and `ActorIsInvisible` are already resolved and used by Aim Assist.
- Player rotation: `Actor::rotation()` reads the actor rotation component. The Freecam module already resolves and uses `ActorGetHeadRotation` and `ActorSetHeadRotation`.
- Tick lifecycle: `LocalPlayerTickEvent` and `LocalPlayerPreTickEvent` are available.
- Attack observation: `AttackEvent` exposes the target actor, but does not itself provide a reliable attack scheduler.
- Block action observation: `GameModeActionEvent` exposes action types, including block breaking and item use.
- Projectile visualization: Projectile Trajectory Preview already has approximate physics for pearls, snowballs, eggs, tridents, bows and crossbows. It explicitly does not model entity collisions or actual bow charge.

## Feature-by-feature status

| Planned hack | Current finding | Implementation gate |
|---|---|---|
| Melee Aimbot | Implemented as a separate full-lock module with configurable range/FOV, player/invisibility filtering, and native head-rotation synchronization. | Pending consolidated compile and in-game validation; solid-block line-of-sight sampling is included, but partial-block and entity visibility edge cases still need testing. |
| Bow Aimbot | Implemented as a separate ballistic-aim module with target-motion estimation and native rotation synchronization. | Pending consolidated compile and in-game validation. Current SDK does not expose exact bow charge, so it explicitly assumes a fully charged bow/crossbow; arc physics are estimates and line-of-sight is not checked. |
| Projectile Aimbot | Implemented separately for ender pearls, snowballs, eggs and tridents, with estimated target-motion lead and ballistic aiming. | Pending consolidated compile and in-game validation. Physics are approximations based on the existing trajectory preview; line-of-sight and entity collisions are not checked. |
| Criticals | Attack events exist, but current SDK surface does not expose verified grounded/fall-distance state. | Do not implement until the correct movement state and timing are verified. |
| AutoClicker | Implemented to repeat attacks only while the native `BlockSelectDown` input is held, using the core GameModeAttackInternal ABI, target HitResult, range/delay limits, and chat/container UI blocking. | Pending consolidated compile and in-game validation. Confirm `BlockSelectDown` maps to the touch/mouse attack control on the target build and verify HitResult freshness. |
| TriggerBot | Implemented as a crosshair-player check using the stored HitResult, player/invisibility filters, a configurable range/delay, and the same GameModeAttackInternal ABI already used by the core hook. | Pending consolidated compile and in-game validation. The HitResultGetEntity ABI and stored hit-result freshness must be verified on the target binary; game-mode context is learned from native action events. |
| WTap | Implemented from AttackEvent plus the verified MoveInputState SprintDown flag; releases the raw sprint request for a configurable 1–4 local ticks after a player attack. | Pending consolidated compile and in-game validation. Confirm sprint release/reacquisition behavior on touch controls and when AutoSprint is enabled. |
| KillAura | Implemented as a nearest-visible-player selector using nearby actor enumeration, player/invisibility checks, sampled solid-block line-of-sight, range/delay settings, and the GameModeAttackInternal path. | Pending consolidated compile and in-game validation. Confirm attack ABI, game-mode lifetime, and line-of-sight sampling against the target binary. The game-mode context is captured from native action events. |
| AutoTool | Block action events exist. | Verify selected-slot mutation and item/tool effectiveness APIs. |
| AntiKnockback | Actor hurt time is exposed, but that alone is not a velocity API. | Verify motion/velocity component layout and server-authoritative behavior. |
| FastPlace | Item-use actions are observable. | Verify the client-side placement cooldown path and avoid unsafe packet spam. |
| AutoTotem | Inventory offsets expose some item-stack fields; offhand getter signature exists. | Verify inventory iteration, item identifiers, and offhand swap ABI before modifying slots. |
| Item ESP | Existing world actor and render infrastructure exists. | Verify item-actor classification and item-stack extraction before drawing markers. |
| Player ESP | Existing Hitbox module already fetches nearby actors and renders player/entity boxes and optional tracers. | Already covered by Hitbox settings; avoid duplicating renderer hooks. |
| Pearl Cooldown | No verified pearl launch/throw event or server cooldown source was found. | Verify local throw detection and reset semantics; server cooldowns may be plugin-specific. |

## Quality requirements

- Do not register a toggle until its behavior is implemented.
- Keep each hack independent from Aim Assist and from other modules.
- Validate pointers, finite values, and actor lifetime before using game memory.
- Unsubscribe listeners and remove hooks during teardown.
- Restore any modified player/input state when a module is disabled or the player changes.
- No anti-cheat evasion or ban-avoidance claims.
- Keep the requested batch workflow: no build/compile until the user asks for the consolidated build and audit.


## Static hardening follow-up
- Added actor-list capacity-pointer validation to Melee Aimbot and Projectile Aimbot, matching the guard already present in KillAura. This is a source-level hardening change only; it has not been compiled or runtime-tested.


## Follow-up hardening — Aim Assist actor-list bounds

- Aim Assist now validates the native actor-list `capacity` pointer and rejects `end > capacity` before iterating, matching the bounds checks already present in Melee Aimbot, Projectile Aimbot, and KillAura.
- This is defensive pointer-range validation only; it does not establish that the target-build native ABI or returned storage lifetime is correct.
- No compile or runtime test was performed. The four actor scanners still require validation on Minecraft Bedrock 1.26.62.1.


## Rotation arbitration follow-up

- Bow Aimbot and Projectile Aimbot now use deterministic mutual exclusion: Bow Aimbot takes priority if both toggles are enabled, preventing both modules from writing competing rotations in the same tick.
- This only resolves the two projectile modules' rotation conflict. It does not validate projectile physics, target selection, or the native rotation setter ABI.
- No compile or runtime test was performed.


## ModuleRegistry formatting correction

- Fixed an escaped-newline insertion in `ModuleRegistry::initialize()` so the enabled-module initialization loop is actual C++ source rather than text embedded in a line comment.
- Verified the corrected source contains no literal `\\n` sequences in that file. This was a source inspection and GitHub commit only; no compilation was run.
