#include "killaura.hpp"

#include "config/ConfigManager.hpp"
#include "modules/ModuleRegistry.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/events/GameModeActionEvent.hpp>
#include <bedrocktools/events/LocalPlayerTickEvent.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/world/Actor.hpp>
#include <bedrocktools/sdk/world/Dimension.hpp>
#include <pl/ModMenu.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace {
using ActorIsPlayerFn = bool (*)(void*);
using ActorIsInvisibleFn = bool (*)(void*);
using IsSolidBlockingBlockFn = bool (*)(void*, const bedrocktools::sdk::BlockPos&);
using AttackInternalFn = bool (*)(void*, void*, bool, const void*);

struct DistanceSortedActor {
    void* actor;
    float distance;
    float padding;
};
struct ActorList {
    DistanceSortedActor* begin;
    DistanceSortedActor* end;
    DistanceSortedActor* capacity;
};
using ActorFetchNearbyFn = ActorList (*)(void*, void*, int);

constexpr int kMobActorType = 0x100;
constexpr float kEyeHeight = 1.62f;
constexpr float kTargetAimHeight = 1.30f;

bool finite(const bedrocktools::sdk::Vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool hasLineOfSight(void* blockSource, IsSolidBlockingBlockFn isSolidBlockingBlock,
                    const bedrocktools::sdk::Vec3& playerPosition,
                    const bedrocktools::sdk::Vec3& targetPosition) {
    if (!blockSource || !isSolidBlockingBlock) return false;

    const bedrocktools::sdk::Vec3 start{
        playerPosition.x, playerPosition.y + kEyeHeight, playerPosition.z};
    const bedrocktools::sdk::Vec3 end{
        targetPosition.x, targetPosition.y + kTargetAimHeight, targetPosition.z};
    const float dx = end.x - start.x;
    const float dy = end.y - start.y;
    const float dz = end.z - start.z;
    const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!std::isfinite(length)) return false;

    const int samples = std::clamp(
        static_cast<int>(std::ceil(length / 0.25f)), 1, 256);
    for (int sample = 1; sample < samples; ++sample) {
        const float t = static_cast<float>(sample) / static_cast<float>(samples);
        const bedrocktools::sdk::BlockPos block{
            static_cast<int>(std::floor(start.x + dx * t)),
            static_cast<int>(std::floor(start.y + dy * t)),
            static_cast<int>(std::floor(start.z + dz * t))};
        if (isSolidBlockingBlock(blockSource, block)) return false;
    }
    return true;
}
}

KillAuraModule::KillAuraModule()
    : Module("KillAura", "Automatically attacks the nearest visible player inside the configured range.") {}

KillAuraModule::~KillAuraModule() {
    if (m_tickSubscription)
        bedrocktools::events::bus().unsubscribe(m_tickSubscription);
    if (m_actionSubscription)
        bedrocktools::events::bus().unsubscribe(m_actionSubscription);
    m_tickSubscription = 0;
    m_actionSubscription = 0;
}

