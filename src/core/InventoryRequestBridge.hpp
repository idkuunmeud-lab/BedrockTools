#pragma once

#include "InventoryAccess.hpp"

namespace bedrocktools::core {

class InventoryRequestBridge {
public:
    static InventoryRequestBridge& get();

    void initialize();

    bool refill(const sdk::Player* player,
                std::size_t destinationSlot,
                std::size_t sourceSlot,
                const InventorySlotSnapshot& destination,
                const InventorySlotSnapshot& source);
    bool moveToOffhand(const sdk::Player* player,
                       std::size_t sourceSlot,
                       const InventorySlotSnapshot& source,
                       const InventorySlotSnapshot& offhand,
                       bool replaceOffhand);

private:
    InventoryRequestBridge() = default;
};

}
