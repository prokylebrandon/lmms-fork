/*
 * AutomationClipView.h - declaration of class AutomationClipView
 *
 * Copyright (c) 2008-2010 Tobias Doerffel <tobydox/at/users.sourceforge.net>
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

#ifndef LMMS_GUI_AUTOMATION_CLIP_VIEW_H
#define LMMS_GUI_AUTOMATION_CLIP_VIEW_H

#include <QStaticText>
#include <optional>

#include "ClipView.h"

namespace lmms
{

class AutomationClip;

namespace gui
{


class AutomationClipView : public ClipView
{
	Q_OBJECT


public:
	AutomationClipView( AutomationClip * _clip, TrackView * _parent );
	~AutomationClipView() override = default;

public slots:
	/// Opens this view's clip in the global automation editor
	void openInAutomationEditor();
	void update() override;


protected slots:
	void resetName();
	void changeName();
	void disconnectObject( QAction * _a );
	void toggleRecording();
	void flipY();
	void flipX();

protected:
	void constructContextMenu( QMenu * ) override;
	void mouseDoubleClickEvent(QMouseEvent * me ) override;
	void mousePressEvent(QMouseEvent* me) override;
	void mouseMoveEvent(QMouseEvent* me) override;
	void mouseReleaseEvent(QMouseEvent* me) override;
	void contextMenuEvent(QContextMenuEvent* cme) override;
	void paintEvent( QPaintEvent * pe ) override;
	void dragEnterEvent( QDragEnterEvent * _dee ) override;
	void dropEvent( QDropEvent * _de ) override;


private:
	AutomationClip * m_clip;
	QPixmap m_paintPixmap;
	
	QStaticText m_staticTextName;

	//! @brief Preserves the auto points over different scale
	void scaleTimemapToFit( float oldMin, float oldMax );

	//! Editing points directly on the clip
	enum class Drag { None, Point, Bend };
	bool canEditPoints();
	double pixelsPerTick() const;
	QPointF toPixels(double tick, float value) const;
	double tickAt(const QPoint& pos) const;
	float valueAtHeight(const QPoint& pos) const;
	std::optional<int> pointAt(const QPoint& pos) const;
	std::optional<int> bendHandleAt(const QPoint& pos) const;
	bool lineAt(const QPoint& pos) const;
	void prepareForBending();
	void bendSegment(int startKey, float middleValue);
	void paintPoints(QPainter& p);
	Drag m_drag = Drag::None;
	int m_dragKey = 0;
	
	bool isResizableBeforeStart() override { return false; }
} ;


} // namespace gui

} // namespace lmms

#endif // LMMS_GUI_AUTOMATION_CLIP_VIEW_H
