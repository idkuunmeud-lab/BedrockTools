#include "InventoryRequestBridge.hpp"

#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/offsets/Inventory.hpp>
#include "core/memory/Hooks.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <limits>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace bedrocktools::core {
namespace {
using namespace bedrocktools::sdk::offsets::Inventory;

constexpr std::size_t ManagerPlayerOffset = 16;
constexpr std::size_t ManagerEnabledOffset = 8;
constexpr std::size_t ManagerClientOffset = 9;
constexpr std::size_t ManagerCurrentRequestHasCraftActionOffset = 64;

struct alignas(8) RawItemStackNetManagerClientLayout {
    std::array<std::uint8_t, 96> base{};
    std::uint8_t isHandlingResponse = 0;
    std::array<std::uint8_t, 7> requestPadding{};
    std::uintptr_t request = 0;
    std::uintptr_t requestBatch = 0;
    std::array<std::uint8_t, 24> requestScreen{};
};
static_assert(offsetof(RawItemStackNetManagerClientLayout, isHandlingResponse) == 96);
static_assert(offsetof(RawItemStackNetManagerClientLayout, request) == 104);
static_assert(sizeof(RawItemStackNetManagerClientLayout) == 144);

constexpr std::size_t ManagerHandlingResponseOffset =
    offsetof(RawItemStackNetManagerClientLayout, isHandlingResponse);
constexpr std::size_t ManagerRequestOffset =
    offsetof(RawItemStackNetManagerClientLayout, request);
constexpr std::size_t ManagerSize = sizeof(RawItemStackNetManagerClientLayout);
// Bedrock 1.26.70/26.71 protocol 2259 ContainerEnumName values.
constexpr std::uint8_t HotbarContainer = 28;
constexpr std::uint8_t InventoryContainer = 29;
constexpr std::uint8_t OffhandContainer = 34;
constexpr std::uint8_t ItemStackRequestActionPlaceType = 1;
constexpr std::uint8_t ItemStackRequestActionSwapType = 2;
constexpr std::uint8_t ItemStackRequestScreenHud = 1;

class ItemStackRequestAction {
public:
    virtual ~ItemStackRequestAction() = default;
};

// ItemStackRequestId is TypedClientNetId: a 16-byte polymorphic object
// (game vptr + 32-bit raw ID). Preserve the live game vptr when passing it
// by value to addContainerToRequest; a locally generated vtable is not ABI-safe.
struct NativeRequestId {
    virtual ~NativeRequestId() = default;
    std::uint32_t rawId = 0;
    std::uint32_t padding = 0;

    NativeRequestId() = default;
    NativeRequestId(const NativeRequestId& other) noexcept {
        std::memcpy(static_cast<void*>(this), static_cast<const void*>(&other), sizeof(*this));
    }
    NativeRequestId(NativeRequestId&& other) noexcept {
        std::memcpy(static_cast<void*>(this), static_cast<const void*>(&other), sizeof(*this));
    }
};
static_assert(sizeof(NativeRequestId) == 16);

struct alignas(8) RawSlotInfo {
    std::array<std::uint8_t, 12> fullContainerName{};
    std::uint8_t slot = 0;
    std::array<std::uint8_t, 3> padding{};
    std::array<std::uint8_t, 24> netIdVariant{};
};
static_assert(sizeof(RawSlotInfo) == 40);
static_assert(offsetof(RawSlotInfo, slot) == 12);
static_assert(offsetof(RawSlotInfo, netIdVariant) == 16);

// ItemStackRequestActionPlace and ItemStackRequestActionSwap share this
// ItemStackRequestActionTransferBase layout. vtable is always captured from
// a real game action; actionType and transfer fields are populated separately.
struct alignas(8) RawPlaceAction {
    void** vtable = nullptr;
    std::uint8_t actionType = ItemStackRequestActionPlaceType;
    std::array<std::uint8_t, 7> basePadding{};
    std::uint8_t destinationSerialized = 1;
    std::uint8_t amountSerialized = 1;
    std::uint8_t amount = 0;
    std::array<std::uint8_t, 5> transferPadding{};
    RawSlotInfo source{};
    RawSlotInfo destination{};
};
static_assert(sizeof(RawPlaceAction) == 104);
static_assert(offsetof(RawPlaceAction, actionType) == 8);
static_assert(offsetof(RawPlaceAction, destinationSerialized) == 16);
static_assert(offsetof(RawPlaceAction, amount) == 18);
static_assert(offsetof(RawPlaceAction, source) == 24);
static_assert(offsetof(RawPlaceAction, destination) == 64);

struct NativeFunctions {
    using BeginRequest = void (*)(void*, std::uint8_t);
    using AddContainer = void (*)(void*, NativeRequestId, void*);
    using AddAction = void (*)(void*, std::unique_ptr<ItemStackRequestAction>);
    using EndRequest = void (*)(void*);
    using SendBatch = void (*)(void*);

