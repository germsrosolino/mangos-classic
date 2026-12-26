// Standalone test: c++ -std=c++20 -Isrc/game tests/playerbot_quest_policy_test.cpp -o playerbot_quest_policy_test
#include "Quests/QuestPlayerbotPolicy.h"
#include <cassert>

int main()
{
    using namespace QuestPlayerbotPolicy;

    constexpr auto human = [] { return true; };
    constexpr auto bot = [] { return false; };

    // Default policy: humans may ring the gong; bots may not.
    static_assert(IsAllowed(BangAGongQuestId, false, human));
    static_assert(!IsAllowed(BangAGongQuestId, false, bot));

    // Explicitly opting in restores unrestricted behavior.
    static_assert(IsAllowed(BangAGongQuestId, true, human));
    static_assert(IsAllowed(BangAGongQuestId, true, bot));

    // Other quests, including all war effort contributions, are unchanged.
    for (std::uint32_t questId = 0; questId <= 10000; ++questId)
    {
        if (questId != BangAGongQuestId)
        {
            assert(IsAllowed(questId, false, human));
            assert(IsAllowed(questId, false, bot));
        }

        assert(IsAllowed(questId, true, human));
        assert(IsAllowed(questId, true, bot));
    }

    // Ordinary quest checks and explicit opt-in don't need an identity lookup.
    int identityLookups = 0;
    auto botWithLookup = [&identityLookups] { ++identityLookups; return false; };
    assert(IsAllowed(8528, false, botWithLookup));
    assert(IsAllowed(BangAGongQuestId, true, botWithLookup));
    assert(identityLookups == 0);
    assert(!IsAllowed(BangAGongQuestId, false, botWithLookup));
    assert(identityLookups == 1);
}
