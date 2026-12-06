# AetherPvP — API research notes (Batch 3)

Date: 2026-12-07  
Target reported by user: Minecraft Bedrock Android 1.26.62.1  
Code branch reviewed: `aetherpvp/planned-hacks-batch-2`

## Evidence baseline

The user-provided `BedrockTools-main.zip` was inspected as a source snapshot, not treated as the current AetherPvP branch.

- Archive SHA-256: `ac3babdeee787f580422e177e575c548a783c41dd9353cddf70e26402fd3b647`
- Extracted regular files: 217
- The archive is the repository's `main` snapshot. The current work branch is `aetherpvp/planned-hacks-batch-2`.
- `levimod.json` declares the compatibility pattern `1.26.6X.X`; this is a declared compatibility range, not proof of runtime behavior on 1.26.62.1.
- SDK header version: `1.5.12`.

## Uploaded target-binary inspection — important version discrepancy

The user uploaded `libminecraftpe.so`. Direct ELF inspection produced:

- File size: 342,231,392 bytes.
- SHA-256: `3c24bf3a20471be41449f1e5cd9354c657995468e412d1631d9828b3f3824892`.
- ELF64, little-endian, AArch64 shared object.
- Android API target: 26.
- Built by Android NDK r28c.
- Build ID: `e96ddd68541814923c35460f8b99f27a66c51232`.
- The binary is stripped, but its dynamic symbol table contains 91,693 entries.
- A printable embedded build/version string is `1.26.66.01_RC0`.

**Important:** the embedded `1.26.66.01_RC0` string does not match the user's previously reported installed version `1.26.62.1`. It is strong evidence that this library may be from a different game build, but the string alone does not prove which installed package it came from. Do not label this as the verified 1.26.62.1 target until the user confirms the source/version or supplies the matching library.

### Component names confirmed in the uploaded binary

The binary's strings include EnTT type metadata markers for:

- `StateVectorComponent`
- `MoveInputComponent` and `RawMoveInputComponent`
- `ActorEquipmentComponent`
- `MobEffectsComponent`
- `HitResultComponent`
- `ItemActorFlagComponent`
- `LocalPlayerComponent`

The file also contains many system/template strings referencing these component types, including strict ticking-system declarations and EnTT storage instantiations. This confirms that these named component types exist in this particular binary.

**What this does not prove:** the strings do not establish component byte sizes, member offsets, type hashes, registry ownership/lifetime, or callable native function addresses. The relevant gameplay C++ names are not exposed as ordinary demangled dynamic symbols in the stripped symbol table. No component layout should be hard-coded from strings alone.

## Important discovery: entity components are already accessible

The project already has an EnTT-backed component-access path:

- `include/bedrocktools/sdk/offsets/World.hpp` declares `Actor::mEntityContext = 0x8` and `Actor::mStateVectorComponent = 0x228`.
- `include/bedrocktools/sdk/world/Actor.hpp` exposes `Actor::entityContext()` and reads the position vector at byte offset `0x0` from the state-vector component.
- `src/core/input/MoveInput.hpp` defines an `EntityContext` wrapper with `tryGetComponent<T>()`, backed by `entt::basic_registry<BedrockEntityId>`.
- Existing code already uses this pattern for `MoveInputComponent`, `ActorEquipmentComponent`, and `MobEffectsComponent` in movement and HUD paths.

This means future component research should reuse the existing registry wrapper rather than introducing another ECS implementation.

### Component-layout caveat

The Bedrock Native Modding Wiki explains that Bedrock entity components are stored in EnTT and that the declaration, size, and type hash must match the game binary. It also notes that the component model and EnTT configuration vary by Minecraft version. Its examples show `tryGetComponent<StateVectorComponent>()` and an `OnGroundFlagComponent` query for modern Bedrock, but the examples are not a verified Android ABI.

Reference: https://bedrock-native-modding.github.io/wiki/entities/entt.html

## AntiKnockback / velocity — promising candidate, not verified

Current project facts:

