#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/sdk/Types.hpp>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string_view>

namespace bedrocktools::sdk { class Player; }

class AimAssistModule : public Module {
public:
    AimAssistModule();
    ~AimAssistModule() override;

    void onInit() override;
    void onDisable() override;
    bool onMenuConfigChanged(std::string_view key, std::string_view value) override;
    void onMenuRegistered() override;
    void loadConfig(const nlohmann::json& j) override;
    void saveConfig(nlohmann::json& j) override;

private:
    void updateTarget(bedrocktools::sdk::Player* player);
    void adjustTurn(bedrocktools::sdk::Player* player, bedrocktools::sdk::Vec2* delta);
    friend void aimAssistTurnDeltaHook(bedrocktools::sdk::Player*, bedrocktools::sdk::Vec2*);

    bedrocktools::events::Subscription m_tickSubscription = 0;
    void* m_hookHandle = nullptr;
    mutable std::mutex m_mutex;
    bedrocktools::sdk::Player* m_localPlayer = nullptr;
    bedrocktools::sdk::Vec3 m_targetPosition{};
    std::chrono::steady_clock::time_point m_targetUpdatedAt{};
    bool m_hasTarget = false;

    int m_rangeBlocks = 7;
    int m_fovDegrees = 35;
    int m_strengthPercent = 18;
};
