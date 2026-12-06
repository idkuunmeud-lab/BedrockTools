#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/EventBus.hpp>

class AutoWalkModule : public Module {
public:
    AutoWalkModule();
    ~AutoWalkModule() override;
    void onInit() override;

private:
    bedrocktools::events::Subscription m_tickSubscription = 0;
};
