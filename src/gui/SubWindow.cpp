/*
 * SubWindow.cpp - Implementation of QMdiSubWindow that correctly tracks
 *   the geometry that windows should be restored to.
 *   Workaround for https://bugreports.qt.io/browse/QTBUG-256
 *   This implementation adds a custom themed title bar to
 *   the subwindow.
 *
 * Copyright (c) 2015 Colin Wallace <wallace.colin.a@gmail.com>
 * Copyright (c) 2016 Steffen Baranowsky <baramgb@freenet.de>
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

#include "SubWindow.h"

#include <algorithm>

#include <limits>
#include <QScreen>
#include <QList>
#include <QCursor>
#include <QGraphicsDropShadowEffect>
#include <QGuiApplication>
#include <QLabel>
#include <QLayout>
#include <QMdiArea>
#include <QMetaMethod>
#include <QMoveEvent>
#include <QPainter>
#include <QPushButton>
#include <QStyleOption>
#include <QStyleOptionTitleBar>
#include <QTimer>
#include <QWindow>

#include "ConfigManager.h"
#include "embed.h"

namespace lmms::gui
{


namespace
{

//! Draws the glyph for the title bar's minimize button, so it doesn't depend on a theme image.
QIcon makeMinimizeIcon(const QSize& size)
{
	QPixmap pixmap(size);
	pixmap.fill(Qt::transparent);

	QPainter p(&pixmap);
	const QRect bar(size.width() / 4, size.height() * 2 / 3, size.width() / 2, 2);
	p.fillRect(bar.translated(1, 1), Qt::black);
	p.fillRect(bar, Qt::white);
	p.end();

	return QIcon(pixmap);
}

} // namespace


SubWindow::SubWindow(QWidget* parent, Qt::WindowFlags windowFlags)
	: QMdiSubWindow{parent, windowFlags}
	, m_buttonSize{17, 17}
	, m_titleBarHeight{titleBarHeight()}
	, m_hasFocus{false}
	, m_isDetachable{true}
{
	// initialize the tracked geometry to whatever Qt thinks the normal geometry currently is.
	// this should always work, since QMdiSubWindows will not start as maximized
	m_trackedNormalGeom = normalGeometry();

	// inits the colors
	m_activeColor = Qt::SolidPattern;
	m_textShadowColor = Qt::black;
	m_borderColor = Qt::black;

	// close, maximize, restore, and detach buttons
	auto createButton = [this](std::string_view iconName, const QString& tooltip) -> QPushButton* {
		auto button = new QPushButton{embed::getIconPixmap(iconName), QString{}, this};
		button->resize(m_buttonSize);
		button->setFocusPolicy(Qt::NoFocus);
		button->setCursor(Qt::ArrowCursor);
		button->setAttribute(Qt::WA_NoMousePropagation);
		button->setToolTip(tooltip);
		return button;
	};
	m_closeBtn = createButton("close", tr("Close"));
	connect(m_closeBtn, &QPushButton::clicked, this, &QWidget::close);

	m_maximizeBtn = createButton("maximize", tr("Maximize"));
	connect(m_maximizeBtn, &QPushButton::clicked, this, &QWidget::showMaximized);

	// minimize button (reuses the restore image, then replaces the glyph)
	m_minimizeBtn = createButton("restore", tr("Minimize"));
	m_minimizeBtn->setIcon(makeMinimizeIcon(m_buttonSize));
	connect(m_minimizeBtn, &QPushButton::clicked, this, &QWidget::showMinimized);

	m_restoreBtn = createButton("restore", tr("Restore"));
	connect(m_restoreBtn, &QPushButton::clicked, this, &QWidget::showNormal);

	m_detachBtn = createButton("detach", tr("Detach"));
	connect(m_detachBtn, &QPushButton::clicked, this, &SubWindow::detach);

	// QLabel for the window title and the shadow effect
	m_shadow = new QGraphicsDropShadowEffect();
	m_shadow->setColor( m_textShadowColor );
	m_shadow->setXOffset( 1 );
	m_shadow->setYOffset( 1 );

	m_windowTitle = new QLabel( this );
	m_windowTitle->setFocusPolicy( Qt::NoFocus );
	m_windowTitle->setAttribute( Qt::WA_TransparentForMouseEvents, true );
	m_windowTitle->setGraphicsEffect( m_shadow );

	layout()->setSizeConstraint(QLayout::SetMinAndMaxSize);

	// Disable the minimize button and make sure that the custom window hint is set
	setWindowFlags((this->windowFlags() & ~Qt::WindowMinimizeButtonHint) | Qt::CustomizeWindowHint);

	connect(mdiArea(), &QMdiArea::subWindowActivated, this, &SubWindow::focusChanged);

	// See checkResizeCursorStuck()'s comment for why this exists and why it
	// is a poll rather than an event hook. Runs for every SubWindow, not
	// just ones that happen to host a native child, so it also covers any
	// future instrument editor embedded the same way.
	m_resizeCursorTimer = new QTimer(this);
	m_resizeCursorTimer->setInterval(150);
	connect(m_resizeCursorTimer, &QTimer::timeout, this, &SubWindow::checkResizeCursorStuck);
	m_resizeCursorTimer->start();
}




void SubWindow::paintEvent( QPaintEvent * )
{
	// Don't paint any of the other stuff if the sub window is maximized
	// so that only its child content is painted.
	if (isMaximized()) { return; }

	QPainter p( this );
	QRect rect( 0, 0, width(), m_titleBarHeight );

	const bool isActive = windowState() & Qt::WindowActive;

	// The inactive case used to fill with p.pen().brush() -- not a real
	// color, just whatever brush a freshly-constructed QPainter's default
	// pen happens to carry (implementation-defined, and in practice whatever
	// paint state was last left on the device). That produced the
	// intermittent thin vertical-line artifacts on inactive subwindows:
	// visually different every time depending on prior paint state, rather
	// than a stable fill. Qt::WindowText/Inactive-adjacent chrome
	// conventionally falls back to the widget's own palette when no custom
	// brush is set, same as the active case already does deliberately via
	// activeColor() -- so mirror that instead of leaving the fill
	// undefined.
	p.fillRect( rect, isActive ? activeColor() : palette().window() );

	// window border
	p.setPen( borderColor() );

	// bottom, left, and right lines
	p.drawLine( 0, height() - 1, width(), height() - 1 );
	p.drawLine( 0, m_titleBarHeight, 0, height() - 1 );
	p.drawLine( width() - 1, m_titleBarHeight, width() - 1, height() - 1 );

	// window icon
	if( widget() )
	{
		QPixmap winicon( widget()->windowIcon().pixmap( m_buttonSize ) );
		p.drawPixmap( 3, 3, m_buttonSize.width(), m_buttonSize.height(), winicon );
	}
}




void SubWindow::changeEvent( QEvent *event )
{
	QMdiSubWindow::changeEvent( event );

	if (event->type() == QEvent::WindowStateChange)
{
// QWidget::showMinimized() sets the minimized state and then calls setVisible(true). Remember that, so
// setVisible() can tell it apart from a request to show the window and doesn't undo the minimize.
const auto oldState = static_cast<QWindowStateChangeEvent*>(event)->oldState();
if (isMinimized() && !(oldState & Qt::WindowMinimized))
{
m_minimizeInProgress = true;
QTimer::singleShot(0, this, [this] { m_minimizeInProgress = false; });
}
}

if( event->type() == QEvent::WindowTitleChange )
	{
		adjustTitleBar();
	}
}




void SubWindow::setVisible(bool visible)
{
	// QWidget::showMinimized() ends up here too (see changeEvent()); the restore below must not undo it.
const bool minimizing = m_minimizeInProgress;
m_minimizeInProgress = false;

// Restore a minimized window: Qt's show() is a no-op on an already visible minimized window, so a
	// minimized editor (e.g. the piano roll) would otherwise never come back when something asks for it.
	if (visible && !minimizing)
	{
		if (isDetached())
		{
			auto* w = widget();
			if (w->isMinimized())
			{
				w->setWindowState((w->windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
				w->raise();
				w->activateWindow();
			}
		}
		else if (isMinimized())
		{
			showNormal();
			return;
		}
	}

	const bool firstShow = visible && !m_shownBefore;
	if (firstShow) { placeNewWindow(); }

	if (isDetached() || visible)
	{
		// When detached, top-level window is the child widget itself. (This is janky and is best changed at some point.)
		// For that reason we forward show/hide to the child widget, and don't touch the hidden attached window frame.
		widget()->setVisible(visible);
	}
	if (!isDetached())
	{
		// When attached, visibility of the actual window is controlled by SubWindow.
		// Nevertheless, the subwindow contents still need to be visible, which is addressed above.
		QMdiSubWindow::setVisible(visible);
	}
	if (firstShow) { m_shownBefore = true; }

// Opening a window brings it to the front, whether it was hidden, minimized or already shown behind other
// windows. The show that follows showMinimized() is not an open request, so it is skipped.
if (visible && !minimizing)
{
if (isDetached())
{
widget()->raise();
widget()->activateWindow();
}
else
{
raise();
if (auto* area = mdiArea()) { area->setActiveSubWindow(this); }
}
	}
}




void SubWindow::showEvent(QShowEvent* e)
{
	if (ConfigManager::inst()->value("ui", "detachbehavior", "show") == "detached") { detach(); }
	if (isDetached())
	{
		widget()->setWindowState((widget()->windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
	}
}




QSize SubWindow::preferredSize() const
{
	const auto decoration = QSize{2 * frameWidth(), titleBarHeight() + frameWidth()};
	const auto w = widget();
	if (w->minimumSize() == w->maximumSize()) { return w->minimumSize() + decoration; }

	auto content = (size() - decoration).expandedTo(w->sizeHint()).expandedTo(w->minimumSizeHint());
	content = content.expandedTo(QSize{480, 320});
	return content.boundedTo(w->maximumSize()).expandedTo(w->minimumSize()) + decoration;
}




namespace {

//! The position in @a area where a window of @a size overlaps @a taken least
QPoint findFreeSpot(const QSize& size, const QRect& area, const QList<QRect>& taken)
{
	constexpr auto Step = 40;
	const int maxX = std::max(0, area.width() - size.width());
	const int maxY = std::max(0, area.height() - size.height());
	const auto windowArea = static_cast<qint64>(size.width()) * size.height();

	auto best = area.topLeft();
	qint64 bestCovered = std::numeric_limits<qint64>::max();
	int bestDistance = -1;
	for (int y = 0; y < maxY + Step; y += Step)
	{
		for (int x = 0; x < maxX + Step; x += Step)
		{
			const auto spot = QRect{area.topLeft() + QPoint{std::min(x, maxX), std::min(y, maxY)}, size};
			qint64 covered = 0;
			int distance = std::numeric_limits<int>::max();
			for (const auto& other : taken)
			{
				const auto overlap = spot.intersected(other);
				covered += static_cast<qint64>(std::max(0, overlap.width())) * std::max(0, overlap.height());
				// never stack one title bar on another
				if ((spot.topLeft() - other.topLeft()).manhattanLength() < Step) { covered += windowArea; }
				distance = std::min(distance, (spot.center() - other.center()).manhattanLength());
			}
			// where every spot is equally covered, as over a maximized editor, spread away from the others
			if (covered < bestCovered || (covered == bestCovered && distance > bestDistance))
			{
				best = spot.topLeft();
				bestCovered = covered;
				bestDistance = distance;
			}
		}
	}
	return best;
}

} // namespace




void SubWindow::placeNewWindow()
{
	if (!widget() || !mdiArea()) { return; }

	const bool detached = isDetached();
	// before the main window is up, its workspace has no real size to place anything in
	if (!detached && (m_geometryRestored || !mdiArea()->isVisible())) { return; }

	QList<QRect> taken;
	for (auto other : mdiArea()->subWindowList())
	{
		auto window = qobject_cast<SubWindow*>(other);
		if (!window || window == this || !window->widget() || window->isDetached() != detached) { continue; }
		const QWidget* shownWidget = detached ? window->widget() : static_cast<QWidget*>(window);
		if (!shownWidget->isVisible() || shownWidget->isMinimized()) { continue; }
		taken << (detached ? shownWidget->frameGeometry() : shownWidget->geometry());
	}

	const auto decoration = QSize{2 * frameWidth(), titleBarHeight() + frameWidth()};
	if (detached)
	{
		// leave room for the system's own title bar and borders
		const auto systemFrame = QSize{16, 40};
		const auto area = mdiArea()->screen()->availableGeometry();
		widget()->resize((preferredSize() - decoration).boundedTo(area.size() - systemFrame));
		widget()->move(findFreeSpot(widget()->size() + systemFrame, area, taken));
	}
	else
	{
		const auto area = mdiArea()->viewport()->rect();
		resize(preferredSize().boundedTo(area.size()));
		move(findFreeSpot(size(), area, taken));
	}
}




bool SubWindow::isDetachable() const
{
	return m_isDetachable;
}




void SubWindow::setDetachable(bool on)
{
	m_isDetachable = on;
}




bool SubWindow::isDetached() const
{
	return widget()->windowFlags().testFlag(Qt::Window);
}




void SubWindow::setDetached(bool on)
{
	if (on) { detach(); }
	else { attach(); }
}




void SubWindow::elideText( QLabel *label, QString text )
{
	QFontMetrics metrix( label->font() );
	int width = label->width() - 2;
	QString clippedText = metrix.elidedText( text, Qt::ElideRight, width );
	label->setText( clippedText );
}




/**
 * @brief SubWindow::getTrueNormalGeometry
 * 
 *  same as QWidet::normalGeometry, but works properly under X11
 *  see https://bugreports.qt.io/browse/QTBUG-256
 */
