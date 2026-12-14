#include "aimassist.hpp"

#include "config/ConfigManager.hpp"
#include "modules/ModuleRegistry.hpp"
#include "core/memory/Hooks.hpp"
#include <bedrocktools/events/LocalPlayerTickEvent.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/world/Actor.hpp>
#include <pl/ModMenu.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace {
using TurnDeltaFn = void (*)(bedrocktools::sdk::Player*, bedrocktools::sdk::Vec2*);
using ActorIsPlayerFn = bool (*)(void*);
using ActorIsInvisibleFn = bool (*)(void*);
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
constexpr float kDegreesToRadians = 0.01745329251994329577f;
constexpr float kRadiansToDegrees = 57.295779513082320876f;
constexpr auto kTargetLifetime = std::chrono::milliseconds(250);

AimAssistModule* g_aimAssist = nullptr;
TurnDeltaFn g_turnDeltaOriginal = nullptr;
ActorIsPlayerFn g_actorIsPlayer = nullptr;
ActorIsInvisibleFn g_actorIsInvisible = nullptr;
ActorFetchNearbyFn g_actorFetchNearby = nullptr;

float wrapDegrees(float value) {
    while (value > 180.0f) value -= 360.0f;
    while (value < -180.0f) value += 360.0f;
    return value;
}

bool finite(const bedrocktools::sdk::Vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}
}

void aimAssistTurnDeltaHook(bedrocktools::sdk::Player* player, bedrocktools::sdk::Vec2* delta) {
    if (g_aimAssist && g_aimAssist->enabled && player && delta) {
        g_aimAssist->adjustTurn(player, delta);
    }
    if (g_turnDeltaOriginal) g_turnDeltaOriginal(player, delta);
}

AimAssistModule::AimAssistModule()
    : Module("Aim Assist", "Gently guides touch aim toward a nearby player while you are turning.") {
    g_aimAssist = this;
}

AimAssistModule::~AimAssistModule() {
    if (m_tickSubscription) {
        bedrocktools::events::bus().unsubscribe(m_tickSubscription);
        m_tickSubscription = 0;
    }
    if (g_aimAssist == this) g_aimAssist = nullptr;
    if (m_hookHandle) {
        bedrocktools::hooks::remove(reinterpret_cast<bedrocktools::hooks::Handle>(m_hookHandle));
        m_hookHandle = nullptr;
    }
}

void AimAssistModule::onInit() {
    const auto turnAddress = bedrocktools::memory::resolve(
        bedrocktools::memory::SignatureId::LocalPlayerApplyTurnDelta);
    const auto playerAddress = bedrocktools::memory::resolve(
        bedrocktools::memory::SignatureId::ActorIsPlayer);
    const auto invisibleAddress = bedrocktools::memory::resolve(
        bedrocktools::memory::SignatureId::ActorIsInvisible);
    const auto nearbyAddress = bedrocktools::memory::resolve(
        bedrocktools::memory::SignatureId::ActorFetchNearbyActorsSorted);

    g_actorIsPlayer = reinterpret_cast<ActorIsPlayerFn>(playerAddress);
    g_actorIsInvisible = reinterpret_cast<ActorIsInvisibleFn>(invisibleAddress);
    g_actorFetchNearby = reinterpret_cast<ActorFetchNearbyFn>(nearbyAddress);

    if (turnAddress && !m_hookHandle) {
        m_hookHandle = bedrocktools::hooks::install(
            reinterpret_cast<void*>(turnAddress),
            reinterpret_cast<void*>(aimAssistTurnDeltaHook),
            reinterpret_cast<void**>(&g_turnDeltaOriginal));
    }

    if (!m_tickSubscription) {
        m_tickSubscription = bedrocktools::events::bus().subscribe<
            bedrocktools::events::LocalPlayerTickEvent>(
            [this](auto& event) {
                if (enabled) updateTarget(event.player);
            });
    }
}