    BeginRequest beginRequest = nullptr;
    AddContainer addContainer = nullptr;
    AddAction addAction = nullptr;
    EndRequest endRequest = nullptr;
    SendBatch sendBatch = nullptr;
};

std::atomic<void**> transferActionVtable{nullptr};
std::atomic<void**> swapActionVtable{nullptr};
NativeFunctions::AddAction addActionOriginal = nullptr;
bedrocktools::hooks::Handle addActionHook = nullptr;

void addRequestActionDetour(void* manager, std::unique_ptr<ItemStackRequestAction> action) {
    if (action) {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(action.get());
        const auto type = bytes[8];
        auto** vtable = *reinterpret_cast<void***>(action.get());
        if (vtable && type == ItemStackRequestActionPlaceType) {
            transferActionVtable.store(vtable, std::memory_order_release);
        } else if (vtable && type == ItemStackRequestActionSwapType) {
            swapActionVtable.store(vtable, std::memory_order_release);
        }
    }
    if (addActionOriginal) addActionOriginal(manager, std::move(action));
}

NativeFunctions& functions() {
    static NativeFunctions native;
    if (!native.beginRequest) {
        native.beginRequest = reinterpret_cast<NativeFunctions::BeginRequest>(
            bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ItemStackNetManagerBeginRequest));
    }
    if (!native.addContainer) {
        native.addContainer = reinterpret_cast<NativeFunctions::AddContainer>(
            memory::resolve(memory::SignatureId::ItemStackNetManagerAddContainerToRequest));
    }
    if (!native.addAction) {
        native.addAction = reinterpret_cast<NativeFunctions::AddAction>(
            memory::resolve(memory::SignatureId::ItemStackNetManagerAddRequestAction));
    }
    if (!native.endRequest) {
        native.endRequest = reinterpret_cast<NativeFunctions::EndRequest>(
            memory::resolve(memory::SignatureId::ItemStackNetManagerEndRequest));
    }
    if (!native.sendBatch) {
        native.sendBatch = reinterpret_cast<NativeFunctions::SendBatch>(
            memory::resolve(memory::SignatureId::ItemStackNetManagerTrySendBatch));
    }

    if (native.addAction && !addActionHook) {
        addActionHook = bedrocktools::hooks::install(
            reinterpret_cast<void*>(native.addAction),
            reinterpret_cast<void*>(addRequestActionDetour),
            reinterpret_cast<void**>(&addActionOriginal));
        if (addActionHook && !addActionOriginal) {
            bedrocktools::hooks::remove(addActionHook);
            addActionHook = nullptr;
        }
    }
    return native;
}

struct MapRange {
    std::uintptr_t begin = 0;
    std::uintptr_t end = 0;
    bool readable = false;
    bool writable = false;
    bool executable = false;
    bool minecraft = false;
    bool anonymous = false;
};

std::vector<MapRange> readMaps() {
    std::vector<MapRange> ranges;
    FILE* maps = std::fopen("/proc/self/maps", "r");
    if (!maps) return ranges;
    char line[1024];
    while (std::fgets(line, sizeof(line), maps)) {
        unsigned long begin = 0;
        unsigned long end = 0;
        char permissions[5]{};
        if (std::sscanf(line, "%lx-%lx %4s", &begin, &end, permissions) != 3) continue;
        const char* path = std::strchr(line, '/');
        ranges.push_back({
            begin,
            end,
            permissions[0] == 'r',
            permissions[1] == 'w',
            permissions[2] == 'x',
            path && std::strstr(path, "libminecraftpe.so"),
            path == nullptr
        });
    }
    std::fclose(maps);
    return ranges;
}

bool inRange(std::uintptr_t address, const std::vector<MapRange>& ranges, bool requireExecutable) {
    return std::any_of(ranges.begin(), ranges.end(), [&](const MapRange& range) {
        return range.readable && (!requireExecutable || range.executable) &&
               address >= range.begin && address < range.end;
    });
}

