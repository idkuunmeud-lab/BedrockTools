#include "autototem.hpp"

#include "core/InventoryRequestBridge.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <string_view>

namespace {
constexpr std::string_view TotemIdentifier = "minecraft:totem_of_undying";
constexpr auto RetryInterval = std::chrono::milliseconds(500);
constexpr std::uint8_t MaximumAttempts = 2;
}

AutoTotemModule::AutoTotemModule()
    : Module("Auto Totem", "Automatically moves a totem from your inventory into an empty offhand slot.") {}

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
    if (!inventory.snapshot(player, m_slots)) return;

    bedrocktools::core::InventorySlotSnapshot offhand;
    if (!inventory.offhandSnapshot(player, offhand)) return;

    if (offhand.occupied()) {
        m_attempts = 0;
        m_lastAttempt = {};
        return;
    }

    std::size_t totemSlot = m_slots.size();
    for (std::size_t index = 0; index < m_slots.size(); ++index) {
        if (m_slots[index].occupied() && m_slots[index].identifier == TotemIdentifier) {
            totemSlot = index;
            break;
        }
    }

    if (totemSlot == m_slots.size()) {
        m_attempts = 0;
        m_lastAttempt = {};
        return;
    }

    if (m_attempts >= MaximumAttempts) return;

    const auto now = std::chrono::steady_clock::now();
    if (m_lastAttempt.time_since_epoch().count() != 0 &&
        now - m_lastAttempt < RetryInterval) return;

    m_lastAttempt = now;
    if (bedrocktools::core::InventoryRequestBridge::get().moveToOffhand(
            player, totemSlot, m_slots[totemSlot], offhand)) {
        ++m_attempts;
    }
}

void AutoTotemModule::onDisable() {
    m_attempts = 0;
    m_lastAttempt = {};
}
