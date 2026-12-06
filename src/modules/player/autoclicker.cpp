#include "autoclicker.hpp"

#include "config/ConfigManager.hpp"
#include "modules/ModuleRegistry.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/events/GameModeActionEvent.hpp>
#include <bedrocktools/events/LocalPlayerTickEvent.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/input/MoveInput.hpp>
#include <bedrocktools/sdk/world/Actor.hpp>
#include <bedrocktools/sdk/world/HitResult.hpp>
#include <pl/ModMenu.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <utility>

namespace {
using HitResultGetEntityFn = bedrocktools::sdk::Actor* (*)(const bedrocktools::sdk::HitResult*);
using ActorIsPlayerFn = bool (*)(void*);
using ActorIsInvisibleFn = bool (*)(void*);
using AttackInternalFn = bool (*)(void*, void*, bool, const void*);

bool finite(const bedrocktools::sdk::Vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}
}

AutoClickerModule::AutoClickerModule()
    : Module("AutoClicker", "Repeats attacks at a configurable interval while the native attack input is held.") {}

AutoClickerModule::~AutoClickerModule() {
    if (m_tickSubscription) bedrocktools::events::bus().unsubscribe(m_tickSubscription);
    if (m_actionSubscription) bedrocktools::events::bus().unsubscribe(m_actionSubscription);
    m_tickSubscription = 0;
    m_actionSubscription = 0;
}

void AutoClickerModule::onInit() {
    using bedrocktools::memory::SignatureId;
    m_hitResultGetEntity = reinterpret_cast<void*>(
        bedrocktools::memory::resolve(SignatureId::HitResultGetEntity));
    m_actorIsPlayer = reinterpret_cast<void*>(
        bedrocktools::memory::resolve(SignatureId::ActorIsPlayer));
    m_actorIsInvisible = reinterpret_cast<void*>(
        bedrocktools::memory::resolve(SignatureId::ActorIsInvisible));
    m_attackInternal = reinterpret_cast<void*>(
        bedrocktools::memory::resolve(SignatureId::GameModeAttackInternal));

    if (!m_actionSubscription) {
        m_actionSubscription = bedrocktools::events::bus().subscribe<
            bedrocktools::events::GameModeActionEvent>(
            [this](auto& event) {
                if (enabled && event.gameMode &&
                    reinterpret_cast<std::uintptr_t>(event.gameMode) >= 0x10000) {
                    m_gameMode = event.gameMode;
                }
            });
    }
    if (!m_tickSubscription) {
        m_tickSubscription = bedrocktools::events::bus().subscribe<
            bedrocktools::events::LocalPlayerTickEvent>(
            [this](auto& event) {
                if (enabled) update(event.player);
            });
    }
}

void AutoClickerModule::onDisable() {
    m_lastAttack = {};
    m_attacking = false;
    m_gameMode = nullptr;
    m_lastPlayer = nullptr;
    m_lastLevel = nullptr;
    m_lastDimension = nullptr;
}