bool readableRange(std::uintptr_t address, std::size_t size,
                   const std::vector<MapRange>& ranges) {
    if (!address || size == 0 ||
        address > std::numeric_limits<std::uintptr_t>::max() - size) return false;
    return std::any_of(ranges.begin(), ranges.end(), [&](const MapRange& range) {
        return range.readable && address >= range.begin && address + size <= range.end;
    });
}

bool validRequestId(std::uintptr_t address, const std::vector<MapRange>& ranges) {
    if (address % alignof(void*) != 0 ||
        !readableRange(address, sizeof(NativeRequestId), ranges)) return false;

    std::uintptr_t vtable = 0;
    std::memcpy(&vtable, reinterpret_cast<const void*>(address), sizeof(vtable));
    // TypedClientNetId has a virtual destructor and two clientInit overloads.
    constexpr std::uintptr_t VtableBytes = sizeof(void*) * 4;
    if (!vtable || vtable % alignof(void*) != 0 ||
        vtable > std::numeric_limits<std::uintptr_t>::max() - VtableBytes) return false;

    const auto vtableMap = std::find_if(ranges.begin(), ranges.end(), [&](const MapRange& range) {
        return range.readable && !range.writable &&
               vtable >= range.begin && vtable + VtableBytes <= range.end;
    });
    if (vtableMap == ranges.end()) return false;

    const auto* entries = reinterpret_cast<const std::uintptr_t*>(vtable);
    for (std::size_t index = 0; index < 4; ++index) {
        if (!inRange(entries[index], ranges, true)) return false;
        const auto codeMap = std::find_if(ranges.begin(), ranges.end(), [&](const MapRange& range) {
            return range.executable &&
                   entries[index] >= range.begin && entries[index] < range.end;
        });
        if (codeMap == ranges.end()) return false;
    }
    return true;
}

bool managerLooksValid(std::uintptr_t manager, const sdk::Player* player,
                       const std::vector<MapRange>& ranges) {
    // Player-memory scans can encounter sentinel values such as UINTPTR_MAX.
    // Reject addresses whose manager-size check would wrap around.
    if (!manager || !player ||
        manager > std::numeric_limits<std::uintptr_t>::max() - ManagerSize) return false;
    const auto objectMap = std::find_if(ranges.begin(), ranges.end(), [&](const MapRange& range) {
        return range.readable && range.writable && manager >= range.begin &&
               manager + ManagerSize <= range.end;
    });
    if (objectMap == ranges.end()) return false;

    const auto* bytes = reinterpret_cast<const std::uint8_t*>(manager);
    if (bytes[ManagerEnabledOffset] != 1 || bytes[ManagerClientOffset] != 1 ||
        bytes[ManagerCurrentRequestHasCraftActionOffset] > 1 ||
        bytes[ManagerHandlingResponseOffset] != 0) return false;

    std::uintptr_t owner = 0;
    std::memcpy(&owner, bytes + ManagerPlayerOffset, sizeof(owner));
    if (owner != reinterpret_cast<std::uintptr_t>(player)) return false;

    std::uintptr_t vtable = 0;
    std::memcpy(&vtable, bytes, sizeof(vtable));
    constexpr std::uintptr_t VtableBytes = sizeof(void*) * 5;
    if (!inRange(vtable, ranges, false) ||
        vtable > std::numeric_limits<std::uintptr_t>::max() - VtableBytes) return false;
    const auto vtableMap = std::find_if(ranges.begin(), ranges.end(), [&](const MapRange& range) {
        return range.minecraft && range.readable && !range.writable &&
               vtable >= range.begin && vtable + VtableBytes <= range.end;
    });
    if (vtableMap == ranges.end()) return false;

    const auto* entries = reinterpret_cast<const std::uintptr_t*>(vtable);
    for (std::size_t i = 0; i < 5; ++i) {
        if (!inRange(entries[i], ranges, true)) return false;
        const auto codeMap = std::find_if(ranges.begin(), ranges.end(), [&](const MapRange& range) {
            return range.minecraft && range.executable && entries[i] >= range.begin && entries[i] < range.end;
        });
        if (codeMap == ranges.end()) return false;
    }

    std::uintptr_t request = 0;
    std::memcpy(&request, bytes + ManagerRequestOffset, sizeof(request));
    return request == 0;
}

