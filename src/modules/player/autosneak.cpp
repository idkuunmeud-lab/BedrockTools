#include "autosneak.hpp"

#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/events/LocalPlayerPreTickEvent.hpp>
#include <bedrocktools/sdk/input/MoveInput.hpp>

AutoSneakModule::AutoSneakModule()
    : Module("AutoSneak", "Keeps the native sneak input held while enabled.") {}

AutoSneakModule::~AutoSneakModule() {
    if (m_tickSubscription) {
        bedrocktools::events::bus().unsubscribe(m_tickSubscription);
        m_tickSubscription = 0;
    }
}

void AutoSneakModule::onInit() {
    if (m_tickSubscription) return;
    m_tickSubscription = bedrocktools::events::bus().subscribe<
        bedrocktools::events::LocalPlayerPreTickEvent>(
        [this](auto& event) {
            if (!enabled || !event.player) return;
            auto* input = bedrocktools::sdk::moveInputComponent(event.player);
            if (!input) return;
            input->mRawInputState.set(MoveInputState::Flag::SneakDown, true);
        }, bedrocktools::events::EventPriority::First);
}

void AutoSneakModule::onDisable() {
    // The next native input update owns the input state again.
}
