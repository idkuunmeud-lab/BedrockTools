#pragma once

#include "../Module.hpp"
#include "core/InventoryAccess.hpp"
#include <array>
#include <chrono>
#include <cstdint>

namespace bedrocktools::sdk { class Player; }

class AutoTotemModule : public Module {
public:
    AutoTotemModule();
    void onInit() override;
    void onDisable() override;

private:
    void observe(bedrocktools::sdk::Player* player);

    std::array<bedrocktools::core::InventorySlotSnapshot,
               bedrocktools::core::InventoryAccess::PlayerSlotCount> m_slots{};
    std::uint8_t m_attempts = 0;
    std::chrono::steady_clock::time_point m_lastAttempt{};
};
