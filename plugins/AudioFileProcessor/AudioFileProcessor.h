/*
 * AudioFileProcessor.h - declaration of class AudioFileProcessor
 *                          (instrument-plugin for using audio-files)
 *
 * Copyright (c) 2004-2014 Tobias Doerffel <tobydox/at/users.sourceforge.net>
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

#ifndef LMMS_AUDIO_FILE_PROCESSOR_H
#define LMMS_AUDIO_FILE_PROCESSOR_H


#include "AutomatableModel.h"
#include "ComboBoxModel.h"

#include "Instrument.h"
#include "Sample.h"
#include "SampleProcessor.h"
#include "TimeStretcher.h"

#include <QTimer>
#include <atomic>
#include <future>
#include "LmmsTypes.h"


namespace lmms
{

class SampleThumbnailCache;

class AudioFileProcessor : public Instrument
{
	Q_OBJECT
public:
	//! A processed sample and the waveform drawn for it
	struct ProcessedSample
	{
		std::shared_ptr<const SampleBuffer> buffer;
		std::shared_ptr<const SampleThumbnailCache> thumbnail;
	};

	AudioFileProcessor( InstrumentTrack * _instrument_track );
	~AudioFileProcessor() override;

	void playNote( NotePlayHandle * _n,
						SampleFrame* _working_buffer ) override;
	void deleteNotePluginData( NotePlayHandle * _n ) override;
	auto clipWaveform() const -> std::optional<ClipWaveform> override;

	void saveSettings(QDomDocument& doc, QDomElement& elem) override;
	void loadSettings(const QDomElement& elem) override;

	void loadFile( const QString & _file ) override;

	QString nodeName() const override;

	auto beatLen(NotePlayHandle* note) const -> f_cnt_t override;

	bool followsPlayhead() const override { return true; }
	// Stutter mode carries its position from note to note, so it cannot be derived from the playhead
	bool canStartMidNote() const override { return !m_stutterModel.value(); }

	float desiredReleaseTimeMs() const override
	{
		return 3.f;
	}

	gui::PluginView* instantiateView( QWidget * _parent ) override;

	Sample const & sample() const { return m_sample; }
	const SampleThumbnailCache* sampleThumbnailCache() const { return m_sampleThumbnailCache.get(); }

	FloatModel & ampModel() { return m_ampModel; }
	FloatModel & startPointModel() { return m_startPointModel; }
	FloatModel & endPointModel() { return m_endPointModel; }
	FloatModel & loopPointModel() { return m_loopPointModel; }
	BoolModel & reverseModel() { return m_reverseModel; }
	IntModel & loopModel() { return m_loopModel; }
	BoolModel & stutterModel() { return m_stutterModel; }
	ComboBoxModel & interpolationModel() { return m_interpolationModel; }

	const SampleToolSettings& toolSettings() const { return m_toolSettings; }
	void setToolSettings(const SampleToolSettings& settings);
	const StretchSettings& stretchSettings() const { return m_stretchSettings; }
	//! Processing starts in the background, and the old audio plays until it is done
	void setStretchSettings(StretchSettings settings);
	bool isProcessing() const { return m_task != nullptr; }
	//! Waits for background processing and puts its result to use
	void finishProcessing();
	float fadeIn() const { return m_fadeIn.load(std::memory_order_relaxed); }
	float fadeOut() const { return m_fadeOut.load(std::memory_order_relaxed); }
	//! Fade lengths as fractions of the region between the start and end points
	void setFades(float newFadeIn, float newFadeOut);
	void setClipFades(float newFadeIn, float newFadeOut) override { setFades(newFadeIn, newFadeOut); }


public slots:
	void setAudioFile(const QString& _audio_file, bool _rename = true);

private slots:
	void reverseModelChanged();
	void ampModelChanged();
	void loopPointChanged();
	void startPointChanged();
	void endPointChanged();
	void pointChanged();
	void stutterModelChanged();


signals:
	void isPlaying( lmms::f_cnt_t _current_frame );
	void sampleUpdated();
	void toolsChanged();
	void processingChanged();

private:
	Sample m_sample;
	std::shared_ptr<const SampleThumbnailCache> m_sampleThumbnailCache;

	FloatModel m_ampModel;
	FloatModel m_startPointModel;
	FloatModel m_endPointModel;
	FloatModel m_loopPointModel;
	BoolModel m_reverseModel;
	IntModel m_loopModel;
	BoolModel m_stutterModel;
	ComboBoxModel m_interpolationModel;

	f_cnt_t m_nextPlayStartPoint;
	bool m_nextPlayBackwards;

	//! A stretch running on a worker thread
	struct StretchTask
	{
		std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>>(false);
		std::future<ProcessedSample> result;
	};

	void installSource(std::shared_ptr<const SampleBuffer> source,
		std::shared_ptr<const SampleThumbnailCache> thumbnail);
	void rebuildSample();
	void installSample(ProcessedSample processed);
	void cancelProcessing();
	void updateFades();

	std::shared_ptr<const SampleBuffer> m_sourceBuffer = SampleBuffer::emptyBuffer();
	std::shared_ptr<const SampleThumbnailCache> m_sourceThumbnailCache;
	SampleToolSettings m_toolSettings;
	SampleToolSettings m_appliedToolSettings;
	StretchSettings m_stretchSettings;
	StretchSettings m_appliedStretchSettings;
	std::unique_ptr<StretchTask> m_task;
	QTimer m_taskTimer;
	std::atomic<float> m_fadeIn{0.f};
	std::atomic<float> m_fadeOut{0.f};
} ;

} // namespace lmms

#endif // LMMS_AUDIO_FILE_PROCESSOR_H