QRect SubWindow::getTrueNormalGeometry() const
{
	return m_trackedNormalGeom;
}




QBrush SubWindow::activeColor() const
{
	return m_activeColor;
}




QColor SubWindow::textShadowColor() const
{
	return m_textShadowColor;
}




QColor SubWindow::borderColor() const
{
	return m_borderColor;
}




void SubWindow::setActiveColor( const QBrush & b )
{
	m_activeColor = b;
}




void SubWindow::setTextShadowColor( const QColor & c )
{
	m_textShadowColor = c;
}




void SubWindow::setBorderColor( const QColor &c )
{
	m_borderColor = c;
}




void SubWindow::detach()
{
	if (!isDetachable() || isDetached()) { return; }

	const auto pos = mapToGlobal(widget()->pos());
	const bool shown = isVisible();

	auto flags = windowFlags();
	flags |= Qt::Window;
	flags &= ~Qt::SubWindow;
	flags |= Qt::WindowTitleHint | Qt::WindowMinimizeButtonHint | Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint;
	flags &= ~Qt::MSWindowsFixedSizeDialogHint;

	hide();
	widget()->setWindowFlags(flags);

	if (shown) { widget()->show(); }

	widget()->move(pos);
	// detached as it first appears: the position it had inside the main window means nothing yet
	if (shown && !m_shownBefore) { placeNewWindow(); }
}

