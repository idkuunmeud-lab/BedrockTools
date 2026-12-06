#include "autowalk.hpp"

#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/events/LocalPlayerPreTickEvent.hpp>
#include <bedrocktools/sdk/input/MoveInput.hpp>

AutoWalkModule::AutoWalkModule()
    : Module("AutoWalk", "Holds the native forward input while enabled.") {}

AutoWalkModule::~AutoWalkModule() {
    if (m_tickSubscription) {
        bedrocktools::events::bus().unsubscribe(m_tickSubscription);
        m_tickSubscription = 0;
    }
}

void AutoWalkModule::onInit() {
    if (m_tickSubscription) return;
    m_tickSubscription = bedrocktools::events::bus().subscribe<
        bedrocktools::events::LocalPlayerPreTickEvent>(
        [this](auto& event) {
            if (!enabled || !event.player) return;
            auto* input = bedrocktools::sdk::moveInputComponent(event.player);
            if (!input) return;
            input->mRawInputState.set(MoveInputState::Flag::Up, true);
        }, bedrocktools::events::EventPriority::First);
}
