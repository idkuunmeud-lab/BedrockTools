#include "playercoords.hpp"
#include "modules/ModuleRegistry.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/sdk/world/Actor.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

static float calcTextWidth(const std::string& text, float size) {
    float width = 0.0f;
    for (char c : text) {
        if (c == 'i' || c == 'l' || c == '1' || c == ':' || c == '.' || c == ' ') width += size * 0.3f;
        else if (c == 'm' || c == 'w' || c == 'M' || c == 'W') width += size * 0.8f;
        else width += size * 0.58f;
    }
    return width;
}

PlayerCoordsModule::PlayerCoordsModule()
    : Module("Player Coords", "Displays your XYZ coordinates on screen.") {}

PlayerCoordsModule::~PlayerCoordsModule() {
    if (m_subscription) bedrocktools::events::bus().unsubscribe(m_subscription);
}

void PlayerCoordsModule::updateCoords(const bedrocktools::sdk::Vec3& pos) {
    std::lock_guard lock(m_positionMutex);
    m_currentPos = pos;
}

void PlayerCoordsModule::onInit() {
    if (m_subscription) return;
    m_subscription = bedrocktools::events::bus().subscribe<bedrocktools::events::LocalPlayerTickEvent>(
        [this](auto& event) {
            if (!enabled || !event.player) return;
            updateCoords(event.player->position());
        });
}

void PlayerCoordsModule::onEnable() {}

void PlayerCoordsModule::onDisable() {
    {
        std::lock_guard lock(m_positionMutex);
        m_currentPos = {0.0f, 0.0f, 0.0f};
    }
    submitDrawCommands(moduleId, {});
}

void PlayerCoordsModule::onFrame() {
    if (!enabled) return;
    bedrocktools::sdk::Vec3 position{};
    {
        std::lock_guard lock(m_positionMutex);
        position = m_currentPos;
    }
    const auto safeCoordinate = [](float value) {
        if (!std::isfinite(value)) return 0;
        return static_cast<int>(std::clamp(value, -10000000.0f, 10000000.0f));
    };
    const std::string text = "X: " + std::to_string(safeCoordinate(position.x)) +
        " Y: " + std::to_string(safeCoordinate(position.y)) +
        " Z: " + std::to_string(safeCoordinate(position.z));
    const float size = std::clamp(m_size, 8.0f, 96.0f);
    const float opacity = std::clamp(m_backgroundOpacity, 0.0f, 1.0f);
    const float boxW = calcTextWidth(text, size) + 12.0f;
    const float boxH = size + 8.0f;
    std::vector<PLModMenu_DrawCommand> commands;
    if (m_background) {
        PLModMenu_DrawCommand background{};
        background.type = PL_DRAW_RECT_FILLED;
        background.x = hudPosX;
        background.y = hudPosY;
        background.w = boxW;
        background.h = boxH;
        background.color = (static_cast<int>(opacity * 255.0f) << 24);
        commands.push_back(background);
    }
    PLModMenu_DrawCommand label{};
    label.type = PL_DRAW_TEXT;
    label.x = hudPosX;
    label.y = hudPosY;
    label.w = boxW;
    label.h = boxH;
    label.color = 0xFFFFFFFF;
    label.size = size;
    label.text = text.c_str();
    commands.push_back(label);
    submitDrawCommands(moduleId, commands);
}

void PlayerCoordsModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    if (j.contains("hudPosX") && j["hudPosX"].is_number()) hudPosX = std::clamp(j["hudPosX"].get<float>(), 0.0f, 4000.0f);
    if (j.contains("hudPosY") && j["hudPosY"].is_number()) hudPosY = std::clamp(j["hudPosY"].get<float>(), 0.0f, 4000.0f);
    if (j.contains("isHudModule") && j["isHudModule"].is_boolean()) isHudModule = j["isHudModule"].get<bool>();
    if (j.contains("m_size") && j["m_size"].is_number()) m_size = std::clamp(j["m_size"].get<float>(), 8.0f, 96.0f);
    if (j.contains("m_background") && j["m_background"].is_boolean()) m_background = j["m_background"].get<bool>();
    if (j.contains("m_backgroundOpacity") && j["m_backgroundOpacity"].is_number()) m_backgroundOpacity = std::clamp(j["m_backgroundOpacity"].get<float>(), 0.0f, 1.0f);
}

void PlayerCoordsModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["hudPosX"] = hudPosX;
    j["hudPosY"] = hudPosY;
    j["isHudModule"] = isHudModule;
    j["m_size"] = m_size;
    j["m_background"] = m_background;
    j["m_backgroundOpacity"] = m_backgroundOpacity;
}
