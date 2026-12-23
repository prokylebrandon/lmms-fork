/*
 * AudioFileProcessor.cpp - instrument for using audio files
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

#include "AudioFileProcessor.h"
#include "AudioFileProcessorView.h"

#include "InstrumentTrack.h"
#include "PathUtil.h"
#include "SampleCache.h"
#include "SampleThumbnailCache.h"
#include "Song.h"
#include "ThreadPool.h"

#include "LmmsTypes.h"
#include "plugin_export.h"

#include <QDomElement>

#include <algorithm>
#include <list>
#include <optional>


namespace lmms
{

extern "C"
{

Plugin::Descriptor PLUGIN_EXPORT audiofileprocessor_plugin_descriptor =
{
	LMMS_STRINGIFY( PLUGIN_NAME ),
	"AudioFileProcessor",
	QT_TRANSLATE_NOOP( "PluginBrowser",
				"Simple sampler with various settings for "
				"using samples (e.g. drums) in an "
				"instrument-track" ),
	"Tobias Doerffel <tobydox/at/users.sf.net>",
	0x0100,
	Plugin::Type::Instrument,
	new PluginPixmapLoader( "logo" ),
	"wav,ogg,ds,spx,au,voc,aif,aiff,flac,raw"
#ifdef LMMS_HAVE_SNDFILE_MP3
	",mp3"
#endif
	,
	nullptr,
} ;

}




AudioFileProcessor::AudioFileProcessor( InstrumentTrack * _instrument_track ) :
	Instrument( _instrument_track, &audiofileprocessor_plugin_descriptor ),
	m_ampModel( 100, 0, 500, 1, this, tr( "Amplify" ) ),
	m_startPointModel( 0, 0, 1, 0.0000001f, this, tr( "Start of sample" ) ),
	m_endPointModel( 1, 0, 1, 0.0000001f, this, tr( "End of sample" ) ),
	m_loopPointModel( 0, 0, 1, 0.0000001f, this, tr( "Loopback point" ) ),
	m_reverseModel( false, this, tr( "Reverse sample" ) ),
	m_loopModel( 0, 0, 2, this, tr( "Loop mode" ) ),
	m_stutterModel( false, this, tr( "Stutter" ) ),
	m_interpolationModel( this, tr( "Interpolation mode" ) ),
	m_nextPlayStartPoint( 0 ),
	m_nextPlayBackwards( false )
{
	m_taskTimer.setInterval(30);
	connect(&m_taskTimer, &QTimer::timeout, this, [this] {
		if (m_task && m_task->result.wait_for(std::chrono::seconds{0}) == std::future_status::ready)
		{
			finishProcessing();
		}
	});

	connect( &m_reverseModel, SIGNAL( dataChanged() ),
				this, SLOT( reverseModelChanged() ), Qt::DirectConnection );
	connect( &m_ampModel, SIGNAL( dataChanged() ),
				this, SLOT( ampModelChanged() ), Qt::DirectConnection );
	connect( &m_startPointModel, SIGNAL( dataChanged() ),
				this, SLOT( startPointChanged() ), Qt::DirectConnection );
	connect( &m_endPointModel, SIGNAL( dataChanged() ),
				this, SLOT( endPointChanged() ), Qt::DirectConnection );
	connect( &m_loopPointModel, SIGNAL( dataChanged() ),
				this, SLOT( loopPointChanged() ), Qt::DirectConnection );
	connect( &m_stutterModel, SIGNAL( dataChanged() ),
				this, SLOT( stutterModelChanged() ), Qt::DirectConnection );

	// Song Editor clips draw this instrument's sample, so tell them when it changes
	connect(this, &AudioFileProcessor::sampleUpdated, this, &Model::dataChanged);
	connect(this, &AudioFileProcessor::toolsChanged, this, &Model::dataChanged);

//interpolation modes
	m_interpolationModel.addItem( tr( "None" ) );
	m_interpolationModel.addItem( tr( "Linear" ) );
	m_interpolationModel.addItem( tr( "Sinc" ) );
	m_interpolationModel.setValue( 1 );

	pointChanged();
}




namespace
{

//! Puts a new note's read position where it would be had it been playing for @p outputFrames
void skipIntoSample(Sample::PlaybackState& state, const Sample& sample, Sample::Loop loop,
	double outputFrames, float noteFrequency)
{
	// source frames read for every output frame, matching Sample::play()
	const double step = static_cast<double>(sample.sampleRate()) / Engine::audioEngine()->outputSampleRate()
		* noteFrequency / sample.frequency();
	long long frame = std::max(state.frameIndex(), sample.startFrame()) + static_cast<long long>(outputFrames * step);

	const long long loopStart = sample.loopStartFrame();
	const long long loopEnd = sample.loopEndFrame();
	const long long loopSize = loopEnd - loopStart;
	if (loop != Sample::Loop::Off && loopSize > 0 && frame >= loopEnd)
	{
		const long long period = loop == Sample::Loop::PingPong ? 2 * loopSize : loopSize;
		const long long phase = (frame - loopStart) % period;
		if (phase >= loopSize)
		{
			state.setBackwards(true);
			frame = loopEnd - 1 - (phase - loopSize);
		}
		else { frame = loopStart + phase; }
	}
	// At the end of a sample that does not loop, playback stays silent
	state.setFrameIndex(static_cast<int>(std::min<long long>(frame, sample.endFrame())));
}

auto clamped(StretchSettings settings) -> StretchSettings
{
	settings.semitones = std::clamp(settings.semitones, -StretchSettings::MaxSemitones, StretchSettings::MaxSemitones);
	settings.cents = std::clamp(settings.cents, -StretchSettings::MaxCents, StretchSettings::MaxCents);
	// Also rejects the zero that an unreadable attribute turns into, and NaN
	settings.timeRatio = settings.timeRatio > 0.0
		? std::clamp(settings.timeRatio, StretchSettings::MinTimeRatio, StretchSettings::MaxTimeRatio)
		: 1.0;
	return settings;
}

//! Stretching is slow, so recent results are kept. This also lets clips with the same settings share audio.
struct CachedStretch
{
	std::weak_ptr<const SampleBuffer> source;
	SampleToolSettings tools;
	StretchSettings stretch;
	AudioFileProcessor::ProcessedSample processed;
};

// Most recently used first. Only touched by the main thread.
std::list<CachedStretch> s_stretchCache;
constexpr std::size_t MaxCachedFrames = 16'000'000; // about 128 MB

auto findStretched(const std::shared_ptr<const SampleBuffer>& source, const SampleToolSettings& tools,
	const StretchSettings& stretch) -> std::optional<AudioFileProcessor::ProcessedSample>
{
	for (auto it = s_stretchCache.begin(); it != s_stretchCache.end(); ++it)
	{
		if (it->source.lock() == source && it->tools == tools && it->stretch == stretch)
		{
			s_stretchCache.splice(s_stretchCache.begin(), s_stretchCache, it);
			return it->processed;
		}
	}
	return std::nullopt;
}

void storeStretched(const std::shared_ptr<const SampleBuffer>& source, const SampleToolSettings& tools,
	const StretchSettings& stretch, const AudioFileProcessor::ProcessedSample& processed)
{
	s_stretchCache.push_front({source, tools, stretch, processed});

	auto frames = std::size_t{0};
	s_stretchCache.remove_if([&frames](const CachedStretch& entry) {
		if (entry.source.expired()) { return true; }
		frames += entry.processed.buffer->size();
		return frames > MaxCachedFrames;
	});
}

} // namespace

AudioFileProcessor::~AudioFileProcessor()
{
	cancelProcessing();
}




void AudioFileProcessor::playNote( NotePlayHandle * _n,
						SampleFrame* _working_buffer )
{
	// A clip with its own sample settings is played by that clip's instance
	if (auto own = _n->clipPlayback().instrument.get(); own && own != this)
	{
		own->playNote(_n, _working_buffer);
		return;
	}

	const f_cnt_t frames = _n->framesLeftForCurrentPeriod();
	const f_cnt_t offset = _n->noteOffset();

	// Magic key - a frequency < 20 (say, the bottom piano note if using
	// a A4 base tuning) restarts the start point. The note is not actually
	// played.
	if( m_stutterModel.value() == true && _n->frequency() < 20.0 )
	{
		m_nextPlayStartPoint = m_sample.startFrame();
		m_nextPlayBackwards = false;
		return;
	}

	if( !_n->m_pluginData )
	{
		if (m_stutterModel.value() == true && m_nextPlayStartPoint >= static_cast<std::size_t>(m_sample.endFrame()))
		{
			// Restart playing the note if in stutter mode, not in loop mode,
			// and we're at the end of the sample.
			m_nextPlayStartPoint = m_sample.startFrame();
			m_nextPlayBackwards = false;
		}
		// set interpolation mode for libsamplerate
		auto interpolationMode = AudioResampler::Mode::Linear;
		switch( m_interpolationModel.value() )
		{
			case 0:
				interpolationMode = AudioResampler::Mode::ZOH;
				break;
			case 1:
				interpolationMode = AudioResampler::Mode::Linear;
				break;
			case 2:
				interpolationMode = AudioResampler::Mode::SincMedium;
				break;
		}

		_n->m_pluginData = new Sample::PlaybackState(interpolationMode);
		static_cast<Sample::PlaybackState*>(_n->m_pluginData)->setFrameIndex(m_nextPlayStartPoint);
		static_cast<Sample::PlaybackState*>(_n->m_pluginData)->setBackwards(m_nextPlayBackwards);
		if (_n->clipPlayback().skipTicks > 0.0)
		{
			skipIntoSample(*static_cast<Sample::PlaybackState*>(_n->m_pluginData), m_sample,
				static_cast<Sample::Loop>(m_loopModel.value()),
				_n->clipPlayback().skipTicks * Engine::framesPerTick(), _n->frequency());
		}

// debug code
/*		qDebug( "frames %d", m_sample->frames() );
		qDebug( "startframe %d", m_sample->startFrame() );
		qDebug( "nextPlayStartPoint %d", m_nextPlayStartPoint );*/
	}

	if( ! _n->isFinished() )
	{
		if (m_sample.play(_working_buffer + offset,
						static_cast<Sample::PlaybackState*>(_n->m_pluginData),
						frames, static_cast<Sample::Loop>(m_loopModel.value()),
						DefaultBaseFreq / _n->frequency()))
		{
			applyRelease( _working_buffer, _n );
			emit isPlaying(static_cast<Sample::PlaybackState*>(_n->m_pluginData)->frameIndex());
		}
		else
		{
			zeroSampleFrames(_working_buffer, frames + offset);
			emit isPlaying( 0 );
		}
	}
	else
	{
		emit isPlaying( 0 );
	}
	if( m_stutterModel.value() == true )
	{
		m_nextPlayStartPoint = static_cast<Sample::PlaybackState*>(_n->m_pluginData)->frameIndex();
		m_nextPlayBackwards = static_cast<Sample::PlaybackState*>(_n->m_pluginData)->backwards();
	}
}




