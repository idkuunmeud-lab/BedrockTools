#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace bedrocktools::sdk { class Player; }

namespace bedrocktools::core {

struct InventorySlotSnapshot {
    std::string identifier;
    std::uint8_t count = 0;
    std::int16_t auxValue = 0;
    std::array<std::uint8_t, 24> netIdVariant{};
    bool occupied() const noexcept { return count != 0 && !identifier.empty(); }
};

class InventoryAccess {
public:
    static constexpr std::size_t HotbarSlotCount = 9;
    static constexpr std::size_t MainInventorySlotCount = 27;
    static constexpr std::size_t PlayerSlotCount = HotbarSlotCount + MainInventorySlotCount;

    static InventoryAccess& get();
    void initialize();
    int countItems(const sdk::Player* player, std::string_view identifierPart) const;
    int countStack(const void* stack, std::string_view identifierPart) const;
    const void* container(const sdk::Player* player) const;
    bool snapshot(const sdk::Player* player,
                  std::array<InventorySlotSnapshot, PlayerSlotCount>& slots) const;
    bool offhandSnapshot(const sdk::Player* player, InventorySlotSnapshot& slot) const;

private:
    using GetOffhandSlotFn = const void* (*)(const void*);
    GetOffhandSlotFn m_getOffhandSlot = nullptr;
};

}
