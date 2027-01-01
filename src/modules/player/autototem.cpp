#include "autototem.hpp"

#include "core/InventoryRequestBridge.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <array>
#include <string_view>
#include <utility>
#include <pl/ModMenuConfig.hpp>

namespace {
constexpr auto RetryInterval = std::chrono::milliseconds(100);
constexpr std::uint8_t MaximumAttempts = 2;

bool isTotemIdentifier(std::string_view identifier) {
    return identifier == "minecraft:totem_of_undying" ||
           identifier == "totem_of_undying" ||
           identifier.find("totem") != std::string_view::npos;
}
}

AutoTotemModule::AutoTotemModule()
    : Module("Auto Totem", "Automatically equips a totem in your offhand, swapping the previous offhand item back into your inventory.") {}

void AutoTotemModule::onInit() {
    auto& inventory = bedrocktools::core::InventoryAccess::get();
    inventory.initialize();
    bedrocktools::core::InventoryRequestBridge::get().initialize();
    bedrocktools::events::bus().subscribe<bedrocktools::events::LocalPlayerTickEvent>(
        [this](auto& event) { observe(event.player); });
}

void AutoTotemModule::observe(bedrocktools::sdk::Player* player) {
    if (!enabled || !player) return;

    auto& inventory = bedrocktools::core::InventoryAccess::get();
    std::array<bedrocktools::core::InventorySlotSnapshot,
               bedrocktools::core::InventoryAccess::PlayerSlotCount> slots{};
    if (!inventory.snapshot(player, slots)) return;

    bedrocktools::core::InventorySlotSnapshot offhand;
    if (!inventory.offhandSnapshot(player, offhand)) return;

    if (offhand.occupied() && isTotemIdentifier(offhand.identifier)) {
        std::lock_guard lock(m_stateMutex);
        m_attempts = 0;
        m_lastAttempt = {};
        return;
    }
    if (offhand.occupied() && !m_replaceOffhand.load(std::memory_order_acquire)) {
        std::lock_guard lock(m_stateMutex);
        m_attempts = 0;
        m_lastAttempt = {};
        return;
    }

    std::size_t totemSlot = slots.size();
    for (std::size_t index = 0; index < slots.size(); ++index) {
        if (slots[index].occupied() && isTotemIdentifier(slots[index].identifier)) {
            totemSlot = index;
            break;
        }
    }

    if (totemSlot == slots.size()) {
        std::lock_guard lock(m_stateMutex);
        m_attempts = 0;
        m_lastAttempt = {};
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard lock(m_stateMutex);
        if (m_attempts >= MaximumAttempts) return;
        if (m_lastAttempt.time_since_epoch().count() != 0 &&
            now - m_lastAttempt < RetryInterval) return;
        m_lastAttempt = now;
    }

    if (bedrocktools::core::InventoryRequestBridge::get().moveToOffhand(
            player, totemSlot, slots[totemSlot], offhand,
            m_replaceOffhand.load(std::memory_order_acquire))) {
        std::lock_guard lock(m_stateMutex);
        if (m_attempts < MaximumAttempts) ++m_attempts;
    }
}

void AutoTotemModule::onDisable() {
    std::lock_guard lock(m_stateMutex);
    m_attempts = 0;
    m_lastAttempt = {};
}

void AutoTotemModule::onMenuRegistered() {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("general").category("general", "General");
    ConfigNodeV2 replace;
    replace.id = "replaceOffhand";
    replace.key = "replaceOffhand";
    replace.title = "Replace Offhand Item";
    replace.description = "Swap the current offhand item back into the totem's inventory slot.";
    replace.category = "general";
    replace.type = ConfigControlTypeV2::Toggle;
    replace.defaultValue = "true";
    replace.currentValue = m_replaceOffhand.load(std::memory_order_acquire) ? "true" : "false";
    replace.hasCurrentValue = true;
    schema.node(std::move(replace));
    setConfigSchemaJson(moduleId, schema.toJson());
}

bool AutoTotemModule::onMenuConfigChanged(std::string_view key, std::string_view value) {
    if (key != "replaceOffhand") return false;
    if (value == "true" || value == "1") {
        m_replaceOffhand.store(true, std::memory_order_release);
    } else if (value == "false" || value == "0") {
        m_replaceOffhand.store(false, std::memory_order_release);
    } else {
        return false;
    }
    {
        std::lock_guard lock(m_stateMutex);
        m_attempts = 0;
        m_lastAttempt = {};
    }
    return true;
}

void AutoTotemModule::loadConfig(const nlohmann::json& json) {
    Module::loadConfig(json);
    if (json.contains("replaceOffhand") && json["replaceOffhand"].is_boolean()) {
        m_replaceOffhand.store(json["replaceOffhand"].get<bool>(), std::memory_order_release);
    }
    std::lock_guard lock(m_stateMutex);
    m_attempts = 0;
    m_lastAttempt = {};
}

void AutoTotemModule::saveConfig(nlohmann::json& json) {
    Module::saveConfig(json);
    json["replaceOffhand"] = m_replaceOffhand.load(std::memory_order_acquire);
}