- `Actor::stateVectorComponent()` returns the component pointer.
- `Actor::position()` reads a `Vec3` at component offset `0x0`.
- There is no first-party `Actor::velocity()` accessor or documented setter in the SDK headers reviewed.

External client SDK references independently declare a state-vector shape equivalent to:

```cpp
struct StateVectorComponent {
    Vec3 pos;
    Vec3 posOld;
    Vec3 velocity;
};
```

One reference has a total size assertion of `0x24`. If each `Vec3` is 12 bytes and this same layout is present in the target binary, velocity would begin at component offset `0x18`.

References:
- https://github.com/flarialmc/dll-oss/blob/40ad1870efd021138241192894cfbfacef1aefa5/src/SDK/Client/Actor/Components/StateVectorComponent.hpp
- https://github.com/LatiteClient/Latite/blob/0c32cbe035b3f4432e51cddadd2ae5a289bc7f89/src/mc/common/entity/component/StateVectorComponent.h

**Gate:** do not hard-code `+0x18` into Aether yet. The uploaded binary confirms the component's name, not its layout. The external references are from other client codebases and do not prove the uploaded Android build's layout. First confirm the target component's EnTT type metadata, size, member accesses, and lifetime. A read-only velocity accessor should be validated before considering any state modification. No AntiKnockback module was added.

## AutoTotem — item detection exists; safe swap path is missing

Current project facts:

- The inventory reader can identify item descriptions and count matching items.
- The offhand getter supplies a pointer used for reading; its local function type is `const void* (*)(const void*)`.
- No verified setter or swap operation for the offhand slot was found in the reviewed SDK.

**Gate:** find the target-build inventory transaction / equipment mutation path and establish ownership, lifetime, and server synchronization before implementing any item movement. Do not cast the read-only offhand pointer and write through it. No AutoTotem module was added.

## FastPlace — action observation exists; placement timing control is not established

Current project facts:

- `GameHooks.cpp` observes `GameModeUseItem` and `GameModeUseItemOn` / SurvivalMode variants.
- The detours call the original function first and publish an event when the native result indicates a successful action.
- The event reports that an item-use or block-use action occurred; it does not expose a verified placement cooldown field or safe cooldown setter.

**Gate:** locate the actual client-side placement delay/state and confirm it is a legitimate local mechanic rather than an assumption based on the observation event. No FastPlace module was added.

## Item ESP — external type lead; client integration missing

An external Bedrock Dedicated Server header describes an `ItemActor` subclass with `getItemStack()` and `tryGetFromEntity(EntityContext&, bool)`. This helps identify the conceptual game-side type, but it is a server SDK and cannot be treated as an Android client ABI.

Reference: https://github.com/dreamguxiang/BETweaker/blob/20760c3788f4d3d71ddbc1ad10ba010a75ec501a/SDK/include/llapi/mc/ItemActor.hpp

The uploaded binary contains `ItemActorFlagComponent` metadata and item-actor packet/type strings. That is a useful lead, but it does not establish the client-side item stack accessor, component layout, actor category mapping, or safe renderer integration.

**Gate:** identify the client-side item-actor component/type, safe item-stack accessor, actor lifetime rules, and a renderer path compatible with the existing ESP/render infrastructure. Do not assume a server-side class layout is reusable in the Android client. No Item ESP module was added.

## What this pass changed

- Inspected the user-uploaded native library directly.
- Added the binary identity, build ID, version-string discrepancy, and confirmed component-name evidence to this document.
- No C++ module or placeholder was added.
- No guessed component layout or native signature was added to production code.
- No compilation or runtime testing was performed.
- The existing draft PR remains unmerged and is not a tested release.

## Next target-binary evidence needed

The uploaded library does not yet qualify as the confirmed 1.26.62.1 target because it contains the embedded version string `1.26.66.01_RC0`. First verify whether the file was extracted from the installed stable app or from another/preview package. If the installed game truly reports 1.26.62.1, provide the library exported from that exact installed package.

After the version is reconciled, the next technical task is to recover and validate component metadata/layouts and member accesses against the matching binary. The strings alone are not sufficient to approve offsets or state writes.


