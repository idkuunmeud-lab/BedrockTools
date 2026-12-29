#include "smartinventory.hpp"

#include "core/InventoryAccess.hpp"
#include "core/InventoryRequestBridge.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <pl/ModMenu.hpp>
#include <map>
#include <string>
#include <utility>

namespace {
std::string itemKey(const bedrocktools::core::InventorySlotSnapshot& slot) {
    return slot.identifier + "#" + std::to_string(slot.auxValue);
}

std::string itemLabel(const bedrocktools::core::InventorySlotSnapshot& slot) {
    return slot.identifier + "  (variant " + std::to_string(slot.auxValue) + ")";
}
}

SmartInventoryModule::SmartInventoryModule()
    : Module("Smart Inventory", "Refills each hotbar slot only with the exact item configured for that slot.") {}

void SmartInventoryModule::onInit() {
    bedrocktools::core::InventoryAccess::get().initialize();
    bedrocktools::core::InventoryRequestBridge::get().initialize();
    bedrocktools::events::bus().subscribe<bedrocktools::events::LocalPlayerTickEvent>(
        [this](auto& event) { observe(event.player); });
}

void SmartInventoryModule::observe(bedrocktools::sdk::Player* player) {
    if (!enabled || !player) return;

    std::array<SlotSnapshot, bedrocktools::core::InventoryAccess::PlayerSlotCount> slots{};
    if (!bedrocktools::core::InventoryAccess::get().snapshot(player, slots)) return;

    std::map<std::string, std::string> available;
    for (const auto& slot : slots) {
        if (slot.occupied()) available.emplace(itemKey(slot), itemLabel(slot));
    }

    std::vector<std::pair<std::string, std::string>> schemaItems;
    bool schemaChanged = false;
    struct PendingTransfer {
        std::size_t destination;
        std::size_t source;
        SlotSnapshot destinationSnapshot;
        SlotSnapshot sourceSnapshot;
    };
    std::vector<PendingTransfer> pending;

    {
        std::lock_guard lock(m_configMutex);
        for (const auto& configured : m_slotItem) {
            if (!configured.empty() && !available.contains(configured)) {
                const auto split = configured.rfind('#');
                const auto label = split == std::string::npos
                    ? configured
                    : configured.substr(0, split) + "  (variant " + configured.substr(split + 1) + ")";
                available.emplace(configured, label);
            }
        }

        schemaItems.emplace_back("", "Disabled — do not refill");
        for (const auto& entry : available) schemaItems.push_back(entry);
        schemaChanged = schemaItems != m_schemaItems;
        if (schemaChanged) m_schemaItems = schemaItems;

        const auto now = std::chrono::steady_clock::now();
        for (std::size_t index = 0; index < m_slotItem.size(); ++index) {
            const auto& selectedItem = m_slotItem[index];
            if (selectedItem.empty() || slots[index].occupied()) {
                m_attempts[index] = 0;
                m_lastAttempt[index] = {};
                continue;
            }

            std::size_t sourceSlot = slots.size();
            for (std::size_t source = bedrocktools::core::InventoryAccess::HotbarSlotCount;
                 source < slots.size(); ++source) {
                if (slots[source].occupied() && itemKey(slots[source]) == selectedItem) {
                    sourceSlot = source;
                    break;
                }
            }
            if (sourceSlot == slots.size()) {
                m_attempts[index] = 0;
                m_lastAttempt[index] = {};
                continue;
            }

            // A submitted request is not proof that the game accepted it. Keep
            // retries bounded until the destination is observed as occupied.
            if (m_attempts[index] >= 2) continue;
            if (m_lastAttempt[index].time_since_epoch().count() != 0 &&
                now - m_lastAttempt[index] < std::chrono::milliseconds(450)) continue;

            m_lastAttempt[index] = now;
            pending.push_back({index, sourceSlot, slots[index], slots[sourceSlot]});
        }
    }

    // Native request construction can enter game code and must never run while
    // the configuration mutex is held.
    for (const auto& transfer : pending) {
        const bool submitted = bedrocktools::core::InventoryRequestBridge::get().refill(
            player, transfer.destination, transfer.source,
            transfer.destinationSnapshot, transfer.sourceSnapshot);
        if (submitted) {
            std::lock_guard lock(m_configMutex);
            if (m_attempts[transfer.destination] < 2) ++m_attempts[transfer.destination];
        }
    }

    if (schemaChanged) publishSchema(schemaItems);
}

void SmartInventoryModule::publishSchema(
    const std::vector<std::pair<std::string, std::string>>& availableItems) {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("hotbar").category(
        "hotbar", "Hotbar Slots",
        "Tap a gear setting and choose the exact item that should refill that numbered slot.");

    std::lock_guard lock(m_configMutex);
    for (std::size_t index = 0; index < m_slotItem.size(); ++index) {
        ConfigNodeV2 node;
        node.id = "slot" + std::to_string(index + 1) + "_item";
        node.key = node.id;
        node.title = "⚙ Hotbar Slot " + std::to_string(index + 1);
        node.description = "Choose the item for this slot. Only this exact item and variant will refill it.";
        node.category = "hotbar";
        node.type = ConfigControlTypeV2::Choice;
        node.choiceStyle = ConfigChoiceStyleV2::Dropdown;
        node.searchable = true;
        node.defaultValue = "";
        node.currentValue = m_slotItem[index];
        node.hasCurrentValue = true;
        for (const auto& [value, label] : availableItems) {
            ConfigOptionV2 option;
            option.value = value;
            option.label = label;
            node.options.push_back(std::move(option));
        }
        schema.node(std::move(node));
    }
    setConfigSchemaJson(moduleId, schema.toJson());
}

void SmartInventoryModule::onDisable() {
    std::lock_guard lock(m_configMutex);
    m_attempts.fill(0);
    m_lastAttempt.fill({});
}

void SmartInventoryModule::loadConfig(const nlohmann::json& json) {
    Module::loadConfig(json);
    std::lock_guard lock(m_configMutex);
    for (std::size_t index = 0; index < m_slotItem.size(); ++index) {
        const auto key = "slot" + std::to_string(index + 1) + "_item";
        if (json.contains(key) && json[key].is_string()) {
            m_slotItem[index] = json[key].get<std::string>();
        }
        m_attempts[index] = 0;
        m_lastAttempt[index] = {};
    }
}

void SmartInventoryModule::saveConfig(nlohmann::json& json) {
    Module::saveConfig(json);
    std::lock_guard lock(m_configMutex);
    for (std::size_t index = 0; index < m_slotItem.size(); ++index) {
        json["slot" + std::to_string(index + 1) + "_item"] = m_slotItem[index];
    }
}

void SmartInventoryModule::onMenuRegistered() {
    publishSchema({{"", "Disabled — do not refill"}});
}
