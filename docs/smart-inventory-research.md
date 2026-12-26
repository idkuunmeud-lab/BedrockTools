# Smart Inventory

Target: Minecraft Bedrock Android 1.26.71.1 ARM64, LeviLauncher.

## Behavior

- Nine independently configurable hotbar slots.
- Track the item identity currently assigned to each enabled slot.
- When that stack becomes empty, find a matching stack in main inventory slots 9-35.
- Move the matching stack into the same hotbar slot while the inventory screen is closed.
- Leave the slot empty when no replacement exists.
- Never modify local ItemStack counts to simulate a transfer.

## Authorized UI references

The user supplied Utility Inventory v1.0.2 and Quick Container v1.1.0 with permission to reuse their code.

Utility Inventory provides hotbar/inventory collection bindings, slot controls, and quick-item UI patterns. Quick Container provides the native inventory button mappings, including `button.container_auto_place`, `button.container_auto_place_one`, and `button.container_take_half_place_one`. Those controls are screen-driven; they do not provide autonomous closed-inventory monitoring.

Aether implements its own per-slot settings through the module menu and uses the native request manager for closed-inventory transfers.

## Implemented module

- Nine per-slot toggles in Smart Inventory settings.
- Snapshot of all 36 player inventory slots, including item identifier, auxiliary value, count, and the 24-byte native ItemStackNetIdVariant.
- Depletion detection with a short settle delay, matching against main-inventory stacks, and bounded retries.
- A native HUD-mode ItemStackRequest lifecycle: begin request, register the player's Inventory container, add a Place action, end request, and flush the batch.
- Native manager response handling reconciles the authoritative inventory. The module does not decrement or rewrite local stack counts.

## Target-build reverse engineering

The uploaded 1.26.71.1 ARM64 library was inspected directly. Five function signatures were added and each matched exactly once in that binary:

- `ItemStackNetManagerClient::_beginRequest`
- `ItemStackNetManagerClient::_endRequest`
- `ItemStackNetManagerClient::addContainerToRequest`
- `ItemStackNetManagerClient::addRequestAction`
- `ItemStackNetManagerClient::trySendBatch`

The manager is located through the player-owned manager pointer and verified using its player reference, flags, vtable, and object layout. The `addRequestAction` method is hooked to capture the real `ItemStackRequestActionPlace` vtable; its vtable getter is not publicly exported in the target SDK.

The Place action is used because it transfers a specified amount directly from one slot to another. Its native object layout is 104 bytes: action type at offset 8, serialization flags at 16-17, amount at 18, source slot info at 24, and destination slot info at 64. Each slot info is 40 bytes and contains the full container name, slot index, and network-ID variant.

The player inventory is addressed as `CombinedHotbarAndInventoryContainer`. In the uploaded 1.26.71.1 binary its native enum value is **35**; this differs from older generated SDK documentation. The action uses HUD screen mode (`ItemStackRequestScreen::Hud = 1`) and the combined container's live network-ID variants.

## Build and validation status

The ARM64 module builds and packages successfully through the repository's Android build workflow. Runtime behavior has not yet been verified on a device. Remaining validation is limited to confirming manager discovery in a live world, capturing a Place vtable from a normal inventory move, server acceptance of the HUD request, and response reconciliation.

Test cases still required: inventory open/closed, full and partial source stacks, multiple matching stacks, no replacement, death/respawn, world changes, and multiplayer rejection.
