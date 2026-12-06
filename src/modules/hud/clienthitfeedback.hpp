#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <chrono>
#include <mutex>

class ClientHitFeedbackModule : public Module {
public:
    ClientHitFeedbackModule();
    ~ClientHitFeedbackModule() override;

    void onInit() override;
    void onDisable() override;
    void onFrame() override;
    void loadConfig(const nlohmann::json& json) override;
    void saveConfig(nlohmann::json& json) override;
    void onMenuRegistered() override;

private:
    void recordPredictedHit();

    bedrocktools::events::Subscription m_attackSubscription = 0;
    std::mutex m_mutex;
    std::chrono::steady_clock::time_point m_lastPredictedHit{};
    bool m_hasPredictedHit = false;

    float m_hudPosX = 20.0f;
    float m_hudPosY = 190.0f;
    float m_textSize = 24.0f;
    int m_displayMs = 180;
    bool m_background = true;
};
