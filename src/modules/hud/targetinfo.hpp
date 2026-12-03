#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/sdk/Types.hpp>
#include <chrono>
#include <mutex>

class TargetInfoModule : public Module {
public:
    TargetInfoModule();
    ~TargetInfoModule() override;

    void onInit() override;
    void onDisable() override;
    void onFrame() override;
    void loadConfig(const nlohmann::json& j) override;
    void saveConfig(nlohmann::json& j) override;

private:
    void updateLocalPlayer(bedrocktools::sdk::Player* player);
    void updateTarget(bedrocktools::sdk::Actor* target);

    bedrocktools::events::Subscription m_tickSubscription = 0;
    bedrocktools::events::Subscription m_attackSubscription = 0;
    mutable std::mutex m_mutex;
    bedrocktools::sdk::Vec3 m_localPosition{};
    float m_targetDistance = 0.0f;
    bool m_hasLocalPosition = false;
    bool m_hasTarget = false;
    std::chrono::steady_clock::time_point m_lastHitAt{};

    float m_hudPosX = 20.0f;
    float m_hudPosY = 140.0f;
    float m_textSize = 22.0f;
    bool m_background = true;
};
