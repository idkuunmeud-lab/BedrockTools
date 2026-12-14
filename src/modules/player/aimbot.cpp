#include "aimbot.hpp"

#include "config/ConfigManager.hpp"
#include "modules/ModuleRegistry.hpp"
#include <bedrocktools/events/EventBus.hpp>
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
using ActorIsPlayerFn = bool (*)(void*);
using ActorIsInvisibleFn = bool (*)(void*);
using SetHeadRotationFn = void (*)(bedrocktools::sdk::Player*, float, float);
using IsSolidBlockingBlockFn = bool (*)(void*, const bedrocktools::sdk::BlockPos&);
struct DistanceSortedActor { void* actor; float distance; float padding; };
struct ActorList { DistanceSortedActor* begin; DistanceSortedActor* end; DistanceSortedActor* capacity; };
using ActorFetchNearbyFn = ActorList (*)(void*, void*, int);

constexpr int kMobActorType = 0x100;
constexpr float kRadiansToDegrees = 57.295779513082320876f;

float wrapDegrees(float value) {
    while (value > 180.0f) value -= 360.0f;
    while (value < -180.0f) value += 360.0f;
    return value;
}

bool finite(const bedrocktools::sdk::Vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}
}

AimbotModule::AimbotModule()
    : Module("Aimbot", "Automatically turns your view toward the best valid player target in range and within your configured FOV.") {}

AimbotModule::~AimbotModule() {
    if (m_tickSubscription) {
        bedrocktools::events::bus().unsubscribe(m_tickSubscription);
        m_tickSubscription = 0;
    }
}

void AimbotModule::onInit() {
    using bedrocktools::memory::SignatureId;
    m_actorIsPlayer = reinterpret_cast<void*>(bedrocktools::memory::resolve(SignatureId::ActorIsPlayer));
    m_actorIsInvisible = reinterpret_cast<void*>(bedrocktools::memory::resolve(SignatureId::ActorIsInvisible));
    m_fetchNearby = reinterpret_cast<void*>(bedrocktools::memory::resolve(SignatureId::ActorFetchNearbyActorsSorted));
    m_setHeadRotation = reinterpret_cast<void*>(bedrocktools::memory::resolve(SignatureId::ActorSetHeadRotation));
    m_isSolidBlockingBlock = reinterpret_cast<void*>(bedrocktools::memory::resolve(SignatureId::BlockSourceIsSolidBlockingBlock));

    if (!m_tickSubscription) {
        m_tickSubscription = bedrocktools::events::bus().subscribe<
            bedrocktools::events::LocalPlayerTickEvent>(
            [this](auto& event) {
                if (enabled) update(event.player);
            });
    }
}

void AimbotModule::onDisable() {
    // Do not retain actor pointers or apply another rotation after the module is disabled.
}

