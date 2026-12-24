/*
 * SampleClipView.cpp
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
 
#include "SampleClipView.h"

#include <QApplication>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QTimer>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>

#include "FileDialog.h"
#include "GuiApplication.h"
#include "AutomationEditor.h"
#include "DeprecationHelper.h"
#include "embed.h"
#include "PathUtil.h"
#include "RenderClipDialog.h"
#include "SampleClip.h"
#include "SampleThumbnailRenderer.h"
#include "Song.h"
#include "StringPairDrag.h"
#include "TrackContainerView.h"
#include "TrackView.h"

namespace lmms::gui
{


SampleClipView::SampleClipView( SampleClip * _clip, TrackView * _tv ) :
	ClipView( _clip, _tv ),
	m_clip( _clip ),
	m_paintPixmap(),
	m_paintPixmapXPosition(0)
{
	// update UI and tooltip
	updateSample();

	// track future changes of SampleClip
	connect(m_clip, SIGNAL(sampleChanged()), this, SLOT(updateSample()));

	connect(m_clip, SIGNAL(wasReversed()), this, SLOT(update()));

	setStyle( QApplication::style() );
}

void SampleClipView::updateSample()
{
	update();

	// set tooltip to filename so that user can see what sample this
	// sample-clip contains
	setToolTip(
		!m_clip->m_sample.sampleFile().isEmpty()
			? PathUtil::toAbsolute(m_clip->m_sample.sampleFile())
			: m_clip->isAudioMissing() ? tr("Rendered audio not found: %1").arg(m_clip->audioPath())
			: tr("Double-click to open sample")
	);
}




void SampleClipView::constructContextMenu(QMenu* cm)
{
	cm->addSeparator();

	/*contextMenu.addAction( embed::getIconPixmap( "record" ),
				tr( "Set/clear record" ),
						m_clip, SLOT(toggleRecord()));*/

	cm->addAction(
		embed::getIconPixmap("flip_x"),
		tr("Reverse sample"),
		this,
		SLOT(reverseSample())
	);

	cm->addAction(
		embed::getIconPixmap("automation_ghost_note"),
		tr("Set as ghost in automation editor"),
		this,
		SLOT(setAutomationGhost())
	);

	if (fixedClips()) { return; }

	if (m_clip->renderOrigin())
	{
		cm->addSeparator();
		// later, because restoring replaces the clip and with it this view
		cm->addAction(tr("Restore original MIDI clip"), this, [clip = QPointer<SampleClip>{m_clip}]
		{
			QTimer::singleShot(0, qApp, [clip] { if (clip) { restoreMidiClip(clip); } });
		});
		if (m_clip->isAudioMissing())
		{
			cm->addAction(tr("Locate rendered audio..."), this, [clip = QPointer<SampleClip>{m_clip}]
			{
				QTimer::singleShot(0, qApp, [clip] { if (clip) { locateRenderedAudio(clip); } });
			});
		}
	}

	cm->addSeparator();
	const auto fades = m_clip->effectiveFades();
	addFadeCurveMenu(cm, tr("Fade in curve"), fades.inCurve,
		[this](float curve) { m_clip->addJournalCheckPoint(); setCurve(Handle::FadeIn, curve); });
	addFadeCurveMenu(cm, tr("Fade out curve"), fades.outCurve,
		[this](float curve) { m_clip->addJournalCheckPoint(); setCurve(Handle::FadeOut, curve); });
	cm->addAction(tr("Crossfade with overlapping clips"), this, [this] {
		m_clip->getTrack()->addJournalCheckPoint();
		m_clip->crossfadeWithOverlaps();
		fadesEdited();
	});
	cm->addAction(tr("Reset fades"), this, [this] {
		m_clip->addJournalCheckPoint();
		m_clip->setManualFades({});
		fadesEdited();
	});
}




void SampleClipView::dragEnterEvent( QDragEnterEvent * _dee )
{
	if( StringPairDrag::processDragEnterEvent( _dee,
					"samplefile,sampledata" ) == false )
	{
		ClipView::dragEnterEvent( _dee );
	}
}






void SampleClipView::dropEvent( QDropEvent * _de )
{
	if( StringPairDrag::decodeKey( _de ) == "samplefile" )
	{
		m_clip->setSampleFile( StringPairDrag::decodeValue( _de ) );
		_de->accept();
	}
	else if( StringPairDrag::decodeKey( _de ) == "sampledata" )
	{
		m_clip->setSampleBuffer(SampleBuffer::fromBase64(StringPairDrag::decodeValue(_de)));
		m_clip->updateLength();
		update();
		_de->accept();
	}
	else
	{
		ClipView::dropEvent( _de );
	}
}




