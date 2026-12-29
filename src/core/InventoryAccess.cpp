#include "InventoryAccess.hpp"

#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/offsets/Inventory.hpp>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <dlfcn.h>
#include <cstring>
#include <string>

namespace bedrocktools::core {
namespace {
using namespace bedrocktools::sdk::offsets::Inventory;
using GetInventoryFn = const void* (*)(const void*);
GetInventoryFn getInventory = nullptr;

bool isReadableRange(const void* address, std::size_t length) {
    if (!address || length == 0) return false;
    const auto start = reinterpret_cast<std::uintptr_t>(address);
    if (start > UINTPTR_MAX - length) return false;
    const auto end = start + length;
    FILE* maps = std::fopen("/proc/self/maps", "r");
    if (!maps) return false;
    char line[1024];
    bool readable = false;
    while (std::fgets(line, sizeof(line), maps)) {
        unsigned long mapStart = 0;
        unsigned long mapEnd = 0;
        char permissions[5]{};
        if (std::sscanf(line, "%lx-%lx %4s", &mapStart, &mapEnd, permissions) != 3) continue;
        if (permissions[0] == 'r' && start >= mapStart && end <= mapEnd) {
            readable = true;
            break;
        }
    }
    std::fclose(maps);
    return readable;
}

template<class T>
T read(const void* object, std::size_t offset) {
    return *reinterpret_cast<const T*>(static_cast<const std::byte*>(object) + offset);
}

bool inventorySlots(const void* player, std::uintptr_t& begin, std::size_t& size) {
    begin = 0;
    size = 0;
    if (!player) return false;
    const void* inventory = InventoryAccess::get().container(
        reinterpret_cast<const sdk::Player*>(player));
    if (!inventory || !isReadableRange(inventory, FillingContainerItems + sizeof(void*) * 2)) return false;
    begin = read<std::uintptr_t>(inventory, FillingContainerItems);
    const auto end = read<std::uintptr_t>(inventory, FillingContainerItems + sizeof(void*));
    if (!begin && !end) return true;
    if (!begin || end < begin || begin % alignof(void*) != 0) return false;
    const auto bytes = end - begin;
    if (bytes % ItemStackSize != 0) return false;
    size = bytes / ItemStackSize;
    return size <= 64 && isReadableRange(reinterpret_cast<const void*>(begin), bytes);
}

std::string stackIdentifier(const void* stack) {
    if (!stack || !read<std::uint8_t>(stack, ItemStackValid) ||
        read<std::uint8_t>(stack, ItemStackCount) == 0) return {};

    using GetRawNameIdFn = std::string (*)(const void*);
    static GetRawNameIdFn getRawNameId = nullptr;
    if (!getRawNameId) {
        const auto address = memory::resolve(memory::SignatureId::ItemStackBaseGetRawNameId);
        if (address) getRawNameId = reinterpret_cast<GetRawNameIdFn>(address);
    }
    if (getRawNameId) {
        auto identifier = getRawNameId(stack);
        if (!identifier.empty() && identifier.size() <= 128) return identifier;
    }

    const void* counter = read<const void*>(stack, ItemStackItemCounter);
    if (!counter || !isReadableRange(counter, sizeof(void*))) return {};
    const void* item = read<const void*>(counter, 0);
    if (!item || !isReadableRange(item, sizeof(void*))) return {};
    const auto address = memory::resolve(memory::SignatureId::ItemGetDescriptionId);
    if (!address) return {};
    using GetDescriptionIdFn = const std::string& (*)(const void*);
    const auto& identifier = reinterpret_cast<GetDescriptionIdFn>(address)(item);
    return identifier.size() <= 128 ? identifier : std::string{};
}
}

const void* InventoryAccess::container(const sdk::Player* player) const {
    if (!player) return nullptr;
    if (getInventory) return getInventory(player);
    if (!isReadableRange(player, PlayerInventory + sizeof(void*))) return nullptr;
    const void* proxy = read<const void*>(player, PlayerInventory);
    if (!proxy || !isReadableRange(proxy, PlayerInventoryContainer + sizeof(void*))) return nullptr;
    return read<const void*>(proxy, PlayerInventoryContainer);
}

InventoryAccess& InventoryAccess::get() {
    static InventoryAccess access;
    return access;
}

void InventoryAccess::initialize() {
    if (!getInventory) {
        void* library = dlopen("libminecraftpe.so", RTLD_NOW | RTLD_NOLOAD);
        if (library) {
            getInventory = reinterpret_cast<GetInventoryFn>(
                dlsym(library, "_ZNK6Player12getInventoryEv"));
        }
        if (!getInventory) {
            getInventory = reinterpret_cast<GetInventoryFn>(
                dlsym(RTLD_DEFAULT, "_ZNK6Player12getInventoryEv"));
        }
    }
    m_getOffhandSlot = reinterpret_cast<GetOffhandSlotFn>(
        memory::resolve(memory::SignatureId::ActorGetOffhandSlot));
}

bool InventoryAccess::snapshot(
    const sdk::Player* player,
    std::array<InventorySlotSnapshot, PlayerSlotCount>& slots) const {
    for (auto& slot : slots) slot = {};
    std::uintptr_t begin = 0;
    std::size_t size = 0;
    if (!inventorySlots(player, begin, size) || !begin || size < PlayerSlotCount) return false;

    for (std::size_t index = 0; index < PlayerSlotCount; ++index) {
        const void* stack = reinterpret_cast<const void*>(begin + index * ItemStackSize);
        std::memcpy(slots[index].netIdVariant.data(),
                    static_cast<const std::byte*>(stack) + ItemStackNetIdVariant,
                    ItemStackNetIdVariantSize);
        slots[index].auxValue = read<std::int16_t>(stack, ItemStackAuxValue);
        const auto count = read<std::uint8_t>(stack, ItemStackCount);
        if (!read<std::uint8_t>(stack, ItemStackValid) || count == 0) continue;
        slots[index].identifier = stackIdentifier(stack);
        slots[index].count = slots[index].identifier.empty() ? 0 : count;
    }
    return true;
}

bool InventoryAccess::offhandSnapshot(const sdk::Player* player, InventorySlotSnapshot& slot) const {
    slot = {};
    if (!player || !m_getOffhandSlot) return false;
    const void* stack = m_getOffhandSlot(player);
    if (!stack || !isReadableRange(stack, ItemStackSize)) return false;

    std::memcpy(slot.netIdVariant.data(),
                static_cast<const std::byte*>(stack) + ItemStackNetIdVariant,
                ItemStackNetIdVariantSize);
    slot.auxValue = read<std::int16_t>(stack, ItemStackAuxValue);
    const auto count = read<std::uint8_t>(stack, ItemStackCount);
    const bool valid = read<std::uint8_t>(stack, ItemStackValid) != 0;
    if (!valid) return count == 0;
    if (count == 0) return true;

    slot.identifier = stackIdentifier(stack);
    if (slot.identifier.empty()) {
        slot = {};
        return false;
    }
    slot.count = count;
    return true;
}

int InventoryAccess::countItems(const sdk::Player* player, std::string_view identifierPart) const {
    if (!player) return 0;
    std::uintptr_t begin = 0;
    std::size_t size = 0;
    int total = 0;
    const bool valid = inventorySlots(player, begin, size);
    if (valid) {
        for (std::size_t slot = 0; slot < size; ++slot) {
            total += countStack(reinterpret_cast<const void*>(begin + slot * ItemStackSize), identifierPart);
        }
    }
    const void* offhand = m_getOffhandSlot ? m_getOffhandSlot(player) : nullptr;
    const auto offhandAddress = reinterpret_cast<std::uintptr_t>(offhand);
    const bool alreadyCounted = valid && begin && offhandAddress >= begin &&
        offhandAddress - begin < size * ItemStackSize && (offhandAddress - begin) % ItemStackSize == 0;
    if (!alreadyCounted) total += countStack(offhand, identifierPart);
    return total;
}

int InventoryAccess::countStack(const void* stack, std::string_view identifierPart) const {
    if (!stack || identifierPart.empty() || !read<std::uint8_t>(stack, ItemStackValid)) return 0;
    const auto count = read<std::uint8_t>(stack, ItemStackCount);
    if (count == 0) return 0;
    const auto identifier = stackIdentifier(stack);
    return identifier.find(identifierPart) != std::string::npos ? count : 0;
}

}
