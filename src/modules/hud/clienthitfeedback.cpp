#include "clienthitfeedback.hpp"

#include <bedrocktools/events/AttackEvent.hpp>
#include <bedrocktools/events/EventBus.hpp>
#include <algorithm>
#include <string>
#include <vector>
#include <utility>
#include <pl/ModMenu.hpp>

ClientHitFeedbackModule::ClientHitFeedbackModule()
    : Module("Client Hit Registration",
             "Shows immediate local hit prediction when an attack targets an actor. This is visual feedback only; the server still decides whether damage is accepted.") {
}

ClientHitFeedbackModule::~ClientHitFeedbackModule() {
    if (m_attackSubscription) {
        bedrocktools::events::bus().unsubscribe(m_attackSubscription);
    }
}

void ClientHitFeedbackModule::onInit() {
    if (m_attackSubscription) return;
    m_attackSubscription = bedrocktools::events::bus().subscribe<bedrocktools::events::AttackEvent>(
        [this](auto& event) {
            if (enabled && event.target) recordPredictedHit();
        });
}

void ClientHitFeedbackModule::recordPredictedHit() {
    std::lock_guard lock(m_mutex);
    m_lastPredictedHit = std::chrono::steady_clock::now();
    m_hasPredictedHit = true;
}

void ClientHitFeedbackModule::onDisable() {
    {
        std::lock_guard lock(m_mutex);
        m_hasPredictedHit = false;
        m_lastPredictedHit = {};
    }
    submitDrawCommands(moduleId, {});
}

void ClientHitFeedbackModule::onFrame() {
    if (!enabled) return;

    float x = 20.0f;
    float y = 190.0f;
    float size = 24.0f;
    bool background = true;
    bool visible = false;
    {
        std::lock_guard lock(m_mutex);
        x = m_hudPosX;
        y = m_hudPosY;
        size = m_textSize;
        background = m_background;
        if (m_hasPredictedHit) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - m_lastPredictedHit).count();
            visible = elapsed >= 0 && elapsed <= m_displayMs;
            if (!visible) m_hasPredictedHit = false;
        }
    }

    if (!visible) {
        submitDrawCommands(moduleId, {});
        return;
    }

    const std::string label = "PREDICTED HIT";
    const float width = static_cast<float>(label.size()) * size * 0.58f + 16.0f;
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
    text.color = 0xFFFF5555;
    text.text = label.c_str();
    commands.push_back(text);

    submitDrawCommands(moduleId, commands);
}

void ClientHitFeedbackModule::loadConfig(const nlohmann::json& json) {
    Module::loadConfig(json);
    std::lock_guard lock(m_mutex);
    if (json.contains("hudPosX")) m_hudPosX = std::clamp(json["hudPosX"].get<float>(), 0.0f, 10000.0f);
    if (json.contains("hudPosY")) m_hudPosY = std::clamp(json["hudPosY"].get<float>(), 0.0f, 10000.0f);
    if (json.contains("textSize")) m_textSize = std::clamp(json["textSize"].get<float>(), 8.0f, 64.0f);
    if (json.contains("displayMs")) m_displayMs = std::clamp(json["displayMs"].get<int>(), 50, 1000);
    if (json.contains("background")) m_background = json["background"].get<bool>();
}

void ClientHitFeedbackModule::saveConfig(nlohmann::json& json) {
    Module::saveConfig(json);
    std::lock_guard lock(m_mutex);
    json["hudPosX"] = m_hudPosX;
    json["hudPosY"] = m_hudPosY;
    json["textSize"] = m_textSize;
    json["displayMs"] = m_displayMs;
    json["background"] = m_background;
}

void ClientHitFeedbackModule::onMenuRegistered() {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("feedback").category("feedback", "Feedback", "Local attack prediction overlay");

    ConfigNodeV2 duration;
    duration.id = "displayMs";
    duration.key = "displayMs";
    duration.title = "Display Duration";
    duration.category = "feedback";
    duration.type = ConfigControlTypeV2::SliderInt;
    duration.defaultValue = "180";
    duration.minValue = "50";
    duration.maxValue = "1000";
    duration.step = "10";
    schema.node(std::move(duration));

    ConfigNodeV2 size;
    size.id = "textSize";
    size.key = "textSize";
    size.title = "Text Size";
    size.category = "feedback";
    size.type = ConfigControlTypeV2::SliderFloat;
    size.defaultValue = "24";
    size.minValue = "8";
    size.maxValue = "64";
    size.step = "1";
    schema.node(std::move(size));

    ConfigNodeV2 background;
    background.id = "background";
    background.key = "background";
    background.title = "Background";
    background.category = "feedback";
    background.type = ConfigControlTypeV2::Toggle;
    background.defaultValue = "true";
    schema.node(std::move(background));

    setConfigSchemaJson(moduleId, schema.toJson());
}
