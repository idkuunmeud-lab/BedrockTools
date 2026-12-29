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
    if (!player) return;

    std::array<SlotSnapshot, bedrocktools::core::InventoryAccess::PlayerSlotCount> slots{};
    if (!bedrocktools::core::InventoryAccess::get().snapshot(player, slots)) return;

    std::map<std::string, std::string> available;
    for (std::size_t source = bedrocktools::core::InventoryAccess::HotbarSlotCount;
         source < slots.size(); ++source) {
        const auto& slot = slots[source];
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
        std::array<bool, bedrocktools::core::InventoryAccess::PlayerSlotCount> reservedSources{};
        for (std::size_t index = 0; index < m_slotItem.size(); ++index) {
            const auto& selectedItem = m_slotItem[index];
            if (selectedItem.empty() || slots[index].occupied()) {
                m_attempts[index] = 0;
                m_lastAttempt[index] = {};
                continue;
            }

            std::size_t sourceSlot = slots.size();
            const int configuredSource = m_slotSource[index];
            if (configuredSource >= static_cast<int>(bedrocktools::core::InventoryAccess::HotbarSlotCount) &&
                configuredSource < static_cast<int>(slots.size())) {
                const auto candidate = static_cast<std::size_t>(configuredSource);
                if (!reservedSources[candidate] && slots[candidate].occupied() &&
                    itemKey(slots[candidate]) == selectedItem) {
                    sourceSlot = candidate;
                }
            } else {
                for (std::size_t source = bedrocktools::core::InventoryAccess::HotbarSlotCount;
                     source < slots.size(); ++source) {
                    if (!reservedSources[source] && slots[source].occupied() &&
                        itemKey(slots[source]) == selectedItem) {
                        sourceSlot = source;
                        break;
                    }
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

            if (!enabled) continue;
            reservedSources[sourceSlot] = true;
            m_lastAttempt[index] = now;
            pending.push_back({index, sourceSlot, slots[index], slots[sourceSlot]});
        }
    }

    // Native request construction can enter game code and must never run while
    // the configuration mutex is held.
    for (const auto& transfer : pending) {
        {
            std::lock_guard lock(m_configMutex);
            const int configuredSource = m_slotSource[transfer.destination];
            if (!enabled ||
                m_slotItem[transfer.destination] != itemKey(transfer.sourceSnapshot) ||
                (configuredSource >= 0 &&
                 configuredSource != static_cast<int>(transfer.source))) continue;
        }

        const bool submitted = bedrocktools::core::InventoryRequestBridge::get().refill(
            player, transfer.destination, transfer.source,
            transfer.destinationSnapshot, transfer.sourceSnapshot);
        if (submitted) {
            std::lock_guard lock(m_configMutex);
            if (m_slotItem[transfer.destination] == itemKey(transfer.sourceSnapshot) &&
                m_attempts[transfer.destination] < 2) {
                ++m_attempts[transfer.destination];
            }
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
        "Open a slot's gear to choose its exact refill item. Reopen it afterward to select a specific source inventory slot or automatic matching.");

    std::lock_guard lock(m_configMutex);
    for (std::size_t index = 0; index < m_slotItem.size(); ++index) {
        const auto slotNumber = std::to_string(index + 1);

        ConfigNodeV2 gear;
        gear.id = "slot" + slotNumber + "_gear";
        gear.key = "slot" + slotNumber + "_open";
        gear.title = "⚙ Hotbar Slot " + slotNumber;
        gear.description = m_slotPickerOpen[index]
            ? "Close this slot's refill settings."
            : (m_slotItem[index].empty()
                ? "Choose the exact item that refills this hotbar slot."
                : "Edit the refill item or choose its source inventory slot.");
        gear.category = "hotbar";
        gear.type = ConfigControlTypeV2::Button;
        gear.actionValue = "toggle";
        schema.node(std::move(gear));

        if (!m_slotPickerOpen[index]) continue;

        ConfigNodeV2 item;
        item.id = "slot" + slotNumber + "_item";
        item.key = item.id;
        item.title = "Refill item";
        item.description = "Only this exact item and variant will refill hotbar slot " + slotNumber + ".";
        item.category = "hotbar";
        item.type = ConfigControlTypeV2::Choice;
        item.choiceStyle = ConfigChoiceStyleV2::Dropdown;
        item.searchable = true;
        item.defaultValue = "";
        item.currentValue = m_slotItem[index];
        item.hasCurrentValue = true;
        for (const auto& [value, label] : availableItems) {
            ConfigOptionV2 option;
            option.value = value;
            option.label = label;
            item.options.push_back(std::move(option));
        }
        schema.node(std::move(item));

        if (!m_slotItem[index].empty()) {
            ConfigNodeV2 source;
            source.id = "slot" + slotNumber + "_source";
            source.key = source.id;
            source.title = "Source inventory slot";
            source.description = "Choose the inventory slot that supplies this hotbar slot, or use automatic matching.";
            source.category = "hotbar";
            source.type = ConfigControlTypeV2::Choice;
            source.choiceStyle = ConfigChoiceStyleV2::Dropdown;
            source.defaultValue = "auto";
            source.currentValue = m_slotSource[index] < 0 ? "auto" : std::to_string(m_slotSource[index]);
            source.hasCurrentValue = true;

            ConfigOptionV2 automatic;
            automatic.value = "auto";
            automatic.label = "Automatic — first matching slot";
            source.options.push_back(std::move(automatic));
            for (std::size_t inventorySlot = bedrocktools::core::InventoryAccess::HotbarSlotCount;
                 inventorySlot < bedrocktools::core::InventoryAccess::PlayerSlotCount; ++inventorySlot) {
                ConfigOptionV2 option;
                option.value = std::to_string(inventorySlot);
                option.label = "Inventory Slot " + std::to_string(inventorySlot + 1);
                source.options.push_back(std::move(option));
            }
            schema.node(std::move(source));
        }

    }
    setConfigSchemaJson(moduleId, schema.toJson());
}

bool SmartInventoryModule::onMenuConfigChanged(std::string_view key, std::string_view value) {
    constexpr std::string_view openSuffix = "_open";
    constexpr std::string_view itemSuffix = "_item";
    constexpr std::string_view sourceSuffix = "_source";

    auto parseSlot = [](std::string_view candidate, std::string_view suffix) -> int {
        if (!candidate.starts_with("slot") || !candidate.ends_with(suffix)) return -1;
        candidate.remove_prefix(4);
        candidate.remove_suffix(suffix.size());
        if (candidate.empty()) return -1;
        int number = 0;
        for (const char ch : candidate) {
            if (ch < '0' || ch > '9') return -1;
            number = number * 10 + (ch - '0');
        }
        return number >= 1 && number <= 9 ? number - 1 : -1;
    };

    const int gearSlot = parseSlot(key, openSuffix);
    const int itemSlot = parseSlot(key, itemSuffix);
    const int sourceSlot = parseSlot(key, sourceSuffix);
    if (gearSlot < 0 && itemSlot < 0 && sourceSlot < 0) return false;

    std::vector<std::pair<std::string, std::string>> available;
    {
        std::lock_guard lock(m_configMutex);
        if (gearSlot >= 0) {
            m_slotPickerOpen[static_cast<std::size_t>(gearSlot)] =
                !m_slotPickerOpen[static_cast<std::size_t>(gearSlot)];
        } else if (itemSlot >= 0) {
            const auto index = static_cast<std::size_t>(itemSlot);
            m_slotItem[index] = std::string(value);
            m_slotPickerOpen[index] = false;
            m_attempts[index] = 0;
            m_lastAttempt[index] = {};
        } else {
            const auto index = static_cast<std::size_t>(sourceSlot);
            if (value == "auto") {
                m_slotSource[index] = -1;
            } else {
                int parsed = -1;
                for (const char ch : value) {
                    if (ch < '0' || ch > '9') return false;
                    if (parsed > 100) return false;
                    parsed = parsed * 10 + (ch - '0');
                }
                if (parsed < static_cast<int>(bedrocktools::core::InventoryAccess::HotbarSlotCount) ||
                    parsed >= static_cast<int>(bedrocktools::core::InventoryAccess::PlayerSlotCount)) return false;
                m_slotSource[index] = parsed;
            }
            m_attempts[index] = 0;
            m_lastAttempt[index] = {};
        }
        available = m_schemaItems;
    }

    publishSchema(available);
    return true;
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
        const auto sourceKey = "slot" + std::to_string(index + 1) + "_source";
        if (json.contains(sourceKey) && json[sourceKey].is_number_integer()) {
            const int source = json[sourceKey].get<int>();
            m_slotSource[index] =
                source >= static_cast<int>(bedrocktools::core::InventoryAccess::HotbarSlotCount) &&
                source < static_cast<int>(bedrocktools::core::InventoryAccess::PlayerSlotCount)
                    ? source : -1;
        } else {
            m_slotSource[index] = -1;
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
        json["slot" + std::to_string(index + 1) + "_source"] = m_slotSource[index];
    }
}

void SmartInventoryModule::onMenuRegistered() {
    publishSchema({{"", "Disabled — do not refill"}});
}