void SampleClipView::mousePressEvent( QMouseEvent * _me )
{
	if( _me->button() == Qt::LeftButton &&
		_me->modifiers() & Qt::ControlModifier &&
		_me->modifiers() & Qt::ShiftModifier )
	{
		m_clip->toggleRecord();
	}
	else
	{
		if (_me->button() == Qt::LeftButton && _me->modifiers() == Qt::NoModifier
			&& !m_trackView->trackContainerView()->knifeMode())
		{
			m_handle = handleAt(position(_me));
			if (m_handle != Handle::None)
			{
				m_clip->addJournalCheckPoint();
				return;
			}
		}
		if( _me->button() == Qt::MiddleButton && _me->modifiers() == Qt::ControlModifier )
		{
			auto sClip = dynamic_cast<SampleClip*>(getClip());
			if( sClip )
			{
				sClip->updateTrackClips();
			}
		}
		ClipView::mousePressEvent( _me );
	}
}




void SampleClipView::mouseReleaseEvent(QMouseEvent *_me)
{
	if (m_handle != Handle::None)
	{
		m_handle = Handle::None;
		QToolTip::hideText();
		return;
	}
	if( _me->button() == Qt::MiddleButton && !_me->modifiers() )
	{
		auto sClip = dynamic_cast<SampleClip*>(getClip());
		if (sClip && !Engine::getSong()->realtimePlayback())
		{
			sClip->playbackPositionChanged();
		}
	}
	ClipView::mouseReleaseEvent( _me );
}




void SampleClipView::mouseDoubleClickEvent( QMouseEvent * me )
{
	if (m_trackView->trackContainerView()->knifeMode()) { return; }

	// double-clicking a fade handle resets that fade
	if (const auto handle = handleAt(position(me)); handle != Handle::None)
	{
		m_clip->addJournalCheckPoint();
		auto fades = m_clip->manualFades();
		if (handle == Handle::FadeIn) { fades.in = 0; fades.inCurve = 0.f; }
		else { fades.out = 0; fades.outCurve = 0.f; }
		m_clip->setManualFades(fades);
		fadesEdited();
		return;
	}

	const QString selectedAudioFile = FileDialog::openAudioFile();

	if (selectedAudioFile.isEmpty()) { return; }
	
	if (!m_clip->hasSampleFileLoaded(selectedAudioFile))
	{
		auto sampleBuffer = SampleBuffer::fromFile(selectedAudioFile);
		if (sampleBuffer != SampleBuffer::emptyBuffer())
		{
			m_clip->setSampleBuffer(sampleBuffer);
		}
	}
	m_clip->updateLength();
}




