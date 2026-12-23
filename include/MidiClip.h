/*
 * MidiClip.h - declaration of class MidiClip, which contains all information
 *              about a clip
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

#ifndef LMMS_MIDI_CLIP_H
#define LMMS_MIDI_CLIP_H

#include "Clip.h"
#include "Note.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>


namespace lmms
{


class InstrumentTrack;
class Instrument;

namespace gui
{
class MidiClipView;
}


class LMMS_EXPORT MidiClip : public Clip
{
	Q_OBJECT
public:
	enum class Type
	{
		BeatClip,
		MelodyClip
	} ;

	static const int MAX_PATTERN_LENGTH_IN_BARS = 500;

	MidiClip( InstrumentTrack* instrumentTrack );
	~MidiClip() override;

	void init();

	void updateLength() override;

	// note management
	Note * addNote( const Note & _new_note, const bool _quant_pos = true );

	NoteVector::const_iterator removeNote(NoteVector::const_iterator it);
	NoteVector::const_iterator removeNote(Note* note);

	Note * noteAtStep( int _step );

	void rearrangeAllNotes();
	void clearNotes();

	inline const NoteVector & notes() const
	{
		return m_notes;
	}

	Note * addStepNote( int step );
	void setStep( int step, bool enabled );

	//! Horizontally flip the positions of the given notes.
	void reverseNotes(const NoteVector& notes);

	// Split the list of notes on the given position
	void splitNotes(const NoteVector& notes, TimePos pos);

	// Split the list of notes along a line
	void splitNotesAlongLine(const NoteVector notes, TimePos pos1, int key1, TimePos pos2, int key2, bool deleteShortEnds);

	// clip-type stuff
	inline Type type() const
	{
		return m_clipType;
	}


	// next/previous track based on position in the containing track
	MidiClip * previousMidiClip() const;
	MidiClip * nextMidiClip() const;

	// settings-management
	void exportToXML(QDomDocument& doc, QDomElement& midiClipElement, bool onlySelectedNotes = false);
	void saveSettings( QDomDocument & _doc, QDomElement & _parent ) override;
	void loadSettings( const QDomElement & _this ) override;
	inline QString nodeName() const override
	{
		return "midiclip";
	}

	inline InstrumentTrack * instrumentTrack() const
	{
		return m_instrumentTrack;
	}

	bool empty();

	//! The clip's own copy of the sample settings. Null while the clip follows the track.
	Instrument* clipInstrument() const { return m_clipInstrument.get(); }
	std::shared_ptr<Instrument> sharedClipInstrument() const { return m_clipInstrument; }
	//! Gives the clip its own copy of the track's settings. Returns false if the instrument has none to copy.
	bool makeClipInstrument();
	void removeClipInstrument();

	//! Volume of this clip only, 1 is unchanged
	float clipGain() const { return m_clipGain.load(std::memory_order_relaxed); }
	void setClipGain(float gain)
	{
		m_clipGain.store(std::clamp(gain, 0.f, 2.f), std::memory_order_relaxed);
		emit dataChanged();
	}
	int fadeInTicks() const { return m_fadeInTicks.load(std::memory_order_relaxed); }
	int fadeOutTicks() const { return m_fadeOutTicks.load(std::memory_order_relaxed); }
	void setFadeTicks(int fadeIn, int fadeOut)
	{
		m_fadeInTicks.store(std::max(0, fadeIn), std::memory_order_relaxed);
		m_fadeOutTicks.store(std::max(0, fadeOut), std::memory_order_relaxed);
		emit dataChanged();
	}
	float fadeInCurve() const { return m_fadeInCurve.load(std::memory_order_relaxed); }
	float fadeOutCurve() const { return m_fadeOutCurve.load(std::memory_order_relaxed); }
	void setFadeCurves(float fadeIn, float fadeOut)
	{
		m_fadeInCurve.store(std::clamp(fadeIn, -1.f, 1.f), std::memory_order_relaxed);
		m_fadeOutCurve.store(std::clamp(fadeOut, -1.f, 1.f), std::memory_order_relaxed);
		emit dataChanged();
	}
	//! Whether a note cut off by the clip's start carries on there instead of starting over
	bool keepsSamplePosition() const { return m_keepsSamplePosition; }
	void setKeepsSamplePosition(bool keeps) { m_keepsSamplePosition = keeps; }


	//! What the playing notes were last matched against. A change means notes may have to be
	//! picked up partway through. Only the audio thread uses it.
	struct PlayState
	{
		std::uint32_t seek = 0;
		std::uint32_t wrap = 0;
		int origin = -1;
		int length = -1;
		const Instrument* instrument = nullptr;
		bool operator==(const PlayState&) const = default;
	};
	PlayState& playState() { return m_playState; }


	gui::ClipView * createView( gui::TrackView * _tv ) override;

	MidiClip* clone() override
	{
		return new MidiClip(*this);
	}


	using Model::dataChanged;

public slots:
	void addSteps();
	void cloneSteps();
	void removeSteps();
	void clear();

protected:
	MidiClip( const MidiClip& other );
	void updatePatternTrack();

protected slots:
	void changeTimeSignature();


private:
	TimePos beatClipLength() const;

	void setType( Type _new_clip_type );
	void checkType();
	bool canIncreaseLength() const;
	void displayLengthError() const;

	void resizeToFirstTrack();

	InstrumentTrack * m_instrumentTrack;

	Type m_clipType;

	// data-stuff
	NoteVector m_notes;
	int m_steps;

	std::shared_ptr<Instrument> m_clipInstrument;
	std::atomic<float> m_clipGain{1.f};
	std::atomic<int> m_fadeInTicks{0};
	std::atomic<int> m_fadeOutTicks{0};
	std::atomic<float> m_fadeInCurve{0.f};
	std::atomic<float> m_fadeOutCurve{0.f};
	PlayState m_playState;
	bool m_keepsSamplePosition = false;
	void setClipInstrument(std::shared_ptr<Instrument> instrument);
	void restoreClipInstrument(const QDomElement& settings);

	MidiClip * adjacentMidiClipByOffset(int offset) const;

	friend class gui::MidiClipView;


signals:
	void destroyedMidiClip( lmms::MidiClip* );
	//! Emitted just before all notes are deleted, so views can drop pointers to them
	void notesAboutToClear();
	//! Emitted when the clip starts or stops having its own sample settings
	void clipInstrumentChanged();
} ;


} // namespace lmms

#endif // LMMS_MIDI_CLIP_H
