/*
 * MidiClipView.cpp - implementation of class MidiClipView which displays notes
 *
 * Copyright (c) 2004-2014 Tobias Doerffel <tobydox/at/users.sourceforge.net>
 * Copyright (c) 2005-2007 Danny McRae <khjklujn/at/yahoo.com>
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

#include "MidiClipView.h"

#include "AudioEngine.h"
#include "InstrumentTrack.h"
#include "SampleThumbnailRenderer.h"
#include "Song.h"


#include <algorithm>
#include <QApplication>
#include <QInputDialog>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QTimer>
#include <QContextMenuEvent>
#include <QToolTip>
#include <set>

#include "AutomationEditor.h"
#include "ConfigManager.h"
#include "DeprecationHelper.h"
#include "GuiApplication.h"
#include "InstrumentTrackView.h"
#include "MidiClip.h"
#include "PianoRoll.h"
#include "RenderClipDialog.h"
#include "RenameDialog.h"
#include "SongEditor.h"
#include "TrackContainerView.h"
#include "TrackView.h"

namespace lmms::gui
{

constexpr int BeatStepButtonOffset = 4;

MidiClipView::MidiClipView( MidiClip* clip, TrackView* parent ) :
	ClipView( clip, parent ),
	m_clip( clip ),
	m_paintPixmap(),
	m_noteFillColor(255, 255, 255, 220),
	m_noteBorderColor(255, 255, 255, 220),
	m_mutedNoteFillColor(100, 100, 100, 220),
	m_mutedNoteBorderColor(100, 100, 100, 220),
	// TODO if this option is ever added to the GUI, rename it to legacysepattern
	m_legacySEPattern(ConfigManager::inst()->value("ui", "legacysebb", "0").toInt())
{
	connect( getGUI()->pianoRoll(), SIGNAL(currentMidiClipChanged()),
			this, SLOT(update()));
	connect(clip->instrumentTrack(), &InstrumentTrack::clipWaveformChanged, this, &MidiClipView::update);
	connect(clip->instrumentTrack(), &InstrumentTrack::instrumentChanged, this, &MidiClipView::update);
	connect(Engine::getSong(), &Song::tempoChanged, this, [this]
	{
		if (m_clip->instrumentTrack()->showsClipWaveform()) { update(); }
	});
	update();

	setStyle( QApplication::style() );
}




MidiClip* MidiClipView::getMidiClip()
{
	return m_clip;
}




void MidiClipView::update()
{
	setToolTip(m_clip->name());

	ClipView::update();
}




void MidiClipView::openInPianoRoll()
{
	auto pRoll = getGUI()->pianoRoll();
	pRoll->setCurrentMidiClip(m_clip);
	pRoll->parentWidget()->show();
	pRoll->show();
	pRoll->setFocus();
}





void MidiClipView::setGhostInPianoRoll()
{
	auto pRoll = getGUI()->pianoRoll();
	pRoll->setGhostMidiClip(m_clip);
	pRoll->parentWidget()->show();
	pRoll->show();
	pRoll->setFocus();
}

void MidiClipView::setGhostInAutomationEditor()
{
	auto aEditor = getGUI()->automationEditor();
	aEditor->setGhostMidiClip(m_clip);
	aEditor->parentWidget()->show();
	aEditor->show();
	aEditor->setFocus();
}

void MidiClipView::openClipSettings()
{
	if (!m_clip->clipInstrument())
	{
		m_clip->addJournalCheckPoint();
		if (!m_clip->makeClipInstrument()) { return; }
		Engine::getSong()->setModified();
	}
	openSampleSettings();
}

void MidiClipView::openSampleSettings()
{
	if (auto trackView = dynamic_cast<InstrumentTrackView*>(m_trackView)) { trackView->showClipSettings(m_clip); }
}

void MidiClipView::useTrackSettings()
{
	m_clip->addJournalCheckPoint();
	m_clip->removeClipInstrument();
	Engine::getSong()->setModified();
}

void MidiClipView::resetName() { m_clip->setName(""); }




void MidiClipView::changeName()
{
	QString s = m_clip->name();
	RenameDialog rename_dlg( s );
	rename_dlg.exec();
	m_clip->setName( s );
}




void MidiClipView::transposeSelection()
{
	const auto selection = getClickedClips();

	// Calculate the key boundaries for all clips
	int highest = 0;
	int lowest = NumKeys - 1;
	for (ClipView* clipview: selection)
	{
		if (auto mcv = qobject_cast<MidiClipView*>(clipview))
		{
			if (auto bounds = boundsForNotes(mcv->getMidiClip()->notes()))
			{
				lowest = std::min(bounds->lowest, lowest);
				highest = std::max(bounds->highest, highest);
			}
		}
	}

	int semitones = QInputDialog::getInt(this, tr("Transpose"), tr("Semitones to transpose by:"),
		/*start*/ 0, /*min*/ -lowest, /*max*/ (NumKeys - 1 - highest));

	if (semitones == 0) { return; }

	// TODO make this not crash
	// Engine::getSong()->addJournalCheckPoint();

	QSet<Track*> m_changedTracks;
	for (ClipView* clipview: selection)
	{
		auto mcv = qobject_cast<MidiClipView*>(clipview);
		if (!mcv) { continue; }

		auto clip = mcv->getMidiClip();
		if (clip->notes().empty()) { continue; }

		auto track = clipview->getTrackView()->getTrack();
		if (!m_changedTracks.contains(track))
		{
			track->addJournalCheckPoint();
			m_changedTracks.insert(track);
		}

		for (Note* note: clip->notes())
		{
			note->setKey(note->key() + semitones);
		}
		emit clip->dataChanged();
	}
	// At least one clip must have notes to show the transpose dialog, so something *has* changed
	Engine::getSong()->setModified();
}




