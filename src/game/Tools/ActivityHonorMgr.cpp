/*
 * This file is part of the CMaNGOS Project. See AUTHORS file for Copyright information
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include "Tools/ActivityHonorMgr.h"
#include "Tools/HonorSettlement.h"
#include "Config/Config.h"
#include "Database/DatabaseEnv.h"
#include "Entities/Player.h"
#include "Globals/ObjectAccessor.h"
#include "Globals/ObjectMgr.h"
#include "Log/Log.h"
#include "Server/WorldSession.h"

#include <cstdlib>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace MaNGOS
{
namespace Honor
{
namespace
{
    bool enabled = false;
    unsigned maintenanceWeekday = 0;
    uint32 settledUntil = 0;
    std::string botPrefix;
    ActivityHonorPolicy playerPolicy;
    ActivityHonorPolicy botPolicy;

    struct CharacterLedger
    {
        uint32 account = 0;
        HonorLedgerState state;
        std::vector<HonorDay> days;
        Player* online = nullptr;
        std::optional<HonorSettlementPlan> plan;
    };

    bool Fail(char const* reason)
    {
        sLog.outError("Activity honor: %s", reason);
        return false;
    }

    bool ReadMarker(uint32& marker, unsigned& weekday)
    {
        auto result = CharacterDatabase.Query("SELECT settled_until, maintenance_day FROM honor_progression_state WHERE id = 1");
        if (!result || result->GetRowCount() != 1)
            return false;
        marker = result->Fetch()[0].GetUInt32();
        weekday = result->Fetch()[1].GetUInt32();
        return true;
    }

    unsigned VisualRank(uint32 rawRank)
    {
        return rawRank > NEGATIVE_HONOR_RANK_COUNT ? rawRank - NEGATIVE_HONOR_RANK_COUNT : 0;
    }

    uint32 StoredRank(unsigned visualRank)
    {
        return visualRank ? visualRank + NEGATIVE_HONOR_RANK_COUNT : 0;
    }

    bool ValidPolicy(ActivityHonorPolicy const& policy)
    {
        return std::isfinite(policy.rpPerHonor) && policy.rpPerHonor > 0.0f &&
            std::isfinite(policy.weeklyCap) && policy.weeklyCap > 0.0f && policy.weeklyCap <= 65000.0f &&
            std::isfinite(policy.activeDecayRate) && policy.activeDecayRate >= 0.0f && policy.activeDecayRate <= 1.0f &&
            std::isfinite(policy.maxDecayFractionOfEarnings) && policy.maxDecayFractionOfEarnings >= 0.0f &&
            policy.maxDecayFractionOfEarnings <= 1.0f && policy.maxRank >= 1 && policy.maxRank <= 14 &&
            policy.minHonorKills > 0;
    }

    bool ReadCharacters(std::map<uint32, CharacterLedger>& characters)
    {
        // The dummy row distinguishes an empty table from an unsuccessful query.
        auto result = CharacterDatabase.Query(
            "SELECT guid, COALESCE(NULLIF(account,0),deleteInfos_Account,0), stored_honor_rating,"
            " honor_highest_rank, stored_honorable_kills, stored_dishonorable_kills FROM characters"
            " UNION ALL SELECT 0,0,0,0,0,0");
        if (!result)
            return false;
        unsigned dummyRows = 0;
        do
        {
            Field* f = result->Fetch();
            uint32 guid = f[0].GetUInt32();
            if (!guid)
            {
                ++dummyRows;
                continue;
            }
            CharacterLedger entry;
            entry.account = f[1].GetUInt32();
            entry.state.storedRP = f[2].GetFloat();
            uint32 rank = f[3].GetUInt32();
            if (!std::isfinite(entry.state.storedRP) || rank >= HONOR_RANK_COUNT)
                return false;
            entry.state.highestVisualRank = VisualRank(rank);
            entry.state.archivedHonorableKills = f[4].GetUInt32();
            entry.state.archivedDishonorableKills = f[5].GetUInt32();
            if (!characters.emplace(guid, std::move(entry)).second)
                return false;
        }
        while (result->NextRow());
        return dummyRows == 1;
    }

    bool ReadAccounts(std::map<uint32, bool>& accounts)
    {
        auto result = LoginDatabase.Query("SELECT id, username FROM account UNION ALL SELECT 0,''");
        if (!result)
            return false;
        unsigned dummyRows = 0;
        do
        {
            Field* f = result->Fetch();
            uint32 account = f[0].GetUInt32();
            if (!account)
            {
                ++dummyRows;
                continue;
            }
            if (!accounts.emplace(account, IsAutonomousHonorAccount(f[1].GetString(), botPrefix)).second)
                return false;
        }
        while (result->NextRow());
        return dummyRows == 1;
    }

    bool ReadHonorDays(std::map<uint32, CharacterLedger>& characters, uint32 dateTop)
    {
        // Count actual kills using the same victim types as Player::isKill.
        // Objective rewards contribute honor but are not honorary kill records.
        auto result = CharacterDatabase.PQuery(
            "SELECT guid,date,SUM(CASE WHEN type=%u THEN honor ELSE 0 END),"
            " SUM(CASE WHEN type=%u AND victim_type IN (%u,%u) THEN 1 ELSE 0 END),"
            " SUM(CASE WHEN type=%u AND victim_type IN (%u,%u) THEN 1 ELSE 0 END)"
            " FROM character_honor_cp WHERE date < %u GROUP BY guid,date"
            " UNION ALL SELECT 0,0,0,0,0",
            uint32(HONORABLE), uint32(HONORABLE), uint32(TYPEID_UNIT), uint32(TYPEID_PLAYER),
            uint32(DISHONORABLE), uint32(TYPEID_UNIT), uint32(TYPEID_PLAYER), dateTop);
        if (!result)
            return false;
        unsigned dummyRows = 0;
        do
        {
            Field* f = result->Fetch();
            uint32 guid = f[0].GetUInt32();
            if (!guid)
            {
                ++dummyRows;
                continue;
            }
            auto it = characters.find(guid);
            uint32 date = f[1].GetUInt32();
            uint64 hk = f[3].GetUInt64(), dk = f[4].GetUInt64();
            if (it == characters.end() || !ValidHonorDate(date) ||
                hk > std::numeric_limits<uint32>::max() || dk > std::numeric_limits<uint32>::max())
                return false;
            // The source honor column is FLOAT, but SQL SUM can be wider.
            double honor = std::strtod(f[2].GetString(), nullptr);
            if (!std::isfinite(honor) || honor < 0.0)
                return false;
            it->second.days.push_back({date, honor, uint32(hk), uint32(dk)});
        }
        while (result->NextRow());
        return dummyRows == 1;
    }

    bool SnapshotOnline(std::map<uint32, CharacterLedger>& characters, std::vector<Player*>& online)
    {
        // Called after MapManager::Update has joined its workers. Do not hold
        // ObjectAccessor's mutex while blocking on the DB worker.
        {
            HashMapHolder<Player>::ReadGuard guard(HashMapHolder<Player>::GetLock());
            for (auto const& entry : sObjectAccessor.GetPlayers())
                online.push_back(entry.second);
        }
        if (online.empty())
            return true;

        // Use the full retained CP snapshot rather than trusting HK_UNCHANGED:
        // a previous asynchronous SaveToDB can have failed after marking a row
        // saved. The replacement transaction is idempotent on retry and also
        // captures new CP from characters currently being teleported.
        for (Player* player : online)
        {
            auto it = characters.find(player->GetGUIDLow());
            if (it == characters.end() || it->second.account != player->GetSession()->GetAccountId())
                return false;
            CharacterLedger& entry = it->second;
            entry.online = player;
            entry.state.storedRP = player->GetStoredHonor();
            entry.state.highestVisualRank = VisualRank(player->GetHonorHighestRankInfo().rank);
            entry.state.archivedHonorableKills = player->GetHonorStoredKills(true);
            entry.state.archivedDishonorableKills = player->GetHonorStoredKills(false);
        }
        // Replacing the same complete snapshot is safe even when the first
        // COMMIT response was lost. Do not resume gameplay with HK_NEW flags
        // if neither attempt confirms persistence: a later save could duplicate
        // records or overwrite them with inconsistent state.
        bool uncertain = false;
        for (unsigned attempt = 0; attempt < 2; ++attempt)
        {
            if (!CharacterDatabase.BeginTransaction())
                break;
            bool ok = true;
            for (Player* player : online)
                ok = ok && player->QueueActivityHonorSnapshot();
            if (!ok)
            {
                CharacterDatabase.RollbackTransaction();
                break;
            }
            if (CharacterDatabase.CommitTransactionOrdered())
            {
                for (Player* player : online)
                    player->MarkActivityHonorSnapshotSaved();
                return true;
            }
            uncertain = true;
        }
        if (uncertain)
        {
            sLog.outError("Activity honor: online snapshot could not be confirmed. Stopping without further saves to avoid duplicate CP.");
            // Do not run static destructors: session destruction may save a
            // player while the persisted snapshot's outcome is still unknown.
            std::_Exit(EXIT_FAILURE);
        }
        return false;
    }

    bool QueueSettlement(std::map<uint32, CharacterLedger> const& characters, uint32 dateTop, uint32 archiveBefore)
    {
        if (!CharacterDatabase.BeginTransaction())
            return false;
        bool ok = true;
        for (auto const& entry : characters)
        {
            if (!entry.second.plan)
                continue;
            HonorLedgerState const& state = entry.second.plan->ledger;
            HonorLedgerState const& old = entry.second.state;
            if (state.storedRP == old.storedRP && state.highestVisualRank == old.highestVisualRank &&
                state.archivedHonorableKills == old.archivedHonorableKills &&
                state.archivedDishonorableKills == old.archivedDishonorableKills)
                continue;
            ok = ok && CharacterDatabase.PExecute(
                "UPDATE characters SET stored_honor_rating=%.9g,honor_highest_rank=%u,"
                "stored_honorable_kills=%u,stored_dishonorable_kills=%u WHERE guid=%u",
                double(state.storedRP), StoredRank(state.highestVisualRank),
                state.archivedHonorableKills, state.archivedDishonorableKills, entry.first);
        }
        // These changes MUST commit together. Last completed week's rows remain
        // for display, but the marker prevents them from awarding RP again.
        ok = ok && CharacterDatabase.PExecute("DELETE FROM character_honor_cp WHERE date < %u", archiveBefore);
        ok = ok && CharacterDatabase.PExecute("UPDATE honor_progression_state SET settled_until=%u WHERE id=1 AND settled_until=%u",
            dateTop, settledUntil);
        if (!ok)
        {
            CharacterDatabase.RollbackTransaction();
            return false;
        }
        return CharacterDatabase.CommitTransactionOrdered();
    }
}

bool ActivityHonorEnabled() { return enabled; }

bool InitializeActivityHonor(unsigned maintenanceDay, unsigned minHonorKills)
{
    bool requested = sConfig.GetBoolDefault("Honor.Progression.Enabled", false);

    // Do not silently return to legacy preview accounting on a database that
    // has been marked for activity settlement. The migration is MariaDB/MySQL.
    auto table = CharacterDatabase.Query(
#ifdef DO_POSTGRESQL
        "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema=current_schema() AND table_name='honor_progression_state'");
#elif DO_SQLITE
        "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='honor_progression_state'");
#else
        "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema=DATABASE() AND table_name='honor_progression_state'");
#endif
    if (!table)
        return Fail("Cannot check progression state table.");
    bool exists = table->Fetch()[0].GetUInt32() != 0;
    if (!exists)
        return requested ? Fail("Enabled but migration table missing; follow the cutover instructions.") : true;
    auto rows = CharacterDatabase.Query("SELECT COUNT(*) FROM honor_progression_state");
    if (!rows)
        return Fail("Cannot read progression state.");
    if (!rows->Fetch()[0].GetUInt32() && !requested)
        return true;
    if (!requested)
        return Fail("Progression state exists but mode is disabled; restore the pre-cutover database to return to legacy.");
#if defined(DO_POSTGRESQL) || DO_SQLITE
    return Fail("Activity honor currently requires the MariaDB/MySQL migration.");
#else
    // An atomic marker is only useful if every participating table supports
    // transactions. Reject old realms whose honor tables are still MyISAM.
    auto engines = CharacterDatabase.Query(
        "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema=DATABASE()"
        " AND table_name IN ('characters','character_honor_cp','honor_progression_state') AND engine='InnoDB'");
    if (!engines || engines->Fetch()[0].GetUInt32() != 3)
        return Fail("Settlement requires InnoDB for all three honor tables.");
#endif
    if (rows->Fetch()[0].GetUInt32() != 1 || !ReadMarker(settledUntil, maintenanceWeekday) ||
        maintenanceWeekday != maintenanceDay || (settledUntil &&
        (!ValidHonorDate(settledUntil) || HonorWeekBegin(settledUntil, maintenanceWeekday) != settledUntil)))
        return Fail("Missing or invalid settlement marker, or MaintenanceDay has changed.");

    playerPolicy.rpPerHonor = sConfig.GetFloatDefault("Honor.Progression.RPPerHonor", 0.5f);
    playerPolicy.weeklyCap = sConfig.GetFloatDefault("Honor.Progression.PlayerWeeklyCap", 6000.0f);
    playerPolicy.activeDecayRate = sConfig.GetFloatDefault("Honor.Progression.PlayerDecay", 0.05f);
    playerPolicy.maxDecayFractionOfEarnings = sConfig.GetFloatDefault("Honor.Progression.PlayerDecayEarnedCap", 0.5f);
    playerPolicy.minHonorKills = minHonorKills;
    botPolicy = playerPolicy;
    botPolicy.weeklyCap = sConfig.GetFloatDefault("Honor.Progression.BotWeeklyCap", 5000.0f);
    botPolicy.activeDecayRate = sConfig.GetFloatDefault("Honor.Progression.BotDecay", 0.20f);
    botPolicy.capDecayByEarnings = false;
    int maxRank = sConfig.GetIntDefault("Honor.Progression.BotMaxRank", 11);
    botPolicy.maxRank = maxRank > 0 ? unsigned(maxRank) : 0;
    botPrefix = sConfig.GetStringDefault("Honor.Progression.BotAccountPrefix", "RNDBOT");
    if (!ValidPolicy(playerPolicy) || !ValidPolicy(botPolicy) || botPolicy.weeklyCap >= playerPolicy.weeklyCap ||
        botPrefix.empty())
        return Fail("Invalid activity honor configuration.");
    enabled = true;
    sLog.outString("Activity honor progression enabled; settled_until=%u.", settledUntil);
    return true;
}

bool SettleActivityHonor(uint32 dateTop)
{
    if (!enabled || !ValidHonorDate(dateTop) || HonorWeekBegin(dateTop, maintenanceWeekday) != dateTop ||
        (settledUntil && dateTop < settledUntil))
        return Fail("Invalid settlement boundary.");
    if (settledUntil == dateTop)
        return true;
    if (!CharacterDatabase.WaitForAsyncWrites())
        return Fail("Could not drain pending character writes.");

    std::map<uint32, CharacterLedger> characters;
    std::map<uint32, bool> accounts;
    std::vector<Player*> online;
    if (!ReadCharacters(characters) || !ReadAccounts(accounts))
        return Fail("Could not load characters or persistent account classifications.");
    if (!SnapshotOnline(characters, online))
        return Fail("Could not durably snapshot online honor; settlement not advanced.");
    if (!ReadHonorDays(characters, dateTop))
        return Fail("Could not load retained honor records; settlement not advanced.");

    uint32 archiveBefore = ShiftHonorDate(dateTop, -7);
    for (auto& entry : characters)
    {
        CharacterLedger& character = entry.second;
        // No rank and no completed honor: no policy decision is needed.
        if (character.days.empty() && !character.online && character.state.storedRP == 0.0f &&
            character.state.highestVisualRank == 0)
            continue;
        auto classification = accounts.find(character.account);
        if (classification == accounts.end())
        {
            sLog.outError("Activity honor: account classification unresolved for character %u (account %u).", entry.first, character.account);
            return false;
        }
        auto const& policy = classification->second ? botPolicy : playerPolicy;
        character.plan = PlanHonorSettlement(character.state, character.days, settledUntil, dateTop, maintenanceWeekday, policy);
        if (!character.plan)
            return Fail("Invalid settlement data; no RP or lifetime kills changed.");
    }

    bool committed = QueueSettlement(characters, dateTop, archiveBefore);
    // COMMIT may have succeeded even if the connection failed to report it.
    // Re-read the durable marker before any stale online character can save.
    uint32 durableMarker = 0;
    unsigned weekday = 0;
    if (!ReadMarker(durableMarker, weekday) || weekday != maintenanceWeekday ||
        (durableMarker != settledUntil && durableMarker != dateTop) ||
        (committed && durableMarker != dateTop))
    {
        sLog.outError("Activity honor: unknown settlement outcome. Stopping without further character saves to prevent overwriting committed RP.");
        std::_Exit(EXIT_FAILURE);
    }
    if (durableMarker != dateTop)
        return Fail("Settlement transaction did not commit; will retry.");

    settledUntil = dateTop;
    // No game updates or login callbacks run between commit and the refresh.
    // Use the exact committed plan, not an additional fallible query per bot.
    for (auto& entry : characters)
    {
        CharacterLedger& character = entry.second;
        if (character.online && character.plan)
        {
            HonorLedgerState const& state = character.plan->ledger;
            character.online->ApplyActivityHonorSettlement(state.storedRP, StoredRank(state.highestVisualRank),
                state.archivedHonorableKills, state.archivedDishonorableKills, archiveBefore);
        }
    }
    sObjectMgr.LoadStandingList(); // informational only in activity mode
    for (Player* player : online)
        player->UpdateHonor();
    sLog.outString("Activity honor: settled completed weeks through %u (exclusive).", dateTop);
    return true;
}
}
}
