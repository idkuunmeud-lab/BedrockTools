#include "smartautomine.hpp"
#include "modules/ModuleRegistry.hpp"

#include <bedrocktools/events/BlockBreakAttemptEvent.hpp>
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/events/LocalPlayerTickEvent.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/Types.hpp>
#include <bedrocktools/sdk/render/Block.hpp>
#include <bedrocktools/sdk/world/Actor.hpp>
#include <bedrocktools/sdk/world/BlockSource.hpp>
#include <bedrocktools/sdk/world/Dimension.hpp>
#include <pl/ModMenu.hpp>

#include <array>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using BlockPos = bedrocktools::sdk::BlockPos;
using BlockSourceGetBlockFn = void* (*)(void*, const BlockPos&);

constexpr std::array<BlockPos, 6> kAdjacentOffsets{{
    {1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
    {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
}};

std::string_view blockName(void* block) {
    if (reinterpret_cast<std::uintptr_t>(block) < 0x1000) return {};
    const auto* name = reinterpret_cast<bedrocktools::sdk::Block*>(block)->fullName();
    if (!name || name->empty() || name->size() > 128) return {};
    return *name;
}

std::string_view pathName(std::string_view fullName) {
    const auto separator = fullName.find(':');
    return separator == std::string_view::npos ? fullName : fullName.substr(separator + 1);
}

bool isLava(std::string_view name) {
    const auto path = pathName(name);
    return path == "lava" || path == "flowing_lava" || path.find("lava") != std::string_view::npos;
}

bool isUnbreakableInSurvival(std::string_view name) {
    const auto path = pathName(name);
    constexpr std::array<std::string_view, 13> ids{{
        "bedrock", "barrier", "end_portal_frame", "end_portal", "end_gateway",
        "command_block", "chain_command_block", "repeating_command_block",
        "structure_block", "structure_void", "jigsaw", "light_block", "border_block"
    }};
    for (const auto id : ids) if (path == id) return true;
    return false;
}

bool hasAdjacentLava(BlockSourceGetBlockFn getBlock, void* source, const BlockPos& position) {
    if (!getBlock || !source) return false;
    for (const auto& offset : kAdjacentOffsets) {
        const BlockPos adjacent{
            position.x + offset.x,
            position.y + offset.y,
            position.z + offset.z
        };
        if (isLava(blockName(getBlock(source, adjacent)))) return true;
    }
    return false;
}
}

SmartAutoMineModule::SmartAutoMineModule()
    : Module("Smart AutoMine",
             "Stops a survival mining attempt on known unbreakable blocks or blocks directly touching lava.") {}

SmartAutoMineModule::~SmartAutoMineModule() {
    if (m_tickSubscription) bedrocktools::events::bus().unsubscribe(m_tickSubscription);
    if (m_breakSubscription) bedrocktools::events::bus().unsubscribe(m_breakSubscription);
}

void SmartAutoMineModule::onInit() {
    m_getBlockAddress = bedrocktools::memory::resolve(
        bedrocktools::memory::SignatureId::BlockSourceGetBlock);

    m_tickSubscription = bedrocktools::events::bus().subscribe<bedrocktools::events::LocalPlayerTickEvent>(
        [this](auto& event) {
            if (enabled) m_localPlayer = event.player;
        });

    m_breakSubscription = bedrocktools::events::bus().subscribe<bedrocktools::events::BlockBreakAttemptEvent>(
        [this](auto& event) {
            if (!enabled || event.modeKind != bedrocktools::events::GameModeType::SurvivalMode ||
                !m_localPlayer || !m_getBlockAddress) return;

            auto* dimension = m_localPlayer->dimension();
            if (!dimension) return;
            auto* source = dimension->blockSource();
            if (!source) return;

            const auto getBlock = reinterpret_cast<BlockSourceGetBlockFn>(m_getBlockAddress);
            const auto targetName = blockName(getBlock(source, event.position));
            if (targetName.empty()) return;

            if (isUnbreakableInSurvival(targetName)) {
                event.cancel();
                warn("SMART MINE  |  Unbreakable block");
                return;
            }

            if (hasAdjacentLava(getBlock, source, event.position)) {
                event.cancel();
                warn("SMART MINE  |  Lava beside target");
            }
        },
        bedrocktools::events::EventPriority::First
    );
}

void SmartAutoMineModule::warn(std::string message) {
    std::lock_guard lock(m_noticeMutex);
    m_notice = std::move(message);
    m_noticeUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(1400);
}

void SmartAutoMineModule::onDisable() {
    m_localPlayer = nullptr;
    {
        std::lock_guard lock(m_noticeMutex);
        m_notice.clear();
        m_noticeUntil = {};
    }
    submitDrawCommands(moduleId, {});
}

void SmartAutoMineModule::onFrame() {
    if (!enabled) return;

    std::string notice;
    {
        std::lock_guard lock(m_noticeMutex);
        if (std::chrono::steady_clock::now() < m_noticeUntil) notice = m_notice;
        else m_notice.clear();
    }

    if (notice.empty()) {
        submitDrawCommands(moduleId, {});
        return;
    }

    std::vector<PLModMenu_DrawCommand> commands;
    PLModMenu_DrawCommand background{};
    background.type = PL_DRAW_RECT_FILLED;
    background.x = 24.0f;
    background.y = 72.0f;
    background.w = 300.0f;
    background.h = 34.0f;
    background.color = 0xD0202020;
    commands.push_back(background);

    PLModMenu_DrawCommand label{};
    label.type = PL_DRAW_TEXT;
    label.x = 34.0f;
    label.y = 78.0f;
    label.w = 280.0f;
    label.h = 24.0f;
    label.size = 17.0f;
    label.color = 0xFFFFC45C;
    label.text = notice.c_str();
    commands.push_back(label);

    submitDrawCommands(moduleId, commands);
}
