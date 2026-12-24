/*
 * This file is part of the CMaNGOS Project. See AUTHORS file for Copyright information
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef CMANGOS_FORCED_SPEED_ACK_H
#define CMANGOS_FORCED_SPEED_ACK_H

#include <cmath>

namespace MaNGOS
{
    inline bool IsValidForcedSpeed(float speed)
    {
        return std::isfinite(speed) && speed >= 0.0f;
    }

    // A speed acknowledgement carries an IEEE single-precision float.
    // Allow only four representable steps in either direction, not a fixed
    // amount of movement speed. Actual speed application remains server-owned.
    inline bool ForcedSpeedAckMatches(float expected, float reported)
    {
        if (!IsValidForcedSpeed(expected) || !IsValidForcedSpeed(reported))
            return false;

        if (expected == reported)
            return true;

        // Zero speed must match exactly; never treat a nonzero speed as zero.
        if (expected == 0.0f || reported == 0.0f)
            return false;

        for (unsigned step = 0; step < 4; ++step)
        {
            expected = std::nextafter(expected, reported);
            if (expected == reported)
                return true;
        }
        return false;
    }
}

#endif
