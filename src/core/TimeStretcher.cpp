#include "TimeStretcher.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

#include "lmmsconfig.h"

#ifdef LMMS_HAVE_RUBBERBAND
#include <rubberband/RubberBandStretcher.h>

// The higher quality "R3" engine first appeared in Rubber Band 3.0 (API 2.7)
#if RUBBERBAND_API_MAJOR_VERSION > 2 || RUBBERBAND_API_MINOR_VERSION >= 7
#define LMMS_RUBBERBAND_HAS_R3
#endif
#endif // LMMS_HAVE_RUBBERBAND

namespace lmms::TimeStretcher {

namespace {

auto pending() -> std::map<const void*, std::function<void()>>&
{
	static auto s_pending = std::map<const void*, std::function<void()>>{};
	return s_pending;
}

} // namespace

bool isAvailable()
{
#ifdef LMMS_HAVE_RUBBERBAND
	return true;
#else
	return false;
#endif
}

bool hasHighQualityEngine()
{
#ifdef LMMS_RUBBERBAND_HAS_R3
	return true;
#else
	return false;
#endif
}

auto process(const std::shared_ptr<const SampleBuffer>& source, const StretchSettings& settings,
	const std::atomic<bool>* cancel) -> std::shared_ptr<const SampleBuffer>
{
	if (!source || source->empty() || !settings.changesAudio()) { return source; }

#ifdef LMMS_HAVE_RUBBERBAND
	using Stretcher = ::RubberBand::RubberBandStretcher;

	constexpr auto BlockSize = std::size_t{4096};

	const auto timeRatio
		= std::clamp(settings.timeRatio, StretchSettings::MinTimeRatio, StretchSettings::MaxTimeRatio);
	const auto pitchScale = std::pow(2.0, (settings.semitones + settings.cents / 100.0) / 12.0);

	int options = Stretcher::OptionProcessOffline | Stretcher::OptionThreadingNever
		| Stretcher::OptionPitchHighQuality | Stretcher::OptionChannelsTogether;
#ifdef LMMS_RUBBERBAND_HAS_R3
	options |= Stretcher::OptionEngineFiner;
#endif

	const auto inputFrames = static_cast<std::size_t>(source->size());
	const auto outputFrames = static_cast<std::size_t>(std::max(1LL, std::llround(inputFrames * timeRatio)));

	auto stretcher = Stretcher{source->sampleRate(), 2, options, timeRatio, pitchScale};
	stretcher.setExpectedInputDuration(inputFrames);
	stretcher.setMaxProcessSize(BlockSize);

	// Rubber Band wants each channel in its own array
	auto block = std::array<std::vector<float>, 2>{std::vector<float>(BlockSize), std::vector<float>(BlockSize)};
	float* channels[] = {block[0].data(), block[1].data()};

	const auto fillBlock = [&](std::size_t start) {
		const auto count = std::min(BlockSize, inputFrames - start);
		for (auto i = std::size_t{0}; i < count; ++i)
		{
			block[0][i] = source->data()[start + i].left();
			block[1][i] = source->data()[start + i].right();
		}
		return count;
	};

	const auto cancelled = [&] { return cancel && cancel->load(std::memory_order_relaxed); };

	// Offline mode reads the whole sample once to plan, then processes it
	for (auto start = std::size_t{0}; start < inputFrames; start += BlockSize)
	{
		if (cancelled()) { return nullptr; }
		const auto count = fillBlock(start);
		stretcher.study(channels, count, start + count == inputFrames);
	}

	auto output = std::vector<SampleFrame>{};
	output.reserve(outputFrames);

	const auto drain = [&] {
		for (auto available = stretcher.available(); available > 0; available = stretcher.available())
		{
			const auto count = stretcher.retrieve(channels, std::min(BlockSize, static_cast<std::size_t>(available)));
			if (count == 0) { break; }
			for (auto i = std::size_t{0}; i < count; ++i)
			{
				output.emplace_back(block[0][i], block[1][i]);
			}
		}
	};

	for (auto start = std::size_t{0}; start < inputFrames; start += BlockSize)
	{
		if (cancelled()) { return nullptr; }
		const auto count = fillBlock(start);
		stretcher.process(channels, count, start + count == inputFrames);
		drain();
	}
	drain();

	// The library can be a few frames out, and the length must be exactly predictable
	output.resize(outputFrames);

	// Keep the original path, so saving still refers to the untouched file
	return std::make_shared<const SampleBuffer>(
		std::move(output), static_cast<int>(source->sampleRate()), source->audioFile());
#else
	static_cast<void>(cancel);
	return source;
#endif
}

void addPending(const void* owner, std::function<void()> finish)
{
	pending()[owner] = std::move(finish);
}

void removePending(const void* owner)
{
	pending().erase(owner);
}

void finishPending()
{
	while (!pending().empty())
	{
		auto finish = std::move(pending().begin()->second);
		pending().erase(pending().begin());
		finish();
	}
}

} // namespace lmms::TimeStretcher
