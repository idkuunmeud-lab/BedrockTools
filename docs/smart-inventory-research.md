# Smart Inventory implementation notes

Target: Minecraft Bedrock Android 1.26.71.1, ARM64, LeviLauncher.

## Required behavior

- Configure each of the nine hotbar slots independently.
- When an enabled hotbar stack reaches zero, locate a compatible stack in the player's main inventory.
- Refill the original hotbar slot without requiring the inventory screen to be open.
- Leave the slot empty when no compatible source stack exists.
- Never change local stack counts optimistically; inventory changes must be accepted and synchronized by the game/server.

## Reference-pack findings

The two user-provided packs are authorized references for this implementation.

### Utility Inventory v1.0.2

Relevant files:
- `ui/utility_inventory/bindings.json`: defines `hotbar_items` and `inventory_items` collection panels, with nine ordinary hotbar indices (0-8) and main-inventory indices (0-26).
- `ui/utility_inventory/features.json`: uses those collections for quick-item selection, totem selection, and armor swapping.
- `ui/utility_inventory/common.json`: shared slot-input and UI interaction patterns.
- `ui/inventory_screen.json` and `ui/hud_screen.json`: screen integration points.

The pack's controls are UI-driven. Its bindings expose item data to controls; they do not provide a background inventory monitor.

### Quick Container v1.1.0

Relevant files:
- `ui/quick_container/data_bindings.json`: binds container, hotbar, and inventory item collections.
- `ui/quick_container/button_mapping.json`: maps user input to native container actions.
- `ui/quick_container/move_item_column.json`: builds collection-based move controls.
- `ui/inventory_screen.json` and `ui/inventory_screen_pocket.json`: insert the quick-container controls into inventory screens.

The action names confirmed in the pack include:
- `button.container_auto_place`
- `button.container_auto_place_one`
- `button.container_take_half_place_one`
- `button.drop_all`
- `button.drop_one`
- `button.container_auto_destroy`

These mappings are invoked through inventory-screen controls. They are useful references for action semantics, but are not callable background APIs by themselves.

## Existing BedrockTools integration points

- `LocalPlayerPreTickEvent` is available for per-tick observation before the player tick.
- `LocalPlayerTickEvent` is already used by Pot Counter.
- `InventoryAccess` currently scans the player's inventory and offhand to count item identifiers. It does not expose a hotbar-slot lookup or move operation.
- `QuickLootModule` resolves `ContainerScreenControllerHandleAutoPlace`, but that function requires an active container-screen controller and therefore cannot satisfy closed-inventory refill.
- Module settings persist through each module's `loadConfig` / `saveConfig`; the mod-menu supports toggle controls through `ConfigSchemaBuilder`.

## Implemented source work

- Added nine independent hotbar-slot toggles in the module settings.
- Added a 36-slot inventory snapshot, including stack identity, count, auxiliary value, and the native 24-byte ItemStackNetIdVariant.
- Added depletion tracking, matching against main-inventory slots 9-35, a short settle delay, and bounded retry/de-duplication.
- Added a HUD-mode native request path. It builds a Place transfer action using the native action vtable captured from real Take/Place actions, registers the player's Inventory container, ends the request, and calls the native batch sender.
- The code does not decrement or rewrite local stack counts. The native manager owns prediction, packet submission, and response reconciliation.

## Exact 1.26.71.1 ARM64 resolution

The uploaded Minecraft 1.26.71.1 ARM64 library was disassembled and the following client manager functions were identified and given unique 44-48 byte signatures in `Signatures.cpp`:

- `ItemStackNetManagerClient::_beginRequest`
- `ItemStackNetManagerClient::_endRequest`
- `ItemStackNetManagerClient::addContainerToRequest`
- `ItemStackNetManagerClient::addRequestAction`
- `ItemStackNetManagerClient::trySendBatch`

The function patterns each matched exactly once in the target library. The manager instance is located by its player reference and verified object/vtable layout. The action vtable is captured by hooking `addRequestAction`, avoiding reliance on stripped dynamic symbols. The manager's `mRequest`, `mRequestBatch`, and response-state offsets were cross-checked against the generated SDK layout.

The request uses `ItemStackRequestScreen::Hud = 1`, `CombinedHotbarAndInventoryContainer = 35` (native enum value in the uploaded 1.26.71.1 binary), source/destination slot indices, and the 24-byte network-ID variants copied from the live stacks. The target and source are re-read every tick before submission; the manager performs the authoritative send and synchronization.

## Remaining validation

