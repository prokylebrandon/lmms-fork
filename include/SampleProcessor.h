#ifndef LMMS_SAMPLE_PROCESSOR_H
#define LMMS_SAMPLE_PROCESSOR_H

#include <memory>

#include "SampleBuffer.h"
#include "lmms_export.h"

namespace lmms {

//! Non-destructive sample tools. All off leaves the audio untouched.
struct SampleToolSettings
{
	bool normalize = false;
	bool removeDcOffset = false;
	bool swapStereo = false;

	bool operator==(const SampleToolSettings&) const = default;
	bool any() const { return normalize || removeDcOffset || swapStereo; }
};

namespace SampleProcessor {

//! Returns the source itself if no tool is on, otherwise a processed copy. Not for use on the audio thread.
LMMS_EXPORT auto process(const std::shared_ptr<const SampleBuffer>& source, const SampleToolSettings& settings)
	-> std::shared_ptr<const SampleBuffer>;

} // namespace SampleProcessor

} // namespace lmms

#endif // LMMS_SAMPLE_PROCESSOR_H
