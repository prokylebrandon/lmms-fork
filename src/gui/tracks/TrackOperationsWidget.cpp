/*
 * TrackOperationsWidget.cpp - implementation of TrackOperationsWidget class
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

#include "TrackOperationsWidget.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QRegularExpression>
#include <memory>

#include "AudioEngine.h"
#include "Mixer.h"
#include "ClipRender.h"
#include "Engine.h"
#include "OutputSettings.h"
#include "RenderManager.h"
#include "SampleClip.h"
#include "SampleTrack.h"
#include "Song.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>

#include "AutomatableButton.h"
#include "AutomationClip.h"
#include "AutomationTrackView.h"
#include "ColorChooser.h"
#include "ConfigManager.h"
#include "embed.h"
#include "Engine.h"
#include "InstrumentTrackView.h"
#include "Instrument.h"
#include "InstrumentTrack.h"
#include "lmms_math.h"
#include "KeyboardShortcuts.h"
#include "Song.h"
#include "StringPairDrag.h"
#include "Track.h"
#include "TrackContainerView.h"
#include "TrackGrip.h"
#include "TrackView.h"

namespace lmms::gui
{

TrackOperationsWidget::TrackOperationsWidget(TrackView* parent)
	: QWidget(parent)
	, m_trackView(parent)
{
	setToolTip(tr("Press <%1> while clicking on move-grip "
				"to begin a new drag'n'drop action." ).arg(UI_CTRL_KEY) );

	auto toMenu = new QMenu(this);
	connect( toMenu, SIGNAL(aboutToShow()), this, SLOT(updateMenu()));


	setObjectName( "automationEnabled" );

	auto layout = new QHBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	layout->setAlignment(Qt::AlignTop);

	m_trackGrip = new TrackGrip(m_trackView, this);
	layout->addWidget(m_trackGrip);

	// This widget holds the gear icon and the mute and solo
	// buttons in a layout.
	auto operationsWidget = new QWidget(this);
	auto operationsLayout = new QHBoxLayout(operationsWidget);
	operationsLayout->setContentsMargins(2, 6, 0, 6);
	operationsLayout->setSpacing(2);

	m_trackOps = new QPushButton(operationsWidget);
	m_trackOps->setFocusPolicy( Qt::NoFocus );
	m_trackOps->setMenu( toMenu );
	m_trackOps->setToolTip(tr("Actions"));
	m_trackOps->setCursor(Qt::PointingHandCursor);

	m_muteBtn = new AutomatableButton(operationsWidget, tr("Mute"));
	m_muteBtn->setCheckable(true);
	m_muteBtn->setToolTip(tr("Mute"));
	m_muteBtn->setObjectName("btn-mute");
	m_soloBtn = new AutomatableButton(operationsWidget, tr("Solo"));
	m_soloBtn->setCheckable(true);
	m_soloBtn->setToolTip(tr("Solo"));
	m_soloBtn->setObjectName("btn-solo");

	operationsLayout->addWidget(m_trackOps);
	operationsLayout->addWidget(m_muteBtn);
	operationsLayout->addWidget(m_soloBtn);

	layout->addWidget(operationsWidget, 0, Qt::AlignTop | Qt::AlignLeading);

	connect( this, SIGNAL(trackRemovalScheduled(lmms::gui::TrackView*)),
			m_trackView->trackContainerView(),
				SLOT(deleteTrackView(lmms::gui::TrackView*)),
							Qt::QueuedConnection );

	connect( m_trackView->getTrack()->getMutedModel(), SIGNAL(dataChanged()),
			this, SLOT(update()));

	connect(m_trackView->getTrack(), SIGNAL(colorChanged()), this, SLOT(update()));
}


void TrackOperationsWidget::paintEvent(QPaintEvent*)
{
	QPainter p( this );

	p.fillRect(rect(), palette().brush(QPalette::Window));
}


bool TrackOperationsWidget::confirmRemoval()
{
	bool needConfirm = ConfigManager::inst()->value("ui", "trackdeletionwarning", "1").toInt();
	if (!needConfirm){ return true; }
	
	QString messageRemoveTrack = tr("After removing a track, it can not "
					"be recovered. Are you sure you want to remove track \"%1\"?")
					.arg(m_trackView->getTrack()->name());
	QString messageTitleRemoveTrack = tr("Confirm removal");
	QString askAgainText = tr("Don't ask again");
	auto askAgainCheckBox = new QCheckBox(askAgainText, nullptr);
	auto onCheckedStateChanged = [](auto state){
		// Invert button state, if it's checked we *shouldn't* ask again
		ConfigManager::inst()->setValue("ui", "trackdeletionwarning", state != Qt::Unchecked ? "0" : "1");
	};

#if (QT_VERSION >= QT_VERSION_CHECK(6, 7, 0))
	connect(askAgainCheckBox, &QCheckBox::checkStateChanged, onCheckedStateChanged);
#else
	connect(askAgainCheckBox, &QCheckBox::stateChanged, onCheckedStateChanged);
#endif

	QMessageBox mb;
	mb.setText(messageRemoveTrack);
	mb.setWindowTitle(messageTitleRemoveTrack);
	mb.setIcon(QMessageBox::Warning);
	mb.addButton(QMessageBox::Cancel);
	mb.addButton(QMessageBox::Ok);
	mb.setCheckBox(askAgainCheckBox);
	mb.setDefaultButton(QMessageBox::Cancel);

	return mb.exec() == QMessageBox::Ok;
}


void TrackOperationsWidget::cloneTrack()
{
	TrackContainerView *tcView = m_trackView->trackContainerView();

	Track *newTrack = m_trackView->getTrack()->clone();
	TrackView *newTrackView = tcView->createTrackView( newTrack );

	int index = tcView->trackViews().indexOf( m_trackView );
	int i = tcView->trackViews().size();
	while ( i != index + 1 )
	{
		tcView->moveTrackView( newTrackView, i - 1 );
		i--;
	}

	if (m_soloBtn->model()->value())
	{
		// if this track was solo, make the new track the new solo
		newTrack->toggleSolo();
	}
}


void TrackOperationsWidget::clearTrack()
{
	Track * t = m_trackView->getTrack();
	t->addJournalCheckPoint();
	t->lock();
	t->deleteClips();
	t->unlock();
}


void TrackOperationsWidget::removeTrack()
{
	if (confirmRemoval())
	{
		emit trackRemovalScheduled(m_trackView);
	}
}

void TrackOperationsWidget::selectTrackColor()
{
	const auto newColor = ColorChooser{this}
		.withPalette(ColorChooser::Palette::Track)
		->getColor(m_trackView->getTrack()->color().value_or(Qt::white));

	if (!newColor.isValid()) { return; }

	const auto track = m_trackView->getTrack();
	track->addJournalCheckPoint();
	track->setColor(newColor);
	Engine::getSong()->setModified();
}

void TrackOperationsWidget::resetTrackColor()
{
	auto track = m_trackView->getTrack();
	track->addJournalCheckPoint();
	track->setColor(std::nullopt);
	Engine::getSong()->setModified();
}

void TrackOperationsWidget::randomizeTrackColor()
{
	QColor buffer = ColorChooser::getPalette(ColorChooser::Palette::Track)[fastRand(48)];
	auto track = m_trackView->getTrack();
	track->addJournalCheckPoint();
	track->setColor(buffer);
	Engine::getSong()->setModified();
}

void TrackOperationsWidget::resetClipColors()
{
	auto track = m_trackView->getTrack();
	track->addJournalCheckPoint();
	for (auto clip : track->getClips())
	{
		clip->setColor(std::nullopt);
	}
	Engine::getSong()->setModified();
}


void TrackOperationsWidget::updateMenu()
{
	QMenu * toMenu = m_trackOps->menu();
	toMenu->clear();
	toMenu->addAction( embed::getIconPixmap( "edit_copy", 16, 16 ),
						tr( "Clone this track" ),
						this, SLOT(cloneTrack()));
	toMenu->addAction( embed::getIconPixmap( "cancel", 16, 16 ),
						tr( "Remove this track" ),
						this, SLOT(removeTrack()));

	if( ! m_trackView->trackContainerView()->fixedClips() )
	{
		toMenu->addAction( tr( "Clear this track" ), this, SLOT(clearTrack()));
	}
	if (QMenu *mixerMenu = m_trackView->createMixerMenu(tr("Channel %1: %2"), tr("Assign to new Mixer Channel")))
	{
		toMenu->addMenu(mixerMenu);
	}

	if (auto trackView = dynamic_cast<InstrumentTrackView*>(m_trackView))
	{
		toMenu->addSeparator();
		toMenu->addMenu(trackView->midiMenu());
	}
	if( dynamic_cast<AutomationTrackView *>( m_trackView ) )
	{
		toMenu->addAction( tr( "Turn all recording on" ), this, SLOT(recordingOn()));
		toMenu->addAction( tr( "Turn all recording off" ), this, SLOT(recordingOff()));
	}

	if (auto instrumentTrack = dynamic_cast<InstrumentTrack*>(m_trackView->getTrack());
		instrumentTrack && !m_trackView->trackContainerView()->fixedClips()
		&& instrumentTrack->instrument() && instrumentTrack->instrument()->clipWaveform())
	{
		toMenu->addSeparator();
		auto waveformAction = toMenu->addAction(tr("Show audio waveform on clips"));
		waveformAction->setCheckable(true);
		waveformAction->setChecked(instrumentTrack->showsClipWaveform());
		connect(waveformAction, &QAction::toggled, this, [instrumentTrack](bool on)
		{
			instrumentTrack->addJournalCheckPoint();
			instrumentTrack->setShowClipWaveform(on);
			Engine::getSong()->setModified();
		});
	}

	if (auto sampleTrack = dynamic_cast<SampleTrack*>(m_trackView->getTrack());
		sampleTrack && !m_trackView->trackContainerView()->fixedClips())
	{
		toMenu->addSeparator();
		auto crossfadeAction = toMenu->addAction(tr("Crossfade overlapping clips automatically"));
		crossfadeAction->setCheckable(true);
		crossfadeAction->setChecked(sampleTrack->autoCrossfade());
		connect(crossfadeAction, &QAction::toggled, this, [this, sampleTrack](bool on)
		{
			sampleTrack->addJournalCheckPoint();
			sampleTrack->setAutoCrossfade(on);
			Engine::getSong()->setModified();
			m_trackView->update();
		});
	}

	if (const auto type = m_trackView->getTrack()->type(); type == Track::Type::Instrument || type == Track::Type::Sample)
	{
		QMenu* freezeMenu = toMenu->addMenu(tr("Freeze / Bounce"));
		freezeMenu->addAction(tr("Bounce to sample track"), this, SLOT(bounceTrack()));
	}

	toMenu->addSeparator();

	QMenu* colorMenu = toMenu->addMenu(tr("Track color"));
	colorMenu->setIcon(embed::getIconPixmap("colorize"));
	colorMenu->addAction(tr("Change"), this, SLOT(selectTrackColor()));
	colorMenu->addAction(tr("Reset"), this, SLOT(resetTrackColor()));
	colorMenu->addAction(tr("Pick random"), this, SLOT(randomizeTrackColor()));
	colorMenu->addSeparator();
	colorMenu->addAction(tr("Reset clip colors"), this, SLOT(resetClipColors()));
}


void TrackOperationsWidget::bounceTrack()
{
	auto song = Engine::getSong();
	auto track = m_trackView->getTrack();

	if (song->isExporting()) { return; }

	if (track->isMuted())
	{
		QMessageBox::information(this, tr("Bounce to sample track"), tr("Unmute the track before bouncing it."));
		return;
	}

	const QString projectFile = song->projectFileName();
	if (projectFile.isEmpty())
	{
		QMessageBox::information(this, tr("Bounce to sample track"),
			tr("Save the project first. Bounced audio is stored in a \"bounces\" folder next to the project file."));
		return;
	}

	const QString bounceDir = QFileInfo{projectFile}.absolutePath() + QStringLiteral("/bounces");
	if (!QDir().mkpath(bounceDir))
	{
		QMessageBox::warning(this, tr("Bounce to sample track"), tr("Could not create the folder %1.").arg(bounceDir));
		return;
	}

	const QString trackName = track->name();
	auto baseName = trackName;
	baseName.remove(QRegularExpression{QStringLiteral("[^A-Za-z0-9_\\- ]")});
	if (baseName.isEmpty()) { baseName = QStringLiteral("track"); }

	QString path;
	for (int i = 1;; ++i)
	{
		path = QStringLiteral("%1/%2_bounce%3.wav").arg(bounceDir, baseName).arg(i);
		if (!QFile::exists(path)) { break; }
	}

	song->setExportLoop(false);
	song->setRenderBetweenMarkers(false);
	song->setExportTail(true);
	song->setLoopRenderCount(1);

	const auto settings = OutputSettings(Engine::audioEngine()->outputSampleRate(), static_cast<bitrate_t>(0),
		OutputSettings::BitDepth::Depth32Bit);

	auto renderManager = new RenderManager(settings, ProjectRenderer::ExportFileFormat::Wave, path);

	// The bounce plays through Master again, so record before Master's effects and fader
	auto capture = std::make_shared<RenderCapture>(RenderCapture::InputOf{Engine::mixer()->mixerChannel(0)});
	Engine::audioEngine()->setRenderCapture(capture.get());
	renderManager->setSource(capture.get());

	auto progress = new QProgressDialog(tr("Bouncing \"%1\"...").arg(trackName), tr("Cancel"), 0, 100, nullptr);
	progress->setWindowTitle(tr("Bounce to sample track"));
	progress->setWindowModality(Qt::ApplicationModal);
	progress->setMinimumDuration(0);
	progress->setAutoClose(false);
	progress->setAutoReset(false);

	// Only true when the render finished without errors. It is checked once the RenderManager is gone,
	// because the wav file is complete only after its file device has been closed.
	auto succeeded = std::make_shared<bool>(false);

	connect(renderManager, &RenderManager::progressChanged, progress, &QProgressDialog::setValue);
	connect(progress, &QProgressDialog::canceled, renderManager, [renderManager, progress]()
	{
		renderManager->abortProcessing();
		progress->deleteLater();
		renderManager->deleteLater();
	});
	connect(renderManager, &RenderManager::finished, renderManager, [renderManager, progress, succeeded]()
	{
		*succeeded = !renderManager->failed();
		progress->deleteLater();
		renderManager->deleteLater();
	});
	connect(renderManager, &QObject::destroyed,
		[path, trackName, succeeded, capture, bouncedTrack = QPointer<Track>(track)]()
	{
		{
			const auto guard = Engine::audioEngine()->requestChangesGuard();
			Engine::audioEngine()->setRenderCapture(nullptr);
		}
		if (*succeeded && QFileInfo::exists(path))
		{
			auto sampleTrack = Track::create(Track::Type::Sample, Engine::getSong());
			sampleTrack->setName(TrackOperationsWidget::tr("%1 (bounce)").arg(trackName));
			if (auto clip = dynamic_cast<SampleClip*>(sampleTrack->createClip(TimePos(0))))
			{
				clip->setSampleFile(path);
			}
			// The bounce now carries the sound, so silence the source (also stops the instrument from using CPU)
			if (bouncedTrack) { bouncedTrack->setMuted(true); }
			Engine::getSong()->setModified();
		}
		else
		{
			QFile::remove(path);
		}
	});

	progress->show();
	renderManager->renderTrack(track);
}


void TrackOperationsWidget::toggleRecording( bool on )
{
	auto atv = dynamic_cast<AutomationTrackView*>(m_trackView);
	if( atv )
	{
		for( Clip * clip : atv->getTrack()->getClips() )
		{
			auto ap = dynamic_cast<AutomationClip*>(clip);
			if( ap ) { ap->setRecording( on ); }
		}
		atv->update();
	}
}


void TrackOperationsWidget::recordingOn()
{
	toggleRecording( true );
}


void TrackOperationsWidget::recordingOff()
{
	toggleRecording( false );
}


} // namespace lmms::gui
