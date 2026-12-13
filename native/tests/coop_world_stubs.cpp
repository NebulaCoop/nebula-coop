// SPDX-License-Identifier: GPL-3.0-only
// The co-op hooks the game's files call, for tests that link those files without the co-op world: no room, so no
// object is shared, every message is the game's own and nothing is told to other players. The player is Mario.
#include "Game/System/NebulaCoopWorld.hpp"
#include "Game/Util/EventUtil.hpp"

namespace NebulaCoopWorld {
    bool sObjectsActive = false;

    bool deliverMessage(u32, HitSensor*, HitSensor*) {
        return false;
    }
    void noticePowerStar(const GameDataHolder*, const char*, s32) {
    }
    void noticeEventFlag(const GameDataHolder*, const char*) {
    }
    void noticeEventValue(const GameDataHolder*, const char*, u16) {
    }
    void noticeStockedStarBits(const GameDataHolder*, s32) {
    }
    void noticeRaceTime(const GameDataHolder*, const char*, u32) {
    }
}  // namespace NebulaCoopWorld

namespace MR {
    bool isPlayerLuigi() {
        return false;
    }
}  // namespace MR
