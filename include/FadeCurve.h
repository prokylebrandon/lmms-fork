#ifndef LMMS_FADE_CURVE_H
#define LMMS_FADE_CURVE_H

#include <algorithm>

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

} // namespace lmms

#endif // LMMS_FADE_CURVE_H
