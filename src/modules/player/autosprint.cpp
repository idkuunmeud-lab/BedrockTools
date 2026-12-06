#include "autosprint.hpp"

#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/events/LocalPlayerPreTickEvent.hpp>
#include <bedrocktools/sdk/input/MoveInput.hpp>

AutoSprintModule::AutoSprintModule()
    : Module("AutoSprint", "Holds Minecraft's native sprint input for you.") {}

AutoSprintModule::~AutoSprintModule() {
    if (m_tickSubscription) {
        bedrocktools::events::bus().unsubscribe(m_tickSubscription);
        m_tickSubscription = 0;
    }
}

void AutoSprintModule::onInit() {
    if (m_tickSubscription) return;
    m_tickSubscription = bedrocktools::events::bus().subscribe<
        bedrocktools::events::LocalPlayerPreTickEvent>(
        [this](auto& event) {
            if (!enabled || !event.player) return;
            auto* input = bedrocktools::sdk::moveInputComponent(event.player);
            if (!input) return;
            input->mRawInputState.set(MoveInputState::Flag::SprintDown, true);
        }, bedrocktools::events::EventPriority::First);
}
