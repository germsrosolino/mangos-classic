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

#ifndef MANGOS_ACTIVITY_HONOR_MGR_H
#define MANGOS_ACTIVITY_HONOR_MGR_H

#include <cstdint>

namespace MaNGOS
{
namespace Honor
{
    // Startup only, before maintenance and before any character can log in.
    bool InitializeActivityHonor(unsigned maintenanceDay, unsigned minHonorKills);
    bool ActivityHonorEnabled();

    // World thread only; map updates must have joined and login callbacks
    // must not run until the online honor state has been refreshed.
    bool SettleActivityHonor(std::uint32_t dateTop);
}
}

#endif
