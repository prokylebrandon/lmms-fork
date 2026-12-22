#include "SampleProcessor.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace lmms::SampleProcessor {

auto process(const std::shared_ptr<const SampleBuffer>& source, const SampleToolSettings& settings)
	-> std::shared_ptr<const SampleBuffer>
{
	if (!source || source->empty() || !settings.any()) { return source; }

	auto data = std::vector<SampleFrame>(source->begin(), source->end());

	if (settings.removeDcOffset)
	{
		auto sumLeft = 0.0;
		auto sumRight = 0.0;
		for (const auto& frame : data)
		{
			sumLeft += frame.left();
			sumRight += frame.right();
		}
		const auto meanLeft = static_cast<float>(sumLeft / static_cast<double>(data.size()));
		const auto meanRight = static_cast<float>(sumRight / static_cast<double>(data.size()));
		for (auto& frame : data)
		{
			frame[0] -= meanLeft;
			frame[1] -= meanRight;
		}
	}

	if (settings.normalize)
	{
		auto peak = 0.f;
		for (const auto& frame : data)
		{
			peak = std::max({peak, std::abs(frame.left()), std::abs(frame.right())});
		}
		if (peak > 0.f)
		{
			const auto scale = 1.f / peak;
			for (auto& frame : data)
			{
				frame[0] *= scale;
				frame[1] *= scale;
			}
		}
	}

	if (settings.swapStereo)
	{
		for (auto& frame : data) { std::swap(frame[0], frame[1]); }
	}

	// Keep the original path, so saving still refers to the untouched file
	return std::make_shared<const SampleBuffer>(
		std::move(data), static_cast<int>(source->sampleRate()), source->audioFile());
}

} // namespace lmms::SampleProcessor