void AutoClickerModule::update(bedrocktools::sdk::Player* player) {
    if (!player || ModuleRegistry::get().keybindBlocked()) return;
    const Module* triggerBot = ModuleRegistry::get().find("bedrocktools.TriggerBot");
    if (triggerBot && triggerBot->enabled) return;

    const bool changedWorld = m_lastPlayer &&
        (player != m_lastPlayer || player->level() != m_lastLevel || player->dimension() != m_lastDimension);
    if (changedWorld) {
        m_gameMode = nullptr;
        m_lastAttack = {};
    }
    m_lastPlayer = player;
    m_lastLevel = player->level();
    m_lastDimension = player->dimension();

    if (!m_gameMode || reinterpret_cast<std::uintptr_t>(m_gameMode) < 0x10000 ||
        !m_hitResultGetEntity || !m_actorIsPlayer || !m_attackInternal) return;

    auto* input = bedrocktools::sdk::moveInputComponent(player);
    if (!input || !input->mRawInputState.test(MoveInputState::Flag::BlockSelectDown)) return;

    auto* level = player->level();
    if (!level || reinterpret_cast<std::uintptr_t>(level) < 0x10000) return;
    auto* hitResult = level->storedHitResult();
    if (!hitResult || reinterpret_cast<std::uintptr_t>(hitResult) < 0x10000) return;

    auto getEntity = reinterpret_cast<HitResultGetEntityFn>(m_hitResultGetEntity);
    auto isPlayer = reinterpret_cast<ActorIsPlayerFn>(m_actorIsPlayer);
    auto isInvisible = reinterpret_cast<ActorIsInvisibleFn>(m_actorIsInvisible);
    auto attack = reinterpret_cast<AttackInternalFn>(m_attackInternal);

    auto* target = getEntity(hitResult);
    if (!target || reinterpret_cast<std::uintptr_t>(target) < 0x10000 ||
        target == player || !isPlayer(target)) return;
    if (isInvisible && isInvisible(target)) return;

    auto* playerState = player->stateVectorComponent();
    auto* targetState = target->stateVectorComponent();
    if (!playerState || reinterpret_cast<std::uintptr_t>(playerState) < 0x10000 ||
        !targetState || reinterpret_cast<std::uintptr_t>(targetState) < 0x10000) return;
    const auto origin = player->position();
    const auto targetPosition = target->position();
    if (!finite(origin) || !finite(targetPosition)) return;
    const float dx = targetPosition.x - origin.x;
    const float dy = targetPosition.y - origin.y;
    const float dz = targetPosition.z - origin.z;
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!std::isfinite(distance) || distance > static_cast<float>(std::clamp(m_rangeBlocks, 2, 8))) return;

    const auto now = std::chrono::steady_clock::now();
    const auto delay = std::chrono::milliseconds(std::clamp(m_delayMs, 100, 1000));
    if (m_lastAttack.time_since_epoch().count() != 0 && now - m_lastAttack < delay) return;
    if (m_attacking) return;

    const auto& hitPosition = hitResult->position();
    if (!finite(hitPosition)) return;

    m_attacking = true;
    m_lastAttack = now;
    (void)attack(m_gameMode, target, false, &hitPosition);
    m_attacking = false;
}

bool AutoClickerModule::onMenuConfigChanged(std::string_view key, std::string_view value) {
    int parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) return false;

    if (key == "rangeBlocks") m_rangeBlocks = std::clamp(parsed, 2, 8);
    else if (key == "delayMs") m_delayMs = std::clamp(parsed, 100, 1000);
    else return false;

    bedrocktools::config::ConfigManager::get().save();
    return true;
}

void AutoClickerModule::onMenuRegistered() {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("clicker").category("clicker", "Clicker", "Automatic attack interval settings");

    auto addSlider = [&schema](const char* id, const char* title, const char* description,
                               const char* defaultValue, const char* minValue,
                               const char* maxValue, const char* step) {
        ConfigNodeV2 node;
        node.id = id;
        node.key = id;
        node.title = title;
        node.description = description;
        node.category = "clicker";
        node.type = ConfigControlTypeV2::SliderInt;
        node.defaultValue = defaultValue;
        node.minValue = minValue;
        node.maxValue = maxValue;
        node.step = step;
        schema.node(std::move(node));
    };

    addSlider("rangeBlocks", "Maximum Range", "Maximum attack distance in blocks", "5", "2", "8", "1");
    addSlider("delayMs", "Click Interval", "Minimum delay between repeated attacks", "150", "100", "1000", "25");
    setConfigSchemaJson(moduleId, schema.toJson());
}

void AutoClickerModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    if (j.contains("rangeBlocks") && j["rangeBlocks"].is_number_integer())
        m_rangeBlocks = std::clamp(j["rangeBlocks"].get<int>(), 2, 8);
    if (j.contains("delayMs") && j["delayMs"].is_number_integer())
        m_delayMs = std::clamp(j["delayMs"].get<int>(), 100, 1000);
}

void AutoClickerModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["rangeBlocks"] = m_rangeBlocks;
    j["delayMs"] = m_delayMs;
}