void SampleClipView::paintEvent( QPaintEvent * pe )
{
	QPainter painter( this );

	if( !needsUpdate() )
	{
		painter.drawPixmap(m_paintPixmapXPosition, 0, m_paintPixmap);
		paintFades(painter);
		return;
	}

	setNeedsUpdate( false );

	const auto trackViewWidth = getTrackView()->rect().width();

	// Use the clip's height to avoid artifacts when rendering while something else is overlaying the clip.
	const auto viewPortRect = QRect(0, 0, trackViewWidth * 2, rect().height());

	m_paintPixmapXPosition = std::max(0, pe->rect().x() - trackViewWidth);

	// painted at the screen's own resolution, so scaled displays don't stretch it
	const auto dpr = devicePixelRatioF();
	const auto pixmapSize = (QSizeF(viewPortRect.size()) * dpr).toSize();
	if (m_paintPixmap.isNull() || m_paintPixmap.size() != pixmapSize)
	{
		m_paintPixmap = QPixmap(pixmapSize);
	}
	m_paintPixmap.setDevicePixelRatio(dpr);

	QPainter p( &m_paintPixmap );

	bool muted = m_clip->getTrack()->isMuted() || m_clip->isMuted();
	bool selected = isSelected();

	QLinearGradient lingrad(0, 0, 0, height());
	QColor c = painter.background().color();
	if (muted) { c = c.darker(150); }
	if (selected) { c = c.darker(150); }

	lingrad.setColorAt( 1, c.darker( 300 ) );
	lingrad.setColorAt( 0, c );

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

	auto clipColor = m_clip->color().value_or(m_clip->getTrack()->color().value_or(painter.pen().brush().color()));

	p.setPen(clipColor);

	if (muted)
	{
		QColor penColor = p.pen().brush().color();
		penColor.setHsv(penColor.hsvHue(), penColor.hsvSaturation() / 4, penColor.value());
		p.setPen(penColor.darker(250));
	}
	if (selected)
	{
		p.setPen(p.pen().brush().color().darker(150));
	}

	const int spacing = BORDER_WIDTH + 1;
	const float ppb = fixedClips() ?
			( parentWidget()->width() - 2 * BORDER_WIDTH )
					/ (float) m_clip->length().getBar() :
								pixelsPerBar();

	float nom = Engine::getSong()->getTimeSigModel().getNumerator();
	float den = Engine::getSong()->getTimeSigModel().getDenominator();
	float ticksPerBar = DefaultTicksPerBar * nom / den;
	float offsetStart = m_clip->startTimeOffset() / ticksPerBar * pixelsPerBar();
	float sampleLength = m_clip->sampleLength() * ppb / ticksPerBar;

	const auto& sample = m_clip->m_sample;

	const auto sampleRextX = static_cast<int>(offsetStart) - m_paintPixmapXPosition;

	if (sample.sampleSize() > 0)
	{
		const auto param = SampleThumbnailRenderer::VisualizeParameters{
			.cache = m_clip->sampleThumbnailCache(),
			.rect = QRect(sampleRextX, spacing, sampleLength, height() - spacing),
			.amplification = sample.amplification(),
			.reversed = sample.reversed()
		};

		SampleThumbnailRenderer::visualize(param, p);
	}

	QString name = PathUtil::cleanName(m_clip->m_sample.sampleFile());
	paintTextLabel(name, p);

	// disable antialiasing for borders, since its not needed
	p.setRenderHint( QPainter::Antialiasing, false );

	// inner border
	p.setPen( c.lighter( 135 ) );
	p.drawRect(
		-m_paintPixmapXPosition + 1,
		1,
		rect().right() - BORDER_WIDTH,
		rect().bottom() - BORDER_WIDTH );

	// outer border
	p.setPen( c.darker( 200 ) );
	p.drawRect(-m_paintPixmapXPosition, 0, rect().right(), rect().bottom());

	// draw the 'muted' pixmap only if the clip was manually muted
	if( m_clip->isMuted() )
	{
		const int spacing = BORDER_WIDTH;
		const int size = 14;
		p.drawPixmap( spacing, height() - ( size + spacing ),
			embed::getIconPixmap( "muted", size, size ) );
	}

	if ( m_marker )
	{
		p.setPen(markerColor());
		p.drawLine(m_markerPos, rect().bottom(), m_markerPos, rect().top());
	}
	// recording sample tracks is not possible at the moment

	/* if( m_clip->isRecord() )
	{
		p.setFont( pointSize<7>( p.font() ) );

		p.setPen( textShadowColor() );
		p.drawText( 10, p.fontMetrics().height()+1, "Rec" );
		p.setPen( textColor() );
		p.drawText( 9, p.fontMetrics().height(), "Rec" );

		p.setBrush( QBrush( textColor() ) );
		p.drawEllipse( 4, 5, 4, 4 );
	}*/

	p.end();

	painter.drawPixmap(m_paintPixmapXPosition, 0, m_paintPixmap);
	paintFades(painter);
}




bool SampleClipView::showsFadeHandles() const
{
	// too narrow a clip would have no room left for moving it
	return width() >= 40 && m_trackView->trackContainerView()->knifeMode() == false
		&& !const_cast<SampleClipView*>(this)->fixedClips();
}




QRect SampleClipView::handleRect(Handle handle) const
{
	constexpr int size = 9;
	const double pxPerTick = (width() - BORDER_WIDTH) / static_cast<double>(std::max(1, static_cast<int>(m_clip->length())));
	const auto fades = m_clip->effectiveFades();

	int x = handle == Handle::FadeIn ? BORDER_WIDTH + static_cast<int>(fades.in * pxPerTick)
		: width() - size - static_cast<int>(fades.out * pxPerTick);
	x = std::clamp(x, 0, std::max(0, width() - size));
	return QRect(x, 1, size, size);
}




SampleClipView::Handle SampleClipView::handleAt(const QPoint& pos) const
{
	if (!showsFadeHandles()) { return Handle::None; }
	for (const auto handle : {Handle::FadeIn, Handle::FadeOut})
	{
		if (handleRect(handle).contains(pos)) { return handle; }
	}
	return Handle::None;
}




