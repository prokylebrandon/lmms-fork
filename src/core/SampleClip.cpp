/*
 * SampleClip.cpp
 *
 * Copyright (c) 2005-2014 Tobias Doerffel <tobydox/at/users.sourceforge.net>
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
 
#include "SampleClip.h"

#include <QDomDocument>
#include <QDomElement>
#include <QFileInfo>

#include "ClipRender.h"
#include "FadeCurve.h"
#include "PatternStore.h"
#include "PathUtil.h"
#include "SampleCache.h"
#include "SampleClipView.h"
#include "SampleTrack.h"
#include "Song.h"

namespace lmms
{

SampleClip::SampleClip(Track* _track, Sample sample, bool isPlaying):
	Clip(_track),
	m_sample(std::move(sample)),
	m_isPlaying(false),
	m_startFrameOffset(0)
{
	saveJournallingState( false );
	setSampleFile( "" );
	restoreJournallingState();

	// we need to receive bpm-change-events, because then we have to
	// change length of this Clip
	connect(Engine::getSong(), &Song::tempoChanged, this, &SampleClip::tempoChanged, Qt::DirectConnection);
	connect(Engine::getSong(), &Song::timeSignatureChanged, this, &SampleClip::updateLength);

	//playbutton clicked or space key / on Export Song set isPlaying to false
	connect( Engine::getSong(), SIGNAL(playbackStateChanged()),
			this, SLOT(playbackPositionChanged()), Qt::DirectConnection );
	//care about loops and jumps
	connect(Engine::getSong(), &Song::playbackPositionJumped,
			this, &SampleClip::playbackPositionChanged, Qt::DirectConnection);
	//care about mute Clips
	connect(this, &SampleClip::dataChanged, this, &SampleClip::restartPlaybackIfLegacy);
	//care about mute track
	connect( getTrack()->getMutedModel(), SIGNAL(dataChanged()),
			this, SLOT(restartPlaybackIfLegacy()), Qt::DirectConnection );
	//care about Clip position
	connect(this, &SampleClip::positionChanged, this, &SampleClip::updateTrackClipsIfLegacy);

	updateTrackClips();
}

SampleClip::SampleClip(Track* track)
	: SampleClip(track, Sample(), false)
{
}

SampleClip::SampleClip(const SampleClip& orig) :
	Clip(orig),
	m_sample(std::move(orig.m_sample)),
	m_isPlaying(orig.m_isPlaying),
	m_startFrameOffset(orig.m_startFrameOffset),
	m_renderOrigin(orig.m_renderOrigin),
	m_missingFile(orig.m_missingFile)
{
	setManualFades(orig.m_fades);
	saveJournallingState( false );
	setSampleFile( "" );
	restoreJournallingState();

	// we need to receive bpm-change-events, because then we have to
	// change length of this Clip
	connect(Engine::getSong(), &Song::tempoChanged, this, &SampleClip::tempoChanged, Qt::DirectConnection);
	connect( Engine::getSong(), SIGNAL(timeSignatureChanged(int,int)),
					this, SLOT(updateLength()));

	//playbutton clicked or space key / on Export Song set isPlaying to false
	connect( Engine::getSong(), SIGNAL(playbackStateChanged()),
			this, SLOT(playbackPositionChanged()), Qt::DirectConnection );
	//care about loops and jumps
	connect(Engine::getSong(), &Song::playbackPositionJumped,
			this, &SampleClip::playbackPositionChanged, Qt::DirectConnection);
	//care about mute Clips
	connect(this, &SampleClip::dataChanged, this, &SampleClip::restartPlaybackIfLegacy);
	//care about mute track
	connect( getTrack()->getMutedModel(), SIGNAL(dataChanged()),
			this, SLOT(restartPlaybackIfLegacy()), Qt::DirectConnection );
	//care about Clip position
	connect(this, &SampleClip::positionChanged, this, &SampleClip::updateTrackClipsIfLegacy);

	updateTrackClips();
}




SampleClip::~SampleClip()
{
	auto sampletrack = dynamic_cast<SampleTrack*>(getTrack());
	if ( sampletrack )
	{
		sampletrack->updateClips();
	}
}




void SampleClip::changeLength( const TimePos & _length )
{
	Clip::changeLength(std::max(static_cast<int>(_length), 1));
}



const QString& SampleClip::sampleFile() const
{
	return m_sample.sampleFile();
}

bool SampleClip::hasSampleFileLoaded(const QString & filename) const
{
	return m_sample.sampleFile() == filename;
}

void SampleClip::setSampleBuffer(std::shared_ptr<const SampleBuffer> sb)
{
	if (!sb) { return; }

	{
		const auto guard = Engine::audioEngine()->requestChangesGuard();
		m_sample = Sample(std::move(sb));
		m_missingFile.clear();
		m_sampleThumbnailCache = std::make_shared<const SampleThumbnailCache>(m_sample.buffer());
	}

	updateLength();
	emit sampleChanged();
	Engine::getSong()->setModified();
}

void SampleClip::setSampleFile(const QString& sf)
{
	if (sf.isEmpty())
	{
		// If there is no sample, make the clip a bar long
		float nom = Engine::getSong()->getTimeSigModel().getNumerator();
		float den = Engine::getSong()->getTimeSigModel().getDenominator();
		changeLength(DefaultTicksPerBar * (nom / den));
	}
	else
	{
		const auto path = PathUtil::stringToPath(sf);

		// TODO: Return an error value back to the caller (via std::expected or our own polyfill)
		auto buffer = SampleCache::instance().fetchBuffer(path);
		if (!buffer) { return; }

		// TODO: Return an error value back to the caller (via std::expected or our own polyfill)
		auto thumbnailCache = SampleCache::instance().fetchThumbnailCache(path);
		if (!thumbnailCache) { return; }

		// Remove any prior offset in the clip
		setStartTimeOffset(0);

		m_sample = Sample{std::move(buffer)};
		m_missingFile.clear();
		m_sampleThumbnailCache = std::move(thumbnailCache);
		updateLength();
	}

	emit sampleChanged();
	emit playbackPositionChanged();
}




bool SampleClip::relocate(const QString& path)
{
	if (!QFileInfo::exists(PathUtil::toAbsolute(path))) { return false; }
	const auto file = PathUtil::stringToPath(path);
	auto buffer = SampleCache::instance().fetchBuffer(file);
	if (!buffer || buffer->empty()) { return false; }
	auto thumbnailCache = SampleCache::instance().fetchThumbnailCache(file);
	if (!thumbnailCache) { return false; }

	{
		const auto guard = Engine::audioEngine()->requestChangesGuard();
		const bool reversed = m_sample.reversed();
		m_sample = Sample{std::move(buffer)};
		m_sample.setReversed(reversed);
		m_sampleThumbnailCache = std::move(thumbnailCache);
		m_missingFile.clear();
	}

	emit sampleChanged();
	emit playbackPositionChanged();
	return true;
}




void SampleClip::toggleRecord()
{
	m_recordModel.setValue( !m_recordModel.value() );
	emit dataChanged();
	// recording and playing need different handles, so this one does restart
	if (Engine::getSong()->realtimePlayback()) { playbackPositionChanged(); }
}




void SampleClip::playbackPositionChanged()
{
	Engine::audioEngine()->removePlayHandlesOfTypes( getTrack(), PlayHandle::Type::SamplePlayHandle );
	auto st = dynamic_cast<SampleTrack*>(getTrack());
	if (st) { st->setPlayingClips( false ); }
}




void SampleClip::restartPlaybackIfLegacy()
{
	if (!Engine::getSong()->realtimePlayback()) { playbackPositionChanged(); }
}




void SampleClip::updateTrackClipsIfLegacy()
{
	if (!Engine::getSong()->realtimePlayback()) { updateTrackClips(); }
}




void SampleClip::updateTrackClips()
{
	auto sampletrack = dynamic_cast<SampleTrack*>(getTrack());
	if( sampletrack)
	{
		sampletrack->updateClips();
	}
}




bool SampleClip::isPlaying() const
{
	return m_isPlaying;
}




void SampleClip::setIsPlaying(bool isPlaying)
{
	m_isPlaying = isPlaying;
}




void SampleClip::updateLength()
{
	// If the clip has already been manually resized, don't automatically resize it.
	if (getAutoResize() && !isAudioMissing())
	{
		if (getTrack()->trackContainer() == Engine::patternStore())
		{
			changeLength(TimePos::ticksPerBar() * Engine::patternStore()->lengthOfPattern(getTrack()->getClipNum(this)));
			return;
		}
		changeLength(sampleLength());
		setStartTimeOffset(0);
	}

	emit sampleChanged();
}


void SampleClip::tempoChanged()
{
	Clip::setStartTimeOffset(std::round(1.0f * m_startFrameOffset / Engine::framesPerTick()));
	updateLength();
	emit sampleChanged();
}

void SampleClip::setStartTimeOffset(const TimePos& startTimeOffset)
{
	m_startFrameOffset = startTimeOffset * Engine::framesPerTick();
	Clip::setStartTimeOffset(startTimeOffset);
}


TimePos SampleClip::sampleLength() const
{
	return static_cast<int>(m_sample.sampleSize() / Engine::framesPerTick(m_sample.sampleRate()));
}




void SampleClip::setSampleStartFrame(f_cnt_t startFrame)
{
	m_sample.setStartFrame(startFrame);
}




void SampleClip::setSamplePlayLength(f_cnt_t length)
{
	m_sample.setEndFrame(length);
}




void SampleClip::saveSettings( QDomDocument & _doc, QDomElement & _this )
{
	if( _this.parentNode().nodeName() == "clipboard" )
	{
		_this.setAttribute( "pos", -1 );
	}
	else
	{
		_this.setAttribute( "pos", startPosition() );
	}
	_this.setAttribute( "len", length() );
	_this.setAttribute( "muted", isMuted() );
	_this.setAttribute("src", m_renderOrigin ? ClipRender::storedPath(audioPath()) : sampleFile());
	_this.setAttribute( "off", startTimeOffset() );
	_this.setAttribute("autoresize", QString::number(getAutoResize()));
	if (sampleFile() == "" && !isAudioMissing())
	{
		QString s;
		_this.setAttribute("data", m_sample.toBase64());
	}

	_this.setAttribute( "sample_rate", m_sample.sampleRate());
	// Only written when set, so that projects without fades are saved as before
	if (m_fades.in > 0) { _this.setAttribute("fadein", m_fades.in); }
	if (m_fades.out > 0) { _this.setAttribute("fadeout", m_fades.out); }
	if (m_fades.inCurve != 0.f) { _this.setAttribute("fadeincurve", static_cast<double>(m_fades.inCurve)); }
	if (m_fades.outCurve != 0.f) { _this.setAttribute("fadeoutcurve", static_cast<double>(m_fades.outCurve)); }
	if (const auto& c = color())
	{
		_this.setAttribute("color", c->name());
	}
	if (m_sample.reversed())
	{
		_this.setAttribute("reversed", "true");
	}
	if (m_renderOrigin)
	{
		auto from = _doc.createElement("renderedfrom");
		from.setAttribute("track", m_renderOrigin->trackId);
		QDomDocument midi;
		if (midi.setContent(m_renderOrigin->midiClip))
		{
			from.appendChild(_doc.importNode(midi.documentElement(), true));
		}
		_this.appendChild(from);
	}
	// TODO: start- and end-frame
}




void SampleClip::loadSettings( const QDomElement & _this )
{
	if( _this.attribute( "pos" ).toInt() >= 0 )
	{
		movePosition( _this.attribute( "pos" ).toInt() );
	}

	m_renderOrigin.reset();
	m_missingFile.clear();
	if (const auto from = _this.firstChildElement("renderedfrom"); !from.isNull())
	{
		QDomDocument midi;
		midi.appendChild(midi.importNode(from.firstChildElement("midiclip"), true));
		m_renderOrigin = RenderOrigin{midi.toString(-1), from.attribute("track")};
	}

	if (const auto srcFile = _this.attribute("src"); !srcFile.isEmpty())
	{
		const auto absolute = PathUtil::toAbsolute(srcFile);
		if (QFileInfo(absolute).exists())
		{
			setSampleFile(srcFile);
		}
		else { Engine::getSong()->collectError(QString("%1: %2").arg(tr("Sample not found"), srcFile)); }
		// keep the path, so that saving does not forget it and the file can be located later
		if (m_renderOrigin && (!QFileInfo(absolute).exists() || sampleFile().isEmpty()))
		{
			const auto guard = Engine::audioEngine()->requestChangesGuard();
			m_sample = Sample{};
			m_sampleThumbnailCache.reset();
			m_missingFile = absolute;
		}
	}

	if (sampleFile().isEmpty() && !isAudioMissing() && _this.hasAttribute("data"))
	{
		auto sampleRate = _this.hasAttribute("sample_rate") ? _this.attribute("sample_rate").toInt() :
			Engine::audioEngine()->outputSampleRate();
		setSampleBuffer(SampleBuffer::fromBase64(_this.attribute("data"), sampleRate));
	}

	changeLength( _this.attribute( "len" ).toInt() );
	setMuted( _this.attribute( "muted" ).toInt() );
	setStartTimeOffset( _this.attribute( "off" ).toInt() );
	setAutoResize(_this.attribute("autoresize", "1").toInt());
	setManualFades({_this.attribute("fadein").toInt(), _this.attribute("fadeout").toInt(),
		_this.attribute("fadeincurve").toFloat(), _this.attribute("fadeoutcurve").toFloat()});

	if (_this.hasAttribute("color"))
	{
		setColor(QColor{_this.attribute("color")});
	}

	if(_this.hasAttribute("reversed"))
	{
		m_sample.setReversed(true);
		emit wasReversed(); // tell SampleClipView to update the view
	}
}




SampleClip::Fades SampleClip::manualFades() const
{
	return m_fades;
}




void SampleClip::setManualFades(const Fades& fades)
{
	m_fades = {std::max(0, fades.in), std::max(0, fades.out),
		std::clamp(fades.inCurve, -1.f, 1.f), std::clamp(fades.outCurve, -1.f, 1.f)};
	updatePlaybackFades();
	emit dataChanged();
}




SampleClip::Fades SampleClip::overlaps() const
{
	auto result = Fades{};
	const int start = startPosition();
	const int end = endPosition();
	for (const auto clip : getTrack()->getClips())
	{
		if (clip == this || clip->isMuted()) { continue; }
		const int otherStart = clip->startPosition();
		const int otherEnd = clip->endPosition();
		// Clips that contain one another have no edge to fade across
		if (otherStart < start && otherEnd > start && otherEnd < end)
		{
			result.in = std::max(result.in, otherEnd - start);
		}
		else if (otherStart > start && otherStart < end && otherEnd > end)
		{
			result.out = std::max(result.out, end - otherStart);
		}
	}
	return result;
}




SampleClip::Fades SampleClip::effectiveFades() const
{
	auto fades = m_fades;
	const auto track = dynamic_cast<SampleTrack*>(getTrack());
	if (track && track->autoCrossfade() && track->trackContainer() != Engine::patternStore() && !isMuted())
	{
		const auto shared = overlaps();
		if (fades.in == 0 && shared.in > 0) { fades.in = shared.in; fades.inCurve = EqualPowerFadeCurve; }
		if (fades.out == 0 && shared.out > 0) { fades.out = shared.out; fades.outCurve = EqualPowerFadeCurve; }
	}
	// Kept as set, but never longer than the clip is now
	fades.in = std::min(fades.in, static_cast<int>(length()));
	fades.out = std::min(fades.out, static_cast<int>(length()));
	return fades;
}




SampleClip::Fades SampleClip::playbackFades() const
{
	return {m_playFadeIn.load(std::memory_order_relaxed), m_playFadeOut.load(std::memory_order_relaxed),
		m_playFadeInCurve.load(std::memory_order_relaxed), m_playFadeOutCurve.load(std::memory_order_relaxed)};
}




void SampleClip::updatePlaybackFades()
{
	const auto fades = effectiveFades();
	m_playFadeIn.store(fades.in, std::memory_order_relaxed);
	m_playFadeOut.store(fades.out, std::memory_order_relaxed);
	m_playFadeInCurve.store(fades.inCurve, std::memory_order_relaxed);
	m_playFadeOutCurve.store(fades.outCurve, std::memory_order_relaxed);
}




void SampleClip::crossfadeWithOverlaps()
{
	const auto shared = overlaps();
	auto fades = m_fades;
	if (shared.in > 0) { fades.in = shared.in; fades.inCurve = EqualPowerFadeCurve; }
	if (shared.out > 0) { fades.out = shared.out; fades.outCurve = EqualPowerFadeCurve; }
	setManualFades(fades);

	// The other side of each crossfade
	for (const auto clip : getTrack()->getClips())
	{
		const auto other = dynamic_cast<SampleClip*>(clip);
		if (!other || other == this || other->isMuted()) { continue; }
		auto theirs = other->m_fades;
		const int in = endPosition() - other->startPosition();
		const int out = other->endPosition() - startPosition();
		if (shared.out > 0 && other->startPosition() > startPosition() && in > 0 && other->endPosition() > endPosition())
		{
			theirs.in = in;
			theirs.inCurve = EqualPowerFadeCurve;
		}
		else if (shared.in > 0 && other->startPosition() < startPosition() && out > 0
			&& other->endPosition() < endPosition())
		{
			theirs.out = out;
			theirs.outCurve = EqualPowerFadeCurve;
		}
		else { continue; }
		other->setManualFades(theirs);
	}
}




gui::ClipView * SampleClip::createView( gui::TrackView * _tv )
{
	return new gui::SampleClipView( this, _tv );
}


} // namespace lmms
