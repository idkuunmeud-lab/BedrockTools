#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/EventBus.hpp>

class AutoSneakModule : public Module {
public:
    AutoSneakModule();
    ~AutoSneakModule() override;
    void onInit() override;
    void onDisable() override;

private:
    bedrocktools::events::Subscription m_tickSubscription = 0;
};
