#include "targetinfo.hpp"

#include "../ModuleRegistry.hpp"
#include <bedrocktools/events/AttackEvent.hpp>
#include <bedrocktools/events/LocalPlayerTickEvent.hpp>
#include <bedrocktools/sdk/world/Actor.hpp>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

TargetInfoModule::TargetInfoModule()
    : Module("Target Info", "Shows the distance to the last actor you attacked; expires when the target is stale.") {
}

TargetInfoModule::~TargetInfoModule() {
    if (m_tickSubscription) bedrocktools::events::bus().unsubscribe(m_tickSubscription);
    if (m_attackSubscription) bedrocktools::events::bus().unsubscribe(m_attackSubscription);
}

void TargetInfoModule::onInit() {
    m_tickSubscription = bedrocktools::events::bus().subscribe<bedrocktools::events::LocalPlayerTickEvent>(
        [this](auto& event) {
            if (enabled && event.player) updateLocalPlayer(event.player);
        });
    m_attackSubscription = bedrocktools::events::bus().subscribe<bedrocktools::events::AttackEvent>(
        [this](auto& event) {
            if (enabled && event.target) updateTarget(event.target);
        });
}

void TargetInfoModule::updateLocalPlayer(bedrocktools::sdk::Player* player) {
    const auto position = player->position();
    if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) return;
    std::lock_guard lock(m_mutex);
    m_localPosition = position;
    m_hasLocalPosition = true;
}

void TargetInfoModule::updateTarget(bedrocktools::sdk::Actor* target) {
    const auto targetPosition = target->position();
    if (!std::isfinite(targetPosition.x) || !std::isfinite(targetPosition.y) ||
        !std::isfinite(targetPosition.z)) return;

    std::lock_guard lock(m_mutex);
    if (!m_hasLocalPosition) return;

    const float dx = targetPosition.x - m_localPosition.x;
    const float dy = targetPosition.y - m_localPosition.y;
    const float dz = targetPosition.z - m_localPosition.z;
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!std::isfinite(distance) || distance > 256.0f) return;

    m_targetDistance = distance;
    m_lastHitAt = std::chrono::steady_clock::now();
    m_hasTarget = true;
}

void TargetInfoModule::onDisable() {
    {
        std::lock_guard lock(m_mutex);
        m_hasTarget = false;
        m_hasLocalPosition = false;
        m_targetDistance = 0.0f;
    }
    submitDrawCommands(moduleId, {});
}

void TargetInfoModule::onFrame() {
    if (!enabled) return;

    float distance = 0.0f;
    float x = 0.0f;
    float y = 0.0f;
    float size = 0.0f;
    bool background = false;
    bool visible = false;
    {
        std::lock_guard lock(m_mutex);
        if (m_hasTarget &&
            std::chrono::steady_clock::now() - m_lastHitAt <= std::chrono::seconds(4)) {
            visible = true;
            distance = m_targetDistance;
        } else {
            m_hasTarget = false;
        }
        x = m_hudPosX;
        y = m_hudPosY;
        size = m_textSize;
        background = m_background;
    }

    if (!visible) {
        submitDrawCommands(moduleId, {});
        return;
    }

    std::ostringstream labelStream;
    labelStream << "TARGET  " << std::fixed << std::setprecision(2) << distance << "m";
    const std::string label = labelStream.str();
    const float width = static_cast<float>(label.size()) * size * 0.62f + 18.0f;
    const float height = size + 12.0f;
    std::vector<PLModMenu_DrawCommand> commands;

    if (background) {
        PLModMenu_DrawCommand panel{};
        panel.type = PL_DRAW_RECT_FILLED;
        panel.x = x;
        panel.y = y;
        panel.w = width;
        panel.h = height;
        panel.color = 0xB0000000;
        commands.push_back(panel);
    }

    PLModMenu_DrawCommand text{};
    text.type = PL_DRAW_TEXT;
    text.x = x + 8.0f;
    text.y = y + 5.0f;
    text.w = width - 16.0f;
    text.h = height - 8.0f;
    text.size = size;
    text.color = 0xFFFFFFFF;
    text.text = label.c_str();
    commands.push_back(text);
    submitDrawCommands(moduleId, commands);
}

void TargetInfoModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    std::lock_guard lock(m_mutex);
    if (j.contains("hudPosX")) m_hudPosX = j["hudPosX"].get<float>();
    if (j.contains("hudPosY")) m_hudPosY = j["hudPosY"].get<float>();
    if (j.contains("textSize")) m_textSize = j["textSize"].get<float>();
    if (j.contains("background")) m_background = j["background"].get<bool>();
}

void TargetInfoModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    std::lock_guard lock(m_mutex);
    j["hudPosX"] = m_hudPosX;
    j["hudPosY"] = m_hudPosY;
    j["textSize"] = m_textSize;
    j["background"] = m_background;
}