void SubWindow::attach()
{
	if (!isDetached()) { return; }

	const bool shown = widget()->isVisible();

	auto frame = widget()->geometry();
	frame.moveTo(mdiArea()->mapFromGlobal(frame.topLeft()));
	frame += decorationMargins();

	// Make sure the window fully fits on screen
	frame.setSize({
		std::min(frame.width(), mdiArea()->width()),
		std::min(frame.height(), mdiArea()->height())
	});

	frame.moveTo(
		std::clamp(frame.left(), 0, mdiArea()->rect().width() - frame.width()),
		std::clamp(frame.top(), 0, mdiArea()->rect().height() - frame.height())
	);

	auto flags = windowFlags();
	flags &= ~Qt::Window;
	flags |= Qt::SubWindow;
	flags &= ~Qt::WindowMinimizeButtonHint;
	widget()->setWindowFlags(flags);

	if (shown)
	{
		widget()->show();
		show();
	}

	if (QGuiApplication::platformName() == "wayland")
	{
		// Workaround for wayland reporting position as 0-0
		// See https://doc.qt.io/qt-6.9/application-windows.html#wayland-peculiarities
		resize(frame.size());
	}
	else
	{
		setGeometry(frame);
	}
}



int SubWindow::titleBarHeight() const
{
	QStyleOptionTitleBar so;
	so.titleBarState = Qt::WindowActive; // kThemeStateActiv
	so.titleBarFlags = Qt::Window;
	return style()->pixelMetric(QStyle::PM_TitleBarHeight, &so, this);
}




