#include "Tools/HonorProgression.h"
#include "Tools/HonorSettlement.h"

#include <cassert>
#include <cmath>
#include <iostream>

using namespace MaNGOS::Honor;

static std::uint32_t date(unsigned year, unsigned day)
{
    return ((year - 1900) << 16) | day;
}

static bool near(float lhs, float rhs)
{
    return std::abs(lhs - rhs) < 0.01f;
}

static unsigned weeksToHWL(double honor, ActivityHonorPolicy const& policy)
{
    float rp = 0;
    unsigned weeks = 0;
    while (rp < 60000 && weeks < 1000)
    {
        rp = ApplyActivityHonorWeek(rp, {honor, 50}, policy);
        ++weeks;
    }
    return weeks;
}

int main()
{
    // Date ranges preserve the current DB encoding and wrap Gregorian years.
    assert(ShiftHonorDate(date(2026, 364), 1) == date(2027, 0));
    assert(ShiftHonorDate(date(2027, 0), -1) == date(2026, 364));
    assert(ShiftHonorDate(date(2024, 365), 1) == date(2025, 0));
    assert(ShiftHonorDate(date(2025, 0), -1) == date(2024, 365));
    assert(ShiftHonorDate(date(2100, 364), 1) == date(2101, 0));
    assert(ShiftHonorDate(date(2000, 365), 1) == date(2001, 0));
    assert(ShiftHonorDate(date(2026, 367), 0) == date(2027, 2));
    assert(NormalizeNextHonorMaintenance(date(2026, 367), date(2026, 364), 3) == date(2027, 2));
    assert(NormalizeNextHonorMaintenance(date(2026, 65534), date(2027, 0), 3) == date(2026, 363));
    assert(ValidHonorDate(date(2026, 364)) && !ValidHonorDate(date(2026, 365)));
    assert(HonorWeekday(date(2027, 0)) == 5); // Friday
    assert(HonorWeekBegin(date(2027, 0), 3) == date(2026, 363)); // Wednesday Dec 30
    assert(HonorWeekBegin(date(2027, 5), 3) == date(2027, 5)); // Wednesday Jan 6
    // The maintenance day belongs to the next interval, not both weeks.
    auto cutoff = date(2027, 5);
    auto previousBegin = ShiftHonorDate(cutoff, -7);
    assert(previousBegin == date(2026, 363));
    assert(date(2027, 0) >= previousBegin && date(2027, 0) < cutoff);
    assert(!(date(2027, 5) < cutoff));
    assert(ShiftHonorDate(previousBegin, 7) == cutoff);

    assert(IsAutonomousHonorAccount("RNDBOT165", "rndbot"));
    assert(!IsAutonomousHonorAccount("JEREMY", "rndbot"));
    assert(!IsAutonomousHonorAccount("xRNDBOT165", "rndbot"));
    assert(!IsAutonomousHonorAccount("RNDBOT165", "rnd_ot"));
    assert(!IsAutonomousHonorAccount("JEREMY", ""));

    ActivityHonorPolicy human;
    ActivityHonorPolicy bot;
    bot.weeklyCap = 5000;
    bot.activeDecayRate = 0.2f;
    bot.capDecayByEarnings = false;
    bot.maxRank = 11;

    assert(near(ApplyActivityHonorWeek(40000, {0, 0}, human), 40000));
    assert(near(ApplyActivityHonorWeek(40000, {0, 0}, bot), 40000));
    assert(near(ApplyActivityHonorWeek(40000, {1000, 15}, human), 40250));
    assert(near(ApplyActivityHonorWeek(40000, {1000, 14}, human), 40000));
    assert(near(ApplyActivityHonorWeek(40000, {1000, 14}, bot), 32000));
    assert(near(ApplyActivityHonorWeek(40000, {1000000, 1000}, bot), 37000));
    assert(near(ApplyActivityHonorWeek(65000, {100000, 100}, human), 65000));
    assert(near(ApplyActivityHonorWeek(51000, {0, 0}, bot), 49999));
    assert(near(ApplyActivityHonorWeek(40000, {100000, 100}, human), 44000));
    assert(RankPointCap(1) == 1999 && RankPointCap(2) == 4999 && RankPointCap(11) == 49999);
    assert(weeksToHWL(12000, human) == 14);
    assert(weeksToHWL(10000, human) == 18);
    assert(weeksToHWL(8000, human) == 24);
    assert(weeksToHWL(6000, human) == 34);
    assert(weeksToHWL(4000, human) == 54);
    assert(weeksToHWL(2000, human) == 114);

    float rp = 0;
    for (unsigned i = 0; i < 300; ++i)
        rp = ApplyActivityHonorWeek(rp, {100000, 1000}, bot);
    assert(near(rp, 25000));
    // Restart / settlement prototype: payment and kill archival are distinct.
    // Only the newly completed week's CP contributes RP; retain its rows for
    // "Last week" display. Next week archives its kills without paying twice.
    const auto dec30 = date(2026, 363);
    const auto jan1 = date(2027, 0);
    const auto jan6 = date(2027, 5);
    const auto jan13 = date(2027, 12);
    const auto jan20 = date(2027, 19);
    std::vector<HonorDay> days{{dec30, 4000, 10, 1}, {jan1, 8000, 20, 1}, {jan6, 6000, 15, 0}};
    HonorLedgerState state;
    auto first = PlanHonorSettlement(state, days, 0, jan6, 3, human);
    assert(first && first->ledger.storedRP == 6000 && first->ledger.archivedHonorableKills == 0);
    assert(first->archiveBefore == dec30 && first->ledger.highestVisualRank == 3);

    auto repeated = PlanHonorSettlement(first->ledger, days, first->settledUntil, jan6, 3, human);
    assert(repeated && repeated->ledger.storedRP == 6000 && repeated->ledger.archivedHonorableKills == 0);

    auto second = PlanHonorSettlement(first->ledger, days, first->settledUntil, jan13, 3, human);
    assert(second && near(second->ledger.storedRP, 8700));
    assert(second->ledger.archivedHonorableKills == 30 && second->ledger.archivedDishonorableKills == 2);
    // Model transactional DELETE date < archiveBefore.
    days.erase(std::remove_if(days.begin(), days.end(), [&](HonorDay const& day) {
        return day.date < second->archiveBefore;
    }), days.end());

    auto third = PlanHonorSettlement(second->ledger, days, second->settledUntil, jan20, 3, human);
    assert(third && near(third->ledger.storedRP, 8700));
    assert(third->ledger.archivedHonorableKills == 45 && third->ledger.archivedDishonorableKills == 2);
    days.clear(); // prior days archived in the same transaction
    auto restart = PlanHonorSettlement(third->ledger, days, third->settledUntil, jan20, 3, human);
    assert(restart && near(restart->ledger.storedRP, 8700) && restart->ledger.archivedHonorableKills == 45);

    // Offline catch-up processes only activity weeks, in chronological order.
    // A DK-only week incurs no additional RP decay.
    auto catchup = PlanHonorSettlement({10000, 4, 0, 0},
        {{date(2027, 0), 8000, 20, 0}, {date(2026, 363), 4000, 10, 0},
        {date(2027, 10), 0, 0, 1}, {date(2027, 19), 12000, 30, 0}},
        dec30, date(2027, 26), 3, human);
    assert(catchup && near(catchup->ledger.storedRP, 20725));
    assert(catchup->ledger.archivedHonorableKills == 30 && catchup->ledger.archivedDishonorableKills == 1);

    auto cappedBot = PlanHonorSettlement({65000, 14, 0, 0}, {}, 0, jan6, 3, bot);
    assert(cappedBot && cappedBot->ledger.storedRP == 49999 && cappedBot->ledger.highestVisualRank == 11);
    assert(!PlanHonorSettlement({}, {}, jan13, jan6, 3, human));
    assert(!PlanHonorSettlement({}, {{date(2026, 400), 100, 15, 0}}, 0, jan6, 3, human));
    assert(!PlanHonorSettlement({}, {}, jan1, jan6, 3, human));
    assert(!PlanHonorSettlement({}, {}, 0, jan1, 3, human));

    std::cout << "Honor progression tests passed; default bot RP asymptote: " << rp << '\n';
}
