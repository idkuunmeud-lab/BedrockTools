#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/sdk/Types.hpp>
#include <cstdint>
#include <string_view>

namespace bedrocktools::sdk { class Player; }

class AimbotModule : public Module {
public:
    AimbotModule();
    ~AimbotModule() override;

    void onInit() override;
    void onDisable() override;
    bool onMenuConfigChanged(std::string_view key, std::string_view value) override;
    void onMenuRegistered() override;
    void loadConfig(const nlohmann::json& j) override;
    void saveConfig(nlohmann::json& j) override;

private:
    void update(bedrocktools::sdk::Player* player);

    bedrocktools::events::Subscription m_tickSubscription = 0;
    void* m_actorIsPlayer = nullptr;
    void* m_actorIsInvisible = nullptr;
    void* m_fetchNearby = nullptr;
    void* m_setHeadRotation = nullptr;
    void* m_isSolidBlockingBlock = nullptr;
    int m_rangeBlocks = 7;
    int m_fovDegrees = 70;
};