int SubWindow::frameWidth() const
{
	QStyleOptionFrame so;
	return style()->pixelMetric(QStyle::PM_MdiSubWindowFrameWidth, &so, this);
}




QMargins SubWindow::decorationMargins() const
{
	return {
		frameWidth(),     // left
		titleBarHeight(), // top
		frameWidth(),     // right
		frameWidth()      // bottom
	};
}




void SubWindow::updateTitleBar()
{
	adjustTitleBar();
}


void SubWindow::moveEvent( QMoveEvent * event )
{
	QMdiSubWindow::moveEvent( event );
	// if the window was moved and ISN'T minimized/maximized/fullscreen,
	// then save the current position
	if( !isMaximized() && !isMinimized() && !isFullScreen() )
	{
		m_trackedNormalGeom.moveTopLeft( event->pos() );
	}
}




void SubWindow::adjustTitleBar()
{
	// Don't show the title or any button if the sub window is maximized. Otherwise they
	// might show up behind the actual maximized content of the child widget.
	if (isMaximized())
	{
		m_closeBtn->hide();
		m_maximizeBtn->hide();
		m_restoreBtn->hide();
		m_windowTitle->hide();
		m_minimizeBtn->hide();

		return;
	}

	// The sub window is not maximized, i.e. the title must be shown
	// as well as some buttons.

	// Title adjustments
	m_windowTitle->show();

	// button adjustments
	m_maximizeBtn->hide();
	m_restoreBtn->hide();
	m_detachBtn->hide();
	m_minimizeBtn->hide();
	m_closeBtn->show();

	const int rightSpace = 3;
	const int buttonGap = 1;
	const int menuButtonSpace = 24;

	auto buttonPos = QPoint{width() - rightSpace - m_buttonSize.width(), 3};
	const auto buttonStep = QPoint{m_buttonSize.width() + buttonGap, 0};

	// the buttonBarWidth depends on the number of buttons.
	// we need it to calculate the width of window title label
	int buttonBarWidth = rightSpace + m_buttonSize.width();

	// set the buttons on their positions.
	// the close button is always needed and on the rightButtonPos
	m_closeBtn->move(buttonPos);
	buttonPos -= buttonStep;

	// here we ask: is the Subwindow maximizable and
	// then we set the buttons and show them if needed
	if( windowFlags() & Qt::WindowMaximizeButtonHint )
	{
		buttonBarWidth = buttonBarWidth + m_buttonSize.width() + buttonGap;
		m_maximizeBtn->move(buttonPos);
		m_restoreBtn->move(buttonPos);
		if (!isMaximized())
		{
			m_maximizeBtn->show();
			buttonPos -= buttonStep;
		}
	}

	// minimize button, to the left of the maximize button. While the window is
	// minimized, the restore button below takes its place.
	if (!isMinimized())
	{
		m_minimizeBtn->move(buttonPos);
		m_minimizeBtn->show();
		buttonPos -= buttonStep;
		buttonBarWidth = buttonBarWidth + m_buttonSize.width() + buttonGap;
	}

	// we're keeping the restore button around if we open projects
	// from older versions that have saved minimized windows
	if (isMinimized())
	{
		m_restoreBtn->move(buttonPos);
		m_restoreBtn->show();
		buttonPos -= buttonStep;
	}

	if (isDetachable())
	{
		m_detachBtn->move(buttonPos);
		m_detachBtn->show();
		buttonBarWidth = buttonBarWidth + m_buttonSize.width() + buttonGap;
	}

	if( widget() )
	{
		// title QLabel adjustments
		m_windowTitle->setAlignment( Qt::AlignHCenter );
		m_windowTitle->setFixedWidth( widget()->width() - ( menuButtonSpace + buttonBarWidth ) );
		m_windowTitle->move( menuButtonSpace,
			( m_titleBarHeight / 2 ) - ( m_windowTitle->sizeHint().height() / 2 ) - 1 );

		// if minimized we can't use widget()->width(). We have to hard code the width,
		// as the width of all minimized windows is the same.
		if( isMinimized() )
		{
			m_windowTitle->setFixedWidth( 120 );
		}

		// truncate the label string if the window is to small. Adds "..."
		elideText( m_windowTitle, widget()->windowTitle() );
		m_windowTitle->setTextInteractionFlags( Qt::NoTextInteraction );
		m_windowTitle->adjustSize();
	}
}



