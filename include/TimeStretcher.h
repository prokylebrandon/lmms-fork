#ifndef LMMS_TIME_STRETCHER_H
#define LMMS_TIME_STRETCHER_H

#include <atomic>
#include <functional>
#include <memory>

#include "SampleBuffer.h"
#include "lmms_export.h"

namespace lmms {

//! Independent pitch and length changes for a sample. The defaults leave the audio untouched.
struct StretchSettings
{
	static constexpr int MaxSemitones = 24;
	static constexpr int MaxCents = 100;
	static constexpr double MinTimeRatio = 0.25;
	static constexpr double MaxTimeRatio = 4.0;

	bool enabled = false; //!< Stretch mode. Off is the plain Resample mode.
	int semitones = 0;
	int cents = 0;
	double timeRatio = 1.0; //!< New length divided by old length

	bool operator==(const StretchSettings&) const = default;
	bool changesAudio() const { return enabled && (semitones != 0 || cents != 0 || timeRatio != 1.0); }
};

namespace TimeStretcher {

//! False if this build has no Rubber Band library. Stretch settings are then kept but not applied.
LMMS_EXPORT bool isAvailable();

//! False with Rubber Band older than 3.0, which only has its less accurate engine
LMMS_EXPORT bool hasHighQualityEngine();

/**
 * Returns the source itself if there is nothing to do, otherwise a stretched copy.
 * Returns null if @p cancel became true. Slow, so never call this on the audio thread.
 */
LMMS_EXPORT auto process(const std::shared_ptr<const SampleBuffer>& source, const StretchSettings& settings,
	const std::atomic<bool>* cancel = nullptr) -> std::shared_ptr<const SampleBuffer>;

// Processing that is still running in the background. Main thread only.

//! @p finish must wait for the owner's result and put it to use
LMMS_EXPORT void addPending(const void* owner, std::function<void()> finish);
LMMS_EXPORT void removePending(const void* owner);
//! Call before rendering, so that no sample is still waiting for its processed audio
LMMS_EXPORT void finishPending();

} // namespace TimeStretcher

} // namespace lmms

#endif // LMMS_TIME_STRETCHER_H
