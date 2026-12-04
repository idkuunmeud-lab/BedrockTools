#include "projectileaim.hpp"

#include "config/ConfigManager.hpp"
#include "modules/ModuleRegistry.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/events/LocalPlayerTickEvent.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <bedrocktools/sdk/world/Actor.hpp>
#include <pl/ModMenu.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>

namespace {
using ActorIsPlayerFn = bool (*)(void*);
using ActorIsInvisibleFn = bool (*)(void*);
using SetHeadRotationFn = void (*)(bedrocktools::sdk::Player*, float, float);
struct DistanceSortedActor { void* actor; float distance; float padding; };
struct ActorList { DistanceSortedActor* begin; DistanceSortedActor* end; DistanceSortedActor* capacity; };
using ActorFetchNearbyFn = ActorList (*)(void*, void*, int);
using GetCarriedItemFn = const void* (*)(const void*);
using GetDescriptionIdFn = const std::string& (*)(const void*);

constexpr int kMobActorType = 0x100;
constexpr float kRadiansToDegrees = 57.295779513082320876f;
constexpr float kDegreesToRadians = 0.01745329251994329577f;
constexpr float kTickSeconds = 0.05f;

struct ProjectilePhysics { float speed; float gravity; };

float wrapDegrees(float value) {
    while (value > 180.0f) value -= 360.0f;
    while (value < -180.0f) value += 360.0f;
    return value;
}

bool finite(const bedrocktools::sdk::Vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool heldItemIdentifier(const bedrocktools::sdk::Player* player, std::string& result) {
    if (!player) return false;
    auto table = *reinterpret_cast<void* const* const*>(player);
    if (!table || !table[bedrocktools::sdk::offsets::VTable::PlayerGetCarriedItem]) return false;

    const void* stack = reinterpret_cast<GetCarriedItemFn>(
        table[bedrocktools::sdk::offsets::VTable::PlayerGetCarriedItem])(player);
    if (!stack || reinterpret_cast<std::uintptr_t>(stack) < 0x10000) return false;

    const auto* counter = *reinterpret_cast<const void* const*>(
        reinterpret_cast<std::uintptr_t>(stack) +
        bedrocktools::sdk::offsets::Inventory::ItemStackItemCounter);
    if (!counter || reinterpret_cast<std::uintptr_t>(counter) < 0x10000) return false;

    const auto* item = *reinterpret_cast<const void* const*>(counter);
    if (!item || reinterpret_cast<std::uintptr_t>(item) < 0x10000) return false;

    auto itemTable = *reinterpret_cast<void* const* const*>(item);
    const auto slot = bedrocktools::sdk::offsets::Inventory::ItemGetDescriptionIdVtableIndex;
    if (!itemTable || !itemTable[slot]) return false;

    const auto& id = reinterpret_cast<GetDescriptionIdFn>(itemTable[slot])(item);
    if (id.empty() || id.size() > 128) return false;
    result = id;
    return true;
}

bool physicsFor(const std::string& id, ProjectileAimModule::Mode mode, ProjectilePhysics& out) {
    if (mode == ProjectileAimModule::Mode::Bow) {
        if (id.find("crossbow") != std::string::npos) {
            out = {3.15f, 0.05f};
            return true;
        }
        if (id.find("bow") != std::string::npos) {
            out = {3.00f, 0.05f};
            return true;
        }
        return false;
    }

    if (id.find("ender_pearl") != std::string::npos) {
        out = {1.50f, 0.03f};
        return true;
    }
    if (id.find("snowball") != std::string::npos || id.find("egg") != std::string::npos) {
        out = {1.50f, 0.045f};
        return true;
    }
    if (id.find("trident") != std::string::npos) {
        out = {2.50f, 0.05f};
        return true;
    }
    return false;
}

// Solves the no-drag ballistic equation for the lower-angle arc.
// Gravity and launch speed are per-tick estimates, matching the existing trajectory preview.
bool solvePitch(float horizontal, float vertical, const ProjectilePhysics& physics, float& pitchDegrees) {
    if (!std::isfinite(horizontal) || !std::isfinite(vertical) ||
        horizontal < 0.05f || physics.speed <= 0.0f || physics.gravity <= 0.0f) return false;

    const float v2 = physics.speed * physics.speed;
    const float discriminant = v2 * v2 -
        physics.gravity * (physics.gravity * horizontal * horizontal + 2.0f * vertical * v2);
    if (!std::isfinite(discriminant) || discriminant < 0.0f) return false;

    const float tangent = (v2 - std::sqrt(discriminant)) / (physics.gravity * horizontal);
    const float angle = std::atan(tangent);
    pitchDegrees = -angle * kRadiansToDegrees;
    return std::isfinite(pitchDegrees);
}
}

ProjectileAimModule::ProjectileAimModule(const char* name, const char* description, Mode mode)
    : Module(name, description), m_mode(mode) {}

ProjectileAimModule::~ProjectileAimModule() {
    if (m_tickSubscription) {
        bedrocktools::events::bus().unsubscribe(m_tickSubscription);
        m_tickSubscription = 0;
    }
}

void ProjectileAimModule::onInit() {
    using bedrocktools::memory::SignatureId;
    m_actorIsPlayer = reinterpret_cast<void*>(bedrocktools::memory::resolve(SignatureId::ActorIsPlayer));
    m_actorIsInvisible = reinterpret_cast<void*>(bedrocktools::memory::resolve(SignatureId::ActorIsInvisible));
    m_fetchNearby = reinterpret_cast<void*>(bedrocktools::memory::resolve(SignatureId::ActorFetchNearbyActorsSorted));
    m_setHeadRotation = reinterpret_cast<void*>(bedrocktools::memory::resolve(SignatureId::ActorSetHeadRotation));

    if (!m_tickSubscription) {
        m_tickSubscription = bedrocktools::events::bus().subscribe<
            bedrocktools::events::LocalPlayerTickEvent>(
            [this](auto& event) {
                if (enabled) update(event.player);
            });
    }
}

void ProjectileAimModule::onDisable() {
    m_motionSamples.clear();
    m_lastPlayer = nullptr;
    m_lastLevel = nullptr;
    m_lastDimension = nullptr;
}

void ProjectileAimModule::update(bedrocktools::sdk::Player* player) {
    // Keep the two projectile aim modes from fighting over the same camera rotation.
    // Bow Aimbot has deterministic priority if both toggles are enabled.
    const auto& registry = ModuleRegistry::get();
    const Module* bowAimbot = registry.find("bedrocktools.Bow Aimbot");
    const Module* projectileAimbot = registry.find("bedrocktools.Projectile Aimbot");
    if ((m_mode == Mode::Bow && projectileAimbot && projectileAimbot->enabled) ||
        (m_mode == Mode::Thrown && bowAimbot && bowAimbot->enabled)) {
        m_motionSamples.clear();
        return;
    }
    if (!player || !m_actorIsPlayer || !m_fetchNearby || !m_setHeadRotation) {
        m_motionSamples.clear();
        return;
    }

    std::string heldItem;
    ProjectilePhysics physics{};
    if (!heldItemIdentifier(player, heldItem) || !physicsFor(heldItem, m_mode, physics)) {
        m_motionSamples.clear();
        return;
    }

    if (player != m_lastPlayer || player->level() != m_lastLevel || player->dimension() != m_lastDimension) {
        m_motionSamples.clear();
        m_lastPlayer = player;
        m_lastLevel = player->level();
        m_lastDimension = player->dimension();
    }

    auto* playerState = player->stateVectorComponent();
    if (!playerState || reinterpret_cast<std::uintptr_t>(playerState) < 0x10000) return;
    const auto origin = player->position();
    const auto currentRotation = player->rotation();
    if (!finite(origin) || !std::isfinite(currentRotation.x) || !std::isfinite(currentRotation.y)) return;

    const int range = std::clamp(m_rangeBlocks, 3, 64);
    const int fov = std::clamp(m_fovDegrees, 5, 180);
    bedrocktools::sdk::Vec3 extent{
        static_cast<float>(range), static_cast<float>(range), static_cast<float>(range)};
    auto fetchNearby = reinterpret_cast<ActorFetchNearbyFn>(m_fetchNearby);
    auto isPlayer = reinterpret_cast<ActorIsPlayerFn>(m_actorIsPlayer);
    auto isInvisible = reinterpret_cast<ActorIsInvisibleFn>(m_actorIsInvisible);
    auto setHeadRotation = reinterpret_cast<SetHeadRotationFn>(m_setHeadRotation);

    const ActorList actors = fetchNearby(player, &extent, kMobActorType);
    if (!actors.begin || !actors.end || !actors.capacity ||
        actors.end < actors.begin || actors.end > actors.capacity ||
        actors.end - actors.begin > 256) return;

    const auto now = std::chrono::steady_clock::now();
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

        bedrocktools::sdk::Vec3 velocity{};
        auto sample = m_motionSamples.find(candidate);
        if (sample != m_motionSamples.end()) {
            const float dt = std::chrono::duration<float>(now - sample->second.sampledAt).count();
            if (dt >= 0.025f && dt <= 0.5f) {
                velocity = {
                    (target.x - sample->second.position.x) / dt,
                    (target.y - sample->second.position.y) / dt,
                    (target.z - sample->second.position.z) / dt
                };
                velocity.x = std::clamp(velocity.x, -10.0f, 10.0f);
                velocity.y = std::clamp(velocity.y, -10.0f, 10.0f);
                velocity.z = std::clamp(velocity.z, -10.0f, 10.0f);
            }
        }
        m_motionSamples[candidate] = {target, now};

        const float dx = target.x - origin.x;
        const float dz = target.z - origin.z;
        const float horizontal = std::sqrt(dx * dx + dz * dz);
        if (!std::isfinite(horizontal) || horizontal < 0.05f ||
            horizontal > static_cast<float>(range)) continue;

        float predictedPitch = 0.0f;
        float flightSeconds = horizontal / (physics.speed * 20.0f);
        bedrocktools::sdk::Vec3 predicted = target;
        bool solved = false;
        for (int iteration = 0; iteration < 3; ++iteration) {
            predicted = {
                target.x + velocity.x * flightSeconds,
                target.y + velocity.y * flightSeconds,
                target.z + velocity.z * flightSeconds
            };
            const float leadX = predicted.x - origin.x;
            const float leadY = predicted.y + 1.30f - (origin.y + 1.62f);
            const float leadZ = predicted.z - origin.z;
            const float leadHorizontal = std::sqrt(leadX * leadX + leadZ * leadZ);
            if (!solvePitch(leadHorizontal, leadY, physics, predictedPitch)) {
                solved = false;
                break;
            }
            const float horizontalSpeed = physics.speed * std::cos(-predictedPitch * kDegreesToRadians);
            if (horizontalSpeed <= 0.05f) {
                solved = false;
                break;
            }
            flightSeconds = leadHorizontal / (horizontalSpeed * 20.0f);
            solved = true;
        }
        if (!solved || !finite(predicted)) continue;

        const float leadX = predicted.x - origin.x;
        const float leadZ = predicted.z - origin.z;
        const float desiredYaw = std::atan2(-leadX, leadZ) * kRadiansToDegrees;
        const float yawError = wrapDegrees(desiredYaw - currentRotation.y);
        const float pitchError = wrapDegrees(predictedPitch - currentRotation.x);
        const float angularError = std::sqrt(yawError * yawError + pitchError * pitchError);
        if (!std::isfinite(angularError) || angularError > static_cast<float>(fov)) continue;

        const float score = angularError + horizontal * 0.08f;
        if (score < bestScore) {
            bestScore = score;
            bestRotation = {predictedPitch, desiredYaw};
            found = true;
        }
    }

