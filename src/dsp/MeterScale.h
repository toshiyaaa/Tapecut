// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The scale of the digital level meter, 0 at the bottom .. 1 at the top. The volume faders use the same one,
// with room above 0 dB.

#include <algorithm>
#include <cmath>

namespace tc {

inline constexpr double kMeterFloorDb = -60.0; // the bottom; for a volume: silence
inline constexpr double kVolumeTopDb = 12.0; // of the volume faders

inline double meterFrac(double db)
{
    if (db >= -20) return std::min(1.0, 0.38 + 0.62 * (db + 20.0) / 20.0);
    if (db >= -40) return 0.13 + 0.25 * (db + 40.0) / 20.0;
    return std::max(0.0, 0.13 * (db + 60.0) / 20.0);
}
inline double meterDb(double f)
{
    f = std::clamp(f, 0.0, 1.0);
    if (f >= 0.38) return -20.0 + (f - 0.38) / 0.62 * 20.0;
    if (f >= 0.13) return -40.0 + (f - 0.13) / 0.25 * 20.0;
    return -60.0 + f / 0.13 * 20.0;
}

// Colour of a level: 0 green, 1 yellow from the reference level (0 VU) on, 2 red just below the top
inline int meterZone(double db, double reference) { return db > -3 ? 2 : db > reference ? 1 : 0; }

// Volume faders: the scale of the meter up to 0 dB at three quarters, then up to +12 dB
inline constexpr double kVolumeZero = 0.75;
inline double volumeFrac(double db)
{
    return db <= 0 ? kVolumeZero * meterFrac(db) : std::min(1.0, kVolumeZero + (1 - kVolumeZero) * db / kVolumeTopDb);
}
inline double volumeDb(double f)
{
    f = std::clamp(f, 0.0, 1.0);
    return f <= kVolumeZero ? meterDb(f / kVolumeZero) : (f - kVolumeZero) / (1 - kVolumeZero) * kVolumeTopDb;
}

} // namespace tc
