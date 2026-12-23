/*
 * SampleClip.h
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

#ifndef LMMS_SAMPLE_CLIP_H
#define LMMS_SAMPLE_CLIP_H

#include <atomic>
#include <memory>
#include <optional>
#include "Clip.h"
#include "Sample.h"
#include "lmms_export.h"

namespace lmms
{

class SampleBuffer;
class SampleThumbnailCache;

namespace gui
{

class SampleClipView;

} // namespace gui


class LMMS_EXPORT SampleClip : public Clip
{
	Q_OBJECT
	mapPropertyFromModel(bool,isRecord,setRecord,m_recordModel);
public:
	SampleClip(Track* track, Sample sample, bool isPlaying);
	SampleClip(Track* track);
	~SampleClip() override;

	SampleClip& operator=( const SampleClip& that ) = delete;

	void changeLength( const TimePos & _length ) override;
	void updateLength() override;

	const QString& sampleFile() const;
	bool hasSampleFileLoaded(const QString & filename) const;

	void saveSettings( QDomDocument & _doc, QDomElement & _parent ) override;
	void loadSettings( const QDomElement & _this ) override;
	inline QString nodeName() const override
	{
		return "sampleclip";
	}

	//! What a clip rendered from a MIDI clip needs to turn back into it
	struct RenderOrigin
	{
		QString midiClip; //!< the saved MIDI clip
		QString trackId;  //!< the permanent ID of the track it was on
	};

	const std::optional<RenderOrigin>& renderOrigin() const { return m_renderOrigin; }
	void setRenderOrigin(std::optional<RenderOrigin> origin) { m_renderOrigin = std::move(origin); }

	//! A rendered clip whose file could not be read still knows where it was
	bool isAudioMissing() const { return !m_missingFile.isEmpty(); }
	QString audioPath() const { return isAudioMissing() ? m_missingFile : sampleFile(); }
	//! Loads the clip's audio from another file, keeping its position, length and fades
	//! @return false if the file could not be read
	bool relocate(const QString& path);

	Sample& sample()
	{
		return m_sample;
	}

	const SampleThumbnailCache* sampleThumbnailCache() const { return m_sampleThumbnailCache.get(); }

	//! Fade lengths in ticks and their curves, see fadeShape()
	struct Fades
	{
		int in = 0;
		int out = 0;
		float inCurve = 0.f;
		float outCurve = 0.f;
	};

	//! The fades set on this clip
	Fades manualFades() const;
	void setManualFades(const Fades& fades);
	//! The fades that are heard: a side without its own fade is crossfaded if the track does that
	Fades effectiveFades() const;
	//! The effective fades as last handed to the audio thread
	Fades playbackFades() const;
	//! Hands the effective fades to the audio thread
	void updatePlaybackFades();
	//! Sets fades on this clip and the clips it overlaps, so that they crossfade
	void crossfadeWithOverlaps();

	TimePos sampleLength() const;
	void setSampleStartFrame( f_cnt_t startFrame );
	void setSamplePlayLength( f_cnt_t length );
	void setStartTimeOffset(const TimePos& startTimeOffset) override;
	//! The start offset in frames, which unlike the offset in ticks does not change with the tempo
	int startFrameOffset() const { return m_startFrameOffset; }
	gui::ClipView * createView( gui::TrackView * _tv ) override;


	bool isPlaying() const;
	void setIsPlaying(bool isPlaying);
	void setSampleBuffer(std::shared_ptr<const SampleBuffer> sb);

	SampleClip* clone() override
	{
		return new SampleClip(*this);
	}

public slots:
	void setSampleFile(const QString& sf);
	void toggleRecord();
	void playbackPositionChanged();
	void updateTrackClips();
	void tempoChanged();

private slots:
	// These restart playback in legacy mode. Otherwise the playing handle follows the change itself.
	void restartPlaybackIfLegacy();
	void updateTrackClipsIfLegacy();

protected:
	SampleClip( const SampleClip& orig );

private:
	Sample m_sample;
	std::shared_ptr<const SampleThumbnailCache> m_sampleThumbnailCache;
	BoolModel m_recordModel;
	bool m_isPlaying;
	int m_startFrameOffset;
	Fades m_fades;
	std::optional<RenderOrigin> m_renderOrigin;
	QString m_missingFile;

	std::atomic<int> m_playFadeIn{0};
	std::atomic<int> m_playFadeOut{0};
	std::atomic<float> m_playFadeInCurve{0.f};
	std::atomic<float> m_playFadeOutCurve{0.f};

	//! Ticks shared with the clip that runs into this one's start, and the one that takes over at its end
	Fades overlaps() const;

	friend class gui::SampleClipView;


signals:
	void sampleChanged();
	void wasReversed();
} ;


} // namespace lmms

#endif // LMMS_SAMPLE_CLIP_H
