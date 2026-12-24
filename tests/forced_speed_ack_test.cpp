#include "MotionGenerators/ForcedSpeedAck.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>

int main()
{
    using MaNGOS::ForcedSpeedAckMatches;
    using MaNGOS::IsValidForcedSpeed;

    // Wavering Will's 20% slow: two distinct floats log as 5.600000.
    float const slowed = 7.0f * 0.8f;
    float const adjacent = std::nextafter(slowed, std::numeric_limits<float>::infinity());
    char expectedLog[32], reportedLog[32];
    std::snprintf(expectedLog, sizeof(expectedLog), "%f", double(slowed));
    std::snprintf(reportedLog, sizeof(reportedLog), "%f", double(adjacent));
    assert(std::strcmp(expectedLog, reportedLog) == 0);
    assert(std::fabs(adjacent - slowed) > std::numeric_limits<float>::epsilon());
    assert(ForcedSpeedAckMatches(slowed, adjacent));

    // Normal walking, swimming, running and mounted speed; the bounds are
    // symmetric in representable steps, including at exponent transitions.
    for (float expected : { 2.5f, 4.722222f, slowed, 7.0f, 8.0f, 14.0f })
    {
        assert(ForcedSpeedAckMatches(expected, expected));
        float upward = expected, downward = expected;
        for (unsigned step = 0; step < 4; ++step)
        {
            upward = std::nextafter(upward, std::numeric_limits<float>::infinity());
            downward = std::nextafter(downward, 0.0f);
            assert(ForcedSpeedAckMatches(expected, upward));
            assert(ForcedSpeedAckMatches(expected, downward));
        }
        assert(!ForcedSpeedAckMatches(expected, std::nextafter(upward, std::numeric_limits<float>::infinity())));
        assert(!ForcedSpeedAckMatches(expected, std::nextafter(downward, 0.0f)));
        assert(!ForcedSpeedAckMatches(expected, expected * 1.01f));
        assert(!ForcedSpeedAckMatches(expected, expected * 0.99f));
    }

    assert(!ForcedSpeedAckMatches(slowed, 7.0f));
    assert(!ForcedSpeedAckMatches(7.0f, slowed));
    assert(ForcedSpeedAckMatches(0.0f, 0.0f));
    assert(!ForcedSpeedAckMatches(0.0f, std::nextafter(0.0f, 1.0f)));
    assert(!ForcedSpeedAckMatches(7.0f, 0.0f));

    for (float invalid : { -1.0f, -std::numeric_limits<float>::infinity(),
                           std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() })
    {
        assert(!IsValidForcedSpeed(invalid));
        assert(!ForcedSpeedAckMatches(7.0f, invalid));
        assert(!ForcedSpeedAckMatches(invalid, 7.0f));
        assert(!ForcedSpeedAckMatches(invalid, invalid));
    }

    std::puts("Forced speed acknowledgement tests passed");
}
