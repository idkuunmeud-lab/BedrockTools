#include "timechanger.hpp"
#include <bedrocktools/memory/Signatures.hpp>
#include "core/memory/Hooks.hpp"
#include <bedrocktools/sdk/Memory.hpp>

static int (*_getTime_orig)(void* _this);
static void (*_setTime_orig)(void* _this, int time);
static TimeChangerModule* g_timeChangerMod = nullptr;

static int _getTime_hook(void* _this) {
    if (g_timeChangerMod && g_timeChangerMod->enabled) {
        return g_timeChangerMod->getCustomTime();
    }
    if (_getTime_orig) {
        return _getTime_orig(_this);
    }
    return 0;
}

static void _setTime_hook(void* _this, int time) {
    if (g_timeChangerMod) {
        g_timeChangerMod->updateRealTime(time);
    }
    
    if (_setTime_orig) {
        if (g_timeChangerMod && g_timeChangerMod->enabled) {
            _setTime_orig(_this, g_timeChangerMod->getCustomTime());
        } else {
            _setTime_orig(_this, time);
        }
    }
}

TimeChangerModule::TimeChangerModule() 
    : Module("Time Changer", "Allows you to set a custom time.") {
    m_customTime = 18000; 
    m_patched = false;
    m_patchTargetGetTime = nullptr;
    m_patchTargetSetTime = nullptr;
    m_realTime = 0;
    g_timeChangerMod = this;
}

TimeChangerModule::~TimeChangerModule() {
    if (g_timeChangerMod == this) g_timeChangerMod = nullptr;
    bedrocktools::hooks::remove(m_setTimeHook);
    bedrocktools::hooks::remove(m_getTimeHook);
    m_setTimeHook = nullptr;
    m_getTimeHook = nullptr;
    m_patched = false;
}

int TimeChangerModule::getCustomTime() const {
    return m_customTime;
}

int TimeChangerModule::getRealTime(void* level) {
    if (level && _getTime_orig) {
        return _getTime_orig(level);
    }
    return m_realTime;
}

void TimeChangerModule::updateRealTime(int newTime) {
    m_realTime = newTime;
}

void TimeChangerModule::onInit() {
    if (!m_patchTargetGetTime) {
        const uintptr_t address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::Time);
        if (address != 0) m_patchTargetGetTime = reinterpret_cast<void*>(address);
    }

    if (!m_patchTargetSetTime) {
        const uintptr_t address = bedrocktools::memory::resolve(bedrocktools::memory::SignatureId::SetTime);
        if (address != 0) m_patchTargetSetTime = reinterpret_cast<void*>(address);
    }

    applyPatch();
}

void TimeChangerModule::applyPatch() {
    if (m_patched || !m_patchTargetGetTime || !m_patchTargetSetTime) return;

    m_getTimeHook = bedrocktools::hooks::install(
        m_patchTargetGetTime, reinterpret_cast<void*>(_getTime_hook),
        reinterpret_cast<void**>(&_getTime_orig));
    if (!m_getTimeHook) {
        _getTime_orig = nullptr;
        return;
    }

    m_setTimeHook = bedrocktools::hooks::install(
        m_patchTargetSetTime, reinterpret_cast<void*>(_setTime_hook),
        reinterpret_cast<void**>(&_setTime_orig));
    if (!m_setTimeHook) {
        bedrocktools::hooks::remove(m_getTimeHook);
        m_getTimeHook = nullptr;
        _getTime_orig = nullptr;
        _setTime_orig = nullptr;
        return;
    }

    m_patched = true;
}

void TimeChangerModule::onEnable() {
    onInit();
}

void TimeChangerModule::onDisable() {
}

void TimeChangerModule::onFrame() {
}


void TimeChangerModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    if (j.contains("m_customTime")) m_customTime = j["m_customTime"].get<int>();
}

void TimeChangerModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["m_customTime"] = m_customTime;
}
