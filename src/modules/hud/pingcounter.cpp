#include "pingcounter.hpp"
#include "modules/ModuleRegistry.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include "core/memory/Hooks.hpp"
#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <chrono>

static void (*_update_orig)(void* _this);
static PingCounterModule* g_pingMod = nullptr;
static auto g_last_update_time = std::chrono::steady_clock::now();

static void _update_hook(void* _this) {
    if (_update_orig) {
        _update_orig(_this);
    }
    
    if (g_pingMod && g_pingMod->enabled && _this) {
        int avgPing = *(int*)((uintptr_t)_this + bedrocktools::sdk::offsets::RakNetConnector::mAvgPing);
        if (avgPing >= 0) {
            g_pingMod->m_ping.store(avgPing, std::memory_order_release);
            g_pingMod->m_hasPing.store(true, std::memory_order_release);
            g_last_update_time = std::chrono::steady_clock::now();
        }
    }
}

static float calcTextWidth(const std::string& text, float size) {
    float width = 0;
    for (char c : text) {
        if (c == 'i' || c == 'l' || c == '1' || c == ':' || c == '.' || c == ' ') width += size * 0.3f;
        else if (c == 'm' || c == 'w' || c == 'M' || c == 'W') width += size * 0.8f;
        else width += size * 0.58f;
    }
    return width;
}

PingCounterModule::PingCounterModule() 
    : Module("Ping Counter", "Displays the server ping on screen.") {
    m_patched = false;
    m_patchTarget = nullptr;
    g_pingMod = this;
}

PingCounterModule::~PingCounterModule() {
    bedrocktools::hooks::remove(m_patchHandle);
    m_patchHandle = nullptr;
    _update_orig = nullptr;
    if (g_pingMod == this) g_pingMod = nullptr;
}

void PingCounterModule::onInit() {
    if (!m_patchTarget) {
        const uintptr_t address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::RaknetUpdate);
        if (address != 0) m_patchTarget = reinterpret_cast<void*>(address);
    }
    applyPatch();
}

void PingCounterModule::applyPatch() {
    if (m_patched || !m_patchTarget) return;
    m_patchHandle = bedrocktools::hooks::install(m_patchTarget, (void*)_update_hook, (void**)&_update_orig);
    m_patched = m_patchHandle != nullptr;
}

void PingCounterModule::onEnable() {
    m_ping.store(0, std::memory_order_release);
    m_hasPing.store(false, std::memory_order_release);
    onInit();
}

void PingCounterModule::onDisable() {
    m_ping.store(0, std::memory_order_release);
    m_hasPing.store(false, std::memory_order_release);
    submitDrawCommands(moduleId, {});
}

void PingCounterModule::onFrame() {
    if (!enabled) return;

    const bool hasPing = m_hasPing.load(std::memory_order_acquire);
    std::string text = hasPing
        ? "Ping: " + std::to_string(m_ping.load(std::memory_order_acquire)) + " ms"
        : "Ping: --";

    std::vector<PLModMenu_DrawCommand> cmds;
    
    float boxW = calcTextWidth(text, m_size) + 12.0f; 
    float boxH = m_size + 8.0f;
    float boxX = hudPosX;
    float boxY = hudPosY;

    if (m_background) {
        PLModMenu_DrawCommand bgCmd = {};
        bgCmd.type = PL_DRAW_RECT_FILLED;
        bgCmd.x = boxX;
        bgCmd.y = boxY;
        bgCmd.w = boxW;
        bgCmd.h = boxH;
        int alpha = (int)(m_backgroundOpacity * 255.0f);
        bgCmd.color = (alpha << 24) | 0x000000;
        cmds.push_back(bgCmd);
    }

    PLModMenu_DrawCommand txtCmd = {};
    txtCmd.type = PL_DRAW_TEXT;
    txtCmd.x = boxX; 
    txtCmd.y = boxY;
    txtCmd.w = boxW;
    txtCmd.h = boxH;
    txtCmd.color = 0xFFFFFFFF; 
    txtCmd.size = m_size;
    txtCmd.text = text.c_str();
    cmds.push_back(txtCmd);

    submitDrawCommands(moduleId, cmds);
}

void PingCounterModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    if (j.contains("hudPosX")) hudPosX = j["hudPosX"].get<float>();
    if (j.contains("hudPosY")) hudPosY = j["hudPosY"].get<float>();
    if (j.contains("isHudModule")) isHudModule = j["isHudModule"].get<bool>();
    if (j.contains("m_size")) m_size = j["m_size"].get<float>();
    if (j.contains("m_background")) m_background = j["m_background"].get<bool>();
    if (j.contains("m_backgroundOpacity")) m_backgroundOpacity = j["m_backgroundOpacity"].get<float>();
}

void PingCounterModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["hudPosX"] = hudPosX;
    j["hudPosY"] = hudPosY;
    j["isHudModule"] = isHudModule;
    j["m_size"] = m_size;
    j["m_background"] = m_background;
    j["m_backgroundOpacity"] = m_backgroundOpacity;
}