void SampleClipView::dragHandle(const QPoint& pos)
{
	const int length = std::max(1, static_cast<int>(m_clip->length()));
	const double ticksPerPx = length / static_cast<double>(std::max(1, width() - BORDER_WIDTH));
	const bool fadingIn = m_handle == Handle::FadeIn;

	auto fades = m_clip->manualFades();
	const int other = fadingIn ? fades.out : fades.in;
	const int px = fadingIn ? pos.x() - BORDER_WIDTH : width() - pos.x();
	const int ticks = std::clamp(static_cast<int>(px * ticksPerPx), 0, std::max(0, length - other));
	(fadingIn ? fades.in : fades.out) = ticks;
	m_clip->setManualFades(fades);
	fadesEdited();

	const auto bars = QString::number(ticks / static_cast<double>(TimePos::ticksPerBar()), 'f', 2);
	QToolTip::showText(mapToGlobal(pos),
		fadingIn ? tr("Fade in: %1 bars").arg(bars) : tr("Fade out: %1 bars").arg(bars), this);
}




void SampleClipView::setCurve(Handle handle, float curve)
{
	auto fades = m_clip->manualFades();
	const auto heard = m_clip->effectiveFades();
	if (handle == Handle::FadeIn)
	{
		if (fades.in == 0) { fades.in = heard.in; }
		fades.inCurve = curve;
	}
	else
	{
		if (fades.out == 0) { fades.out = heard.out; }
		fades.outCurve = curve;
	}
	m_clip->setManualFades(fades);
	fadesEdited();
}




void SampleClipView::fadesEdited()
{
	Engine::getSong()->setModified();
	update();
}




void SampleClipView::paintFades(QPainter& painter)
{
	if (fixedClips()) { return; }
	const double pxPerTick = (width() - BORDER_WIDTH) / static_cast<double>(std::max(1, static_cast<int>(m_clip->length())));
	const auto fades = m_clip->effectiveFades();

	painter.save();
	painter.setRenderHint(QPainter::Antialiasing);
	if (fades.in > 0)
	{
		paintFadeCurve(painter, BORDER_WIDTH, BORDER_WIDTH + fades.in * pxPerTick, fades.inCurve, true);
	}
	if (fades.out > 0)
	{
		paintFadeCurve(painter, width() - fades.out * pxPerTick, width(), fades.outCurve, false);
	}
	if (showsFadeHandles())
	{
		painter.setPen(Qt::black);
		painter.setBrush(QColor(255, 255, 255, 190));
		for (const auto handle : {Handle::FadeIn, Handle::FadeOut})
		{
			painter.drawRect(handleRect(handle).adjusted(1, 1, -2, -2));
		}
	}
	painter.restore();
}




void SampleClipView::mouseMoveEvent(QMouseEvent* me)
{
	if (m_handle != Handle::None)
	{
		dragHandle(position(me));
		return;
	}
	ClipView::mouseMoveEvent(me);
}




void SampleClipView::wheelEvent(QWheelEvent* we)
{
	const auto handle = handleAt(we->position().toPoint());
	const int delta = we->angleDelta().y();
	if (handle == Handle::None || delta == 0)
	{
		ClipView::wheelEvent(we);
		return;
	}
	m_clip->addJournalCheckPoint();
	const auto fades = m_clip->effectiveFades();
	const float curve = wheeledFadeCurve(handle == Handle::FadeIn ? fades.inCurve : fades.outCurve, delta);
	setCurve(handle, curve);
	QToolTip::showText(mapToGlobal(we->position().toPoint()), tr("Curve: %1").arg(static_cast<double>(curve)), this);
	we->accept();
}




void SampleClipView::clipWasSplit(Clip* rightPart)
{
	const auto right = dynamic_cast<SampleClip*>(rightPart);
	if (!right) { return; }
	// the fade in stays with the left part, the fade out with the right
	auto rightFades = right->manualFades();
	rightFades.in = 0;
	right->setManualFades(rightFades);
	auto leftFades = m_clip->manualFades();
	leftFades.out = 0;
	m_clip->setManualFades(leftFades);
}




void SampleClipView::reverseSample()
{
	m_clip->m_sample.setReversed(!m_clip->m_sample.reversed());
	m_clip->setStartTimeOffset(m_clip->length() - m_clip->startTimeOffset() - m_clip->sampleLength());
	Engine::getSong()->setModified();
	update();
}



void SampleClipView::setAutomationGhost()
{
	auto aEditor = gui::getGUI()->automationEditor();
	aEditor->setGhostSample(m_clip);
	aEditor->parentWidget()->show();
	aEditor->show();
	aEditor->setFocus();
}

} // namespace lmms::gui
