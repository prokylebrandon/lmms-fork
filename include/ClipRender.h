/*
 * ClipRender.h - renders a MIDI clip to an audio clip, and turns it back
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

#ifndef LMMS_CLIP_RENDER_H
#define LMMS_CLIP_RENDER_H

#include <memory>
#include <span>
#include <vector>

#include <QObject>
#include <QString>

#include "LmmsTypes.h"
#include "ProjectRenderer.h"
#include "SampleFrame.h"
#include "TimePos.h"
#include "lmms_export.h"

namespace lmms
{

class AudioBuffer;
class AudioBusHandle;
class Clip;
class FloatModel;
class InstrumentTrack;
class MidiClip;
class MixerChannel;
class RenderManager;
class SampleClip;

/**
 * Takes the signal of one track out of the audio graph while the song is rendered.
 *
 * Without a mixer channel it takes what the track sends to the mixer: after its volume, panning and effects.
 * With one it takes what that channel sends on: after its effects and fader. Only the one track feeds the
 * channel then, while everything else keeps running, so that peak controllers still move.
 */
class LMMS_EXPORT RenderCapture : public RenderSource
{
public:
	RenderCapture(const AudioBusHandle* bus, const MixerChannel* channel = nullptr);

	//! Takes everything that arrives at @a channel instead, before its effects and fader
	struct InputOf
	{
		const MixerChannel* channel;
	};
	explicit RenderCapture(InputOf input);

	void beginPeriod() override;
	std::span<const SampleFrame> period() override { return m_period; }

	//! Called by a track that is about to send its output on. Returns whether that may reach the mixer.
	bool busOutput(const AudioBusHandle* bus, mix_ch_t destination, const AudioBuffer& buffer);
	bool captures(const MixerChannel* channel) const { return channel == m_channel; }
	//! Called by every channel before its effects run
	void channelInput(const MixerChannel* channel, const AudioBuffer& buffer);
	//! Called by the captured channel once its effects have run
	void channelOutput(const AudioBuffer& buffer, FloatModel& volume);

private:
	const AudioBusHandle* m_bus;
	const MixerChannel* m_channel;
	const MixerChannel* m_inputOf = nullptr;
	std::vector<SampleFrame> m_period;
};


namespace ClipRender
{

//! Renders [begin, end) of one track into a 32-bit float WAV, with whatever tail follows
class LMMS_EXPORT Job : public QObject
{
	Q_OBJECT
public:
	Job(const AudioBusHandle* bus, const MixerChannel* channel, const TimePos& begin, const TimePos& end,
		const Clip* onlyClip, const QString& path);
	~Job() override;

	void start();
	//! Stops the render and removes the file. finished() is not emitted.
	void cancel();

signals:
	void progressChanged(int percent);
	//! The file is complete and closed if @a succeeded, and removed if not
	void finished(bool succeeded);

private:
	void end(bool succeeded);

	RenderCapture m_capture;
	std::unique_ptr<RenderManager> m_manager;
	TimePos m_begin;
	TimePos m_end;
	const Clip* m_onlyClip;
	QString m_path;
	TimePos m_previousPosition;
};

//! Why the clip cannot be rendered now, or an empty string
LMMS_EXPORT QString renderBlocker(const MidiClip* clip);
//! Why the mixer effects cannot be baked in, or an empty string
LMMS_EXPORT QString mixerBlocker(InstrumentTrack* track);
//! What to know before baking in the mixer effects, or an empty string
LMMS_EXPORT QString mixerNote(InstrumentTrack* track);

//! The folder renders are saved in, as set: relative to the project's folder, or absolute
LMMS_EXPORT QString renderFolder();
LMMS_EXPORT void setRenderFolder(const QString& folder);
//! A file name that does not exist yet, for a render of the named track. Creates the folder.
//! @return an empty string if the folder cannot be created
LMMS_EXPORT QString newRenderPath(const QString& trackName);

//! Replaces the clip with the audio file rendered from it, as one undo step
//! @return the new audio clip, or nullptr if the file could not be loaded, which changes nothing
LMMS_EXPORT SampleClip* replaceWithAudio(MidiClip* clip, const QString& audioFile, bool includeMixer);

//! The track the audio clip was rendered from, or nullptr if it is gone
LMMS_EXPORT InstrumentTrack* sourceTrack(const SampleClip* clip);
//! Puts the MIDI clip kept in an audio clip back on @a track, where the audio now starts. One undo step.
LMMS_EXPORT MidiClip* restore(SampleClip* clip, InstrumentTrack* track);

//! How a rendered file is written into a clip: relative to the project being saved if it is inside its
//! folder, else absolute
LMMS_EXPORT QString storedPath(const QString& file);

/**
 * Surrounds saving a project file under the user's chosen name. Renders that are not inside that project's
 * folder yet are copied to its render folder, and paths are written relative to it. The originals are kept,
 * and if the save does not succeed the clips point where they did before.
 */
class LMMS_EXPORT SaveScope
{
public:
	explicit SaveScope(const QString& projectFile);
	~SaveScope();
	SaveScope(const SaveScope&) = delete;
	SaveScope& operator=(const SaveScope&) = delete;

	//! The file was written
	void succeeded() { m_succeeded = true; }

private:
	struct Moved
	{
		SampleClip* clip;
		QString previous;
	};
	std::vector<Moved> m_moved;
	bool m_succeeded = false;
};

} // namespace ClipRender

} // namespace lmms

#endif // LMMS_CLIP_RENDER_H
