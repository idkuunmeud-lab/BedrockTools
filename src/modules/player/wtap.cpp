#include "wtap.hpp"

#include "config/ConfigManager.hpp"
#include <bedrocktools/events/AttackEvent.hpp>
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/events/LocalPlayerPreTickEvent.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/input/MoveInput.hpp>
#include <pl/ModMenu.hpp>
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <utility>

namespace {
using ActorIsPlayerFn = bool (*)(void*);
}

WTapModule::WTapModule()
    : Module("WTap", "Briefly releases the native sprint request after attacking a player, then lets normal input resume.") {}

WTapModule::~WTapModule() {
    if (m_attackSubscription)
        bedrocktools::events::bus().unsubscribe(m_attackSubscription);
    if (m_tickSubscription)
        bedrocktools::events::bus().unsubscribe(m_tickSubscription);
    m_attackSubscription = 0;
    m_tickSubscription = 0;
}

void WTapModule::onInit() {
    m_actorIsPlayer = reinterpret_cast<void*>(
        bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::ActorIsPlayer));

    if (!m_attackSubscription) {
        m_attackSubscription = bedrocktools::events::bus().subscribe<
            bedrocktools::events::AttackEvent>(
            [this](auto& event) {
                if (!enabled || event.cancelled() || !event.target ||
                    reinterpret_cast<std::uintptr_t>(event.target) < 0x10000 ||
                    !m_actorIsPlayer) return;

                auto isPlayer = reinterpret_cast<ActorIsPlayerFn>(m_actorIsPlayer);
                if (!isPlayer(event.target)) return;

                // The attack hook publishes this event before the native attack call.
                // Apply the sprint release on the following local-player pre-tick.
                m_ticksRemaining = std::clamp(m_releaseTicks, 1, 4);
            }, bedrocktools::events::EventPriority::Last);
    }

    if (!m_tickSubscription) {
        m_tickSubscription = bedrocktools::events::bus().subscribe<
            bedrocktools::events::LocalPlayerPreTickEvent>(
            [this](auto& event) {
                if (!enabled || m_ticksRemaining <= 0) return;
                if (!event.player ||
                    reinterpret_cast<std::uintptr_t>(event.player) < 0x10000) {
                    m_ticksRemaining = 0;
                    return;
                }

                auto* input = bedrocktools::sdk::moveInputComponent(event.player);
                if (!input) {
                    m_ticksRemaining = 0;
                    return;
                }

                const bool sprintRequested =
                    input->mRawInputState.test(MoveInputState::Flag::SprintDown) ||
                    input->mInputState.test(MoveInputState::Flag::SprintDown) ||
                    input->mFlagValues.test(static_cast<std::size_t>(
                        MoveInputComponent::Flag::Sprinting));
                if (!sprintRequested) {
                    m_ticksRemaining = 0;
                    return;
                }

                // Run late in the pre-tick event so AutoSprint cannot overwrite
                // this one-tick release earlier in the same input update.
                input->mRawInputState.set(MoveInputState::Flag::SprintDown, false);
                --m_ticksRemaining;
            }, bedrocktools::events::EventPriority::Last);
    }
}

void WTapModule::onDisable() {
    m_ticksRemaining = 0;
}

bool WTapModule::onMenuConfigChanged(std::string_view key, std::string_view value) {
    if (key != "releaseTicks") return false;

    int parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) return false;

    m_releaseTicks = std::clamp(parsed, 1, 4);
    bedrocktools::config::ConfigManager::get().save();
    return true;
}

void WTapModule::onMenuRegistered() {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("wtap").category("wtap", "WTap", "Sprint reset timing");

    ConfigNodeV2 ticks;
    ticks.id = "releaseTicks";
    ticks.key = "releaseTicks";
    ticks.title = "Sprint Release";
    ticks.description = "Number of local input ticks to release sprint after a player attack";
    ticks.category = "wtap";
    ticks.type = ConfigControlTypeV2::SliderInt;
    ticks.defaultValue = "1";
    ticks.minValue = "1";
    ticks.maxValue = "4";
    ticks.step = "1";
    schema.node(std::move(ticks));
    setConfigSchemaJson(moduleId, schema.toJson());
}

void WTapModule::loadConfig(const nlohmann::json& json) {
    Module::loadConfig(json);
    if (json.contains("releaseTicks") && json["releaseTicks"].is_number_integer())
        m_releaseTicks = std::clamp(json["releaseTicks"].get<int>(), 1, 4);
}

void WTapModule::saveConfig(nlohmann::json& json) {
    Module::saveConfig(json);
    json["releaseTicks"] = m_releaseTicks;
}
