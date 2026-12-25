#include "InventoryRequestBridge.hpp"
#include "core/memory/Hooks.hpp"

#include <bedrocktools/sdk/offsets/Inventory.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace bedrocktools::core {
namespace {

class ItemStackRequestAction {
public:
    virtual ~ItemStackRequestAction() = default;
};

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

struct alignas(8) RawTakeAction {
    void** vtable = nullptr;
    std::uint8_t actionType = 0;
    std::array<std::uint8_t, 7> basePadding{};
    std::uint8_t destinationSerialized = 0;
    std::uint8_t amountSerialized = 0;
    std::uint8_t amount = 0;
    std::array<std::uint8_t, 5> transferPadding{};
    RawSlotInfo source{};
    RawSlotInfo destination{};
};
static_assert(sizeof(RawTakeAction) == 104);
static_assert(offsetof(RawTakeAction, actionType) == 8);
static_assert(offsetof(RawTakeAction, destinationSerialized) == 16);
static_assert(offsetof(RawTakeAction, amount) == 18);
static_assert(offsetof(RawTakeAction, source) == 24);
static_assert(offsetof(RawTakeAction, destination) == 64);

struct MapRange {
    std::uintptr_t begin = 0;
    std::uintptr_t end = 0;
    bool readable = false;
    bool writable = false;
    bool executable = false;
    bool minecraft = false;
    bool anonymous = false;
};

struct NativeFunctions {
    using BeginRequest = void (*)(void*, std::uint8_t);
    using AddContainer = void (*)(void*, NativeRequestId, void*);
    using AddAction = void (*)(void*, std::unique_ptr<ItemStackRequestAction>);
    using EndRequest = void (*)(void*);
    using SendBatch = void (*)(void*);
    using TakeVtable = void** (*)();
    using ManagerVtable = void** (*)();
    using TransferBaseVtable = void** (*)();