void AimAssistModule::onDisable() {
    std::lock_guard lock(m_mutex);
    m_localPlayer = nullptr;
    m_hasTarget = false;
    m_targetUpdatedAt = {};
}

void AimAssistModule::updateTarget(bedrocktools::sdk::Player* player) {
    if (!player || !g_actorFetchNearby || !g_actorIsPlayer) {
        std::lock_guard lock(m_mutex);
        m_localPlayer = player;
        m_hasTarget = false;
        return;
    }

    const auto origin = player->position();
    const auto rotation = player->rotation();
    if (!finite(origin) || !std::isfinite(rotation.x) || !std::isfinite(rotation.y)) {
        std::lock_guard lock(m_mutex);
        m_localPlayer = player;
        m_hasTarget = false;
        return;
    }

    int range = 7;
    int fov = 35;
    {
        std::lock_guard lock(m_mutex);
        range = m_rangeBlocks;
        fov = m_fovDegrees;
    }

    bedrocktools::sdk::Vec3 extent{
        static_cast<float>(range), static_cast<float>(range), static_cast<float>(range)};
    ActorList actors = g_actorFetchNearby(player, &extent, kMobActorType);
    if (!actors.begin || !actors.end || !actors.capacity ||
        actors.end < actors.begin || actors.end > actors.capacity ||
        actors.end - actors.begin > 256) {
        std::lock_guard lock(m_mutex);
        m_localPlayer = player;
        m_hasTarget = false;
        return;
    }

    float bestScore = std::numeric_limits<float>::max();
    bedrocktools::sdk::Vec3 bestPosition{};
    bool found = false;

    for (auto* it = actors.begin; it < actors.end; ++it) {
        void* actor = it->actor;
        if (!actor || actor == player || !g_actorIsPlayer(actor)) continue;
        if (g_actorIsInvisible && g_actorIsInvisible(actor)) continue;

        const auto target = reinterpret_cast<bedrocktools::sdk::Actor*>(actor)->position();
        if (!finite(target)) continue;

        const float dx = target.x - origin.x;
        const float dy = target.y + 1.30f - (origin.y + 1.62f);
        const float dz = target.z - origin.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(distance) || distance < 0.1f ||
            distance > static_cast<float>(range)) continue;

        const float horizontal = std::sqrt(dx * dx + dz * dz);
        const float desiredYaw = std::atan2(-dx, dz) * kRadiansToDegrees;
        const float desiredPitch = -std::atan2(dy, horizontal) * kRadiansToDegrees;
        const float yawError = wrapDegrees(desiredYaw - rotation.y);
        const float pitchError = wrapDegrees(desiredPitch - rotation.x);
        const float angularError = std::sqrt(
            yawError * yawError + pitchError * pitchError);
        if (!std::isfinite(angularError) || angularError > static_cast<float>(fov)) continue;

        const float score = angularError + distance * 0.15f;
        if (score < bestScore) {
            bestScore = score;
            bestPosition = target;
            found = true;
        }
    }

    std::lock_guard lock(m_mutex);
    m_localPlayer = player;
    m_hasTarget = found;
    m_targetPosition = bestPosition;
    m_targetUpdatedAt = found ? std::chrono::steady_clock::now()
                              : std::chrono::steady_clock::time_point{};
}