void AudioFileProcessor::deleteNotePluginData( NotePlayHandle * _n )
{
	delete static_cast<Sample::PlaybackState*>(_n->m_pluginData);
}




void AudioFileProcessor::saveSettings(QDomDocument& doc, QDomElement& elem)
{
	// The source, because m_sample may still hold earlier audio while the source is being processed
	elem.setAttribute("src", m_sourceBuffer->audioFile());
	if (m_sourceBuffer->audioFile().isEmpty())
	{
		elem.setAttribute("sampledata", m_sourceBuffer->toBase64());
	}
	m_reverseModel.saveSettings(doc, elem, "reversed");
	m_loopModel.saveSettings(doc, elem, "looped");
	m_ampModel.saveSettings(doc, elem, "amp");
	m_startPointModel.saveSettings(doc, elem, "sframe");
	m_endPointModel.saveSettings(doc, elem, "eframe");
	m_loopPointModel.saveSettings(doc, elem, "lframe");
	m_stutterModel.saveSettings(doc, elem, "stutter");
	m_interpolationModel.saveSettings(doc, elem, "interp");
	if (m_toolSettings.normalize) { elem.setAttribute("normalize", 1); }
	if (m_toolSettings.removeDcOffset) { elem.setAttribute("removedc", 1); }
	if (m_toolSettings.swapStereo) { elem.setAttribute("swapstereo", 1); }
	if (fadeIn() > 0.f) { elem.setAttribute("fadein", static_cast<double>(fadeIn())); }
	if (fadeOut() > 0.f) { elem.setAttribute("fadeout", static_cast<double>(fadeOut())); }
	// Saved even where this build cannot apply them
	if (m_stretchSettings.enabled) { elem.setAttribute("stretchmode", 1); }
	if (m_stretchSettings.semitones != 0) { elem.setAttribute("stretchsemitones", m_stretchSettings.semitones); }
	if (m_stretchSettings.cents != 0) { elem.setAttribute("stretchcents", m_stretchSettings.cents); }
	if (m_stretchSettings.timeRatio != 1.0) { elem.setAttribute("stretchtime", m_stretchSettings.timeRatio); }
}