void KillAuraModule::onInit() {
    using bedrocktools::memory::SignatureId;
    m_actorIsPlayer = reinterpret_cast<void*>(
        bedrocktools::memory::resolve(SignatureId::ActorIsPlayer));
    m_actorIsInvisible = reinterpret_cast<void*>(
        bedrocktools::memory::resolve(SignatureId::ActorIsInvisible));
    m_fetchNearby = reinterpret_cast<void*>(
        bedrocktools::memory::resolve(SignatureId::ActorFetchNearbyActorsSorted));
    m_isSolidBlockingBlock = reinterpret_cast<void*>(
        bedrocktools::memory::resolve(SignatureId::BlockSourceIsSolidBlockingBlock));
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

void KillAuraModule::onDisable() {
    m_lastAttack = {};
    m_gameMode = nullptr;
}

void KillAuraModule::update(bedrocktools::sdk::Player* player) {
    if (!player || reinterpret_cast<std::uintptr_t>(player) < 0x10000 ||
        ModuleRegistry::get().keybindBlocked()) return;

    const auto& registry = ModuleRegistry::get();
    const Module* triggerBot = registry.find("bedrocktools.TriggerBot");
    const Module* autoClicker = registry.find("bedrocktools.AutoClicker");
    if ((triggerBot && triggerBot->enabled) || (autoClicker && autoClicker->enabled)) return;

    const bool changedWorld = m_lastPlayer &&
        (player != m_lastPlayer || player->level() != m_lastLevel ||
         player->dimension() != m_lastDimension);
    if (changedWorld) {
        m_gameMode = nullptr;
        m_lastAttack = {};
    }
    m_lastPlayer = player;
    m_lastLevel = player->level();
    m_lastDimension = player->dimension();

    if (!m_actorIsPlayer || !m_fetchNearby || !m_isSolidBlockingBlock ||
        !m_attackInternal || !m_gameMode ||
        reinterpret_cast<std::uintptr_t>(m_gameMode) < 0x10000) return;

    auto* playerState = player->stateVectorComponent();
    if (!playerState || reinterpret_cast<std::uintptr_t>(playerState) < 0x10000) return;
    const auto origin = player->position();
    if (!finite(origin)) return;

    auto* dimension = player->dimension();
    if (!dimension || reinterpret_cast<std::uintptr_t>(dimension) < 0x10000) return;
    auto* blockSource = dimension->blockSource();
    if (!blockSource || reinterpret_cast<std::uintptr_t>(blockSource) < 0x10000) return;

    const int range = std::clamp(m_rangeBlocks, 2, 8);
    bedrocktools::sdk::Vec3 extent{
        static_cast<float>(range), static_cast<float>(range), static_cast<float>(range)};

    const auto fetchNearby = reinterpret_cast<ActorFetchNearbyFn>(m_fetchNearby);
    const auto isPlayer = reinterpret_cast<ActorIsPlayerFn>(m_actorIsPlayer);
    const auto isInvisible = reinterpret_cast<ActorIsInvisibleFn>(m_actorIsInvisible);
    const auto isSolidBlockingBlock =
        reinterpret_cast<IsSolidBlockingBlockFn>(m_isSolidBlockingBlock);
    const auto attack = reinterpret_cast<AttackInternalFn>(m_attackInternal);

    const ActorList actors = fetchNearby(player, &extent, kMobActorType);
    if (!actors.begin || !actors.end || !actors.capacity ||
        actors.end < actors.begin || actors.end > actors.capacity ||
        actors.end - actors.begin > 256) return;

    bedrocktools::sdk::Actor* bestTarget = nullptr;
    bedrocktools::sdk::Vec3 bestHitPosition{};
    float bestDistance = std::numeric_limits<float>::max();

    for (auto* it = actors.begin; it < actors.end; ++it) {
        void* candidate = it->actor;
        if (!candidate || reinterpret_cast<std::uintptr_t>(candidate) < 0x10000 ||
            candidate == player || !isPlayer(candidate)) continue;
        if (isInvisible && isInvisible(candidate)) continue;

        auto* target = reinterpret_cast<bedrocktools::sdk::Actor*>(candidate);
        auto* targetState = target->stateVectorComponent();
        if (!targetState || reinterpret_cast<std::uintptr_t>(targetState) < 0x10000) continue;

        const auto targetPosition = target->position();
        if (!finite(targetPosition)) continue;

        const float dx = targetPosition.x - origin.x;
        const float dy = targetPosition.y - origin.y;
        const float dz = targetPosition.z - origin.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(distance) || distance < 0.1f ||
            distance > static_cast<float>(range) || distance >= bestDistance) continue;

        if (!hasLineOfSight(blockSource, isSolidBlockingBlock, origin, targetPosition)) continue;

        bestTarget = target;
        bestHitPosition = {
            targetPosition.x, targetPosition.y + kTargetAimHeight, targetPosition.z};
        bestDistance = distance;
    }

    if (!bestTarget) return;

    const auto now = std::chrono::steady_clock::now();
    const auto delay = std::chrono::milliseconds(std::clamp(m_delayMs, 100, 2000));
    if (m_lastAttack.time_since_epoch().count() != 0 &&
        now - m_lastAttack < delay) return;

    // The ABI matches the GameModeAttackInternal call path already used by
    // TriggerBot and AutoClicker. This is still gated on target-build validation.
    m_lastAttack = now;
    (void)attack(m_gameMode, bestTarget, false, &bestHitPosition);
}

bool KillAuraModule::onMenuConfigChanged(std::string_view key, std::string_view value) {
    int parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) return false;

    if (key == "rangeBlocks") m_rangeBlocks = std::clamp(parsed, 2, 8);
    else if (key == "delayMs") m_delayMs = std::clamp(parsed, 100, 2000);
    else return false;

    bedrocktools::config::ConfigManager::get().save();
    return true;
}

void KillAuraModule::onMenuRegistered() {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("killaura")
        .category("killaura", "KillAura", "Target selection and attack timing");

    auto addSlider = [&schema](const char* id, const char* title, const char* description,
                               const char* defaultValue, const char* minValue,
                               const char* maxValue, const char* step) {
        ConfigNodeV2 node;
        node.id = id;
        node.key = id;
        node.title = title;
        node.description = description;
        node.category = "killaura";
        node.type = ConfigControlTypeV2::SliderInt;
        node.defaultValue = defaultValue;
        node.minValue = minValue;
        node.maxValue = maxValue;
        node.step = step;
        schema.node(std::move(node));
    };

    addSlider("rangeBlocks", "Target Range", "Maximum target distance in blocks", "4", "2", "8", "1");
    addSlider("delayMs", "Attack Delay", "Minimum delay between attack attempts", "500", "100", "2000", "25");
    setConfigSchemaJson(moduleId, schema.toJson());
}

void KillAuraModule::loadConfig(const nlohmann::json& json) {
    Module::loadConfig(json);
    if (json.contains("rangeBlocks") && json["rangeBlocks"].is_number_integer())
        m_rangeBlocks = std::clamp(json["rangeBlocks"].get<int>(), 2, 8);
    if (json.contains("delayMs") && json["delayMs"].is_number_integer())
        m_delayMs = std::clamp(json["delayMs"].get<int>(), 100, 2000);
}

void KillAuraModule::saveConfig(nlohmann::json& json) {
    Module::saveConfig(json);
    json["rangeBlocks"] = m_rangeBlocks;
    json["delayMs"] = m_delayMs;
}
