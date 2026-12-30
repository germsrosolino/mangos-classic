#include "ActivityHonorFixture.h"
#include "Tools/ActivityHonorMgr.h"
#include "Tools/HonorDate.h"
#include <cmath>
#include <iostream>

using namespace MaNGOS::Honor;
static uint32 date(unsigned year, unsigned day) { return ((year - 1900) << 16) | day; }

int main()
{
    assert(CharacterDatabase.Run("CREATE TABLE characters (guid INTEGER PRIMARY KEY, account INTEGER, deleteInfos_Account INTEGER, stored_honor_rating REAL, honor_highest_rank INTEGER, stored_honorable_kills INTEGER, stored_dishonorable_kills INTEGER);"
        "CREATE TABLE character_honor_cp (guid INTEGER,victim_type INTEGER,victim INTEGER,honor REAL,date INTEGER,type INTEGER);"));
    assert(LoginDatabase.Run("CREATE TABLE account(id INTEGER PRIMARY KEY, username TEXT); INSERT INTO account VALUES (1,'JEREMY'),(2,'rndbot17');"));
    assert(InitializeActivityHonor(3, 15) && !ActivityHonorEnabled());
    sConfig.active = true;
    assert(!InitializeActivityHonor(3, 15)); // opt-in requires explicit migration
    assert(CharacterDatabase.Run("CREATE TABLE honor_progression_state (id INTEGER PRIMARY KEY, settled_until INTEGER, maintenance_day INTEGER);"));
    auto prior = date(2026, 356); // Wed Dec 23
    auto top = ShiftHonorDate(prior, 7);
    assert(CharacterDatabase.PExecute("INSERT INTO honor_progression_state VALUES (1,%u,3)", prior));
    assert(CharacterDatabase.Run("INSERT INTO characters VALUES (100,1,NULL,10000,8,20,1),(200,2,NULL,40000,14,50,0)"));
    sConfig.active = true;
    assert(InitializeActivityHonor(3, 15));
    assert(ActivityHonorEnabled());

    // Online player has one already-paid older record plus 15 last-week
    // kills, only some of which were previously saved. Current-week CP must
    // remain open. Offline bot has a full qualifying week in the database.
    Player player{100, {1}, 10000, 8, 20, 1, {}, false, false};
    player.cp.push_back({4, 90, ShiftHonorDate(prior,-1), 1, 100});
    for (unsigned i = 0; i < 15; ++i)
        player.cp.push_back({4, 300+i, prior, 1, 800});
    player.cp.push_back({0, 0, top, 1, 1000});
    assert(CharacterDatabase.PExecute("INSERT INTO character_honor_cp VALUES (100,4,90,100,%u,1)", ShiftHonorDate(prior,-1)));
    assert(CharacterDatabase.PExecute("INSERT INTO character_honor_cp VALUES (100,4,300,800,%u,1)", prior));
    for (unsigned i = 0; i < 15; ++i)
        assert(CharacterDatabase.PExecute("INSERT INTO character_honor_cp VALUES (200,4,%u,800,%u,1)", 400+i, prior));
    sObjectAccessor.players.emplace(100, &player);

    CharacterDatabase.failSettlement = true;
    assert(!SettleActivityHonor(top));
    assert(player.snapshotSaved && !player.refreshed);
    assert(CharacterDatabase.Scalar("SELECT settled_until FROM honor_progression_state")==prior);
    assert(CharacterDatabase.Scalar("SELECT stored_honor_rating FROM characters WHERE guid=100")==10000);
    assert(CharacterDatabase.Scalar("SELECT COUNT(*) FROM character_honor_cp WHERE guid=100")==17);

    // COMMIT succeeds but the worker reports failure. The adapter reads the
    // marker, applies exactly the committed state to online objects, and pays
    // no duplicate award on retry or startup at the same boundary.
    CharacterDatabase.loseSettlementAck = true;
    assert(SettleActivityHonor(top));
    assert(player.refreshed && std::abs(player.rp-15500)<0.01f && player.hk==21);
    assert(player.cp.size()==16);
    assert(CharacterDatabase.Scalar("SELECT stored_honor_rating FROM characters WHERE guid=200")==37000);
    assert(CharacterDatabase.Scalar("SELECT settled_until FROM honor_progression_state")==top);
    assert(SettleActivityHonor(top));
    assert(InitializeActivityHonor(3,15) && SettleActivityHonor(top));
    assert(CharacterDatabase.Scalar("SELECT stored_honor_rating FROM characters WHERE guid=100")==15500);

    auto next = ShiftHonorDate(top,7); // crossing the calendar year
    assert(SettleActivityHonor(next));
    assert(player.hk==36 && player.cp.size()==1);
    assert(std::abs(player.rp-15500)<0.01f); // bonus CP under minimum kills
    assert(CharacterDatabase.Scalar("SELECT stored_honorable_kills FROM characters WHERE guid=200")==65);
    assert(CharacterDatabase.Scalar("SELECT stored_honor_rating FROM characters WHERE guid=200")==37000); // inactive
    assert(SettleActivityHonor(next));
    assert(CharacterDatabase.Scalar("SELECT stored_honorable_kills FROM characters WHERE guid=100")==36);
    // Missing persistent account classification is a fail-closed condition,
    // not a reason to pay bot honor as if it were a human account.
    assert(CharacterDatabase.Run("INSERT INTO characters VALUES (999,99,NULL,3000,6,0,0)"));
    assert(!SettleActivityHonor(ShiftHonorDate(next,7)));
    assert(CharacterDatabase.Scalar("SELECT settled_until FROM honor_progression_state")==next);
    sConfig.active = false;
    assert(!InitializeActivityHonor(3,15)); // refuse legacy on a settled DB
    std::cout << "Activity honor adapter rollback, ambiguous commit, online refresh, archive and rollover tests passed.\n";
}
