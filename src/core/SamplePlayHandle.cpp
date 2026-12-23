/*
 * SamplePlayHandle.cpp - implementation of class SamplePlayHandle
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

#include "SamplePlayHandle.h"
#include "AudioEngine.h"
#include "AudioBusHandle.h"
#include "Engine.h"
#include "PatternTrack.h"
#include "FadeCurve.h"
#include "SampleClip.h"
#include "Song.h"
#include "SampleTrack.h"

namespace lmms
{

SamplePlayHandle::SamplePlayHandle(Sample* sample, bool ownAudioBusHandle)
	: PlayHandle(Type::SamplePlayHandle)
	, m_sample(sample)
	, m_ownAudioBusHandle(ownAudioBusHandle)
{
	if (ownAudioBusHandle)
	{
		setAudioBusHandle(new AudioBusHandle("SamplePlayHandle", false));
	}
}




SamplePlayHandle::SamplePlayHandle( const QString& sampleFile ) :
	SamplePlayHandle(new Sample(SampleBuffer::fromFile(sampleFile)), true)
{
}




SamplePlayHandle::SamplePlayHandle( SampleClip* clip ) :
	SamplePlayHandle(&clip->sample(), false)
{
	m_track = clip->getTrack();
	m_clip = clip;
	m_clipStart = clip->startPosition();
	m_clipLength = clip->length();
	m_clipOffsetFrames = clip->startFrameOffset();
	m_sourceStart = m_sample->startFrame();
	setAudioBusHandle(((SampleTrack *)clip->getTrack())->audioBusHandle());
}




SamplePlayHandle::~SamplePlayHandle()
{
	if(m_ownAudioBusHandle)
	{
		delete audioBusHandle();
		delete m_sample;
	}
}




void SamplePlayHandle::play( SampleFrame* buffer )
{
	const f_cnt_t fpp = Engine::audioEngine()->framesPerPeriod();
	const auto song = Engine::getSong();
	const bool realtime = m_clip && song->realtimePlayback();

	m_followingClip = realtime && !m_patternTrack && song->playMode() == Song::PlayMode::Song && song->isPlaying();
	if (m_followingClip) { followClip(fpp); }

	//play( 0, _try_parallelizing );
	if (m_leftClip || framesDone() >= totalFrames())
	{
		zeroSampleFrames(buffer, fpp);
		return;
	}

	SampleFrame* workingBuffer = buffer;
	f_cnt_t frames = fpp;

	// apply offset for the first period
	if (!m_started)
	{
		zeroSampleFrames(buffer, offset());
		workingBuffer += offset();
		frames -= offset();
		m_started = true;
	}

	const bool muted = (m_track && m_track->isMuted())
		|| (m_patternTrack && m_patternTrack->isMuted());
	const bool clipMuted = realtime && m_clip->isMuted();

	// In real-time mode a muted sample keeps running, so that unmuting it is in step with the playhead
	if (!muted || realtime)
	{
/*		StereoVolumeVector v =
			{ { m_volumeModel->value() / DefaultVolume,
				m_volumeModel->value() / DefaultVolume } };*/
		// SamplePlayHandle always plays the sample at its original pitch;
		// it is used only for previews, SampleTracks and the metronome.
		if (!m_sample->play(workingBuffer, &m_state, frames) || muted || clipMuted)
		{
			zeroSampleFrames(workingBuffer, frames);
		}
	}

	if (m_fadeInPending)
	{
		for (f_cnt_t frame = 0; frame < frames; ++frame)
		{
			const float level = static_cast<float>(frame + 1) / static_cast<float>(frames);
			workingBuffer[frame][0] *= level;
			workingBuffer[frame][1] *= level;
		}
		m_fadeInPending = false;
	}

	if (m_clip) { applyClipFades(workingBuffer, frames); }

	m_frame += frames;
}