void SubWindow::focusChanged( QMdiSubWindow *subWindow )
{
	if( m_hasFocus && subWindow != this )
	{
		m_hasFocus = false;
		emit focusLost();
	}
	else if( subWindow == this )
	{
		m_hasFocus = true;
	}
}




void SubWindow::resizeEvent( QResizeEvent * event )
{
	// When the parent QMdiArea gets resized, maximized subwindows also gets resized, if any.
	// In that case, we should call QMdiSubWindow::resizeEvent first
	// to ensure we get the correct window state.
	QMdiSubWindow::resizeEvent( event );
	adjustTitleBar();

	// if the window was resized and ISN'T minimized/maximized/fullscreen,
	// then save the current size
	if( !isMaximized() && !isMinimized() && !isFullScreen() )
	{
		m_trackedNormalGeom.setSize( event->size() );
	}
}




bool SubWindow::eventFilter(QObject* obj, QEvent* event)
{
	if (obj != static_cast<QObject*>(widget()))
	{
		return QMdiSubWindow::eventFilter(obj, event);
	}

	switch (event->type())
	{
		case QEvent::Close:
			if (isDetached())
			{
				QString detachBehavior = ConfigManager::inst()->value("ui", "detachbehavior", "show");
				if (detachBehavior == "show")
				{
					attach();
					event->ignore();
					return true;
				}
				else if (detachBehavior == "hide")
				{
					attach();
					hide();
					event->ignore();
					return QMdiSubWindow::eventFilter(obj, event);
				}
				else if (detachBehavior == "detached")
				{
					event->accept();
					return QMdiSubWindow::eventFilter(obj, event);
				}
			}
			else
			{
				hide();
			}
			return QMdiSubWindow::eventFilter(obj, event);
			
		case QEvent::WindowStateChange:
			// A detached window is a real top-level window whose native frame minimizes and restores it.
			// QMdiSubWindow's filter would mirror that onto the hidden attached frame by calling showMinimized()
			// on it. That shows this SubWindow, and showEvent() then undoes the minimize, so the window only flickers.
			if (isDetached()) { return false; }
			return QMdiSubWindow::eventFilter(obj, event);

		case QEvent::Hide:
			layout()->setSizeConstraint(QLayout::SetNoConstraint);
			return QMdiSubWindow::eventFilter(obj, event);

		case QEvent::Show:
			layout()->setSizeConstraint(QLayout::SetMinAndMaxSize);
			return QMdiSubWindow::eventFilter(obj, event);

		default:
			return QMdiSubWindow::eventFilter(obj, event);
	}
}