## Follow-up audit — EnTT dependency and Freecam component access

### EnTT dependency lock

- `xmake.lua` declares `add_requires("entt")` and defines `ENTT_PACKED_PAGE=128` plus `ENTT_SPARSE_PAGE=2048`.
- The branch's `xmake-requires.lock` currently resolves EnTT to package version `v3.16.0`. The lock records the Xmake package repository snapshot at commit `d3c2d28d747b3325e2b0df9f0ee6b92a379c72dd`. This makes the dependency resolution reproducible; it does not establish compatibility with Bedrock's modified EnTT build.
- The Bedrock Native Modding EnTT guide currently lists commit `fe8d7d78c4823e8a66a050bf86f5c6318cf76ce7` for Bedrock 1.21.90+ (no matching release tag in its table). It also explains that the entity traits, component-storage traits, and storage type configuration must match the game's EnTT configuration.
- The reviewed `include/bedrocktools/sdk/input/MoveInput.hpp` defines `entt_traits<EntityId>` and its sparse page size, but that header does not itself define component-storage or storage-type specializations. A branch-wide search for such specializations and a direct comparison against the exact target binary are still required before changing the dependency.
- **Decision:** do not replace EnTT v3.16.0 or add guessed trait specializations yet. The uploaded library's embedded `1.26.66.01_RC0` string still does not match the previously reported installed `1.26.62.1`; the exact target binary must be reconciled before approving any ABI-specific EnTT configuration.

Reference: https://bedrock-native-modding.github.io/wiki/entities/entt.html

### Freecam EnTT-access cleanup

- Commit `261ce9980c246bc4e4a38bb375804ae84395d951` changes `src/modules/visual/freelook.cpp`.
- Removed the module-local raw EnTT bucket/node traversal, including the hard-coded component hash `0x018b1887` and internal node/page arithmetic.
- Freecam now uses the existing `sdk::moveInputComponent(player)` accessor and the named `mCameraOrientation` and `mFlagValues.value` members when saving/restoring its camera-input state.
- Post-write source check confirmed that the raw hash, bucket/node traversal, and local `InputComponent` scanner are absent; the SDK accessor and named fields are present.
- This removes a duplicate implementation of component lookup. It does **not** prove that the project's EnTT version/configuration or the SDK component ABI matches the target Minecraft binary.
- No compilation or runtime test was performed, in keeping with the batch workflow.


### Freecam session-transition hardening

- Commit `f787e1216276d407981b31abef8c3f012955dfce` hardens cleanup when the local player or world context changes.
- `synchronizePlayer()` no longer attempts to restore processed input by dereferencing the cached previous-player pointer after detecting a transition. The old actor may already have been destroyed.
- `discardSession()` now restores saved movement flags only when the supplied player pointer is the same as the session player and `samePlayer()` confirms the recorded level and dimension still match. If the context changed, it discards the cached session rather than writing stale state into a potentially recycled actor.
- This is a defensive source-level change. It intentionally prioritizes avoiding stale-pointer access over restoring state to an actor that is no longer the current player.
- No compilation or runtime test was performed.


### Freecam non-finite camera-state guards

- Commit `529914e73ce460dadb055766c20f4048cadf62e2` adds finite-value checks around Freecam movement and camera transforms.
- Non-finite analog input components are treated as neutral input; non-finite yaw falls back to a neutral heading; invalid elapsed-time values fall back to the normal tick estimate.
- Camera base/offset values and the next calculated offset are checked before updating state. The renderer camera position is written only when the resulting position is finite.
- This reduces the chance that a corrupted or uninitialized float propagates into the renderer transform. It does not validate the native renderer or EnTT ABI.
- No compilation or runtime test was performed.


## Client Hit Registration — source-only implementation

