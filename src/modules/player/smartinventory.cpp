#include "smartinventory.hpp"

#include "core/InventoryAccess.hpp"
#include "core/InventoryRequestBridge.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <pl/ModMenu.hpp>
#include <string>
#include <utility>

namespace {
std::string itemKey(const bedrocktools::core::InventorySlotSnapshot& slot) {
    return slot.identifier + "#" + std::to_string(slot.auxValue);
}
}

SmartInventoryModule::SmartInventoryModule()
    : Module("Smart Inventory", "Automatically refills selected hotbar slots from the main inventory.") {
    m_pendingSourceSlot.fill(-1);
}

void SmartInventoryModule::onInit() {
    bedrocktools::core::InventoryAccess::get().initialize();
    bedrocktools::core::InventoryRequestBridge::get().initialize();
    bedrocktools::events::bus().subscribe<bedrocktools::events::LocalPlayerTickEvent>(
        [this](auto& event) { observe(event.player); });
}

void SmartInventoryModule::observe(bedrocktools::sdk::Player* player) {
    if (!enabled || !player) return;

    std::array<bedrocktools::core::InventorySlotSnapshot,
               bedrocktools::core::InventoryAccess::PlayerSlotCount> slots{};
    if (!bedrocktools::core::InventoryAccess::get().snapshot(player, slots)) return;

    std::lock_guard lock(m_configMutex);
    const auto now = std::chrono::steady_clock::now();
    for (std::size_t index = 0; index < m_slotEnabled.size(); ++index) {
        if (!m_slotEnabled[index]) {
            m_lastHotbarItem[index].clear();
            m_pendingRefill[index].clear();
            m_pendingSourceSlot[index] = -1;
            m_attempts[index] = 0;
            m_lastAttempt[index] = {};
            continue;
        }

        const auto& hotbar = slots[index];
        if (hotbar.occupied()) {
            m_lastHotbarItem[index] = itemKey(hotbar);
            m_pendingRefill[index].clear();
            m_pendingSourceSlot[index] = -1;
            m_attempts[index] = 0;
            m_lastAttempt[index] = {};
            continue;
        }

        if (!m_lastHotbarItem[index].empty()) {
            m_pendingRefill[index] = m_lastHotbarItem[index];
            m_lastHotbarItem[index].clear();
            m_attempts[index] = 0;
            m_lastAttempt[index] = now - std::chrono::milliseconds(300);
        }

        if (m_pendingRefill[index].empty()) {
            m_pendingSourceSlot[index] = -1;
            continue;
        }

        m_pendingSourceSlot[index] = -1;
        for (std::size_t source = bedrocktools::core::InventoryAccess::HotbarSlotCount;
             source < slots.size(); ++source) {
            if (slots[source].occupied() && itemKey(slots[source]) == m_pendingRefill[index]) {
                m_pendingSourceSlot[index] = static_cast<int>(source);
                break;
            }
        }

        if (m_pendingSourceSlot[index] < 0 || m_attempts[index] >= 3 ||
            now - m_lastAttempt[index] < std::chrono::milliseconds(400)) continue;

        m_lastAttempt[index] = now;
        if (bedrocktools::core::InventoryRequestBridge::get().refill(
                player,
                index,
                static_cast<std::size_t>(m_pendingSourceSlot[index]),
                slots[index],
                slots[static_cast<std::size_t>(m_pendingSourceSlot[index])])) {
            ++m_attempts[index];
        }
    }
}

void SmartInventoryModule::onDisable() {
    std::lock_guard lock(m_configMutex);
    for (auto& item : m_lastHotbarItem) item.clear();
    for (auto& item : m_pendingRefill) item.clear();
    m_pendingSourceSlot.fill(-1);
    m_attempts.fill(0);
    m_lastAttempt.fill({});
}

void SmartInventoryModule::loadConfig(const nlohmann::json& json) {
    Module::loadConfig(json);
    std::lock_guard lock(m_configMutex);
    for (std::size_t index = 0; index < m_slotEnabled.size(); ++index) {
        const auto key = "slot" + std::to_string(index + 1);
        if (json.contains(key) && json[key].is_boolean()) {
            m_slotEnabled[index] = json[key].get<bool>();
        }
    }
}

void SmartInventoryModule::saveConfig(nlohmann::json& json) {
    Module::saveConfig(json);
    std::lock_guard lock(m_configMutex);
    for (std::size_t index = 0; index < m_slotEnabled.size(); ++index) {
        json["slot" + std::to_string(index + 1)] = m_slotEnabled[index];
    }
}

void SmartInventoryModule::onMenuRegistered() {
    using namespace pl::modmenu;
    ConfigSchemaBuilder schema;
    schema.defaultCategory("hotbar").category("hotbar", "Hotbar Slots");
    for (std::size_t index = 0; index < m_slotEnabled.size(); ++index) {
        ConfigNodeV2 node;
        node.id = "slot" + std::to_string(index + 1);
        node.key = node.id;
        node.title = "Hotbar Slot " + std::to_string(index + 1);
        node.category = "hotbar";
        node.type = ConfigControlTypeV2::Toggle;
        schema.node(std::move(node));
    }
    setConfigSchemaJson(moduleId, schema.toJson());
}