void MidiClipView::constructContextMenu( QMenu * _cm )
{
	bool isBeat = m_clip->type() == MidiClip::Type::BeatClip;

	auto a = new QAction(embed::getIconPixmap("piano"), tr("Open in piano-roll"), _cm);
	_cm->insertAction( _cm->actions()[0], a );
	connect( a, SIGNAL(triggered(bool)),
					this, SLOT(openInPianoRoll()));

	auto b = new QAction(embed::getIconPixmap("ghost_note"), tr("Set as ghost in piano-roll"), _cm);
	if( m_clip->empty() ) { b->setEnabled( false ); }
	_cm->insertAction( _cm->actions()[1], b );
	connect( b, SIGNAL(triggered(bool)),
					this, SLOT(setGhostInPianoRoll()));

	auto c = new QAction(embed::getIconPixmap("automation_ghost_note"), tr("Set as ghost in automation editor"), _cm);
	if (m_clip->empty()) { c->setEnabled(false); }
	_cm->insertAction(_cm->actions()[2], c);
	connect(c, &QAction::triggered, this, &MidiClipView::setGhostInAutomationEditor);

	_cm->insertSeparator(_cm->actions()[3]);
	_cm->addSeparator();

	const auto trackInstrument = m_clip->instrumentTrack()->instrument();
	if (!fixedClips() && trackInstrument && trackInstrument->nodeName() == "audiofileprocessor")
	{
		_cm->addAction(tr("Sample settings for this clip only..."), this, &MidiClipView::openClipSettings);
		if (m_clip->clipInstrument())
		{
			_cm->addAction(tr("Use the track's sample settings"), this, &MidiClipView::useTrackSettings);
		}
		_cm->addSeparator();
	}

	if (!fixedClips() && m_clip->instrumentTrack()->trackContainer() == Engine::getSong())
	{
		_cm->addAction(tr("Render as audio clip..."), this, [clip = QPointer<MidiClip>{m_clip}]
		{
			// later, because rendering replaces the clip and with it this view
			QTimer::singleShot(0, qApp, [clip] { if (clip) { renderAsAudioClip(clip); } });
		});
		_cm->addSeparator();
	}

	_cm->addAction( embed::getIconPixmap( "edit_erase" ),
			tr( "Clear all notes" ), m_clip, SLOT(clear()));

	if (canMergeSelection(getClickedClips()))
	{
		_cm->addAction(
			embed::getIconPixmap("edit_merge"),
			tr("Merge Selection"),
			[this]() { mergeClips(getClickedClips()); }
		);
	}

	_cm->addAction(embed::getIconPixmap("clear_notes_out_of_bounds"), tr("Clear notes out of bounds"), [this]() { bulkClearNotesOutOfBounds(getClickedClips()); });

	if (!isBeat)
	{
		_cm->addAction(embed::getIconPixmap("scale"), tr("Transpose"), this, &MidiClipView::transposeSelection);
	}
	_cm->addSeparator();

	_cm->addAction( embed::getIconPixmap( "reload" ), tr( "Reset name" ),
						this, SLOT(resetName()));
	_cm->addAction( embed::getIconPixmap( "edit_rename" ),
						tr( "Change name" ),
						this, SLOT(changeName()));

	if (isBeat)
	{
		_cm->addSeparator();

		_cm->addAction( embed::getIconPixmap( "step_btn_add" ),
			tr( "Add steps" ), m_clip, SLOT(addSteps()));
		_cm->addAction( embed::getIconPixmap( "step_btn_remove" ),
			tr( "Remove steps" ), m_clip, SLOT(removeSteps()));
		_cm->addAction( embed::getIconPixmap( "step_btn_duplicate" ),
			tr( "Clone Steps" ), m_clip, SLOT(cloneSteps()));
	}
	// Fades exist on clips that play the instrument's sample
	if (waveform() && !fixedClips())
	{
		_cm->addSeparator();
		addFadeCurveMenu(_cm, tr("Fade in curve"), m_clip->fadeInCurve(), [this](float curve) {
			m_clip->addJournalCheckPoint();
			m_clip->setFadeCurves(curve, m_clip->fadeOutCurve());
			Engine::getSong()->setModified();
			update();
		});
		addFadeCurveMenu(_cm, tr("Fade out curve"), m_clip->fadeOutCurve(), [this](float curve) {
			m_clip->addJournalCheckPoint();
			m_clip->setFadeCurves(m_clip->fadeInCurve(), curve);
			Engine::getSong()->setModified();
			update();
		});
		_cm->addAction(tr("Reset clip fades"), this, [this] {
			m_clip->addJournalCheckPoint();
			m_clip->setFadeTicks(0, 0);
			m_clip->setFadeCurves(0.f, 0.f);
			Engine::getSong()->setModified();
			update();
		});
	}
}



bool MidiClipView::canMergeSelection(QVector<ClipView*> clipvs)
{
	// Can't merge a single Clip
	if (clipvs.size() < 2) { return false; }

	// We check if the owner of the first Clip is an Instrument Track
	bool isInstrumentTrack = dynamic_cast<InstrumentTrackView*>(clipvs.at(0)->getTrackView());

	// Then we create a set with all the Clips owners
	std::set<TrackView*> ownerTracks;
	for (auto clipv: clipvs) { ownerTracks.insert(clipv->getTrackView()); }

	// Can merge if there's only one owner track and it's an Instrument Track
	return isInstrumentTrack && ownerTracks.size() == 1;
}

void MidiClipView::mergeClips(QVector<ClipView*> clipvs)
{
	// Get the track that we are merging Clips in
	auto track = dynamic_cast<InstrumentTrack*>(clipvs.at(0)->getTrackView()->getTrack());

	if (!track)
	{
		qWarning("Warning: Couldn't retrieve InstrumentTrack in mergeClips()");
		return;
	}

	// For Undo/Redo
	track->addJournalCheckPoint();
	track->saveJournallingState(false);

	// Find the earliest position of all the selected ClipVs
	const auto earliestClipV = std::min_element(clipvs.constBegin(), clipvs.constEnd(),
		[](ClipView* a, ClipView* b)
		{
			return a->getClip()->startPosition() <
				b->getClip()->startPosition();
		}
	);
	const TimePos earliestPos = (*earliestClipV)->getClip()->startPosition();

	// Find the latest position of all the selected ClipVs
	const auto latestClipV = std::max_element(clipvs.constBegin(), clipvs.constEnd(),
	[](ClipView* a, ClipView* b)
	{
		return a->getClip()->endPosition() <
			b->getClip()->endPosition();
	}
	);
	const TimePos latestPos = (*latestClipV)->getClip()->endPosition();


	// Create a clip where all notes will be added
	auto newMidiClip = dynamic_cast<MidiClip*>(track->createClip(earliestPos));
	if (!newMidiClip)
	{
		qWarning("Warning: Failed to convert Clip to MidiClip on mergeClips");
		return;
	}

	newMidiClip->saveJournallingState(false);

	// Add the notes and remove the Clips that are being merged
	for (auto clipv: clipvs)
	{
		// Convert ClipV to MidiClipView
		auto mcView = dynamic_cast<MidiClipView*>(clipv);

		if (!mcView)
		{
			qWarning("Warning: Non-MidiClip Clip on InstrumentTrack");
			continue;
		}

		const NoteVector& currentClipNotes = mcView->getMidiClip()->notes();
		TimePos mcViewPos = mcView->getMidiClip()->startPosition() + mcView->getMidiClip()->startTimeOffset();

		const TimePos clipStartTime = -mcView->getMidiClip()->startTimeOffset();
		const TimePos clipEndTime = mcView->getMidiClip()->length() - mcView->getMidiClip()->startTimeOffset();

		for (Note* note: currentClipNotes)
		{
			const TimePos newNoteStart = std::max(note->pos(), clipStartTime);
			const TimePos newNoteEnd = std::min(note->endPos(), clipEndTime);
			const TimePos newLength = newNoteEnd - newNoteStart;
			if (newLength > 0)
			{
				Note* newNote = newMidiClip->addNote(*note, false);
				newNote->setPos(newNoteStart + (mcViewPos - earliestPos));
				newNote->setLength(newLength);
			}
		}

		// We disable the journalling system before removing, so the
		// removal doesn't get added to the undo/redo history
		clipv->getClip()->saveJournallingState(false);
		// No need to check for nullptr because we check while building the clipvs QVector
		clipv->remove();
	}

	// Update length to extend from the start of the first clip to the end of the last clip
	newMidiClip->changeLength(latestPos - earliestPos);
	newMidiClip->setAutoResize(false);
	// Rearrange notes because we might have moved them
	newMidiClip->rearrangeAllNotes();
	// Restore journalling states now that the operation is finished
	newMidiClip->restoreJournallingState();
	track->restoreJournallingState();
	// Update song
	Engine::getSong()->setModified();
	getGUI()->songEditor()->update();
}

