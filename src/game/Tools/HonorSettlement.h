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
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#ifndef MANGOS_HONOR_SETTLEMENT_H
#define MANGOS_HONOR_SETTLEMENT_H

#include "Tools/HonorProgression.h"

#include <limits>
#include <map>
#include <optional>
#include <vector>

namespace MaNGOS
{
namespace Honor
{
    // Aggregate the CP rows by character and day. Count kills only for rows
    // with a player/creature victim type (Player::isKill); BG bonus CP is honor
    // but not a kill. DHK RP penalties have already been applied by the player.
    struct HonorDay
    {
        std::uint32_t date;
        double honor;
        std::uint32_t honorableKills;
        std::uint32_t dishonorableKills;
    };

    struct HonorLedgerState
    {
        float storedRP = 0.0f;
        unsigned highestVisualRank = 0;
        std::uint32_t archivedHonorableKills = 0;
        std::uint32_t archivedDishonorableKills = 0;
    };

    struct HonorSettlementPlan
    {
        HonorLedgerState ledger;
        std::uint32_t settledUntil; // Exclusive. Persist atomically with ledger and archival.
        std::uint32_t archiveBefore; // Keep last completed week and current week rows.
    };

    inline unsigned VisualRankForRP(float rp)
    {
        if (!(rp > 0.0f))
            return 0;
        if (rp < 2000.0f)
            return 1;
        return std::min(14u, static_cast<unsigned>(rp / 5000.0f) + 2u);
    }

    // Deterministic settlement prototype, without database side effects.
    //
    // Contract for DB adapter:
    // * supply durable ledger and marker plus all retained days before dateTop;
    // * perform all character UPDATEs, archival DELETE date < archiveBefore,
    //   and global settledUntil update in the SAME transaction;
    // * never retain a partial prefix of the settlement on failure.
    // The caller must not invoke legacy distribution for this ledger.
    //
    // A zero marker means first activation: existing retained completed rows
    // are presumed unawarded in legacy stored RP. Never synthesize lost CP.
    // Invalid, backward, or non-boundary marker dates fail closed.
    inline std::optional<HonorSettlementPlan> PlanHonorSettlement(
        HonorLedgerState state, std::vector<HonorDay> const& days,
        std::uint32_t settledUntil, std::uint32_t dateTop,
        unsigned maintenanceDay, ActivityHonorPolicy const& policy)
    {
        if (!ValidHonorDate(dateTop) || maintenanceDay > 6 ||
            HonorWeekBegin(dateTop, maintenanceDay) != dateTop ||
            (settledUntil && (!ValidHonorDate(settledUntil) || settledUntil > dateTop ||
                HonorWeekBegin(settledUntil, maintenanceDay) != settledUntil)))
            return std::nullopt;

        auto archiveBefore = ShiftHonorDate(dateTop, -7);
        // Enforce configured ceiling even for existing characters with no
        // new honor. Keep historical highest rank for humans, but respect
        // autonomous bot cap (item eligibility uses highest rank).
        state.storedRP = ApplyActivityHonorWeek(state.storedRP, {}, policy);
        state.highestVisualRank = std::max(VisualRankForRP(state.storedRP),
            std::min(state.highestVisualRank, policy.maxRank));

        std::map<std::uint32_t, ActivityHonorWeek> weeks;
        std::uint64_t hk = state.archivedHonorableKills;
        std::uint64_t dk = state.archivedDishonorableKills;

        for (HonorDay const& day : days)
        {
            if (!ValidHonorDate(day.date) || !std::isfinite(day.honor) || day.honor < 0.0)
                return std::nullopt;
            if (day.date >= dateTop)
                continue; // open week, display only
            if (day.date < archiveBefore)
            {
                hk += day.honorableKills;
                dk += day.dishonorableKills;
            }
            if (day.date < settledUntil)
                continue; // counted already for RP, not necessarily archived HK/DK

            auto& week = weeks[HonorWeekBegin(day.date, maintenanceDay)];
            if (day.honorableKills > std::numeric_limits<std::uint32_t>::max() - week.kills)
                return std::nullopt;
            week.kills += day.honorableKills;
            week.honor += day.honor;
            if (!std::isfinite(week.honor))
                return std::nullopt;
        }

        if (hk > std::numeric_limits<std::uint32_t>::max() || dk > std::numeric_limits<std::uint32_t>::max())
            return std::nullopt;
        state.archivedHonorableKills = static_cast<std::uint32_t>(hk);
        state.archivedDishonorableKills = static_cast<std::uint32_t>(dk);

        // Empty weeks do not appear at all. That deliberately avoids any
        // fictitious decay for vacations or long server shutdowns.
        for (auto const& entry : weeks)
        {
            state.storedRP = ApplyActivityHonorWeek(state.storedRP, entry.second, policy);
            state.highestVisualRank = std::max(state.highestVisualRank, VisualRankForRP(state.storedRP));
        }

        return HonorSettlementPlan{state, dateTop, archiveBefore};
    }
}
}

#endif
