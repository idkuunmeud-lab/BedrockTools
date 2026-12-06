#pragma once

#include <bedrocktools/events/Event.hpp>
#include <cstdint>

namespace bedrocktools::events {

enum class GameModeType : std::uint8_t {
    GameMode,
    SurvivalMode
};

enum class GameModeAction : std::uint8_t {
    StartDestroyBlock,
    StopDestroyBlock,
    StartBuildBlock,
    UseItem,
    UseItemAsAttack,
    UseItemOn,
    Interact,
    Attack
};

struct GameModeActionEvent {
    static constexpr EventType type = EventType::GameModeAction;

    GameModeActionEvent(GameModeType modeType, GameModeAction actionType, void* mode, bool hasResult = false, bool result = false, void* itemArgument = nullptr)
        : modeKind(modeType), action(actionType), gameMode(mode), hasNativeResult(hasResult), nativeResult(result), itemArgument(itemArgument) {}

    GameModeType modeKind;
    GameModeAction action;
    void* gameMode;
    bool hasNativeResult;
    bool nativeResult;
    // Opaque native item argument for item-use actions. Valid only during synchronous event dispatch.
    void* itemArgument;
};

}
