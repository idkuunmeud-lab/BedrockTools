#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/EventBus.hpp>

class AutoSprintModule : public Module {
public:
    AutoSprintModule();
    ~AutoSprintModule() override;
    void onInit() override;

private:
    bedrocktools::events::Subscription m_tickSubscription = 0;
};