void AudioFileProcessor::loadSettings(const QDomElement& elem)
{
	m_toolSettings.normalize = elem.attribute("normalize").toInt() != 0;
	m_toolSettings.removeDcOffset = elem.attribute("removedc").toInt() != 0;
	m_toolSettings.swapStereo = elem.attribute("swapstereo").toInt() != 0;
	m_fadeIn.store(std::clamp(elem.attribute("fadein").toFloat(), 0.f, 1.f), std::memory_order_relaxed);
	m_fadeOut.store(std::clamp(elem.attribute("fadeout").toFloat(), 0.f, 1.f), std::memory_order_relaxed);

	m_stretchSettings = clamped({elem.attribute("stretchmode").toInt() != 0,
		elem.attribute("stretchsemitones").toInt(), elem.attribute("stretchcents").toInt(),
		elem.attribute("stretchtime", "1").toDouble()});

	if (auto srcFile = elem.attribute("src"); !srcFile.isEmpty())
	{
		if (QFileInfo(PathUtil::toAbsolute(srcFile)).exists())
		{
			setAudioFile(srcFile, false);
		}
		else { Engine::getSong()->collectError(QString("%1: %2").arg(tr("Sample not found"), srcFile)); }
	}
	else if (auto sampleData = elem.attribute("sampledata"); !sampleData.isEmpty())
	{
		installSource(SampleBuffer::fromBase64(sampleData), nullptr);
	}

	m_loopModel.loadSettings(elem, "looped");
	m_ampModel.loadSettings(elem, "amp");
	m_endPointModel.loadSettings(elem, "eframe");
	m_startPointModel.loadSettings(elem, "sframe");

	// compat code for not having a separate loopback point
	if (elem.hasAttribute("lframe") || !elem.firstChildElement("lframe").isNull())
	{
		m_loopPointModel.loadSettings(elem, "lframe");
	}
	else
	{
		m_loopPointModel.loadSettings(elem, "sframe");
	}

	m_reverseModel.loadSettings(elem, "reversed");

	m_stutterModel.loadSettings(elem, "stutter");
	if (elem.hasAttribute("interp") || !elem.firstChildElement("interp").isNull())
	{
		m_interpolationModel.loadSettings(elem, "interp");
	}
	else
	{
		m_interpolationModel.setValue(1.0f); // linear by default
	}

	if (m_appliedToolSettings != m_toolSettings || m_appliedStretchSettings != m_stretchSettings) { rebuildSample(); }
	// Loading must end with the final audio in place, so that playback and export cannot start on anything else
	finishProcessing();
	pointChanged();
	emit sampleUpdated();
}




