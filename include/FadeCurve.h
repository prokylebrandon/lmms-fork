#ifndef LMMS_FADE_CURVE_H
#define LMMS_FADE_CURVE_H

#include <algorithm>
#include <cmath>

namespace lmms {

//! Gain of a linear fade-in and fade-out over the frames [start, end). A length of 0 turns that fade off.
inline auto fadeGain(int frame, int start, int end, int fadeInFrames, int fadeOutFrames) -> float
{
	auto gain = 1.0f;
	const auto fromStart = frame - start;
	const auto toEnd = end - 1 - frame;
	if (fadeInFrames > 0 && fromStart < fadeInFrames)
	{
		gain *= std::clamp(static_cast<float>(fromStart) / static_cast<float>(fadeInFrames), 0.f, 1.f);
	}
	if (fadeOutFrames > 0 && toEnd < fadeOutFrames)
	{
		gain *= std::clamp(static_cast<float>(toEnd) / static_cast<float>(fadeOutFrames), 0.f, 1.f);
	}
	return gain;
}

//! Curve of an equal-power crossfade
inline constexpr float EqualPowerFadeCurve = -0.5f;

//! Gain at @p position (0 = silent end, 1 = full level) of an adjustable fade.
//! A curve of 0 is linear, above 0 stays quiet for longer, below 0 rises sooner. Range -1 to 1.
inline auto fadeShape(double position, float curve) -> double
{
	const auto x = std::clamp(position, 0.0, 1.0);
	return curve == 0.f ? x : std::pow(x, std::exp2(2.0 * std::clamp(curve, -1.f, 1.f)));
}

} // namespace lmms

#endif // LMMS_FADE_CURVE_H