void* findManager(const sdk::Player* player) {
    if (!player) return nullptr;
    static std::uintptr_t cachedManager = 0;
    static std::uintptr_t cachedPlayer = 0;
    static auto lastScan = std::chrono::steady_clock::time_point{};

    const auto playerAddress = reinterpret_cast<std::uintptr_t>(player);
    const auto now = std::chrono::steady_clock::now();
    if (cachedPlayer == playerAddress && cachedManager == 0 &&
        now - lastScan < std::chrono::seconds(2)) return nullptr;

    const auto ranges = readMaps();
    if (cachedPlayer == playerAddress && managerLooksValid(cachedManager, player, ranges)) {
        return reinterpret_cast<void*>(cachedManager);
    }
    if (cachedPlayer == playerAddress && now - lastScan < std::chrono::seconds(2)) return nullptr;

    cachedPlayer = playerAddress;
    cachedManager = 0;
    lastScan = now;

    const auto playerMap = std::find_if(ranges.begin(), ranges.end(), [&](const MapRange& range) {
        return range.readable && range.writable &&
               playerAddress <= std::numeric_limits<std::uintptr_t>::max() - 0x2000 &&
               playerAddress >= range.begin && playerAddress + 0x2000 <= range.end;
    });
    if (playerMap != ranges.end()) {
        for (std::uintptr_t offset = 0; offset < 0x2000; offset += sizeof(std::uintptr_t)) {
            std::uintptr_t candidate = 0;
            std::memcpy(&candidate, reinterpret_cast<const void*>(playerAddress + offset), sizeof(candidate));
            if (managerLooksValid(candidate, player, ranges)) {
                cachedManager = candidate;
                return reinterpret_cast<void*>(cachedManager);
            }
        }
    }

    std::size_t totalScanned = 0;
    for (const auto& range : ranges) {
        if (!range.readable || !range.writable || (!range.anonymous && !range.minecraft) ||
            range.end - range.begin < ManagerSize) continue;
        const auto length = range.end - range.begin;
        if (length > 256 * 1024 * 1024 || totalScanned + length > 256 * 1024 * 1024) continue;
        totalScanned += length;

        for (std::uintptr_t address = (range.begin + 7) & ~std::uintptr_t{7};
             address <= range.end && range.end - address >= ManagerSize; address += 8) {
            std::uintptr_t owner = 0;
            std::memcpy(&owner, reinterpret_cast<const void*>(address + ManagerPlayerOffset), sizeof(owner));
            if (owner != playerAddress) continue;
            if (!managerLooksValid(address, player, ranges)) continue;
            if (cachedManager) return nullptr;
            cachedManager = address;
        }
    }
    return reinterpret_cast<void*>(cachedManager);
}

std::uint8_t playerContainerName(std::size_t slot) {
    return slot < InventoryAccess::HotbarSlotCount ? HotbarContainer : InventoryContainer;
}

void fillSlotInfo(RawSlotInfo& output, std::uint8_t containerName, std::size_t playerSlot,
                  const InventorySlotSnapshot& snapshot) {
    output = {};
    output.fullContainerName[0] = containerName;

    // ItemStackRequest slot numbers are local to the named container:
    // Hotbar is 0..8, while Inventory is 0..26. InventoryAccess snapshots
    // use player-wide indices 9..35, so translate those before serializing.
    const std::size_t containerSlot = containerName == InventoryContainer
        ? playerSlot - InventoryAccess::HotbarSlotCount
        : playerSlot;
    output.slot = static_cast<std::uint8_t>(containerSlot);
    std::memcpy(output.netIdVariant.data(), snapshot.netIdVariant.data(), snapshot.netIdVariant.size());
}
}

InventoryRequestBridge& InventoryRequestBridge::get() {
    static InventoryRequestBridge bridge;
    return bridge;
}

void InventoryRequestBridge::initialize() {
    (void)functions();
}

