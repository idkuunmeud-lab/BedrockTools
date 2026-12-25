#pragma once

#include "../Module.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>

namespace bedrocktools::sdk { class Player; }

class SmartInventoryModule : public Module {
public:
    SmartInventoryModule();
    void onInit() override;
    void onDisable() override;
    void onMenuRegistered() override;
    void loadConfig(const nlohmann::json& json) override;
    void saveConfig(nlohmann::json& json) override;

private:
    void observe(bedrocktools::sdk::Player* player);
    std::array<bool, 9> m_slotEnabled{};
    std::array<std::string, 9> m_lastHotbarItem{};
    std::array<std::string, 9> m_pendingRefill{};
    std::array<int, 9> m_pendingSourceSlot{};
    std::array<std::uint8_t, 9> m_attempts{};
    std::array<std::chrono::steady_clock::time_point, 9> m_lastAttempt{};
    std::mutex m_configMutex;
};