The ARM64 module compiles and packages successfully. Runtime behavior is not yet verified on-device. The remaining checks are manager discovery, first Take/Place vtable capture, server acceptance of the HUD request, and response reconciliation. Test inventory-open and inventory-closed cases, partial stacks, no replacement, death/respawn, world changes, and multiplayer rejection before treating the feature as production-ready.

## Safety invariant

Never mutate local ItemStack counts to simulate a refill. Only the native request manager may submit the transfer and reconcile the authoritative response. If manager discovery, the action vtable, or any required native function is unavailable, the module skips the transfer rather than sending a malformed request.


## Protocol cross-check (1.26.71)

The official Bedrock protocol reference lists 1.26.71 as protocol 2259 with no packet changes from 1.26.70. Packet 147 is ItemStackRequestPacket. The wire-level CombinedHotbarAndInventoryContainer enum is **12**, not 35. Slot descriptors serialize a full container name, slot index, and ItemStackNetIdVariant. The native SDK enum value must not be substituted for the wire enum without confirming the serializer mapping.

References:
- https://mojang.github.io/bedrock-protocol-docs/changelog/
- https://mojang.github.io/bedrock-protocol-docs/1.26.70/packets/item-stack-request-packet/

Current source work adds a nine-slot settings panel and a read-only 36-slot snapshot path. The module detects depleted configured slots and records a matching main-inventory source slot. It does not yet submit transfer requests.


## Native request object layout cross-check

LeviLamina's generated Bedrock client SDK documentation exposes the native type layouts:

- `ItemStackRequestPacketPayload::mRequests` is a 24-byte `std::vector<ItemStackRequestPacketData::RequestData>`.
- `RequestData` contains a 16-byte polymorphic `ItemStackRequestId`, a 24-byte action vector, a 24-byte string-filter vector, and a 4-byte text-filter origin.
- `TypedClientNetId` has a vptr and a raw ID member; request IDs must be initialized as native objects, not written as a bare integer.
- `ItemStackRequestSlotInfo` contains a 12-byte `FullContainerName`, a slot byte, and a 24-byte `ItemStackNetIdVariant`.
- `FullContainerName` contains the container enum and an optional 32-bit dynamic ID.
- `ItemStackNetIdVariant` is a 24-byte variant of server net ID, client request ID, and legacy request ID. Its default constructor selects server net ID zero.
- `TakeActionData` contains amount, source slot info, and destination slot info; its cereal representation uses the same fields.
- `ItemStackRequestActionTake` is a polymorphic native action class with amount/source/destination fields.
- `PlayerAuthInputPacketPayload` also carries an optional `ItemStackRequestData` pointer and exposes the `PerformItemStackRequest` input flag (enum value 36).

These layouts narrow the native construction problem substantially. They do not by themselves provide a safe constructor path for the polymorphic request ID/action objects, a verified client manager pointer, or the target build's exact ABI offsets. No experimental request is sent until those are resolved.

The native `TypedClientNetId<T, int>` template has a virtual destructor and stores `mRawId`; on ARM64 this places the vptr at offset 0 and the 32-bit raw ID at offset 8, matching the 16-byte typed storage reported for `ItemStackRequestId`. The request ID must still use the game's template vtable and monotonic ID source; writing the raw integer alone is insufficient.


## Client-side request manager API

The generated native client SDK exposes a direct request lifecycle on `ItemStackNetManagerClient`:

- `getRequestId()`
- `_beginRequest(ItemStackRequestScreen)`
- `addRequestAction(std::unique_ptr<ItemStackRequestAction>)`
- `_endTakeRequest()`
- `addContainerToRequest(requestId, container)`
- `cacheHistoricPrediction(container, requestId, slot, item)`
- `cacheZeroedOutItem(container, requestId, slot, item)`
- `trySendBatch()`
- `handleItemStackResponse(responses)`

The manager owns the pending request and response-prediction state. This is the correct path to reuse rather than constructing packet 147 independently. The manager's owning pointer/location in the target client's object graph is not yet mapped for the 1.26.71.1 binary; the sparse-container listener stores a reference to it, and the manager owns persistent player predictive-container records. That pointer resolution and the native Take-action construction remain the next reverse-engineering targets.


The native request scope explicitly distinguishes `ItemStackRequestScreen::Top = 0` and `ItemStackRequestScreen::Hud = 1`. This confirms the client manager has a HUD request mode separate from the inventory/top screen, so the supported client request pipeline is not inherently limited to an open inventory UI. The remaining work is resolving the manager instance and invoking its request lifecycle safely from the tick module, then validating that the player-owned predictive container is available in HUD mode.