void AudioFileProcessor::loadFile( const QString & _file )
{
	setAudioFile( _file );
}




QString AudioFileProcessor::nodeName() const
{
	return audiofileprocessor_plugin_descriptor.name;
}




auto AudioFileProcessor::beatLen(NotePlayHandle* note) const -> f_cnt_t
{
	if (auto own = note->clipPlayback().instrument.get(); own && own != this) { return own->beatLen(note); }

	// If we can play indefinitely, use the default beat note duration
	if (static_cast<Sample::Loop>(m_loopModel.value()) != Sample::Loop::Off) { return 0; }

	// Otherwise, use the remaining sample duration
	const auto baseFreq = instrumentTrack()->baseFreq();
	const auto freqFactor = baseFreq / note->frequency()
		* Engine::audioEngine()->outputSampleRate()
		/ Engine::audioEngine()->baseSampleRate();
	const auto sampleRateRatio = static_cast<double>(Engine::audioEngine()->outputSampleRate()) / m_sample.sampleRate();

	const auto startFrame = m_nextPlayStartPoint >= static_cast<std::size_t>(m_sample.endFrame())
		? m_sample.startFrame()
		: m_nextPlayStartPoint;
	const auto duration = m_sample.endFrame() - startFrame;

	return static_cast<f_cnt_t>(std::floor(duration * freqFactor * sampleRateRatio));
}




