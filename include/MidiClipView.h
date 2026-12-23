/*
 * MidiClipView.h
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

#ifndef LMMS_GUI_MIDI_CLIP_VIEW_H
#define LMMS_GUI_MIDI_CLIP_VIEW_H

#include <QPointer>
#include <QStaticText>
#include <optional>
#include "ClipView.h"
#include "embed.h"
#include "Instrument.h"
#include "Note.h"

namespace lmms
{

class MidiClip;

namespace gui
{


class MidiClipView : public ClipView
{
	Q_OBJECT

public:
	MidiClipView( MidiClip* clip, TrackView* parent );
	~MidiClipView() override = default;

	Q_PROPERTY(QColor noteFillColor READ getNoteFillColor WRITE setNoteFillColor)
	Q_PROPERTY(QColor noteBorderColor READ getNoteBorderColor WRITE setNoteBorderColor)
	Q_PROPERTY(QColor mutedNoteFillColor READ getMutedNoteFillColor WRITE setMutedNoteFillColor)
	Q_PROPERTY(QColor mutedNoteBorderColor READ getMutedNoteBorderColor WRITE setMutedNoteBorderColor)

	QColor const & getNoteFillColor() const { return m_noteFillColor; }
	void setNoteFillColor(QColor const & color) { m_noteFillColor = color; }

	QColor const & getNoteBorderColor() const { return m_noteBorderColor; }
	void setNoteBorderColor(QColor const & color) { m_noteBorderColor = color; }

	QColor const & getMutedNoteFillColor() const { return m_mutedNoteFillColor; }
	void setMutedNoteFillColor(QColor const & color) { m_mutedNoteFillColor = color; }

	QColor const & getMutedNoteBorderColor() const { return m_mutedNoteBorderColor; }
	void setMutedNoteBorderColor(QColor const & color) { m_mutedNoteBorderColor = color; }

	// Returns true if selection can be merged and false if not
	static bool canMergeSelection(QVector<ClipView*> clipvs);
	static void mergeClips(QVector<ClipView*> clipvs);
	static void bulkClearNotesOutOfBounds(QVector<ClipView*> clipvs);

public slots:
	lmms::MidiClip* getMidiClip();
	void update() override;


protected slots:
	void openInPianoRoll();
	void setGhostInPianoRoll();
	void setGhostInAutomationEditor();

	void resetName();
	void changeName();
	void transposeSelection();
	void clearNotesOutOfBounds();
	void openClipSettings();
	void useTrackSettings();


protected:
	void constructContextMenu( QMenu * ) override;
	void mousePressEvent( QMouseEvent * _me ) override;
	void mouseDoubleClickEvent( QMouseEvent * _me ) override;
	void paintEvent( QPaintEvent * pe ) override;
	void wheelEvent( QWheelEvent * _we ) override;
	void mouseMoveEvent(QMouseEvent* me) override;
	void mouseReleaseEvent(QMouseEvent* me) override;
	void contextMenuEvent(QContextMenuEvent* cme) override;


private:
	QPixmap m_stepBtnOn0 = embed::getIconPixmap("step_btn_on_0");
	QPixmap m_stepBtnOn200 = embed::getIconPixmap("step_btn_on_200");
	QPixmap m_stepBtnOff = embed::getIconPixmap("step_btn_off");
	QPixmap m_stepBtnOffLight = embed::getIconPixmap("step_btn_off_light");
	QPixmap m_stepBtnHighlight = embed::getIconPixmap("step_btn_highlight");

	MidiClip* m_clip;
	QPixmap m_paintPixmap;

	QColor m_noteFillColor;
	QColor m_noteBorderColor;
	QColor m_mutedNoteFillColor;
	QColor m_mutedNoteBorderColor;

	QStaticText m_staticTextName;

	bool m_legacySEPattern;

	//! The audio this clip should draw, or nothing if it should draw notes
	auto waveform() -> std::optional<ClipWaveform>;
	void paintWaveform(QPainter& p, const ClipWaveform& wave, const QColor& color);
	QPointer<Instrument> m_waveSource;
	//! Opens the instrument window on whatever settings this clip plays with
	void openSampleSettings();

	//! Draggable squares on a waveform clip
	enum class Handle { None, FadeIn, FadeOut, Volume };
	//! Where one pass of the sample sits on the clip, in ticks from its left edge
	struct SampleSpan
	{
		double start;
		double length;
	};
	//! The pass whose own fade the handle edits. Nothing if the clip cuts the sample off there.
	std::optional<SampleSpan> sampleSpan(Handle handle);
	void setSampleFade(Handle handle, const SampleSpan& span, double tick);
	std::optional<SampleSpan> m_dragSpan;
	QRect handleRect(Handle handle);
	Handle handleAt(const QPoint& pos);
	void dragHandle(const QPoint& pos);
	void paintClipLevels(QPainter& p);
	Handle m_handle = Handle::None;
	int m_handleStartY = 0;
	float m_handleStartGain = 1.f;

	//! Editing notes directly on a tall enough clip
	struct NoteArea
	{
		int minKey;
		int maxKey;
		double top;
		double rowHeight;
	};
	NoteArea noteArea() const;
	bool canEditNotes();
	QRectF noteRect(const Note& note, const NoteArea& area) const;
	Note* noteAt(const QPoint& pos);
	void dragNote(const QPoint& pos, Qt::KeyboardModifiers modifiers);
	void addNoteAt(const QPoint& pos);
	Note* m_dragNote = nullptr;
	bool m_resizingNote = false;
	bool m_noteChanged = false;
	QPoint m_noteDragFrom;
	int m_noteStartPos = 0;
	int m_noteStartKey = 0;
	int m_noteStartLength = 0;
	int m_newNoteLength = DefaultTicksPerBar / 4;
	NoteArea m_dragArea = {0, 0, 0.0, 1.0};

	bool isResizableBeforeStart() override { return false; }
	bool cutsLikeAudio() override { return waveform().has_value(); }
	void aboutToTrimStart() override;
	void clipWasSplit(Clip* rightPart) override;
	
	bool destructiveSplitClip(const TimePos pos) override;
} ;


} // namespace gui

} // namespace lmms

#endif // LMMS_GUI_MIDI_CLIP_VIEW_H
