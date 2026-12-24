/*
 * SampleThumbnailRenderer.cpp
 *
 * Copyright (c) 2026 Khoi Dau <casboi86@gmail.com>
 * Copyright (c) 2026 saker <sakertooth@gmail.com>
 *
 * This file is part of LMMS - https://lmms.io
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public
 * License along with this program (see COPYING); if not, write to the
 * Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301 USA.
 *
 */

#include "SampleThumbnailRenderer.h"

#include <QFileInfo>
#include <QPainter>

#include "SampleThumbnailCache.h"
#include "ConfigManager.h"

namespace lmms::gui {

void SampleThumbnailRenderer::visualize(VisualizeParameters parameters, QPainter& painter)
{
	assert(0 <= parameters.sampleStart && parameters.sampleStart < parameters.sampleEnd && parameters.sampleEnd <= 1
		&& "invalid sample range");

	if (parameters.rect.width() == 0) { return; }

	// Get the number of samples that will be drawn in this rectangle
	const auto numSamples = (parameters.sampleEnd - parameters.sampleStart) * parameters.cache->sampleCount();

	// One column per screen pixel, which is narrower than a widget pixel on scaled displays
	const double dpr = painter.device()->devicePixelRatioF();
	const auto columns = std::ceil(parameters.rect.width() * dpr);
	const double firstColumn = std::floor(parameters.rect.x() * dpr);

	// For our rectangle, how many samples each column has
	const auto samplesPerPixel = numSamples / columns;

	// We want a thumbnail that has the same SPP as our own rectangle
	// However, it needs to cover the full sample
	const auto wantedWidth = std::clamp(std::round(parameters.cache->sampleCount() / samplesPerPixel), 1.0,
		static_cast<double>(parameters.cache->sampleCount()));
	const auto& nearestThumbnail
		= parameters.cache->nearestThumbnailForWidth(static_cast<f_cnt_t>(wantedWidth));

	// Draw quiet audio taller without touching the audio itself. The whole sample sets the scale,
	// so that pieces of a split clip stay comparable.
	float displayGain = 1.f;
	if (ConfigManager::inst()->value("ui", "normalizewaveform", "1").toInt())
	{
		const auto coarsest = parameters.cache->nearestThumbnailForWidth(1);
		const auto whole = std::accumulate(coarsest.begin(), coarsest.end(), SampleThumbnailCache::Thumbnail::Peak{});
		const float level = std::max(std::abs(whole.min), std::abs(whole.max));
		// below this it is silence or a noise floor, which should not fill the clip
		if (std::isfinite(level) && level > 0.001f) { displayGain = 0.95f / level; }
	}

	const auto yScale = parameters.rect.height() / 2 * parameters.amplification * displayGain;
	const auto yCenter = parameters.rect.center().y();

	// Calculate how far along we should be in the thumbnail based on where we begin and end in the sample
	const auto nearestThumbnailStart = parameters.sampleStart * nearestThumbnail.width();
	const auto nearestThumbnailEnd = parameters.sampleEnd * nearestThumbnail.width();
	const auto nearestThumbnailRange = nearestThumbnailEnd - nearestThumbnailStart;

	painter.save();
	painter.setRenderHint(QPainter::Antialiasing, true);

	// exactly one screen pixel wide
	auto pen = painter.pen();
	pen.setWidth(0);
	pen.setCosmetic(true);
	painter.setPen(pen);

	const auto width = static_cast<std::ptrdiff_t>(nearestThumbnail.width());
	for (double out = 0; out < columns; ++out)
	{
		// zoomed in far enough, neighbouring columns share a peak rather than some getting none
		const auto peakStart = std::clamp(static_cast<std::ptrdiff_t>(
			nearestThumbnailStart + (out / columns) * nearestThumbnailRange), std::ptrdiff_t{0}, width - 1);
		const auto peakEnd = std::clamp(static_cast<std::ptrdiff_t>(
			nearestThumbnailStart + ((out + 1) / columns) * nearestThumbnailRange), peakStart + 1, width);

		const auto peak = parameters.reversed
			? std::accumulate(nearestThumbnail.rbegin() + peakStart, nearestThumbnail.rbegin() + peakEnd,
				  SampleThumbnailCache::Thumbnail::Peak{})
			: std::accumulate(nearestThumbnail.begin() + peakStart, nearestThumbnail.begin() + peakEnd,
				  SampleThumbnailCache::Thumbnail::Peak{});

		const double yMin = yCenter - peak.min * yScale;
		const double yMax = std::min(yCenter - peak.max * yScale, yMin - 1 / dpr);
		const double x = (firstColumn + out + 0.5) / dpr;
		painter.drawLine(QPointF(x, yMin), QPointF(x, yMax));
	}

	painter.restore();
}

} // namespace lmms::gui