- Added `ClientHitFeedbackModule` to show a short-lived `PREDICTED HIT` overlay when the existing `AttackEvent` contains a non-null target.
- The module subscribes to the existing event bus, stores only a timestamp (not an actor pointer), and draws a local HUD label for a configurable duration.
- Registered it in `ModuleRegistry` and exposed it through the AetherPvP feature hub.
- This is explicitly client-side prediction/feedback. `AttackEvent` is published before the original GameMode attack call, and neither that event nor this overlay proves that the server accepted damage.
- No new game hooks, offsets, packet writes, or component layouts were introduced.
- Static source review only; no compile or runtime test was performed.

## Fast XP — implementation gate

- The current SDK/event inventory does not expose a verified XP-orb actor accessor, local-player experience accessor, or server-confirmed XP pickup event.
- Vanilla Bedrock handles XP-orb collection through game-side entity/player interaction; a client-only overlay cannot award server XP or force a server pickup.
- Do not add a fake XP multiplier, guessed experience offset, or packet-spoofing implementation.
- A legitimate client-side feature can be added after the user clarifies whether “Fast XP” means faster local pickup feedback, XP-orb tracking/visualization, or a single-player-only XP display.


### Fast XP follow-up — item-use event payload

- The GameModeUseItem and SurvivalModeUseItem detours receive an opaque second argument. The previous GameModeActionEvent discarded it, so subscribers could not inspect the item-use argument.
- Added itemArgument to GameModeActionEvent as an opaque pointer and forwarded it for UseItem, successful UseItemAsAttack, and UseItemOn notifications.
- InventoryAccess already contains a description-ID lookup path for inventory stacks, but its offsets and assumptions are version-specific. Do not pass itemArgument into that helper until the native argument type and the matching Minecraft build have been verified.
- The pointer is documented as valid only during synchronous event dispatch. Subscribers must not retain it or dereference it until the native argument's exact type/layout and lifetime are confirmed for the target build.
- This is an observation/API-enablement change only. It does not accelerate XP-bottle use, alter cooldowns, increase pickup radius, award XP, or bypass server authority.
- Still required before a real Fast XP module: verify the native argument type and exact target build, identify XP bottles safely, locate an XP-orb actor/pickup event, and distinguish predicted local changes from server-confirmed experience.
- Source-only update; compilation and runtime validation intentionally deferred until the batch is declared ready.


### Fast XP identifier research

- The Bedrock non-mob runtime-identifier reference lists `minecraft:xp_bottle` as the thrown projectile and `minecraft:xp_orb` as a distinct entity. It describes XP-orb absorption as automatic on player contact. This reference is explicitly last updated for Bedrock 1.19.10, so it is a naming lead only—not a current native ABI or layout source: https://github.com/MCNeteaseDevs/modsdk_mcp_server/blob/main/bedrock-wiki-wiki/docs/entities/non-mob-runtime-identifiers.md
- A Bedrock 26.62 item reference identifies the inventory item as `minecraft:experience_bottle`, distinct from the projectile runtime identifier: https://progameinfo.com/wiki/minecraft/bottle-o-enchanting
- Keep the inventory item identifier, projectile runtime identifier, and XP-orb runtime identifier separate. None of these strings proves a C++ class layout, vtable index, actor-type enum value, or stable memory offset in the installed Android build.
- This narrows the semantic names for future inspection but does not yet establish a safe implementation for faster XP collection or bottle use.

## Follow-up audit — combat module GameMode cache cleanup

- Static review found that TriggerBot and AutoClicker both subscribed to GameModeActionEvent and cached event.gameMode even while their modules were disabled.
- Their disable handlers also left the cached GameMode, player, level, and dimension pointers populated. This could leave stale context available after a world/session transition or later re-enable.
- Both modules now update the cached GameMode only while enabled and only for non-null pointers at or above the project's existing low-address guard threshold.
- Both disable handlers now clear the cached GameMode and player/world context along with their attack timers/state.
- KillAura already gated its GameMode event callback on enabled and cleared its GameMode pointer on disable; this follow-up makes TriggerBot and AutoClicker consistent with that pattern.
- Source changes were pushed to the current draft branch and re-fetched to verify the exact updated contents.
- No compilation or runtime test was performed. The draft PR currently has no check runs on the new commits, so there is no CI result for these changes.
