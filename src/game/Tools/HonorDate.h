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

#ifndef MANGOS_HONOR_DATE_H
#define MANGOS_HONOR_DATE_H

#include <cstdint>

namespace MaNGOS
{
namespace Honor
{
    // Honor dates are stored as (tm_year << 16) | tm_yday. They sort
    // chronologically but are not linear day numbers across New Year's Day.
    inline bool HonorLeapYear(int year)
    {
        return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    }

    inline int HonorDaysInYear(int year)
    {
        return HonorLeapYear(year) ? 366 : 365;
    }

    inline bool ValidHonorDate(std::uint32_t date)
    {
        return date && static_cast<int>(date & 0xffffu) < HonorDaysInYear(1900 + static_cast<int>(date >> 16));
    }

    // Advance or rewind actual calendar days without changing the stored
    // encoding. A zero offset also normalizes small legacy year-end overflows.
    inline std::uint32_t ShiftHonorDate(std::uint32_t date, int days)
    {
        int year = 1900 + static_cast<int>(date >> 16);
        int day = static_cast<int>(date & 0xffffu) + days;
        while (day < 0)
            day += HonorDaysInYear(--year);
        while (day >= HonorDaysInYear(year))
            day -= HonorDaysInYear(year++);
        return (static_cast<std::uint32_t>(year - 1900) << 16) | static_cast<std::uint32_t>(day);
    }

    inline int HonorWeekday(std::uint32_t date)
    {
        // Jan 1, 1900 was Monday. Sunday = 0, as with tm_wday.
        int year = 1900 + static_cast<int>(date >> 16);
        auto leapYearsThrough = [](int y) { return y / 4 - y / 100 + y / 400; };
        int days = 365 * (year - 1900) + leapYearsThrough(year - 1) - leapYearsThrough(1899) + static_cast<int>(date & 0xffffu);
        return (days + 1) % 7;
    }

    inline std::uint32_t HonorWeekBegin(std::uint32_t date, unsigned maintenanceDay)
    {
        return ShiftHonorDate(date, -(HonorWeekday(date) - static_cast<int>(maintenanceDay) + 7) % 7);
    }

    // The old scheduler could write a day up to six days beyond December 31.
    // Treat corrupt/non-calendar values as due now, not as dates decades ahead.
    inline std::uint32_t NormalizeNextHonorMaintenance(std::uint32_t savedDate, std::uint32_t today, unsigned maintenanceDay)
    {
        if (!savedDate || ValidHonorDate(savedDate))
            return savedDate;
        int day = static_cast<int>(savedDate & 0xffffu);
        int year = 1900 + static_cast<int>(savedDate >> 16);
        if (day < HonorDaysInYear(year) + 7)
            return ShiftHonorDate(savedDate, 0);
        return HonorWeekBegin(today, maintenanceDay);
    }
}
}

#endif
