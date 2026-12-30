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

#ifndef MANGOS_HONOR_PROGRESSION_H
#define MANGOS_HONOR_PROGRESSION_H

#include "Tools/HonorDate.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace MaNGOS
{
namespace Honor
{
    inline char HonorUpperAscii(char ch)
    {
        return (ch >= 'a' && ch <= 'z') ? char(ch - 'a' + 'A') : ch;
    }

    inline bool IsAutonomousHonorAccount(std::string_view name, std::string_view reservedPrefix)
    {
        return !reservedPrefix.empty() && name.size() >= reservedPrefix.size() &&
            std::equal(reservedPrefix.begin(), reservedPrefix.end(), name.begin(),
                [](char a, char b) { return HonorUpperAscii(a) == HonorUpperAscii(b); });
    }

    // The next visual rank begins at 2000, 5000, then every 5000 RP.
    // Use integral points below the next threshold, including when persisted.
    inline float RankPointCap(unsigned visualRank)
    {
        if (visualRank >= 14)
            return 65000.0f;
        if (visualRank <= 1)
            return 1999.0f;
        return 5000.0f * (visualRank - 1) - 1.0f;
    }

    struct ActivityHonorPolicy
    {
        float rpPerHonor = 0.5f;
        float weeklyCap = 6000.0f;
        float activeDecayRate = 0.05f;
        float maxDecayFractionOfEarnings = 0.5f;
        unsigned minHonorKills = 15;
        unsigned maxRank = 14;
        bool capDecayByEarnings = true;
    };

    struct ActivityHonorWeek
    {
        double honor = 0.0;
        std::uint32_t kills = 0;
    };

    // No standings or population counts are involved in this calculation.
    // Ineligible human weeks incur no loss (0 earnings => 0 allowed decay);
    // ineligible but honor-active autonomous bots incur normal active decay.
    // Completely inactive / DHK-only weeks have no additional weekly decay.
    // DKs are deducted by the normal game path immediately.
    inline float ApplyActivityHonorWeek(float storedRP, ActivityHonorWeek const& week, ActivityHonorPolicy const& policy)
    {
        float rp = std::clamp(std::isfinite(storedRP) ? storedRP : 0.0f, 0.0f, RankPointCap(policy.maxRank));
        if (!(week.honor > 0.0) || !std::isfinite(week.honor))
            return rp;

        double earned = week.kills >= policy.minHonorKills
            ? std::min(week.honor * policy.rpPerHonor, double(policy.weeklyCap)) : 0.0;
        double decay = double(rp) * policy.activeDecayRate;
        if (policy.capDecayByEarnings)
            decay = std::min(decay, earned * policy.maxDecayFractionOfEarnings);

        return static_cast<float>(std::clamp(double(rp) + earned - decay, 0.0, double(RankPointCap(policy.maxRank))));
    }
}
}

#endif
