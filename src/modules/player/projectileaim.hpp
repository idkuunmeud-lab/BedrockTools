#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/sdk/Types.hpp>
#include <chrono>
#include <string_view>
#include <unordered_map>

namespace bedrocktools::sdk { class Player; }

class ProjectileAimModule : public Module {
public:
    enum class Mode { Bow, Thrown };

    ProjectileAimModule(const char* name, const char* description, Mode mode);
    ~ProjectileAimModule() override;

    void onInit() override;
    void onDisable() override;
    bool onMenuConfigChanged(std::string_view key, std::string_view value) override;
    void onMenuRegistered() override;
    void loadConfig(const nlohmann::json& j) override;
    void saveConfig(nlohmann::json& j) override;

private:
    struct MotionSample {
        bedrocktools::sdk::Vec3 position{};
        std::chrono::steady_clock::time_point sampledAt{};
    };

    void update(bedrocktools::sdk::Player* player);

    Mode m_mode;
    bedrocktools::events::Subscription m_tickSubscription = 0;
    void* m_actorIsPlayer = nullptr;
    void* m_actorIsInvisible = nullptr;
    void* m_fetchNearby = nullptr;
    void* m_setHeadRotation = nullptr;
    bedrocktools::sdk::Player* m_lastPlayer = nullptr;
    void* m_lastLevel = nullptr;
    void* m_lastDimension = nullptr;
    std::unordered_map<void*, MotionSample> m_motionSamples;
    int m_rangeBlocks = 32;
    int m_fovDegrees = 100;
};

class BowAimbotModule final : public ProjectileAimModule {
public:
    BowAimbotModule();
};

class ProjectileAimbotModule final : public ProjectileAimModule {
public:
    ProjectileAimbotModule();
};