bool InventoryRequestBridge::refill(const sdk::Player* player,
                                    std::size_t destinationSlot,
                                    std::size_t sourceSlot,
                                    const InventorySlotSnapshot& destination,
                                    const InventorySlotSnapshot& source) {
    if (!player || destinationSlot >= InventoryAccess::HotbarSlotCount ||
        sourceSlot < InventoryAccess::HotbarSlotCount ||
        sourceSlot >= InventoryAccess::PlayerSlotCount || destination.occupied() ||
        !source.occupied()) return false;

    auto& native = functions();
    if (!native.beginRequest || !native.addContainer || !native.addAction ||
        !native.endRequest || !native.sendBatch) return false;

    void** actionVtable = transferActionVtable.load(std::memory_order_acquire);
    if (!actionVtable) return false;

    const void* inventoryContainer = InventoryAccess::get().container(player);
    if (!inventoryContainer) return false;

    void* manager = findManager(player);
    if (!manager) return false;

    auto* action = static_cast<RawPlaceAction*>(::operator new(sizeof(RawPlaceAction), std::nothrow));
    if (!action) return false;
    ::new (action) RawPlaceAction{};
    action->vtable = actionVtable;
    action->actionType = ItemStackRequestActionPlaceType;
    action->destinationSerialized = 1;
    action->amountSerialized = 1;
    action->amount = source.count;
    fillSlotInfo(action->source, playerContainerName(sourceSlot), sourceSlot, source);
    fillSlotInfo(action->destination, playerContainerName(destinationSlot), destinationSlot, destination);

    native.beginRequest(manager, ItemStackRequestScreenHud);
    std::uintptr_t request = 0;
    std::memcpy(&request, reinterpret_cast<const std::uint8_t*>(manager) + ManagerRequestOffset, sizeof(request));
    const auto ranges = readMaps();
    if (!validRequestId(request, ranges)) {
        if (request % alignof(void*) == 0 &&
            readableRange(request, sizeof(NativeRequestId), ranges)) {
            native.endRequest(manager);
            native.sendBatch(manager);
        }
        delete reinterpret_cast<ItemStackRequestAction*>(action);
        return false;
    }

    NativeRequestId requestId;
    std::memcpy(static_cast<void*>(&requestId), reinterpret_cast<const void*>(request), sizeof(requestId));
    native.addContainer(manager, std::move(requestId), const_cast<void*>(inventoryContainer));
    native.addAction(manager, std::unique_ptr<ItemStackRequestAction>(
        reinterpret_cast<ItemStackRequestAction*>(action)));
    native.endRequest(manager);
    native.sendBatch(manager);
    return true;
}

bool InventoryRequestBridge::moveToOffhand(const sdk::Player* player,
                                           std::size_t sourceSlot,
                                           const InventorySlotSnapshot& source,
                                           const InventorySlotSnapshot& offhand,
                                           bool replaceOffhand) {
    if (!player || sourceSlot >= InventoryAccess::PlayerSlotCount || !source.occupied() ||
        (offhand.occupied() && !replaceOffhand)) return false;

    auto& native = functions();
    if (!native.beginRequest || !native.addContainer || !native.addAction ||
        !native.endRequest || !native.sendBatch) return false;

    const bool useSwap = offhand.occupied();
    void** actionVtable = useSwap
        ? swapActionVtable.load(std::memory_order_acquire)
        : transferActionVtable.load(std::memory_order_acquire);
    if (!actionVtable) return false;

    const void* inventoryContainer = InventoryAccess::get().container(player);
    if (!inventoryContainer) return false;

    void* manager = findManager(player);
    if (!manager) return false;

    auto* action = static_cast<RawPlaceAction*>(::operator new(sizeof(RawPlaceAction), std::nothrow));
    if (!action) return false;
    ::new (action) RawPlaceAction{};
    action->vtable = actionVtable;
    action->actionType = useSwap ? ItemStackRequestActionSwapType : ItemStackRequestActionPlaceType;
    action->destinationSerialized = 1;
    action->amountSerialized = useSwap ? 0 : 1;
    action->amount = useSwap ? 0 : source.count;
    fillSlotInfo(action->source, playerContainerName(sourceSlot), sourceSlot, source);
    fillSlotInfo(action->destination, OffhandContainer, 0, offhand);

    native.beginRequest(manager, ItemStackRequestScreenHud);
    std::uintptr_t request = 0;
    std::memcpy(&request, reinterpret_cast<const std::uint8_t*>(manager) + ManagerRequestOffset, sizeof(request));
    const auto ranges = readMaps();
    if (!validRequestId(request, ranges)) {
        if (request % alignof(void*) == 0 &&
            readableRange(request, sizeof(NativeRequestId), ranges)) {
            native.endRequest(manager);
            native.sendBatch(manager);
        }
        delete reinterpret_cast<ItemStackRequestAction*>(action);
        return false;
    }

    NativeRequestId requestId;
    std::memcpy(static_cast<void*>(&requestId), reinterpret_cast<const void*>(request), sizeof(requestId));
    native.addContainer(manager, std::move(requestId), const_cast<void*>(inventoryContainer));
    native.addAction(manager, std::unique_ptr<ItemStackRequestAction>(
        reinterpret_cast<ItemStackRequestAction*>(action)));
    native.endRequest(manager);
    native.sendBatch(manager);
    return true;
}

}
