#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/EventBus.hpp>

class AutoJumpModule : public Module {
public:
    AutoJumpModule();
    ~AutoJumpModule() override;
    void onInit() override;
    void onDisable() override;

private:
    bedrocktools::events::Subscription m_tickSubscription = 0;
};