void MidiClipView::clearNotesOutOfBounds()
{
	m_clip->getTrack()->addJournalCheckPoint();
	m_clip->getTrack()->saveJournallingState(false);

	auto newClip = m_clip->clone();
	newClip->clearNotes();

	TimePos startBound = -m_clip->startTimeOffset();
	TimePos endBound = m_clip->length() - m_clip->startTimeOffset();

	for (Note const* note: m_clip->m_notes)
	{
		const TimePos newNoteStart = std::max(note->pos(), startBound) - startBound;
		const TimePos newNoteEnd = std::min(note->endPos(), endBound) - startBound;
		const TimePos newLength = newNoteEnd - newNoteStart;
		if (newLength > 0)
		{
			Note newNote = Note{*note};
			newNote.setPos(newNoteStart);
			newNote.setLength(newLength);
			newClip->addNote(newNote, false);
		}
	}
	newClip->setStartTimeOffset(0);
	newClip->changeLength(m_clip->length());
	newClip->updateLength();

	remove();
	m_clip->getTrack()->restoreJournallingState();
}

void MidiClipView::bulkClearNotesOutOfBounds(QVector<ClipView*> clipvs)
{
	for (auto clipv: clipvs)
	{
		// Convert ClipV to MidiClipView
		auto mcView = dynamic_cast<MidiClipView*>(clipv);
		if (!mcView)
		{
			qWarning("Warning: Non-MidiClip Clip on InstrumentTrack");
			continue;
		}
		mcView->clearNotesOutOfBounds();
	}
	Engine::getSong()->setModified();
	getGUI()->songEditor()->update();
}


void MidiClipView::mousePressEvent( QMouseEvent * _me )
{
	const auto pos = position(_me);

	if (_me->button() == Qt::LeftButton && _me->modifiers() == Qt::NoModifier
		&& !m_trackView->trackContainerView()->knifeMode())
	{
		m_handle = handleAt(pos);
		if (m_handle != Handle::None)
		{
			m_clip->addJournalCheckPoint();
			m_handleStartY = pos.y();
			m_handleStartGain = m_clip->clipGain();
			m_dragSpan = m_handle == Handle::Volume ? std::nullopt : sampleSpan(m_handle);
			return;
		}
		if (Note* note = canEditNotes() ? noteAt(pos) : nullptr)
		{
			m_dragArea = noteArea();
			const auto rect = noteRect(*note, m_dragArea);
			m_dragNote = note;
			m_resizingNote = rect.width() > 8 && pos.x() >= rect.right() - 4;
			m_noteChanged = false;
			m_noteDragFrom = pos;
			m_noteStartPos = note->pos();
			m_noteStartKey = note->key();
			m_noteStartLength = note->length();
			return;
		}
	}

	bool displayPattern = fixedClips() || (pixelsPerBar() >= 96 && m_legacySEPattern);
	if (_me->button() == Qt::LeftButton && m_clip->m_clipType == MidiClip::Type::BeatClip && displayPattern
		&& pos.y() > BeatStepButtonOffset && pos.y() < BeatStepButtonOffset + m_stepBtnOff.height())

	// when mouse button is pressed in pattern mode

	{
//	get the step number that was clicked on and
//	do calculations in floats to prevent rounding errors...
		float tmp = ((static_cast<float>(pos.x()) - BORDER_WIDTH)
			* static_cast<float>(m_clip->m_steps)) / static_cast<float>(width() - BORDER_WIDTH * 2);

		int step = int( tmp );

//	debugging to ensure we get the correct step...
//		qDebug( "Step (%f) %d", tmp, step );

		if( step >= m_clip->m_steps )
		{
			qDebug( "Something went wrong in clip.cpp: step %d doesn't exist in clip!", step );
			return;
		}

		Note * n = m_clip->noteAtStep( step );

		if( n == nullptr )
		{
			m_clip->addStepNote( step );
		}
		else // note at step found
		{
			m_clip->addJournalCheckPoint();
			m_clip->setStep( step, false );
		}

		Engine::getSong()->setModified();
		update();

		if( getGUI()->pianoRoll()->currentMidiClip() == m_clip )
		{
			getGUI()->pianoRoll()->update();
		}
	}
	else

	// if not in pattern mode, let parent class handle the event

	{
		ClipView::mousePressEvent( _me );
	}
}

void MidiClipView::mouseDoubleClickEvent(QMouseEvent *_me)
{
	if (m_trackView->trackContainerView()->knifeMode()) { return; }

	if( _me->button() != Qt::LeftButton )
	{
		_me->ignore();
		return;
	}
	if ((_me->modifiers() & Qt::ShiftModifier) && canEditNotes())
	{
		if (!noteAt(position(_me))) { addNoteAt(position(_me)); }
		return;
	}
	// a quick second click on a note must not open the piano roll
	if (canEditNotes() && noteAt(position(_me))) { return; }
	if (const auto handle = handleAt(position(_me)); handle != Handle::None)
	{
		m_clip->addJournalCheckPoint();
		const auto span = handle == Handle::Volume ? std::nullopt : sampleSpan(handle);
		if (handle == Handle::Volume) { m_clip->setClipGain(1.f); }
		else if (span) { setSampleFade(handle, *span, handle == Handle::FadeIn ? span->start : span->start + span->length); }
		else if (handle == Handle::FadeIn)
		{
			m_clip->setFadeTicks(0, m_clip->fadeOutTicks());
			m_clip->setFadeCurves(0.f, m_clip->fadeOutCurve());
		}
		else
		{
			m_clip->setFadeTicks(m_clip->fadeInTicks(), 0);
			m_clip->setFadeCurves(m_clip->fadeInCurve(), 0.f);
		}
		Engine::getSong()->setModified();
		return;
	}
	// Like an audio clip: double-click opens the sound, the piano roll stays in the right-click menu
	if (waveform()) { openSampleSettings(); }
	else if( m_clip->m_clipType == MidiClip::Type::MelodyClip || !fixedClips() )
	{
		openInPianoRoll();
	}
}




void MidiClipView::wheelEvent(QWheelEvent * we)
{
	const auto pos = we->position().toPoint();
	// Over a fade handle the wheel adjusts that fade's curve
	const auto fadeHandle = handleAt(pos);
	if (const int delta = we->angleDelta().y();
		delta != 0 && (fadeHandle == Handle::FadeIn || fadeHandle == Handle::FadeOut))
	{
		const bool fadingIn = fadeHandle == Handle::FadeIn;
		const float curve = wheeledFadeCurve(fadingIn ? m_clip->fadeInCurve() : m_clip->fadeOutCurve(), delta);
		m_clip->addJournalCheckPoint();
		m_clip->setFadeCurves(fadingIn ? curve : m_clip->fadeInCurve(), fadingIn ? m_clip->fadeOutCurve() : curve);
		Engine::getSong()->setModified();
		update();
		QToolTip::showText(mapToGlobal(pos), tr("Curve: %1").arg(static_cast<double>(curve)), this);
		we->accept();
		return;
	}
	if(m_clip->m_clipType == MidiClip::Type::BeatClip &&
				(fixedClips() || pixelsPerBar() >= 96) &&
				pos.y() > height() - m_stepBtnOff.height())
	{
//	get the step number that was wheeled on and
//	do calculations in floats to prevent rounding errors...
		float tmp = ((float(pos.x()) - BORDER_WIDTH) *
				float(m_clip -> m_steps)) / float(width() - BORDER_WIDTH*2);

		int step = int( tmp );

		if( step >= m_clip->m_steps )
		{
			return;
		}

		Note * n = m_clip->noteAtStep( step );
		const int direction = (we->angleDelta().y() > 0 ? 1 : -1) * (we->inverted() ? -1 : 1);
		if(!n && direction > 0)
		{
			n = m_clip->addStepNote( step );
			n->setVolume( 0 );
		}
		if( n != nullptr )
		{
			int vol = n->getVolume();
			if(direction > 0)
			{
				n->setVolume( qMin( 100, vol + 5 ) );
			}
			else
			{
				n->setVolume( qMax( 0, vol - 5 ) );
			}

			Engine::getSong()->setModified();
			update();
			m_clip->updatePatternTrack();
		}
		we->accept();
	}
	else
	{
		ClipView::wheelEvent(we);
	}
}