    if (m_motionSamples.size() > 256) m_motionSamples.clear();
    if (!found) return;

    void* rotationComponent = player->rotationComponent();
    if (!rotationComponent || reinterpret_cast<std::uintptr_t>(rotationComponent) < 0x10000) return;
    *reinterpret_cast<bedrocktools::sdk::Vec2*>(rotationComponent) = bestRotation;
    setHeadRotation(player, bestRotation.x, bestRotation.y);
}

bool ProjectileAimModule::onMenuConfigChanged(std::string_view key, std::string_view value) {
    int parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) return false;

    if (key == "rangeBlocks") m_rangeBlocks = std::clamp(parsed, 3, 64);
    else if (key == "fovDegrees") m_fovDegrees = std::clamp(parsed, 5, 180);
    else return false;

    bedrocktools::config::ConfigManager::get().save();
    return true;
}

void ProjectileAimModule::onMenuRegistered() {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("projectile_aim").category("projectile_aim", "Projectile Aim", "Ballistic target acquisition");

    auto addSlider = [&schema](const char* id, const char* title, const char* description,
                               const char* defaultValue, const char* minValue,
                               const char* maxValue, const char* step) {
        ConfigNodeV2 node;
        node.id = id;
        node.key = id;
        node.title = title;
        node.description = description;
        node.category = "projectile_aim";
        node.type = ConfigControlTypeV2::SliderInt;
        node.defaultValue = defaultValue;
        node.minValue = minValue;
        node.maxValue = maxValue;
        node.step = step;
        schema.node(std::move(node));
    };

    addSlider("rangeBlocks", "Target Range", "Maximum target distance in blocks", "32", "3", "64", "1");
    addSlider("fovDegrees", "Target FOV", "Maximum angle from your current view", "100", "5", "180", "5");
    setConfigSchemaJson(moduleId, schema.toJson());
}

void ProjectileAimModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    if (j.contains("rangeBlocks") && j["rangeBlocks"].is_number_integer())
        m_rangeBlocks = std::clamp(j["rangeBlocks"].get<int>(), 3, 64);
    if (j.contains("fovDegrees") && j["fovDegrees"].is_number_integer())
        m_fovDegrees = std::clamp(j["fovDegrees"].get<int>(), 5, 180);
}

void ProjectileAimModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["rangeBlocks"] = m_rangeBlocks;
    j["fovDegrees"] = m_fovDegrees;
}

BowAimbotModule::BowAimbotModule()
    : ProjectileAimModule("Bow Aimbot",
        "Automatically aims at players with a ballistic arc and estimated movement lead. Assumes a fully charged bow/crossbow; exact charge is not exposed by the current SDK.",
        Mode::Bow) {}

ProjectileAimbotModule::ProjectileAimbotModule()
    : ProjectileAimModule("Projectile Aimbot",
        "Automatically aims thrown pearls, snowballs, eggs and tridents using an estimated ballistic arc and movement lead.",
        Mode::Thrown) {}
