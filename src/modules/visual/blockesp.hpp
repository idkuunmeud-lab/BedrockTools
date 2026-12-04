#pragma once

#include "../Module.hpp"
#include <cstdint>

class BlockEspModule : public Module {
public:
    BlockEspModule();
    ~BlockEspModule() override;

    void onInit() override;
    void onEnable() override;
    void onDisable() override;
    void loadConfig(const nlohmann::json& j) override;
    void saveConfig(nlohmann::json& j) override;
    bool onMenuConfigChanged(std::string_view key, std::string_view value) override;
    void onMenuRegistered() override;

    bool showOres = true;
    bool showContainers = true;
    bool showBedsAndUtility = true;

private:
    void applyPatch();
    void* m_patchTarget = nullptr;
    void* m_hookHandle = nullptr;
    std::uint64_t m_tickSubscription = 0;
};
