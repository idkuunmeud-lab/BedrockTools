#include "autojump.hpp"

#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/events/LocalPlayerPreTickEvent.hpp>
#include <bedrocktools/sdk/input/MoveInput.hpp>

AutoJumpModule::AutoJumpModule()
    : Module("AutoJump", "Keeps the native jump input held while enabled; vanilla movement decides when a jump can occur.") {}

AutoJumpModule::~AutoJumpModule() {
    if (m_tickSubscription) {
        bedrocktools::events::bus().unsubscribe(m_tickSubscription);
        m_tickSubscription = 0;
    }
}

void AutoJumpModule::onInit() {
    if (m_tickSubscription) return;
    m_tickSubscription = bedrocktools::events::bus().subscribe<
        bedrocktools::events::LocalPlayerPreTickEvent>(
        [this](auto& event) {
            if (!enabled || !event.player) return;
            auto* input = bedrocktools::sdk::moveInputComponent(event.player);
            if (!input) return;
            input->mRawInputState.set(MoveInputState::Flag::JumpDown, true);
        }, bedrocktools::events::EventPriority::First);
}

void AutoJumpModule::onDisable() {
    // The next native input update owns the input state again.
}
