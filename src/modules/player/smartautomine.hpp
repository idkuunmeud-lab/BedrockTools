#pragma once

#include "modules/Module.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>

namespace bedrocktools::sdk { class Player; }

class SmartAutoMineModule : public Module {
public:
    SmartAutoMineModule();
    ~SmartAutoMineModule() override;

    void onInit() override;
    void onDisable() override;
    void onFrame() override;

private:
    void warn(std::string message);

    bedrocktools::events::Subscription m_tickSubscription = 0;
    bedrocktools::events::Subscription m_breakSubscription = 0;
    bedrocktools::sdk::Player* m_localPlayer = nullptr;
    std::uintptr_t m_getBlockAddress = 0;
    std::mutex m_noticeMutex;
    std::string m_notice;
    std::chrono::steady_clock::time_point m_noticeUntil{};
};
