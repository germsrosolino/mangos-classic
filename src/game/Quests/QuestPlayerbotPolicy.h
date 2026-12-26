#ifndef QUEST_PLAYERBOT_POLICY_H
#define QUEST_PLAYERBOT_POLICY_H

#include <cstdint>

namespace QuestPlayerbotPolicy
{
    constexpr std::uint32_t BangAGongQuestId = 8743;

    // Resolve player identity only for the restricted quest. This avoids an
    // unnecessary session/remote address lookup on ordinary quest checks.
    template<class IsRealPlayer>
    constexpr bool IsAllowed(std::uint32_t questId, bool allowPlayerbotBangGong, IsRealPlayer isRealPlayer)
    {
        return questId != BangAGongQuestId || allowPlayerbotBangGong || isRealPlayer();
    }
}

#endif