    void* library = nullptr;
    BeginRequest beginRequest = nullptr;
    AddContainer addContainer = nullptr;
    AddAction addAction = nullptr;
    EndRequest endRequest = nullptr;
    SendBatch sendBatch = nullptr;
    TakeVtable takeVtable = nullptr;
    ManagerVtable managerVtable = nullptr;
    TransferBaseVtable transferBaseVtable = nullptr;
};

std::atomic<void**> takeActionVtable{nullptr};
std::atomic<void**> placeActionVtable{nullptr};
NativeFunctions::AddAction addActionOriginal = nullptr;
bedrocktools::hooks::Handle addActionHook = nullptr;

void addRequestActionDetour(void* manager, std::unique_ptr<ItemStackRequestAction> action) {
    if (action) {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(action.get());
        const auto type = bytes[8];
        auto** vtable = *reinterpret_cast<void***>(action.get());
        if (vtable && type == ItemStackRequestActionTakeType) {
            takeActionVtable.store(vtable, std::memory_order_release);
        } else if (vtable && type == 1) {
            placeActionVtable.store(vtable, std::memory_order_release);
        }
    }
    if (addActionOriginal) addActionOriginal(manager, std::move(action));
}

constexpr std::size_t ManagerPlayerOffset = 16;
constexpr std::size_t ManagerEnabledOffset = 8;
constexpr std::size_t ManagerClientOffset = 9;
constexpr std::size_t ManagerCurrentRequestHasCraftActionOffset = 64;
constexpr std::size_t ManagerHandlingResponseOffset = 88;
constexpr std::size_t ManagerRequestOffset = 96;
constexpr std::size_t ManagerRequestBatchOffset = 104;
constexpr std::size_t ManagerSize = 136;
constexpr std::uint8_t CombinedHotbarAndInventoryContainer = 12;
constexpr std::uint8_t ItemStackRequestScreenHud = 1;
constexpr std::uint8_t ItemStackRequestActionTakeType = 0;

void* openMinecraftLibrary() {
    if (void* handle = dlopen("libminecraftpe.so", RTLD_NOW | RTLD_NOLOAD)) return handle;
    FILE* maps = std::fopen("/proc/self/maps", "r");
    if (!maps) return nullptr;
    char line[1024];
    void* handle = nullptr;
    while (std::fgets(line, sizeof(line), maps)) {
        const char* path = std::strchr(line, '/');
        if (!path || !std::strstr(path, "libminecraftpe.so")) continue;
        std::string fullPath(path);
        while (!fullPath.empty() && (fullPath.back() == '\n' || fullPath.back() == '\r')) fullPath.pop_back();
        handle = dlopen(fullPath.c_str(), RTLD_NOW | RTLD_NOLOAD);
        if (handle) break;
    }
    std::fclose(maps);
    return handle;
}

NativeFunctions& functions() {
    static NativeFunctions native;
    static bool initialized = false;
    if (!initialized) {
        native.library = openMinecraftLibrary();
        if (!native.library) return native;

        native.beginRequest = reinterpret_cast<NativeFunctions::BeginRequest>(
            dlsym(native.library, "_ZN25ItemStackNetManagerClient13_beginRequestE22ItemStackRequestScreen"));
        native.addContainer = reinterpret_cast<NativeFunctions::AddContainer>(
            dlsym(native.library, "_ZN25ItemStackNetManagerClient21addContainerToRequestE18ItemStackRequestIdP9Container"));
        native.addAction = reinterpret_cast<NativeFunctions::AddAction>(
            dlsym(native.library, "_ZN25ItemStackNetManagerClient16addRequestActionESt10unique_ptrI22ItemStackRequestActionSt14default_deleteIS1_EE"));
        native.endRequest = reinterpret_cast<NativeFunctions::EndRequest>(
            dlsym(native.library, "_ZN25ItemStackNetManagerClient11_endRequestEv"));
        native.sendBatch = reinterpret_cast<NativeFunctions::SendBatch>(
            dlsym(native.library, "_ZN25ItemStackNetManagerClient12trySendBatchEv"));
        native.takeVtable = reinterpret_cast<NativeFunctions::TakeVtable>(
            dlsym(native.library, "_ZN26ItemStackRequestActionTake8$vftableEv"));
        native.managerVtable = reinterpret_cast<NativeFunctions::ManagerVtable>(
            dlsym(native.library, "_ZN25ItemStackNetManagerClient8$vftableEv"));
        native.transferBaseVtable = reinterpret_cast<NativeFunctions::TransferBaseVtable>(
            dlsym(native.library, "_ZN34ItemStackRequestActionTransferBase8$vftableEv"));
        initialized = true;
    }

    if (!takeActionVtable.load(std::memory_order_acquire) && native.transferBaseVtable) {
        if (void** table = native.transferBaseVtable()) {
            takeActionVtable.store(table, std::memory_order_release);
        }
    }
    if (!takeActionVtable.load(std::memory_order_acquire) && native.takeVtable) {
        if (void** table = native.takeVtable()) takeActionVtable.store(table, std::memory_order_release);
    }
    if (!takeActionVtable.load(std::memory_order_acquire)) {
        void* table = dlsym(native.library, "_ZTV26ItemStackRequestActionTake");
        if (table) {
            auto** addressPoint = reinterpret_cast<void**>(
                reinterpret_cast<std::uintptr_t>(table) + sizeof(void*) * 2);
            takeActionVtable.store(addressPoint, std::memory_order_release);
        }
    }
    if (!placeActionVtable.load(std::memory_order_acquire)) {
        void* table = dlsym(native.library, "_ZTV27ItemStackRequestActionPlace");
        if (table) {
            auto** addressPoint = reinterpret_cast<void**>(
                reinterpret_cast<std::uintptr_t>(table) + sizeof(void*) * 2);
            placeActionVtable.store(addressPoint, std::memory_order_release);
        }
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

bool inRange(std::uintptr_t address, const std::vector<MapRange>& ranges, bool requireExecutable) {
    for (const auto& range : ranges) {
        if (address >= range.begin && address < range.end && range.readable &&
            (!requireExecutable || range.executable)) return true;
    }
    return false;
}

std::vector<MapRange> readMaps() {
    std::vector<MapRange> ranges;
    FILE* file = std::fopen("/proc/self/maps", "r");
    if (!file) return ranges;

    char line[1024];
    while (std::fgets(line, sizeof(line), file)) {
        unsigned long start = 0;
        unsigned long end = 0;
        char permissions[5]{};
        if (std::sscanf(line, "%lx-%lx %4s", &start, &end, permissions) != 3 || end <= start) continue;
        const char* path = std::strchr(line, '/');
        ranges.push_back({
            static_cast<std::uintptr_t>(start),
            static_cast<std::uintptr_t>(end),
            permissions[0] == 'r',
            permissions[1] == 'w',
            permissions[2] == 'x',
            path && std::strstr(path, "libminecraftpe.so"),
            path == nullptr
        });
    }
    std::fclose(file);
    return ranges;
}

bool managerLooksValid(std::uintptr_t manager,
                       const sdk::Player* player,
                       const std::vector<MapRange>& ranges,
                       void** expectedVtable) {
    if (!manager || !player || !expectedVtable) return false;
    const auto objectMap = std::find_if(ranges.begin(), ranges.end(), [&](const MapRange& range) {
        return range.readable && range.writable && manager >= range.begin &&
               manager + ManagerSize <= range.end;
    });
    if (objectMap == ranges.end()) return false;

    std::uintptr_t vtable = 0;
    std::memcpy(&vtable, reinterpret_cast<const void*>(manager), sizeof(vtable));
    if (vtable != reinterpret_cast<std::uintptr_t>(expectedVtable) ||
        !inRange(vtable, ranges, false)) return false;

    const auto map = std::find_if(ranges.begin(), ranges.end(), [&](const MapRange& range) {
        return range.minecraft && range.readable && !range.writable &&
               vtable >= range.begin && vtable + sizeof(void*) * 5 <= range.end;
    });
    if (map == ranges.end()) return false;

    for (std::size_t i = 0; i < 5; ++i) {
        std::uintptr_t function = 0;
        std::memcpy(&function, reinterpret_cast<const void*>(vtable + i * sizeof(void*)), sizeof(function));
        const bool executable = std::any_of(ranges.begin(), ranges.end(), [&](const MapRange& range) {
            return range.minecraft && range.readable && range.executable &&
                   function >= range.begin && function < range.end;
        });
        if (!executable) return false;
    }

    const auto* bytes = reinterpret_cast<const std::uint8_t*>(manager);
    if (bytes[ManagerEnabledOffset] != 1 || bytes[ManagerClientOffset] != 1 ||
        bytes[ManagerHandlingResponseOffset] != 0 ||
        bytes[ManagerCurrentRequestHasCraftActionOffset] > 1) return false;

    std::uintptr_t owner = 0;
    std::uintptr_t request = 0;
    std::memcpy(&owner, bytes + ManagerPlayerOffset, sizeof(owner));
    std::memcpy(&request, bytes + ManagerRequestOffset, sizeof(request));
    return owner == reinterpret_cast<std::uintptr_t>(player) && request == 0;
}

void* findManager(const sdk::Player* player, void** expectedVtable) {
    if (!player || !expectedVtable) return nullptr;
    static std::uintptr_t cachedPlayer = 0;
    static std::uintptr_t cachedManager = 0;
    static auto lastScan = std::chrono::steady_clock::time_point{};

    const auto playerAddress = reinterpret_cast<std::uintptr_t>(player);
    auto ranges = readMaps();
    if (ranges.empty()) return nullptr;

    if (cachedPlayer == playerAddress && managerLooksValid(cachedManager, player, ranges, expectedVtable)) {
        return reinterpret_cast<void*>(cachedManager);
    }
    cachedPlayer = playerAddress;
    cachedManager = 0;

    const auto now = std::chrono::steady_clock::now();
    if (now - lastScan < std::chrono::seconds(2)) return nullptr;
    lastScan = now;

    std::size_t totalScanned = 0;
    std::uintptr_t found = 0;
    for (const auto& range : ranges) {
        if (!range.readable || !range.writable || (!range.anonymous && !range.minecraft) ||
            range.end - range.begin < ManagerSize) continue;
        const auto length = range.end - range.begin;
        if (length > 96 * 1024 * 1024 || totalScanned + length > 256 * 1024 * 1024) continue;
        totalScanned += length;

        auto start = (range.begin + 7) & ~std::uintptr_t{7};
        for (auto address = start; address + ManagerSize <= range.end; address += 8) {
            std::uintptr_t owner = 0;
            std::memcpy(&owner, reinterpret_cast<const void*>(address + ManagerPlayerOffset), sizeof(owner));
            if (owner != playerAddress) continue;
            if (!managerLooksValid(address, player, ranges, expectedVtable)) continue;
            if (found && found != address) return nullptr;
            found = address;
        }
    }

    cachedManager = found;
    return reinterpret_cast<void*>(found);
}

void fillSlotInfo(RawSlotInfo& output,
                  std::size_t slot,
                  const InventorySlotSnapshot& snapshot) {
    output = {};
    output.fullContainerName[0] = CombinedHotbarAndInventoryContainer;
    output.slot = static_cast<std::uint8_t>(slot);
    output.netIdVariant = snapshot.netIdVariant;
}

}

InventoryRequestBridge& InventoryRequestBridge::get() {
    static InventoryRequestBridge bridge;
    return bridge;
}

void InventoryRequestBridge::initialize() {
    (void)functions();
}

bool InventoryRequestBridge::refill(
    const sdk::Player* player,
    std::size_t destinationSlot,
    std::size_t sourceSlot,
    const InventorySlotSnapshot& destination,
    const InventorySlotSnapshot& source) {
    if (!player || destinationSlot >= InventoryAccess::HotbarSlotCount ||
        sourceSlot < InventoryAccess::HotbarSlotCount ||
        sourceSlot >= InventoryAccess::PlayerSlotCount ||
        destination.occupied() || !source.occupied() || source.count == 0) return false;

    auto& native = functions();
    if (!native.beginRequest || !native.addContainer || !native.addAction ||
        !native.endRequest || !native.sendBatch || !native.managerVtable) return false;

    void** expectedManagerVtable = native.managerVtable ? native.managerVtable() : nullptr;
    void* manager = findManager(player, expectedManagerVtable);
    const void* inventoryContainer = InventoryAccess::get().container(player);
    if (!manager || !inventoryContainer) return false;

    void** takeVtable = native.takeVtable();
    if (!takeVtable) return false;

    auto* action = static_cast<RawTakeAction*>(::operator new(sizeof(RawTakeAction), std::nothrow));
    if (!action) return false;
    ::new (action) RawTakeAction{};
    action->vtable = takeVtable;
    action->actionType = ItemStackRequestActionTakeType;
    action->destinationSerialized = 1;
    action->amountSerialized = 1;
    action->amount = source.count;
    fillSlotInfo(action->source, sourceSlot, source);
    fillSlotInfo(action->destination, destinationSlot, destination);

    native.beginRequest(manager, ItemStackRequestScreenHud);

    std::uintptr_t request = 0;
    std::memcpy(&request,
                reinterpret_cast<const std::byte*>(manager) + ManagerRequestOffset,
                sizeof(request));
    if (!request) {
        native.endRequest(manager);
        reinterpret_cast<void (*)(void*)>(takeVtable[1])(action);
        return false;
    }

    NativeRequestId requestId;
    std::memcpy(&requestId, reinterpret_cast<const void*>(request), sizeof(requestId));
    native.addContainer(manager, std::move(requestId), const_cast<void*>(inventoryContainer));
    native.addAction(manager,
        std::unique_ptr<ItemStackRequestAction>(reinterpret_cast<ItemStackRequestAction*>(action)));
    native.endRequest(manager);
    native.sendBatch(manager);
    return true;
}

}
