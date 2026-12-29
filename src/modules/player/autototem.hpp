#pragma once

#include "../Module.hpp"
#include "core/InventoryAccess.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string_view>

namespace bedrocktools::sdk { class Player; }

class AutoTotemModule : public Module {
public:
    AutoTotemModule();
    void onInit() override;
    void onDisable() override;
    void onMenuRegistered() override;
    bool onMenuConfigChanged(std::string_view key, std::string_view value) override;
    bool showInLegacyMenu(std::string_view key) const override { return key != "replaceOffhand"; }
    void loadConfig(const nlohmann::json& json) override;
    void saveConfig(nlohmann::json& json) override;

private:
    void observe(bedrocktools::sdk::Player* player);

    std::array<bedrocktools::core::InventorySlotSnapshot,
               bedrocktools::core::InventoryAccess::PlayerSlotCount> m_slots{};
    std::uint8_t m_attempts = 0;
    std::atomic<bool> m_replaceOffhand{true};
    std::chrono::steady_clock::time_point m_lastAttempt{};
};
