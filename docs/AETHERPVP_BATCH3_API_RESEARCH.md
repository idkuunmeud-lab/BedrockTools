# AetherPvP — API research notes (Batch 3)

Date: 2026-12-04  
Target reported by user: Minecraft Bedrock Android 1.26.62.1  
Code branch reviewed: `aetherpvp/planned-hacks-batch-2`

## Evidence baseline

The user-provided `BedrockTools-main.zip` was inspected as a source snapshot, not treated as the current AetherPvP branch.

- Archive SHA-256: `ac3babdeee787f580422e177e575c548a783c41dd9353cddf70e26402fd3b647`
- Extracted regular files: 217
- The archive is the repository's `main` snapshot. The current work branch is `aetherpvp/planned-hacks-batch-2`.
- `levimod.json` declares the compatibility pattern `1.26.6X.X`; this is a declared compatibility range, not proof of runtime behavior on 1.26.62.1.
- SDK header version: `1.5.12`.

## Important discovery: entity components are already accessible

The project already has an EnTT-backed component-access path:

- `include/bedrocktools/sdk/offsets/World.hpp` declares `Actor::mEntityContext = 0x8` and `Actor::mStateVectorComponent = 0x228`.
- `include/bedrocktools/sdk/world/Actor.hpp` exposes `Actor::entityContext()` and reads the position vector at byte offset `0x0` from the state-vector component.
- `src/core/input/MoveInput.hpp` defines an `EntityContext` wrapper with `tryGetComponent<T>()`, backed by `entt::basic_registry<BedrockEntityId>`.
- Existing code already uses this pattern for `MoveInputComponent`, `ActorEquipmentComponent`, and `MobEffectsComponent` in movement and HUD paths.

This means future component research should reuse the existing registry wrapper rather than introducing another ECS implementation.

### Component-layout caveat

The Bedrock Native Modding Wiki explains that Bedrock entity components are stored in EnTT and that the declaration, size, and type hash must match the game binary. It also notes that the component model and EnTT configuration vary by Minecraft version. Its examples show `tryGetComponent<StateVectorComponent>()` and an `OnGroundFlagComponent` query for modern Bedrock, but the examples are not a verified Android 1.26.62.1 ABI.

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

**Gate:** do not hard-code `+0x18` into Aether yet. These references are from other client codebases and do not prove the Android 1.26.62.1 layout. First confirm the target component's EnTT type metadata, size, member accesses, and lifetime. A read-only velocity accessor should be validated before considering any state modification. No AntiKnockback module was added.

## AutoTool — read path exists; selection path is missing

Current project facts:

- `InventoryAccess` traverses the player's inventory container and reads stack identifiers/counts.
- It uses `ActorGetOffhandSlot` as a read-only offhand-stack lookup.
- `PlayerGetCarriedItem` appears as a vtable slot in `Core.hpp`; current code uses it to retrieve the carried stack.
- The `ContainerScreenControllerSetSelectedSlot` and `GetSelectedSlotInfo` entries refer to container-screen UI selection, not a proven player hotbar mutation API.

**Gate:** identify the actual player hotbar selected-slot member or supported input/action path for the Android target, including the correct network synchronization behavior. Do not reuse a container-screen setter or import offsets from another platform/version. No AutoTool module was added.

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

**Gate:** identify the client-side item-actor component/type, safe item-stack accessor, actor lifetime rules, and a renderer path compatible with the existing ESP/render infrastructure. Do not assume a server-side class layout is reusable in the Android client. No Item ESP module was added.

## What this pass changed

- Added this research document only.
- No C++ module or placeholder was added.
- No source API was guessed into production code.
- No compilation or runtime testing was performed.
- The existing draft PR remains unmerged and is not a tested release.

## Next target-binary evidence needed

The decisive missing artifact is the exact `libminecraftpe.so` from the user's installed Minecraft Bedrock 1.26.62.1 build. With that binary, the candidate component metadata/layouts and native signatures can be compared against the actual target instead of borrowing offsets from Windows or older builds.