void AimAssistModule::adjustTurn(
    bedrocktools::sdk::Player* player, bedrocktools::sdk::Vec2* delta) {
    const auto& registry = ModuleRegistry::get();
    const Module* bowAim = registry.find("bedrocktools.Bow Aimbot");
    const Module* projectileAim = registry.find("bedrocktools.Projectile Aimbot");
    if ((bowAim && bowAim->enabled) || (projectileAim && projectileAim->enabled)) return;
    if (!player || !delta || !std::isfinite(delta->x) || !std::isfinite(delta->y) ||
        std::abs(delta->x) + std::abs(delta->y) < 0.05f) return;

    bedrocktools::sdk::Vec3 target{};
    int fov = 35;
    int strength = 18;
    {
        std::lock_guard lock(m_mutex);
        if (!m_hasTarget || player != m_localPlayer ||
            std::chrono::steady_clock::now() - m_targetUpdatedAt > kTargetLifetime) return;
        target = m_targetPosition;
        fov = m_fovDegrees;
        strength = m_strengthPercent;
    }

    const auto origin = player->position();
    const auto rotation = player->rotation();
    if (!finite(origin) || !finite(target) ||
        !std::isfinite(rotation.x) || !std::isfinite(rotation.y)) return;

    const float dx = target.x - origin.x;
    const float dy = target.y + 1.30f - (origin.y + 1.62f);
    const float dz = target.z - origin.z;
    const float horizontal = std::sqrt(dx * dx + dz * dz);
    if (horizontal < 0.05f) return;

    const float desiredYaw = std::atan2(-dx, dz) * kRadiansToDegrees;
    const float desiredPitch = -std::atan2(dy, horizontal) * kRadiansToDegrees;
    const float yawError = wrapDegrees(desiredYaw - rotation.y);
    const float pitchError = wrapDegrees(desiredPitch - rotation.x);
    const float angularError = std::sqrt(yawError * yawError + pitchError * pitchError);
    if (!std::isfinite(angularError) || angularError > static_cast<float>(fov)) return;

    const float amount = static_cast<float>(strength) / 100.0f;
    constexpr float maxAdjustmentPerTurn = 2.5f;
    delta->x += std::clamp(pitchError * amount, -maxAdjustmentPerTurn, maxAdjustmentPerTurn);
    delta->y += std::clamp(yawError * amount, -maxAdjustmentPerTurn, maxAdjustmentPerTurn);
}

bool AimAssistModule::onMenuConfigChanged(std::string_view key, std::string_view value) {
    int parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) return false;

    {
        std::lock_guard lock(m_mutex);
        if (key == "rangeBlocks") m_rangeBlocks = std::clamp(parsed, 3, 8);
        else if (key == "fovDegrees") m_fovDegrees = std::clamp(parsed, 10, 90);
        else if (key == "strengthPercent") m_strengthPercent = std::clamp(parsed, 5, 40);
        else return false;
    }
    bedrocktools::config::ConfigManager::get().save();
    return true;
}

void AimAssistModule::onMenuRegistered() {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("aim").category("aim", "Aim", "Touch aim assistance");

    auto addSlider = [&schema](const char* id, const char* title, const char* description,
                               const char* defaultValue, const char* minValue,
                               const char* maxValue, const char* step) {
        ConfigNodeV2 node;
        node.id = id;
        node.key = id;
        node.title = title;
        node.description = description;
        node.category = "aim";
        node.type = ConfigControlTypeV2::SliderInt;
        node.defaultValue = defaultValue;
        node.minValue = minValue;
        node.maxValue = maxValue;
        node.step = step;
        schema.node(std::move(node));
    };

    addSlider("rangeBlocks", "Target Range", "Maximum distance for a target", "7", "3", "8", "1");
    addSlider("fovDegrees", "Aim FOV", "Maximum angle from your current aim", "35", "10", "90", "5");
    addSlider("strengthPercent", "Strength", "How strongly aim is guided while turning", "18", "5", "40", "1");
    setConfigSchemaJson(moduleId, schema.toJson());
}

void AimAssistModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    std::lock_guard lock(m_mutex);
    if (j.contains("rangeBlocks")) m_rangeBlocks = std::clamp(j["rangeBlocks"].get<int>(), 3, 8);
    if (j.contains("fovDegrees")) m_fovDegrees = std::clamp(j["fovDegrees"].get<int>(), 10, 90);
    if (j.contains("strengthPercent")) m_strengthPercent = std::clamp(j["strengthPercent"].get<int>(), 5, 40);
}

void AimAssistModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    std::lock_guard lock(m_mutex);
    j["rangeBlocks"] = m_rangeBlocks;
    j["fovDegrees"] = m_fovDegrees;
    j["strengthPercent"] = m_strengthPercent;
}
