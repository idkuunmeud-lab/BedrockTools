#pragma once

#include "../Module.hpp"
#include "core/memory/Hooks.hpp"
#include <atomic>

class PingCounterModule : public Module {
public:
    PingCounterModule();
    ~PingCounterModule() override;
    
    void onInit() override;
    void onEnable() override;
    void onDisable() override;
    void onFrame() override;
    void loadConfig(const nlohmann::json& j) override;
    void saveConfig(nlohmann::json& j) override;

    std::atomic_int m_ping{0};
    std::atomic_bool m_hasPing{false};
private:
    void applyPatch();
    
    bool m_patched = false;
    void* m_patchTarget = nullptr;
    bedrocktools::hooks::Handle m_patchHandle = nullptr;
    
    float hudPosX = 20.0f;
    float hudPosY = 140.0f;
    bool isHudModule = true;
    
    float m_size = 40.0f;
    bool m_background = false;
    float m_backgroundOpacity = 0.5f;
};
