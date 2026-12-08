#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <string_view>

class WTapModule final : public Module {
public:
    WTapModule();
    ~WTapModule() override;

    void onInit() override;
    void onDisable() override;
    bool onMenuConfigChanged(std::string_view key, std::string_view value) override;
    void onMenuRegistered() override;
    void loadConfig(const nlohmann::json& json) override;
    void saveConfig(nlohmann::json& json) override;

private:
    bedrocktools::events::Subscription m_attackSubscription = 0;
    bedrocktools::events::Subscription m_tickSubscription = 0;
    void* m_actorIsPlayer = nullptr;
    int m_releaseTicks = 1;
    int m_ticksRemaining = 0;
};