static int computeNoteRange(int minKey, int maxKey)
{
	return (maxKey - minKey) + 1;
}

void MidiClipView::paintEvent( QPaintEvent * )
{
	QPainter painter( this );

	if( !needsUpdate() )
	{
		painter.drawPixmap( 0, 0, m_paintPixmap );
		return;
	}

	setNeedsUpdate( false );

	// painted at the screen's own resolution, so scaled displays don't stretch it
	const auto dpr = devicePixelRatioF();
	const auto pixmapSize = (QSizeF(size()) * dpr).toSize();
	if (m_paintPixmap.isNull() || m_paintPixmap.size() != pixmapSize)
	{
		m_paintPixmap = QPixmap(pixmapSize);
	}
	m_paintPixmap.setDevicePixelRatio(dpr);

	QPainter p( &m_paintPixmap );

	QColor c;
	bool const muted = m_clip->getTrack()->isMuted() || m_clip->isMuted();
	bool current = getGUI()->pianoRoll()->currentMidiClip() == m_clip;
	bool beatClip = m_clip->m_clipType == MidiClip::Type::BeatClip;

	if( beatClip )
	{
		// Do not paint PatternClips how we paint MidiClips
		c = patternClipBackground();
	}
	else
	{
		c = getColorForDisplay( painter.background().color() );
	}

	// invert the gradient for the background in the B&B editor
	QLinearGradient lingrad( 0, 0, 0, height() );
	lingrad.setColorAt( beatClip ? 0 : 1, c.darker( 300 ) );
	lingrad.setColorAt( beatClip ? 1 : 0, c );

	// paint a black rectangle under the clip to prevent glitches with transparent backgrounds
	p.fillRect( rect(), QColor( 0, 0, 0 ) );

	if( gradient() )
	{
		p.fillRect( rect(), lingrad );
	}
	else
	{
		p.fillRect( rect(), c );
	}

	// Check whether we will paint a text box and compute its potential height
	// This is needed so we can paint the notes underneath it.
	bool const drawTextBox = !m_clip->name().isEmpty();

	// TODO Warning! This might cause problems if ClipView::paintTextLabel changes
	int textBoxHeight = 0;
	const int textTop = BORDER_WIDTH + 1;
	if (drawTextBox)
	{
		QFont labelFont = this->font();
		labelFont.setHintingPreference( QFont::PreferFullHinting );

		QFontMetrics fontMetrics(labelFont);
		textBoxHeight = fontMetrics.height() + 2 * textTop;
	}

	// Compute pixels per bar
	const int baseWidth = fixedClips() ? parentWidget()->width() - 2 * BORDER_WIDTH
						: width() - BORDER_WIDTH;
	const float pixelsPerBar = 1.0f * baseWidth / m_clip->length() * TimePos::ticksPerBar();

	const int offset = m_clip->startTimeOffset();

	// Length of one bar/beat in the [0,1] x [0,1] coordinate system
	const float tickLength = 1.0f / m_clip->length();

	const int x_base = BORDER_WIDTH;

	bool displayPattern = fixedClips() || (pixelsPerBar >= 96 && m_legacySEPattern);
	NoteVector const & noteCollection = m_clip->m_notes;

	// Beat clip paint event (on BB Editor)
	if (beatClip && displayPattern)
	{
		const int steps = std::max(1, m_clip->m_steps);
		const int w = width() - 2 * BORDER_WIDTH;
		const int scaledStepWidth = w / steps;

		// The scaled step graphics only depend on the step width and on the source pixmaps, so they are kept
		// between paints instead of smooth-scaling five pixmaps for every beat clip on every repaint.
		// The cache is deliberately never freed: a pixmap must not be destroyed after the QApplication is gone.
		struct StepPixmapCache
		{
			int stepWidth = -1;
			qint64 keyOn0 = 0, keyOn200 = 0, keyOff = 0, keyOffLight = 0, keyHighlight = 0;
			QPixmap on0, on200, off, offLight, highlight;
		};
		static auto* const stepCache = new StepPixmapCache;
		if (stepCache->stepWidth != scaledStepWidth
			|| stepCache->keyOn0 != m_stepBtnOn0.cacheKey()
			|| stepCache->keyOn200 != m_stepBtnOn200.cacheKey()
			|| stepCache->keyOff != m_stepBtnOff.cacheKey()
			|| stepCache->keyOffLight != m_stepBtnOffLight.cacheKey()
			|| stepCache->keyHighlight != m_stepBtnHighlight.cacheKey())
		{
			const auto scale = [scaledStepWidth](const QPixmap& source)
			{
				return source.scaled(scaledStepWidth, source.height(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
			};
			stepCache->on0 = scale(m_stepBtnOn0);
			stepCache->on200 = scale(m_stepBtnOn200);
			stepCache->off = scale(m_stepBtnOff);
			stepCache->offLight = scale(m_stepBtnOffLight);
			stepCache->highlight = scale(m_stepBtnHighlight);
			stepCache->stepWidth = scaledStepWidth;
			stepCache->keyOn0 = m_stepBtnOn0.cacheKey();
			stepCache->keyOn200 = m_stepBtnOn200.cacheKey();
			stepCache->keyOff = m_stepBtnOff.cacheKey();
			stepCache->keyOffLight = m_stepBtnOffLight.cacheKey();
			stepCache->keyHighlight = m_stepBtnHighlight.cacheKey();
		}
		const QPixmap& stepon0 = stepCache->on0;
		const QPixmap& stepon200 = stepCache->on200;
		const QPixmap& stepoff = stepCache->off;
		const QPixmap& stepoffl = stepCache->offLight;
		const QPixmap& stephighlight = stepCache->highlight;

		for (int it = 0; it < steps; it++)	// go through all the steps in the beat clip
		{
			Note* n = m_clip->noteAtStep(it);

			// figure out x and y coordinates for step graphic
			const int x = BORDER_WIDTH + static_cast<int>(it * w / steps);
			const int y = BeatStepButtonOffset;

			const bool isAtPlayPos = Engine::getSong()->getPlayPos(Song::PlayMode::Pattern) * TimePos::stepsPerBar() / TimePos::ticksPerBar() == it
				&& Engine::getSong()->playMode() == Song::PlayMode::Pattern;

			if (n)
			{
				const int vol = n->getVolume();
				p.drawPixmap(x, y, stepoffl);
				p.drawPixmap(x, y, stepon0);
				p.setOpacity(std::sqrt(vol / 200.0));
				p.drawPixmap(x, y, stepon200);
				p.setOpacity(1);
			}
			else if ((it / 4) % 2)
			{
				p.drawPixmap(x, y, stepoffl);
			}
			else
			{
				p.drawPixmap(x, y, stepoff);
			}
			if (isAtPlayPos)
			{
				p.drawPixmap(x, y, stephighlight);
			}
		} // end for loop

		// draw a transparent rectangle over muted clips
		if (muted)
		{
			p.setBrush(mutedBackgroundColor());
			p.setOpacity(0.5);
			p.drawRect(0, 0, width(), height());
		}
	}
	// A clip that shows its instrument's audio instead of notes
	else if (const auto wave = waveform())
	{
		paintWaveform(p, *wave, muted ? getMutedNoteFillColor().lighter(200)
			: (c.lightness() > 175 ? getNoteFillColor().darker(400) : getNoteFillColor()));
		paintClipLevels(p);
	}
	// Melody clip and Beat clip (on Song Editor) paint event
	else if
	(
		!noteCollection.empty() &&
			(m_clip->m_clipType == MidiClip::Type::MelodyClip ||
			m_clip->m_clipType == MidiClip::Type::BeatClip)
	)
	{
		// Compute the minimum and maximum key in the clip
		// so that we know how much there is to draw.
		int maxKey = std::numeric_limits<int>::min();
		int minKey = std::numeric_limits<int>::max();

		for (Note const * note : noteCollection)
		{
			int const key = note->key();
			maxKey = qMax( maxKey, key );
			minKey = qMin( minKey, key );
		}

		// If needed adjust the note range so that we always have paint a certain interval
		int const minimalNoteRange = 12; // Always paint at least one octave
		int const actualNoteRange = computeNoteRange(minKey, maxKey);

		if (actualNoteRange < minimalNoteRange)
		{
			int missingNumberOfNotes = minimalNoteRange - actualNoteRange;
			minKey = std::max(0, minKey - missingNumberOfNotes / 2);
			maxKey = maxKey + missingNumberOfNotes / 2;
			if (missingNumberOfNotes % 2 == 1)
			{
				// Put more range at the top to bias drawing towards the bottom
				++maxKey;
			}
		}

		if (m_dragNote)
		{
			minKey = m_dragArea.minKey;
			maxKey = m_dragArea.maxKey;
		}

		int const adjustedNoteRange = computeNoteRange(minKey, maxKey);

		// Transform such that [0, 1] x [0, 1] paints in the correct area
		float distanceToTop = textBoxHeight;

		// This moves the notes smoothly under the text
		int widgetHeight = height();
		int fullyAtTopAtLimit = MINIMAL_TRACK_HEIGHT;
		int fullyBelowAtLimit = 4 * fullyAtTopAtLimit;
		if (widgetHeight <= fullyBelowAtLimit)
		{
			if (widgetHeight <= fullyAtTopAtLimit)
			{
				distanceToTop = 0;
			}
			else
			{
				float const a = 1. / (fullyAtTopAtLimit - fullyBelowAtLimit);
				float const b = - float(fullyBelowAtLimit) / (fullyAtTopAtLimit - fullyBelowAtLimit);
				float const scale = a * widgetHeight + b;
				distanceToTop = (1. - scale) * textBoxHeight;
			}
		}

		int const notesBorder = 4; // Border for the notes towards the top and bottom in pixels

		// The relevant painting code starts here
		p.save();

		// set colour based on mute status
		QColor noteFillColor = muted ? getMutedNoteFillColor().lighter(200)
									 : (c.lightness() > 175 ? getNoteFillColor().darker(400) : getNoteFillColor());
		QColor noteBorderColor = muted ? getMutedNoteBorderColor()
									   : (hasCustomColor() ? c.lighter(200) : getNoteBorderColor());

		p.setPen(noteBorderColor);

		// Needed for Qt5 although the documentation for QPainter::setPen(QColor) as it's used above
		// states that it should already set a width of 0.
		QPen pen = p.pen();
		pen.setWidth(0);
		p.setPen(pen);

		float const drawHeight = std::max(1.f, height() - distanceToTop - 2 * notesBorder);
		float const rowHeight = drawHeight / adjustedNoteRange;
		float const scale = static_cast<float>(devicePixelRatioF());
		// every note is the same whole number of screen pixels thick
		float const thickness
			= std::round(std::clamp(rowHeight, 2.f, std::max(3.f, drawHeight / 20)) * scale) / scale;

		// scan through all the notes and draw them on the clip
		for (Note const * currentNote : noteCollection)
		{
			// Map to 0, 1, 2, ...
			int mappedNoteKey = currentNote->key() - minKey;
			int invertedMappedNoteKey = adjustedNoteRange - mappedNoteKey - 1;

			float const noteStartX = (currentNote->pos() + offset) * tickLength * width();
			float const noteWidth = std::max(currentNote->length() * tickLength * width(), 1.f);

			float const centre = distanceToTop + notesBorder + (invertedMappedNoteKey + 0.5f) * rowHeight;
			float const noteStartY = std::round((centre - thickness / 2) * scale) / scale;

			QRectF noteRectF(noteStartX, noteStartY, noteWidth, thickness);
			p.fillRect(noteRectF, noteFillColor);
			// on a small note the outline, which is close to the background colour, would cover most of the fill
			if (thickness >= 8 && noteWidth >= 8) { p.drawRect(noteRectF); }
		}

		p.restore();
	}

	// bar lines
	const int lineSize = 3;
	p.setPen( c.darker( 200 ) );

	for(float t = (offset % TimePos::ticksPerBar()) * pixelsPerBar / TimePos::ticksPerBar(); t < m_clip->length(); t += pixelsPerBar)
	{
		p.drawLine( x_base + t - 1,
				BORDER_WIDTH,
				x_base + t - 1,
				BORDER_WIDTH + lineSize );
		p.drawLine( x_base + t - 1,
				rect().bottom() - ( lineSize + BORDER_WIDTH ),
				x_base + t - 1,
				rect().bottom() - BORDER_WIDTH );
	}

	// clip name
	if (drawTextBox)
	{
		paintTextLabel(m_clip->name(), p);
	}

	if( !( fixedClips() && beatClip ) )
	{
		// inner border
		p.setPen( c.lighter( current ? 160 : 130 ) );
		p.drawRect( 1, 1, rect().right() - BORDER_WIDTH,
			rect().bottom() - BORDER_WIDTH );

		// outer border
		p.setPen( current ? c.lighter( 130 ) : c.darker( 300 ) );
		p.drawRect( 0, 0, rect().right(), rect().bottom() );
	}

	// a dot marks a clip that has its own sample settings
	if (m_clip->clipInstrument())
	{
		p.setRenderHint(QPainter::Antialiasing);
		p.setPen(Qt::black);
		p.setBrush(QColor(255, 160, 0));
		p.drawEllipse(width() - 11, height() - 11, 7, 7);
		p.setBrush(Qt::NoBrush);
	}

	// draw the 'muted' pixmap only if the clip was manually muted
	if( m_clip->isMuted() )
	{
		const int spacing = BORDER_WIDTH;
		const int size = 14;
		p.drawPixmap( spacing, height() - ( size + spacing ),
			embed::getIconPixmap( "muted", size, size ) );
	}
	
	if (m_marker)
	{
		p.setPen(markerColor());
		p.drawLine(m_markerPos, rect().bottom(), m_markerPos, rect().top());
	}

	painter.drawPixmap( 0, 0, m_paintPixmap );
}


auto MidiClipView::waveform() -> std::optional<ClipWaveform>
{
	const auto track = m_clip->instrumentTrack();
	// Pattern Editor rows keep their step buttons
	if (!track->showsClipWaveform() || !track->instrument() || fixedClips()) { return std::nullopt; }

	Instrument* source = track->instrument();
	if (m_clip->clipInstrument() && source->nodeName() == "audiofileprocessor") { source = m_clip->clipInstrument(); }
	if (source != m_waveSource)
	{
		if (m_waveSource) { disconnect(m_waveSource.data(), nullptr, this, nullptr); }
		m_waveSource = source;
		connect(source, &Model::dataChanged, this, &MidiClipView::update);
	}
	return source->clipWaveform();
}




void MidiClipView::paintWaveform(QPainter& p, const ClipWaveform& wave, const QColor& color)
{
	const auto track = m_clip->instrumentTrack();
	const double length = std::max(1, static_cast<int>(m_clip->length()));
	const double pxPerTick = (width() - BORDER_WIDTH) / length;
	const int offset = m_clip->startTimeOffset();
	const double ticksPerSecond = Engine::audioEngine()->outputSampleRate() / Engine::framesPerTick();
	const double top = BORDER_WIDTH + 1;
	const double areaHeight = height() - 2 * top;

	p.save();
	p.setPen(color);

	for (const Note* note : m_clip->m_notes)
	{
		const double pitch = DefaultBaseFreq / track->baseFreq()
			* std::pow(2.0, (track->baseNote() - note->key()) / 12.0);
		const double passTicks = wave.seconds * ticksPerSecond * pitch;
		const bool isStep = note->type() == Note::Type::Step;

		double start = static_cast<int>(note->pos());
		double noteTicks = isStep ? passTicks : static_cast<double>(static_cast<int>(note->length()));
		if (start + noteTicks <= -offset) { continue; }
		// A clip that starts part-way through a note plays the sample from its start again
		if (start < -offset && !m_clip->keepsSamplePosition())
		{
			noteTicks -= -offset - start;
			start = -offset;
		}
		if (wave.loopMode == 0) { noteTicks = std::min(noteTicks, passTicks); }
		if (start + noteTicks <= -offset) { continue; }

		const double left = BORDER_WIDTH + (start + offset) * pxPerTick;
		const double right = std::min(left + noteTicks * pxPerTick, static_cast<double>(width()));
		const double visibleLeft = std::max(left, 0.0);
		const double passPx = passTicks * pxPerTick;
		if (right <= visibleLeft || passPx <= 0.0) { continue; }

		const double loopSpan = wave.end - wave.loopStart;
		const double loopPx = wave.end > wave.start ? passPx * loopSpan / (wave.end - wave.start) : 0.0;

		double x = left;
		for (int pass = 0; x < right && pass < 2000; ++pass)
		{
			const bool first = pass == 0;
			const double segmentPx = first ? passPx : loopPx;
			if (!first && (wave.loopMode == 0 || segmentPx < 2.0))
			{
				// Too dense to draw pass by pass
				if (wave.loopMode != 0)
				{
					p.fillRect(QRectF(x, top + areaHeight / 4, right - x, areaHeight / 2), color);
				}
				break;
			}

			// A ping-pong loop plays every other pass backwards
			const bool backwards = wave.loopMode == 2 && pass % 2 == 1;
			double from = first ? wave.start : wave.loopStart;
			double to = wave.end;
			if (backwards)
			{
				from = 1.0 - wave.end;
				to = 1.0 - wave.loopStart;
			}

			const double segmentLeft = std::max(x, visibleLeft);
			const double segmentRight = std::min(x + segmentPx, right);
			if (segmentRight > segmentLeft)
			{
				const auto param = SampleThumbnailRenderer::VisualizeParameters{
					.cache = wave.thumbnail.get(),
					.rect = QRectF(segmentLeft, top, segmentRight - segmentLeft, areaHeight),
					.sampleStart = std::clamp(from + (to - from) * (segmentLeft - x) / segmentPx, 0.0, 1.0),
					.sampleEnd = std::clamp(from + (to - from) * (segmentRight - x) / segmentPx, 0.0, 1.0),
					.amplification = wave.amplification * m_clip->clipGain(),
					.reversed = backwards != wave.reversed
				};
				SampleThumbnailRenderer::visualize(param, p);
			}
			x += segmentPx;
		}

		// The sample's own fades, shared with the instrument window
		p.setPen(QColor(255, 255, 255));
		if (wave.fadeIn > 0.f)
		{
			p.drawLine(QPointF(left, top + areaHeight), QPointF(left + passPx * wave.fadeIn, top));
		}
		if (wave.fadeOut > 0.f)
		{
			p.drawLine(QPointF(left + passPx * (1.0 - wave.fadeOut), top), QPointF(left + passPx, top + areaHeight));
		}
		p.setPen(color);
	}

	p.restore();
}




std::optional<MidiClipView::SampleSpan> MidiClipView::sampleSpan(Handle handle)
{
	const auto wave = waveform();
	// A looping sample has no single end for a fade out to sit on
	if (!wave || (handle == Handle::FadeOut && wave->loopMode != 0)) { return std::nullopt; }

	const auto track = m_clip->instrumentTrack();
	const double ticksPerSecond = Engine::audioEngine()->outputSampleRate() / Engine::framesPerTick();
	const double length = static_cast<int>(m_clip->length());
	const int offset = m_clip->startTimeOffset();

	// the first note to start sounding on the clip for a fade in, the last to stop for a fade out
	std::optional<SampleSpan> result;
	double edge = 0.0;
	bool wholeSample = false;
	for (const Note* note : m_clip->m_notes)
	{
		const double pass = wave->seconds * ticksPerSecond * DefaultBaseFreq / track->baseFreq()
			* std::pow(2.0, (track->baseNote() - note->key()) / 12.0);
		const double played = note->type() == Note::Type::Step ? pass : static_cast<int>(note->length());
		const double start = static_cast<int>(note->pos()) + offset;
		const double end = start + (wave->loopMode == 0 ? std::min(played, pass) : played);
		if (pass <= 0.0 || end <= 0.0 || start >= length) { continue; }

		const double from = std::max(start, 0.0);
		if (handle == Handle::FadeIn)
		{
			if (result && from >= edge) { continue; }
			edge = from;
			// cut off and carrying on mid-sample means the sample's start is not on this clip
			wholeSample = start >= 0.0 || !m_clip->keepsSamplePosition();
			result = SampleSpan{from, pass};
		}
		else
		{
			if (result && end <= edge) { continue; }
			edge = end;
			const bool restarts = start < 0.0 && !m_clip->keepsSamplePosition();
			const double sampleStart = restarts ? 0.0 : start;
			// half a tick of slack for notes drawn to the sample's length
			wholeSample = played + 0.5 >= pass && sampleStart + pass <= length + 0.5;
			result = SampleSpan{sampleStart, pass};
		}
	}
	return wholeSample ? result : std::nullopt;
}




void MidiClipView::setSampleFade(Handle handle, const SampleSpan& span, double tick)
{
	const auto wave = waveform();
	if (!wave) { return; }

	const bool fadingIn = handle == Handle::FadeIn;
	const float other = fadingIn ? wave->fadeOut : wave->fadeIn;
	const double part = (fadingIn ? tick - span.start : span.start + span.length - tick) / span.length;
	const float fade = std::clamp(static_cast<float>(part), 0.f, std::max(0.f, 1.f - other));

	// a clip-only fade left on this side would stack on the sample's
	if (fadingIn) { m_clip->setFadeTicks(0, m_clip->fadeOutTicks()); }
	else { m_clip->setFadeTicks(m_clip->fadeInTicks(), 0); }

	// The fade belongs to this clip alone, so give it its own settings first
	if (fade != (fadingIn ? wave->fadeIn : wave->fadeOut) && m_clip->makeClipInstrument())
	{
		const float in = fadingIn ? fade : wave->fadeIn;
		const float out = fadingIn ? wave->fadeOut : fade;
		m_clip->clipInstrument()->setClipFades(in, out);
	}
	update();
}




QRect MidiClipView::handleRect(Handle handle)
{
	constexpr int size = 9;
	const double pxPerTick = (width() - BORDER_WIDTH) / static_cast<double>(std::max(1, static_cast<int>(m_clip->length())));

	int x = (width() - size) / 2;
	if (handle != Handle::Volume)
	{
		const bool fadingIn = handle == Handle::FadeIn;
		const auto span = m_dragSpan && m_handle == handle ? m_dragSpan : sampleSpan(handle);
		const int clipTicks = fadingIn ? m_clip->fadeInTicks() : m_clip->fadeOutTicks();
		if (const auto wave = waveform(); wave && span && clipTicks == 0)
		{
			// sits on the end of the sample's own fade line
			x = fadingIn
				? BORDER_WIDTH + static_cast<int>((span->start + wave->fadeIn * span->length) * pxPerTick)
				: BORDER_WIDTH + static_cast<int>((span->start + (1.0 - wave->fadeOut) * span->length) * pxPerTick) - size;
		}
		else
		{
			x = fadingIn ? BORDER_WIDTH + static_cast<int>(clipTicks * pxPerTick)
				: width() - size - static_cast<int>(clipTicks * pxPerTick);
		}
	}
	x = std::clamp(x, 0, std::max(0, width() - size));

	return QRect(x, handle == Handle::Volume ? height() - size - 1 : 1, size, size);
}




MidiClipView::Handle MidiClipView::handleAt(const QPoint& pos)
{
	// too narrow a clip would have no room left for moving it
	if (width() < 40 || !waveform()) { return Handle::None; }
	for (const auto handle : {Handle::FadeIn, Handle::FadeOut, Handle::Volume})
	{
		if (handleRect(handle).contains(pos)) { return handle; }
	}
	return Handle::None;
}




void MidiClipView::dragHandle(const QPoint& pos)
{
	const int length = std::max(1, static_cast<int>(m_clip->length()));
	const double ticksPerPx = length / static_cast<double>(std::max(1, width() - BORDER_WIDTH));
	QString text;

	if (m_handle == Handle::Volume)
	{
		float gain = m_handleStartGain + static_cast<float>(m_handleStartY - pos.y()) / 50.f;
		if (std::abs(gain - 1.f) < 0.04f) { gain = 1.f; }
		m_clip->setClipGain(gain);
		text = tr("Clip volume: %1%").arg(std::lround(m_clip->clipGain() * 100.f));
	}
	else if (m_dragSpan)
	{
		const bool fadingIn = m_handle == Handle::FadeIn;
		const double pxPerTick = (width() - BORDER_WIDTH) / static_cast<double>(length);
		setSampleFade(m_handle, *m_dragSpan, (pos.x() - BORDER_WIDTH) / pxPerTick);
		const auto wave = waveform();
		const int percent = wave ? static_cast<int>(std::lround((fadingIn ? wave->fadeIn : wave->fadeOut) * 100.f)) : 0;
		text = fadingIn ? tr("Sample fade in: %1%").arg(percent) : tr("Sample fade out: %1%").arg(percent);
	}
	else
	{
		const bool fadingIn = m_handle == Handle::FadeIn;
		const int other = fadingIn ? m_clip->fadeOutTicks() : m_clip->fadeInTicks();
		const int px = fadingIn ? pos.x() - BORDER_WIDTH : width() - pos.x();
		const int ticks = std::clamp(static_cast<int>(px * ticksPerPx), 0, std::max(0, length - other));
		if (fadingIn) { m_clip->setFadeTicks(ticks, other); }
		else { m_clip->setFadeTicks(other, ticks); }
		const auto bars = QString::number(ticks / static_cast<double>(TimePos::ticksPerBar()), 'f', 2);
		text = fadingIn ? tr("Fade in: %1 bars").arg(bars) : tr("Fade out: %1 bars").arg(bars);
	}

	QToolTip::showText(mapToGlobal(pos), text, this);
}




void MidiClipView::paintClipLevels(QPainter& p)
{
	const double pxPerTick = (width() - BORDER_WIDTH) / static_cast<double>(std::max(1, static_cast<int>(m_clip->length())));

	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(QColor(255, 255, 255));
	if (m_clip->fadeInTicks() > 0)
	{
		paintFadeCurve(p, BORDER_WIDTH, BORDER_WIDTH + m_clip->fadeInTicks() * pxPerTick, m_clip->fadeInCurve(), true);
	}
	if (m_clip->fadeOutTicks() > 0)
	{
		paintFadeCurve(p, width() - m_clip->fadeOutTicks() * pxPerTick, width(), m_clip->fadeOutCurve(), false);
	}
	if (width() >= 40)
	{
		p.setPen(Qt::black);
		p.setBrush(QColor(255, 255, 255, 190));
		for (const auto handle : {Handle::FadeIn, Handle::FadeOut, Handle::Volume})
		{
			p.drawRect(handleRect(handle).adjusted(1, 1, -2, -2));
		}
	}
	p.restore();
}




void MidiClipView::mouseMoveEvent(QMouseEvent* me)
{
	const auto pos = position(me);
	if (m_dragNote)
	{
		dragNote(pos, me->modifiers());
		return;
	}
	if (m_handle != Handle::None)
	{
		dragHandle(pos);
		return;
	}
	ClipView::mouseMoveEvent(me);

	if (me->buttons() == Qt::NoButton && !m_trackView->trackContainerView()->knifeMode())
	{
		const auto handle = handleAt(pos);
		if (handle != Handle::None) { setCursor(handle == Handle::Volume ? Qt::SizeVerCursor : Qt::SizeHorCursor); }
		else if (const Note* note = canEditNotes() ? noteAt(pos) : nullptr)
		{
			const auto rect = noteRect(*note, noteArea());
			setCursor(rect.width() > 8 && pos.x() >= rect.right() - 4 ? Qt::SizeHorCursor : Qt::CrossCursor);
		}
	}
}




void MidiClipView::mouseReleaseEvent(QMouseEvent* me)
{
	if (m_dragNote)
	{
		m_dragNote = nullptr;
		if (m_noteChanged)
		{
			m_clip->updateLength();
			Engine::getSong()->setModified();
		}
		update();
		return;
	}
	if (m_handle != Handle::None)
	{
		// an open instrument window should show the fade that was just set
		if (m_dragSpan && m_clip->clipInstrument())
		{
			if (auto trackView = dynamic_cast<InstrumentTrackView*>(m_trackView)) { trackView->followClipSettings(m_clip); }
		}
		m_handle = Handle::None;
		m_dragSpan.reset();
		QToolTip::hideText();
		Engine::getSong()->setModified();
		return;
	}
	ClipView::mouseReleaseEvent(me);
}




void MidiClipView::aboutToTrimStart()
{
	// Only clips shown as audio are trimmed like audio; others keep restarting the sample
	if (waveform()) { m_clip->setKeepsSamplePosition(true); }
}




void MidiClipView::clipWasSplit(Clip* rightPart)
{
	auto right = dynamic_cast<MidiClip*>(rightPart);
	if (!right) { return; }
	if (waveform()) { right->setKeepsSamplePosition(true); }
	// the fade in stays with the left part, the fade out with the right
	right->setFadeTicks(0, std::min(right->fadeOutTicks(), static_cast<int>(right->length())));
	m_clip->setFadeTicks(std::min(m_clip->fadeInTicks(), static_cast<int>(m_clip->length())), 0);
}




// The same layout paintEvent() draws the notes with
MidiClipView::NoteArea MidiClipView::noteArea() const
{
	int maxKey = std::numeric_limits<int>::min();
	int minKey = std::numeric_limits<int>::max();
	for (const Note* note : m_clip->m_notes)
	{
		maxKey = std::max(maxKey, note->key());
		minKey = std::min(minKey, note->key());
	}
	if (m_clip->m_notes.empty()) { minKey = maxKey = DefaultKey; }

	constexpr int minimalRange = 12;
	const int range = maxKey - minKey + 1;
	if (range < minimalRange)
	{
		const int missing = minimalRange - range;
		minKey = std::max(0, minKey - missing / 2);
		maxKey += missing / 2 + missing % 2;
	}

	int textBoxHeight = 0;
	if (!m_clip->name().isEmpty())
	{
		QFont labelFont = font();
		labelFont.setHintingPreference(QFont::PreferFullHinting);
		textBoxHeight = QFontMetrics(labelFont).height() + 2 * (BORDER_WIDTH + 1);
	}

	double top = textBoxHeight;
	const int fullyAtTop = MINIMAL_TRACK_HEIGHT;
	const int fullyBelow = 4 * fullyAtTop;
	if (height() <= fullyBelow)
	{
		top = height() <= fullyAtTop
			? 0.0
			: textBoxHeight * static_cast<double>(height() - fullyAtTop) / (fullyBelow - fullyAtTop);
	}

	constexpr int border = 4;
	return {minKey, maxKey, top + border, (height() - top - 2 * border) / (maxKey - minKey + 1)};
}




bool MidiClipView::canEditNotes()
{
	// On a short track the notes are too small to grab, so clicks keep moving the clip
	return !fixedClips() && !m_trackView->trackContainerView()->knifeMode() && !waveform()
		&& (m_clip->m_clipType == MidiClip::Type::MelodyClip || m_clip->m_notes.empty())
		&& noteArea().rowHeight >= 3.0;
}




QRectF MidiClipView::noteRect(const Note& note, const NoteArea& area) const
{
	const double pxPerTick = width() / static_cast<double>(std::max(1, static_cast<int>(m_clip->length())));
	const int offset = m_clip->startTimeOffset();
	return QRectF((static_cast<int>(note.pos()) + offset) * pxPerTick,
		area.top + (area.maxKey - note.key()) * area.rowHeight,
		std::max(3.0, static_cast<int>(note.length()) * pxPerTick),
		area.rowHeight);
}




Note* MidiClipView::noteAt(const QPoint& pos)
{
	const auto area = noteArea();
	for (auto it = m_clip->m_notes.rbegin(); it != m_clip->m_notes.rend(); ++it)
	{
		if (noteRect(**it, area).contains(QPointF(pos))) { return *it; }
	}
	return nullptr;
}




void MidiClipView::dragNote(const QPoint& pos, Qt::KeyboardModifiers modifiers)
{
	// the note may have been removed meanwhile, for example by undo
	if (std::find(m_clip->m_notes.begin(), m_clip->m_notes.end(), m_dragNote) == m_clip->m_notes.end())
	{
		m_dragNote = nullptr;
		return;
	}
	if (!m_noteChanged)
	{
		if ((pos - m_noteDragFrom).manhattanLength() < 3) { return; }
		m_clip->addJournalCheckPoint();
		m_noteChanged = true;
	}

	const double ticksPerPx = std::max(1, static_cast<int>(m_clip->length())) / static_cast<double>(std::max(1, width()));
	const int snap = modifiers & (Qt::ControlModifier | Qt::AltModifier)
		? 1
		: std::max(1, getGUI()->pianoRoll()->quantization());
	const int ticks = static_cast<int>(std::lround((pos.x() - m_noteDragFrom.x()) * ticksPerPx / snap)) * snap;

	m_clip->instrumentTrack()->lock();
	if (m_resizingNote)
	{
		m_newNoteLength = std::max(snap, m_noteStartLength + ticks);
		m_dragNote->setLength(TimePos(m_newNoteLength));
	}
	else
	{
		const int keys = static_cast<int>(std::lround((m_noteDragFrom.y() - pos.y()) / m_dragArea.rowHeight));
		m_dragNote->setPos(TimePos(std::max(0, m_noteStartPos + ticks)));
		m_dragNote->setKey(std::clamp(m_noteStartKey + keys, 0, NumKeys - 1));
		m_clip->rearrangeAllNotes();
	}
	m_clip->instrumentTrack()->unlock();
	emit m_clip->dataChanged();
}




void MidiClipView::addNoteAt(const QPoint& pos)
{
	const auto area = noteArea();
	const double ticksPerPx = std::max(1, static_cast<int>(m_clip->length())) / static_cast<double>(std::max(1, width()));
	const int snap = std::max(1, getGUI()->pianoRoll()->quantization());
	const int offset = m_clip->startTimeOffset();
	const int tick = std::max(0, static_cast<int>(pos.x() * ticksPerPx) - offset) / snap * snap;
	const int row = static_cast<int>(std::floor((pos.y() - area.top) / area.rowHeight));
	const int key = std::clamp(area.maxKey - row, 0, NumKeys - 1);

	m_clip->addJournalCheckPoint();
	m_clip->addNote(Note(TimePos(m_newNoteLength), TimePos(tick), key), false);
	Engine::getSong()->setModified();
}




// Right-click on a note removes it; anywhere else it opens the clip menu
void MidiClipView::contextMenuEvent(QContextMenuEvent* cme)
{
	if (!cme->modifiers() && canEditNotes())
	{
		if (Note* note = noteAt(cme->pos()))
		{
			m_clip->addJournalCheckPoint();
			m_clip->removeNote(note);
			Engine::getSong()->setModified();
			return;
		}
	}
	ClipView::contextMenuEvent(cme);
}




bool MidiClipView::destructiveSplitClip(const TimePos pos)
{
	const TimePos splitPos = m_initialClipPos + pos;
	const TimePos internalSplitPos = pos - m_clip->startTimeOffset();

	// Don't split if we slid off the Clip or if we're on the clip's start/end
	// Cutting at exactly the start/end position would create a zero length
	// clip (bad), and a clip the same length as the original one (pointless).
	if (splitPos <= m_initialClipPos || splitPos >= m_initialClipEnd) { return false; }

	m_clip->getTrack()->addJournalCheckPoint();
	m_clip->getTrack()->saveJournallingState(false);

	auto leftClip = m_clip->clone();
	leftClip->clearNotes();
	auto rightClip =  m_clip->clone();
	rightClip->clearNotes();

	for (Note const* note : m_clip->m_notes)
	{
		if (note->pos() >= internalSplitPos)
		{
			auto movedNote = Note{*note};
			movedNote.setPos(note->pos() - internalSplitPos);
			rightClip->addNote(movedNote, false);
		}
		else if (note->endPos() > internalSplitPos)
		{
			auto movedNote = Note{*note};
			movedNote.setPos(0);
			movedNote.setLength(note->endPos() - internalSplitPos);
			rightClip->addNote(movedNote, false);
		}
	}

	for (Note const* note : m_clip->m_notes)
	{
		if (note->endPos() <= internalSplitPos)
		{
			leftClip->addNote(*note, false);
		}
		else if (note->pos() < internalSplitPos)
		{
			auto movedNote = Note{*note};
			movedNote.setLength(internalSplitPos - note->pos());
			leftClip->addNote(movedNote, false);
		}
	}

	leftClip->movePosition(m_initialClipPos);
	leftClip->setAutoResize(false);
	leftClip->changeLength(splitPos - m_initialClipPos);
	leftClip->setStartTimeOffset(m_clip->startTimeOffset());

	rightClip->movePosition(splitPos);
	rightClip->setAutoResize(false);
	rightClip->changeLength(m_initialClipEnd - splitPos);
	rightClip->setStartTimeOffset(0);

	remove();
	m_clip->getTrack()->restoreJournallingState();
	return true;
}


} // namespace lmms::gui