auto AudioFileProcessor::clipWaveform() const -> std::optional<ClipWaveform>
{
	const auto size = static_cast<double>(m_sample.sampleSize());
	if (!m_sampleThumbnailCache || size < 2 || m_sample.sampleRate() <= 0) { return std::nullopt; }

	auto info = ClipWaveform{};
	info.thumbnail = m_sampleThumbnailCache;
	info.start = std::clamp(m_sample.startFrame() / size, 0.0, 1.0);
	info.end = std::clamp(m_sample.endFrame() / size, info.start, 1.0);
	info.loopStart = std::clamp(m_sample.loopStartFrame() / size, info.start, info.end);
	info.seconds = (info.end - info.start) * size / m_sample.sampleRate();
	info.loopMode = m_loopModel.value();
	info.reversed = m_sample.reversed();
	info.amplification = m_sample.amplification();
	info.fadeIn = fadeIn();
	info.fadeOut = fadeOut();
	return info;
}




gui::PluginView* AudioFileProcessor::instantiateView( QWidget * _parent )
{
	return new gui::AudioFileProcessorView( this, _parent );
}

void AudioFileProcessor::setAudioFile(const QString& _audio_file, bool _rename)
{
	const auto path = PathUtil::stringToPath(_audio_file);

	// TODO: Return an error value back to the caller (via std::expected or our own polyfill)
	auto buffer = SampleCache::instance().fetchBuffer(path);
	if (!buffer) { return; }

	// TODO: Return an error value back to the caller (via std::expected or our own polyfill)
	auto thumbnailCache = SampleCache::instance().fetchThumbnailCache(path);
	if (!thumbnailCache) { return; }

	// is current channel-name equal to previous-filename??
	if( _rename && (!instrumentTrack()->instrument() || instrumentTrack()->instrument() == this) &&
		( instrumentTrack()->name() ==
			QFileInfo(m_sourceBuffer->audioFile()).fileName() ||
				m_sourceBuffer->audioFile().isEmpty()))
	{
		// then set it to new one
		instrumentTrack()->setName( PathUtil::cleanName( _audio_file ) );
	}
	// else we don't touch the track-name, because the user named it self

	installSource(std::move(buffer), std::move(thumbnailCache));
}




