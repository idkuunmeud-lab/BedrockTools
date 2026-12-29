#pragma once

#include "../Module.hpp"
#include "core/InventoryAccess.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bedrocktools::sdk { class Player; }

class SmartInventoryModule : public Module {
public:
    SmartInventoryModule();
    void onInit() override;
    void onDisable() override;
    void onMenuRegistered() override;
    bool onMenuConfigChanged(std::string_view key, std::string_view value) override;
    bool showInLegacyMenu(std::string_view key) const override { return false; }
    void loadConfig(const nlohmann::json& json) override;
    void saveConfig(nlohmann::json& json) override;

private:
    using SlotSnapshot = bedrocktools::core::InventorySlotSnapshot;
    void observe(bedrocktools::sdk::Player* player);
    void publishSchema(const std::vector<std::pair<std::string, std::string>>& availableItems);

    std::array<std::string, 9> m_slotItem{};
    std::array<int, 9> m_slotSource{{-1, -1, -1, -1, -1, -1, -1, -1, -1}};
    std::array<bool, 9> m_slotPickerOpen{};
    std::array<std::uint8_t, 9> m_attempts{};
    std::array<std::chrono::steady_clock::time_point, 9> m_lastAttempt{};
    std::vector<std::pair<std::string, std::string>> m_schemaItems;
    std::mutex m_configMutex;
};