void SamplePlayHandle::followClip(f_cnt_t framesPerPeriod)
{
	const auto& timeline = Engine::getSong()->getTimeline(Song::PlayMode::Song);
	const double framesPerTick = Engine::framesPerTick();
	// The timeline already points past this period. Find the tick of the first frame written here.
	const double now = timeline.ticks() + (static_cast<double>(timeline.frameOffset())
		- static_cast<double>(framesPerPeriod)
		+ static_cast<double>(m_started ? 0 : offset())) / framesPerTick;

	const int clipStart = m_clip->startPosition();
	const int clipLength = m_clip->length();
	const int clipEnd = clipStart + clipLength;
	const double origin = clipStart + static_cast<int>(m_clip->startTimeOffset());

	const auto leave = [this]
	{
		m_leftClip = true;
		// lets the track start the clip again if the playhead comes to it
		m_clip->setIsPlaying(false);
	};

	// the tolerance covers rounding between ticks and frames
	if (now >= clipEnd || now < clipStart - 1) { return leave(); }

	const int offsetFrames = m_clip->startFrameOffset();
	const bool moved = clipStart != m_clipStart || offsetFrames != m_clipOffsetFrames;
	if (!moved && clipLength == m_clipLength) { return; }
	m_clipStart = clipStart;
	m_clipLength = clipLength;
	m_clipOffsetFrames = offsetFrames;

	const double sourceFramesPerTick = Engine::framesPerTick(m_sample->sampleRate());
	const int endFrame = static_cast<int>(std::clamp((clipEnd - origin) * sourceFramesPerTick,
		0.0, static_cast<double>(m_sample->sampleSize())));
	const bool ranOut = framesDone() >= totalFrames();

	if (moved || (ranOut && endFrame > m_sample->endFrame()))
	{
		const double position = (now - origin) * sourceFramesPerTick;
		// the clip now starts later than the playhead
		if (position < -sourceFramesPerTick) { return leave(); }
		const int startFrame = std::clamp(static_cast<int>(position), 0, endFrame);
		m_sample->setStartFrame(startFrame);
		m_sample->setEndFrame(endFrame);
		m_state.seek(startFrame);
		m_sourceStart = startFrame;
		m_frame = 0;
		m_fadeInPending = true;
	}
	else { m_sample->setEndFrame(std::max(endFrame, m_sample->startFrame())); }
}




void SamplePlayHandle::applyClipFades(SampleFrame* buffer, f_cnt_t frames) const
{
	const auto fades = m_clip->playbackFades();
	if (fades.in <= 0 && fades.out <= 0) { return; }

	const double framesPerTick = Engine::framesPerTick();
	const double outputPerSource
		= static_cast<double>(Engine::audioEngine()->outputSampleRate()) / m_sample->sampleRate();
	// Position of the first frame and length of the clip, in output frames from its left edge
	const double first = static_cast<int>(m_clip->startTimeOffset()) * framesPerTick
		+ m_sourceStart * outputPerSource + static_cast<double>(m_frame);
	const double length = static_cast<int>(m_clip->length()) * framesPerTick;
	const double fadeIn = fades.in * framesPerTick;
	const double fadeOut = fades.out * framesPerTick;

	for (f_cnt_t frame = 0; frame < frames; ++frame)
	{
		const double position = first + static_cast<double>(frame);
		double gain = 1.0;
		if (position < fadeIn) { gain *= fadeShape(position / fadeIn, fades.inCurve); }
		if (position > length - fadeOut) { gain *= fadeShape((length - position) / fadeOut, fades.outCurve); }
		buffer[frame][0] *= static_cast<float>(gain);
		buffer[frame][1] *= static_cast<float>(gain);
	}
}




bool SamplePlayHandle::isFinished() const
{
	// While following a clip the handle stays until the playhead leaves it, so that lengthening or
	// moving the clip can bring the sound back without a new handle
	const bool done = m_followingClip ? m_leftClip : framesDone() >= totalFrames();
	return done && m_doneMayReturnTrue;
}




bool SamplePlayHandle::isFromTrack( const Track * _track ) const
{
	return m_track == _track || m_patternTrack == _track;
}




f_cnt_t SamplePlayHandle::totalFrames() const
{
	return (m_sample->endFrame() - m_sample->startFrame()) *
			(static_cast<float>(Engine::audioEngine()->outputSampleRate()) / m_sample->sampleRate());
}


} // namespace lmms