void AudioFileProcessor::installSource(std::shared_ptr<const SampleBuffer> source,
	std::shared_ptr<const SampleThumbnailCache> thumbnail)
{
	m_sourceBuffer = std::move(source);
	m_sourceThumbnailCache = std::move(thumbnail);
	rebuildSample();
}




void AudioFileProcessor::rebuildSample()
{
	cancelProcessing();
	m_appliedToolSettings = m_toolSettings;
	m_appliedStretchSettings = m_stretchSettings;

	const auto stretching = m_stretchSettings.changesAudio() && TimeStretcher::isAvailable()
		&& !m_sourceBuffer->empty();
	if (stretching)
	{
		if (auto cached = findStretched(m_sourceBuffer, m_toolSettings, m_stretchSettings))
		{
			installSample(std::move(*cached));
			return;
		}
	}

	// Do the slow work first, so the audio engine is only held for the swap
	auto buffer = SampleProcessor::process(m_sourceBuffer, m_toolSettings);
	if (!stretching)
	{
		auto thumbnail = buffer == m_sourceBuffer && m_sourceThumbnailCache
			? m_sourceThumbnailCache
			: std::make_shared<const SampleThumbnailCache>(*buffer);
		installSample({std::move(buffer), std::move(thumbnail)});
		return;
	}

	m_task = std::make_unique<StretchTask>();
	// The worker only gets immutable or shared data, never this object, which may be destroyed first
	m_task->result = ThreadPool::instance().enqueue(
		[buffer, settings = m_stretchSettings, cancel = m_task->cancel]() -> ProcessedSample {
			try
			{
				auto stretched = TimeStretcher::process(buffer, settings, cancel.get());
				if (!stretched) { return {}; }
				return {stretched, std::make_shared<const SampleThumbnailCache>(*stretched)};
			}
			catch (const std::bad_alloc&)
			{
				qWarning("AudioFileProcessor: not enough memory to stretch this sample");
				return {};
			}
		});
	m_taskTimer.start();
	TimeStretcher::addPending(this, [this] { finishProcessing(); });
	emit processingChanged();
}




void AudioFileProcessor::finishProcessing()
{
	if (!m_task) { return; }

	const auto task = std::move(m_task);
	m_taskTimer.stop();
	TimeStretcher::removePending(this);

	// Empty if the work failed, in which case the audio stays as it was
	if (auto processed = task->result.get(); processed.buffer)
	{
		storeStretched(m_sourceBuffer, m_appliedToolSettings, m_appliedStretchSettings, processed);
		installSample(std::move(processed));
	}
	emit processingChanged();
}




void AudioFileProcessor::cancelProcessing()
{
	if (!m_task) { return; }

	m_task->cancel->store(true, std::memory_order_relaxed);
	m_task.reset();
	m_taskTimer.stop();
	TimeStretcher::removePending(this);
	// No signal here: this also runs from the destructor, and the caller reports the new state
}




void AudioFileProcessor::installSample(ProcessedSample processed)
{
	{
		const auto guard = Engine::audioEngine()->requestChangesGuard();
		m_sample = Sample{std::move(processed.buffer)};
		m_sample.setAmplification(m_ampModel.value() / 100.0f);
		m_sample.setReversed(m_reverseModel.value());
		m_sampleThumbnailCache = std::move(processed.thumbnail);
		pointChanged();
	}
	loopPointChanged();
	emit sampleUpdated();
}




void AudioFileProcessor::setStretchSettings(StretchSettings settings)
{
	settings = clamped(settings);
	if (settings == m_stretchSettings) { return; }
	m_stretchSettings = settings;

	// Changing values that have no effect, as in Resample mode, needs no processing
	if (!settings.changesAudio() && !m_appliedStretchSettings.changesAudio())
	{
		m_appliedStretchSettings = settings;
	}
	else { rebuildSample(); }
	emit toolsChanged();
}




void AudioFileProcessor::setToolSettings(const SampleToolSettings& settings)
{
	if (settings == m_toolSettings) { return; }
	m_toolSettings = settings;
	rebuildSample();
}