void AimbotModule::update(bedrocktools::sdk::Player* player) {
    if (!player || !m_actorIsPlayer || !m_fetchNearby || !m_setHeadRotation) return;
    const auto& registry = ModuleRegistry::get();
    const Module* aimAssist = registry.find("bedrocktools.Aim Assist");
    const Module* bowAim = registry.find("bedrocktools.Bow Aimbot");
    const Module* projectileAim = registry.find("bedrocktools.Projectile Aimbot");
    if ((aimAssist && aimAssist->enabled) || (bowAim && bowAim->enabled) ||
        (projectileAim && projectileAim->enabled)) return;

    auto* playerState = player->stateVectorComponent();
    if (!playerState || reinterpret_cast<std::uintptr_t>(playerState) < 0x10000) return;
    const auto origin = player->position();
    const auto currentRotation = player->rotation();
    if (!finite(origin) || !std::isfinite(currentRotation.x) || !std::isfinite(currentRotation.y)) return;

    const int range = std::clamp(m_rangeBlocks, 3, 12);
    const int fov = std::clamp(m_fovDegrees, 5, 180);
    bedrocktools::sdk::Vec3 extent{
        static_cast<float>(range), static_cast<float>(range), static_cast<float>(range)};
    auto fetchNearby = reinterpret_cast<ActorFetchNearbyFn>(m_fetchNearby);
    auto isPlayer = reinterpret_cast<ActorIsPlayerFn>(m_actorIsPlayer);
    auto isInvisible = reinterpret_cast<ActorIsInvisibleFn>(m_actorIsInvisible);
    auto setHeadRotation = reinterpret_cast<SetHeadRotationFn>(m_setHeadRotation);
    auto isSolidBlockingBlock = reinterpret_cast<IsSolidBlockingBlockFn>(m_isSolidBlockingBlock);
    auto* dimension = player->dimension();
    void* blockSource = dimension && reinterpret_cast<std::uintptr_t>(dimension) >= 0x10000
        ? dimension->blockSource() : nullptr;
    if (reinterpret_cast<std::uintptr_t>(blockSource) < 0x10000) blockSource = nullptr;

    const ActorList actors = fetchNearby(player, &extent, kMobActorType);
    if (!actors.begin || !actors.end || !actors.capacity ||
        actors.end < actors.begin || actors.end > actors.capacity ||
        actors.end - actors.begin > 256) return;

    float bestScore = std::numeric_limits<float>::max();
    bedrocktools::sdk::Vec2 bestRotation{};
    bool found = false;

    for (auto* it = actors.begin; it < actors.end; ++it) {
        void* candidate = it->actor;
        if (!candidate || reinterpret_cast<std::uintptr_t>(candidate) < 0x10000 ||
            candidate == player || !isPlayer(candidate)) continue;
        if (isInvisible && isInvisible(candidate)) continue;

        auto* targetActor = reinterpret_cast<bedrocktools::sdk::Actor*>(candidate);
        auto* targetState = targetActor->stateVectorComponent();
        if (!targetState || reinterpret_cast<std::uintptr_t>(targetState) < 0x10000) continue;
        const auto target = targetActor->position();
        if (!finite(target)) continue;

        if (blockSource && isSolidBlockingBlock) {
            const bedrocktools::sdk::Vec3 start{origin.x, origin.y + 1.62f, origin.z};
            const bedrocktools::sdk::Vec3 end{target.x, target.y + 1.30f, target.z};
            const float sx = end.x - start.x;
            const float sy = end.y - start.y;
            const float sz = end.z - start.z;
            const float lineLength = std::sqrt(sx * sx + sy * sy + sz * sz);
            const int samples = std::clamp(static_cast<int>(std::ceil(lineLength / 0.25f)), 1, 256);
            bool blocked = false;
            for (int sample = 1; sample < samples; ++sample) {
                const float t = static_cast<float>(sample) / static_cast<float>(samples);
                const bedrocktools::sdk::BlockPos block{
                    static_cast<int>(std::floor(start.x + sx * t)),
                    static_cast<int>(std::floor(start.y + sy * t)),
                    static_cast<int>(std::floor(start.z + sz * t))};
                if (isSolidBlockingBlock(blockSource, block)) { blocked = true; break; }
            }
            if (blocked) continue;
        }

        const float dx = target.x - origin.x;
        const float dy = target.y + 1.30f - (origin.y + 1.62f);
        const float dz = target.z - origin.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(distance) || distance < 0.1f || distance > static_cast<float>(range)) continue;

        const float horizontal = std::sqrt(dx * dx + dz * dz);
        if (horizontal < 0.05f) continue;

        const float yaw = std::atan2(-dx, dz) * kRadiansToDegrees;
        const float pitch = -std::atan2(dy, horizontal) * kRadiansToDegrees;
        const float yawError = wrapDegrees(yaw - currentRotation.y);
        const float pitchError = wrapDegrees(pitch - currentRotation.x);
        const float angle = std::sqrt(yawError * yawError + pitchError * pitchError);
        if (!std::isfinite(angle) || angle > static_cast<float>(fov)) continue;

        const float score = angle + distance * 0.12f;
        if (score < bestScore) {
            bestScore = score;
            bestRotation = {pitch, yaw};
            found = true;
        }
    }

    if (!found) return;

    // Actor::rotation() reads a Vec2 at the start of the actor rotation component.
    // Check the component pointer before writing, then synchronize the head rotation
    // through the version-resolved native setter used by the Freecam implementation.
    void* rotationComponent = player->rotationComponent();
    if (!rotationComponent || reinterpret_cast<std::uintptr_t>(rotationComponent) < 0x10000) return;
    *reinterpret_cast<bedrocktools::sdk::Vec2*>(rotationComponent) = bestRotation;
    setHeadRotation(player, bestRotation.x, bestRotation.y);
}

bool AimbotModule::onMenuConfigChanged(std::string_view key, std::string_view value) {
    int parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) return false;

    if (key == "rangeBlocks") m_rangeBlocks = std::clamp(parsed, 3, 12);
    else if (key == "fovDegrees") m_fovDegrees = std::clamp(parsed, 5, 180);
    else return false;

    bedrocktools::config::ConfigManager::get().save();
    return true;
}

void AimbotModule::onMenuRegistered() {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("aimbot").category("aimbot", "Aimbot", "Automatic player targeting");

    auto addSlider = [&schema](const char* id, const char* title, const char* description,
                               const char* defaultValue, const char* minValue,
                               const char* maxValue, const char* step) {
        ConfigNodeV2 node;
        node.id = id;
        node.key = id;
        node.title = title;
        node.description = description;
        node.category = "aimbot";
        node.type = ConfigControlTypeV2::SliderInt;
        node.defaultValue = defaultValue;
        node.minValue = minValue;
        node.maxValue = maxValue;
        node.step = step;
        schema.node(std::move(node));
    };

    addSlider("rangeBlocks", "Target Range", "Maximum target distance in blocks", "7", "3", "12", "1");
    addSlider("fovDegrees", "Target FOV", "Maximum angle from your current view", "70", "5", "180", "5");
    setConfigSchemaJson(moduleId, schema.toJson());
}

void AimbotModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    if (j.contains("rangeBlocks") && j["rangeBlocks"].is_number_integer())
        m_rangeBlocks = std::clamp(j["rangeBlocks"].get<int>(), 3, 12);
    if (j.contains("fovDegrees") && j["fovDegrees"].is_number_integer())
        m_fovDegrees = std::clamp(j["fovDegrees"].get<int>(), 5, 180);
}

void AimbotModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["rangeBlocks"] = m_rangeBlocks;
    j["fovDegrees"] = m_fovDegrees;
}