void SubWindow::checkResizeCursorStuck()
{
	// Nothing to fix while maximized: there is no resize margin to hover,
	// and isMaximized()/isMinimized() paths elsewhere in this class already
	// treat this state specially (see paintEvent(), adjustTitleBar()).
	if (isMaximized() || isMinimized())
	{
		return;
	}

	// Never touch the cursor mid-drag. During an active resize (or move),
	// the pointer legitimately ends up far from the original edge while a
	// mouse button stays held, and Qt keeps the resize cursor for the whole
	// gesture on purpose -- clearing it here would fight that, not fix
	// anything.
	if (QGuiApplication::mouseButtons() != Qt::NoButton)
	{
		return;
	}

	// Only a resize cursor can be "stuck" in the sense this works around;
	// leave anything else (including a cursor a child widget set on
	// purpose) alone.
	static const Qt::CursorShape resizeShapes[] = {
		Qt::SizeVerCursor, Qt::SizeHorCursor, Qt::SizeFDiagCursor, Qt::SizeBDiagCursor
	};
	if (std::find(std::begin(resizeShapes), std::end(resizeShapes), cursor().shape())
		== std::end(resizeShapes))
	{
		return;
	}

	// Qt's own QMdiSubWindow resize-cursor tracking only updates while mouse
	// moves keep arriving for this window. A plugin editor embedded as a
	// real native child HWND right beneath the title bar (see
	// PrestigeView::openEditorWindow()'s WA_NativeWindow host widget) can
	// take over input the moment the pointer crosses onto it, so Qt never
	// sees the move that would have told it the pointer left the margin,
	// and the resize cursor it set there freezes. An earlier fix tried to
	// catch that transition with an event filter on the native child
	// itself (QEvent::Enter -> unsetCursor()) but did not hold up in
	// testing -- most likely because reliable event delivery for that kind
	// of native, WA_PaintOnScreen child is exactly what is missing here, so
	// no event hook on it can be trusted. This instead depends on no event
	// from that native area at all: compare the real cursor position
	// (QCursor::pos(), which reflects the OS's own idea of where the
	// pointer is, regardless of which HWND is currently receiving input)
	// against this window's own known frame width, and clear a resize
	// cursor once the pointer is no longer near any edge.
	const QPoint local = mapFromGlobal(QCursor::pos());
	const int margin = std::max(frameWidth(), 1);
	const bool nearEdge = local.x() <= margin || local.x() >= width() - margin
		|| local.y() <= margin || local.y() >= height() - margin;

	if (!nearEdge)
	{
		unsetCursor();
	}
}


} // namespace lmms::gui