void AudioFileProcessor::setFades(float newFadeIn, float newFadeOut)
{
	m_fadeIn.store(std::clamp(newFadeIn, 0.f, 1.f), std::memory_order_relaxed);
	m_fadeOut.store(std::clamp(newFadeOut, 0.f, 1.f), std::memory_order_relaxed);
	updateFades();
	emit toolsChanged();
}




void AudioFileProcessor::updateFades()
{
	const auto region = static_cast<float>(std::max(0, m_sample.endFrame() - m_sample.startFrame()));
	m_sample.setFadeFrames(static_cast<int>(fadeIn() * region), static_cast<int>(fadeOut() * region));
}




void AudioFileProcessor::reverseModelChanged()
{
	m_sample.setReversed(m_reverseModel.value());
	m_nextPlayStartPoint = m_sample.startFrame();
	m_nextPlayBackwards = false;
	emit sampleUpdated();
}




void AudioFileProcessor::ampModelChanged()
{
	m_sample.setAmplification(m_ampModel.value() / 100.0f);
	emit sampleUpdated();
}


void AudioFileProcessor::stutterModelChanged()
{
	m_nextPlayStartPoint = m_sample.startFrame();
	m_nextPlayBackwards = false;
}


void AudioFileProcessor::startPointChanged()
{
	// check if start is over end and swap values if so
	if( m_startPointModel.value() > m_endPointModel.value() )
	{
		float tmp = m_endPointModel.value();
		m_endPointModel.setValue( m_startPointModel.value() );
		m_startPointModel.setValue( tmp );
	}

	// nudge loop point with end
	if( m_loopPointModel.value() >= m_endPointModel.value() )
	{
		m_loopPointModel.setValue( qMax( m_endPointModel.value() - 0.001f, 0.0f ) );
	}

	// nudge loop point with start
	if( m_loopPointModel.value() < m_startPointModel.value() )
	{
		m_loopPointModel.setValue( m_startPointModel.value() );
	}

	// check if start & end overlap and nudge end up if so
	if( m_startPointModel.value() == m_endPointModel.value() )
	{
		m_endPointModel.setValue( qMin( m_endPointModel.value() + 0.001f, 1.0f ) );
	}

	pointChanged();

}

void AudioFileProcessor::endPointChanged()
{
	// same as start, for now
	startPointChanged();

}

void AudioFileProcessor::loopPointChanged()
{

	// check that loop point is between start-end points and not overlapping with endpoint
	// ...and move start/end points ahead if loop point is moved over them
	if( m_loopPointModel.value() >= m_endPointModel.value() )
	{
		m_endPointModel.setValue( m_loopPointModel.value() + 0.001f );
		if( m_endPointModel.value() == 1.0f )
		{
			m_loopPointModel.setValue( 1.0f - 0.001f );
		}
	}

	// nudge start point with loop
	if( m_loopPointModel.value() < m_startPointModel.value() )
	{
		m_startPointModel.setValue( m_loopPointModel.value() );
	}

	pointChanged();
}

void AudioFileProcessor::pointChanged()
{
	const auto f_start = static_cast<f_cnt_t>(m_startPointModel.value() * m_sample.sampleSize());
	const auto f_end = static_cast<f_cnt_t>(m_endPointModel.value() * m_sample.sampleSize());
	const auto f_loop = static_cast<f_cnt_t>(m_loopPointModel.value() * m_sample.sampleSize());

	m_nextPlayStartPoint = f_start;
	m_nextPlayBackwards = false;

	m_sample.setAllPointFrames(f_start, f_end, f_loop, f_end);
	updateFades();
	emit dataChanged();
}


extern "C"
{

// necessary for getting instance out of shared lib
PLUGIN_EXPORT Plugin * lmms_plugin_main(Model * model, void *)
{
	return new AudioFileProcessor(static_cast<InstrumentTrack *>(model));
}


}


} // namespace lmms
