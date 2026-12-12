#pragma once

#include <bedrocktools/events/GameModeActionEvent.hpp>
#include <bedrocktools/sdk/Types.hpp>
#include <cstdint>

namespace bedrocktools::events {

struct BlockBreakAttemptEvent : Cancellable {
    static constexpr EventType type = EventType::BlockBreakAttempt;

    BlockBreakAttemptEvent(GameModeType modeType, void* mode, const sdk::BlockPos& blockPosition,
                           std::uint8_t blockFace)
        : modeKind(modeType), gameMode(mode), position(blockPosition), face(blockFace) {}

    GameModeType modeKind;
    void* gameMode;
    sdk::BlockPos position;
    std::uint8_t face;
};

}
