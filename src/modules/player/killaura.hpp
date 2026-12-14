#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <chrono>
#include <string_view>

namespace bedrocktools::sdk { class Player; }

class KillAuraModule final : public Module {
public:
    KillAuraModule();
    ~KillAuraModule() override;

    void onInit() override;
    void onDisable() override;
    bool onMenuConfigChanged(std::string_view key, std::string_view value) override;
    void onMenuRegistered() override;
    void loadConfig(const nlohmann::json& json) override;
    void saveConfig(nlohmann::json& json) override;

private:
    void update(bedrocktools::sdk::Player* player);

    bedrocktools::events::Subscription m_tickSubscription = 0;
    bedrocktools::events::Subscription m_actionSubscription = 0;
    void* m_actorIsPlayer = nullptr;
    void* m_actorIsInvisible = nullptr;
    void* m_fetchNearby = nullptr;
    void* m_isSolidBlockingBlock = nullptr;
    void* m_attackInternal = nullptr;
    void* m_gameMode = nullptr;
    bedrocktools::sdk::Player* m_lastPlayer = nullptr;
    void* m_lastLevel = nullptr;
    void* m_lastDimension = nullptr;
    std::chrono::steady_clock::time_point m_lastAttack{};
    int m_rangeBlocks = 4;
    int m_delayMs = 500;
};
