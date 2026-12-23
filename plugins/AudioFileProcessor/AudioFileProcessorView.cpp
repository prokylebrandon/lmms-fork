/*
 * AudioFileProcessor.cpp - instrument for using audio files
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

#include "AudioFileProcessorView.h"

#include "AudioFileProcessor.h"
#include "AudioFileProcessorWaveView.h"

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>

#include <cmath>

#include "ComboBox.h"
#include "DataFile.h"
#include "FileDialog.h"
#include "FontHelper.h"
#include "PixmapButton.h"
#include "Song.h"
#include "StringPairDrag.h"
#include "Track.h"
#include "Clipboard.h"


namespace lmms
{

namespace gui
{

AudioFileProcessorView::AudioFileProcessorView(Instrument* instrument,
							QWidget* parent) :
	InstrumentViewFixedSize(instrument, parent)
{
	m_openAudioFileButton = new PixmapButton(this);
	m_openAudioFileButton->setCursor(Qt::PointingHandCursor);
	m_openAudioFileButton->move(227, 72);
	m_openAudioFileButton->setActiveGraphic(PLUGIN_NAME::getIconPixmap(
							"select_file"));
	m_openAudioFileButton->setInactiveGraphic(PLUGIN_NAME::getIconPixmap(
							"select_file"));
	connect(m_openAudioFileButton, SIGNAL(clicked()),
					this, SLOT(openAudioFile()));
	m_openAudioFileButton->setToolTip(tr("Open sample"));

	m_reverseButton = new PixmapButton(this);
	m_reverseButton->setCheckable(true);
	m_reverseButton->move(164, 105);
	m_reverseButton->setActiveGraphic(PLUGIN_NAME::getIconPixmap(
							"reverse_on"));
	m_reverseButton->setInactiveGraphic(PLUGIN_NAME::getIconPixmap(
							"reverse_off"));
	m_reverseButton->setToolTip(tr("Reverse sample"));

// loop button group

	auto m_loopOffButton = new PixmapButton(this);
	m_loopOffButton->setCheckable(true);
	m_loopOffButton->move(190, 105);
	m_loopOffButton->setActiveGraphic(PLUGIN_NAME::getIconPixmap(
							"loop_off_on"));
	m_loopOffButton->setInactiveGraphic(PLUGIN_NAME::getIconPixmap(
							"loop_off_off"));
	m_loopOffButton->setToolTip(tr("Disable loop"));

	auto m_loopOnButton = new PixmapButton(this);
	m_loopOnButton->setCheckable(true);
	m_loopOnButton->move(190, 124);
	m_loopOnButton->setActiveGraphic(PLUGIN_NAME::getIconPixmap(
							"loop_on_on"));
	m_loopOnButton->setInactiveGraphic(PLUGIN_NAME::getIconPixmap(
							"loop_on_off"));
	m_loopOnButton->setToolTip(tr("Enable loop"));

	auto m_loopPingPongButton = new PixmapButton(this);
	m_loopPingPongButton->setCheckable(true);
	m_loopPingPongButton->move(216, 124);
	m_loopPingPongButton->setActiveGraphic(PLUGIN_NAME::getIconPixmap(
							"loop_pingpong_on"));
	m_loopPingPongButton->setInactiveGraphic(PLUGIN_NAME::getIconPixmap(
							"loop_pingpong_off"));
	m_loopPingPongButton->setToolTip(tr("Enable ping-pong loop"));

	m_loopGroup = new AutomatableButtonGroup(this);
	m_loopGroup->addButton(m_loopOffButton);
	m_loopGroup->addButton(m_loopOnButton);
	m_loopGroup->addButton(m_loopPingPongButton);

	m_stutterButton = new PixmapButton(this);
	m_stutterButton->setCheckable(true);
	m_stutterButton->move(164, 124);
	m_stutterButton->setActiveGraphic(PLUGIN_NAME::getIconPixmap(
								"stutter_on"));
	m_stutterButton->setInactiveGraphic(PLUGIN_NAME::getIconPixmap(
								"stutter_off"));
	m_stutterButton->setToolTip(
		tr("Continue sample playback across notes"));

	m_ampKnob = new VolumeKnob(KnobType::Bright26, this);
	m_ampKnob->move(5, 108);
	m_ampKnob->setHintText(tr("Amplify:"), "%");

	m_startKnob = new AudioFileProcessorWaveView::knob(this);
	m_startKnob->move(50, 108);
	m_startKnob->setHintText(tr("Start point:"), "");

	m_endKnob = new AudioFileProcessorWaveView::knob(this);
	m_endKnob->move(130, 108);
	m_endKnob->setHintText(tr("End point:"), "");

	m_loopKnob = new AudioFileProcessorWaveView::knob(this);
	m_loopKnob->move(90, 108);
	m_loopKnob->setHintText(tr("Loopback point:"), "");

// interpolation selector
	m_interpBox = new ComboBox(this);
	m_interpBox->setGeometry(142, 62, 82, ComboBox::DEFAULT_HEIGHT);

	m_toolsButton = new QPushButton(tr("Tools"), this);
	m_toolsButton->setGeometry(186, 149, 56, 19);
	m_toolsButton->setStyleSheet("padding: 0px;");
	m_toolsButton->setFont(adjustedToPixelSize(font(), SMALL_FONT_SIZE));
	m_toolsButton->setCursor(Qt::PointingHandCursor);
	m_toolsButton->setToolTip(tr("Sample tools. Drag the orange squares on the waveform to fade."));
	connect(m_toolsButton, &QPushButton::clicked, this, &AudioFileProcessorView::showToolsMenu);

	m_stretchButton = new QPushButton(tr("Stretch"), this);
	m_stretchButton->setGeometry(124, 149, 58, 19);
	m_stretchButton->setStyleSheet("padding: 0px;");
	m_stretchButton->setFont(adjustedToPixelSize(font(), SMALL_FONT_SIZE));
	m_stretchButton->setCursor(Qt::PointingHandCursor);
	m_stretchButton->setToolTip(tr("Change pitch and length separately"));
	connect(m_stretchButton, &QPushButton::clicked, this, &AudioFileProcessorView::showStretchPanel);

// wavegraph
	m_waveView = 0;
	newWaveView();

	connect(castModel<AudioFileProcessor>(), SIGNAL(isPlaying(lmms::f_cnt_t)),
			m_waveView, SLOT(isPlaying(lmms::f_cnt_t)));

	qRegisterMetaType<lmms::f_cnt_t>("lmms::f_cnt_t");

	setAcceptDrops(true);
}

void AudioFileProcessorView::dragEnterEvent(QDragEnterEvent* dee)
{
	// For mimeType() and MimeType enum class
	using namespace Clipboard;

	if (dee->mimeData()->hasFormat(mimeType(MimeType::StringPair)))
	{
		QString txt = dee->mimeData()->data(
						mimeType(MimeType::StringPair));
		if (txt.section(':', 0, 0) == QString("clip_%1").arg(
							static_cast<int>(Track::Type::Sample)))
		{
			dee->acceptProposedAction();
		}
		else if (txt.section(':', 0, 0) == "samplefile")
		{
			dee->acceptProposedAction();
		}
		else
		{
			dee->ignore();
		}
	}
	else
	{
		dee->ignore();
	}
}

void AudioFileProcessorView::newWaveView()
{
	if (m_waveView)
	{
		delete m_waveView;
		m_waveView = 0;
	}
	m_waveView = new AudioFileProcessorWaveView(this, 245, 75, &castModel<AudioFileProcessor>()->sample(),
		dynamic_cast<AudioFileProcessorWaveView::knob*>(m_startKnob),
		dynamic_cast<AudioFileProcessorWaveView::knob*>(m_endKnob),
		dynamic_cast<AudioFileProcessorWaveView::knob*>(m_loopKnob));
	m_waveView->move(2, 172);
	
	m_waveView->show();
}

void AudioFileProcessorView::dropEvent(QDropEvent* de)
{
	const auto type = StringPairDrag::decodeKey(de);
	const auto value = StringPairDrag::decodeValue(de);

	if (type == "samplefile") { castModel<AudioFileProcessor>()->setAudioFile(value); }
	else if (type == QString("clip_%1").arg(static_cast<int>(Track::Type::Sample)))
	{
		DataFile dataFile(value.toUtf8());
		castModel<AudioFileProcessor>()->setAudioFile(dataFile.content().firstChild().toElement().attribute("src"));
	}
	else
	{
		de->ignore();
		return;
	}

	m_waveView->updateSampleRange();
	Engine::getSong()->setModified();
	de->accept();
}

void AudioFileProcessorView::paintEvent(QPaintEvent*)
{
	QPainter p(this);

	static auto s_artwork = PLUGIN_NAME::getIconPixmap("artwork");
	p.drawPixmap(0, 0, s_artwork);

	auto a = castModel<AudioFileProcessor>();

	QString file_name = "";

	int idx = a->sample().sampleFile().length();

	p.setFont(adjustedToPixelSize(font(), SMALL_FONT_SIZE));

	QFontMetrics fm(p.font());

	// simple algorithm for creating a text from the filename that
	// matches in the white rectangle
	while(idx > 0 &&
		fm.size(Qt::TextSingleLine, file_name + "...").width() < 210)
	{
		file_name = a->sample().sampleFile()[--idx] + file_name;
	}

	if (idx > 0)
	{
		file_name = "..." + file_name;
	}

	p.setPen(QColor(255, 255, 255));
	p.drawText(8, 99, file_name);
}

void AudioFileProcessorView::sampleUpdated()
{
	m_waveView->invalidate();
	m_waveView->updateSampleRange();
	m_waveView->update();
	update();
}

void AudioFileProcessorView::refreshWaveform()
{
	m_waveView->invalidate();
	m_waveView->update();
}

void AudioFileProcessorView::showToolsMenu()
{
	auto afp = castModel<AudioFileProcessor>();
	auto tools = afp->toolSettings();

	QMenu menu(this);
	auto normalize = menu.addAction(tr("Normalize"));
	normalize->setCheckable(true);
	normalize->setChecked(tools.normalize);
	auto removeDc = menu.addAction(tr("Remove DC offset"));
	removeDc->setCheckable(true);
	removeDc->setChecked(tools.removeDcOffset);
	auto swapStereo = menu.addAction(tr("Swap stereo"));
	swapStereo->setCheckable(true);
	swapStereo->setChecked(tools.swapStereo);
	menu.addSeparator();
	auto resetFades = menu.addAction(tr("Reset fades"));

	const auto chosen = menu.exec(m_toolsButton->mapToGlobal(QPoint(0, m_toolsButton->height())));
	if (!chosen) { return; }

	if (chosen == resetFades) { afp->setFades(0.f, 0.f); }
	else
	{
		tools.normalize = normalize->isChecked();
		tools.removeDcOffset = removeDc->isChecked();
		tools.swapStereo = swapStereo->isChecked();
		afp->setToolSettings(tools);
	}
	Engine::getSong()->setModified();
}

void AudioFileProcessorView::createStretchPanel()
{
	m_stretchPanel = new QDialog(this, Qt::Tool);
	m_stretchPanel->setWindowTitle(tr("Stretch"));

	m_stretchMode = new QComboBox(m_stretchPanel);
	m_stretchMode->addItem(tr("Resample"));
	m_stretchMode->addItem(tr("Stretch"));

	m_semitones = new QSpinBox(m_stretchPanel);
	m_semitones->setRange(-StretchSettings::MaxSemitones, StretchSettings::MaxSemitones);
	m_cents = new QSpinBox(m_stretchPanel);
	m_cents->setRange(-StretchSettings::MaxCents, StretchSettings::MaxCents);
	m_timeRatio = new QDoubleSpinBox(m_stretchPanel);
	m_timeRatio->setDecimals(3);
	m_timeRatio->setRange(StretchSettings::MinTimeRatio, StretchSettings::MaxTimeRatio);
	m_timeRatio->setSingleStep(0.05);
	m_timeRatio->setSuffix("x");

	m_stretchStatus = new QLabel(m_stretchPanel);
	m_stretchStatus->setWordWrap(true);
	m_stretchStatus->setMinimumWidth(180);

	auto layout = new QFormLayout(m_stretchPanel);
	layout->addRow(tr("Mode"), m_stretchMode);
	layout->addRow(tr("Semitones"), m_semitones);
	layout->addRow(tr("Cents"), m_cents);
	layout->addRow(tr("Time"), m_timeRatio);
	layout->addRow(m_stretchStatus);

	// Wait until the values stop changing, so that each step does not start processing again
	m_stretchDelay = new QTimer(this);
	m_stretchDelay->setSingleShot(true);
	m_stretchDelay->setInterval(400);
	connect(m_stretchDelay, &QTimer::timeout, this, &AudioFileProcessorView::applyStretchPanel);

	const auto changed = [this] { m_stretchDelay->start(); };
	for (auto spinBox : {m_semitones, m_cents})
	{
		spinBox->setKeyboardTracking(false);
		connect(spinBox, qOverload<int>(&QSpinBox::valueChanged), this, changed);
	}
	m_timeRatio->setKeyboardTracking(false);
	connect(m_timeRatio, qOverload<double>(&QDoubleSpinBox::valueChanged), this, changed);
	connect(m_stretchMode, qOverload<int>(&QComboBox::currentIndexChanged), this,
		&AudioFileProcessorView::applyStretchPanel);
}

void AudioFileProcessorView::showStretchPanel()
{
	if (!m_stretchPanel) { createStretchPanel(); }
	updateStretchPanel();
	m_stretchPanel->show();
	m_stretchPanel->raise();
	m_stretchPanel->activateWindow();
}

void AudioFileProcessorView::updateStretchPanel()
{
	const auto afp = castModel<AudioFileProcessor>();
	m_stretchButton->setText(afp->isProcessing() ? tr("Working...") : tr("Stretch"));
	if (!m_stretchPanel) { return; }

	const auto settings = afp->stretchSettings();
	// Leave the values alone while the user is still changing them
	if (!m_stretchDelay->isActive())
	{
		const auto modeBlocker = QSignalBlocker{m_stretchMode};
		const auto semitonesBlocker = QSignalBlocker{m_semitones};
		const auto centsBlocker = QSignalBlocker{m_cents};
		const auto timeBlocker = QSignalBlocker{m_timeRatio};
		m_stretchMode->setCurrentIndex(settings.enabled ? 1 : 0);
		m_semitones->setValue(settings.semitones);
		m_cents->setValue(settings.cents);
		m_timeRatio->setValue(settings.timeRatio);
	}

	const auto stretchMode = m_stretchMode->currentIndex() == 1;
	m_semitones->setEnabled(stretchMode);
	m_cents->setEnabled(stretchMode);
	m_timeRatio->setEnabled(stretchMode);

	if (!TimeStretcher::isAvailable())
	{
		m_stretchStatus->setText(tr("This build has no Rubber Band. Settings are saved but not applied."));
	}
	else { m_stretchStatus->setText(afp->isProcessing() ? tr("Processing...") : QString{}); }
}

void AudioFileProcessorView::applyStretchPanel()
{
	m_stretchDelay->stop();
	const auto afp = castModel<AudioFileProcessor>();

	auto settings = afp->stretchSettings();
	settings.enabled = m_stretchMode->currentIndex() == 1;
	settings.semitones = m_semitones->value();
	settings.cents = m_cents->value();
	// The box shows fewer decimals than a project may hold, so only take a value that was changed
	if (std::abs(m_timeRatio->value() - settings.timeRatio) > 0.0005) { settings.timeRatio = m_timeRatio->value(); }

	if (settings != afp->stretchSettings())
	{
		afp->setStretchSettings(settings);
		Engine::getSong()->setModified();
	}
	updateStretchPanel();
}

void AudioFileProcessorView::openAudioFile()
{
	QString af = FileDialog::openAudioFile();
	if (af.isEmpty()) { return; }

	castModel<AudioFileProcessor>()->setAudioFile(af);
	Engine::getSong()->setModified();
	m_waveView->updateSampleRange();
}

void AudioFileProcessorView::modelChanged()
{
	auto a = castModel<AudioFileProcessor>();
	connect(a, &AudioFileProcessor::sampleUpdated, this, &AudioFileProcessorView::sampleUpdated);
	connect(a, &AudioFileProcessor::toolsChanged, this, &AudioFileProcessorView::refreshWaveform);
	connect(a, &AudioFileProcessor::toolsChanged, this, &AudioFileProcessorView::updateStretchPanel);
	connect(a, &AudioFileProcessor::processingChanged, this, &AudioFileProcessorView::updateStretchPanel);
	connect(a, &AudioFileProcessor::sampleUpdated, this, &AudioFileProcessorView::updateStretchPanel);
	m_ampKnob->setModel(&a->ampModel());
	m_startKnob->setModel(&a->startPointModel());
	m_endKnob->setModel(&a->endPointModel());
	m_loopKnob->setModel(&a->loopPointModel());
	m_reverseButton->setModel(&a->reverseModel());
	m_loopGroup->setModel(&a->loopModel());
	m_stutterButton->setModel(&a->stutterModel());
	m_interpBox->setModel(&a->interpolationModel());
	sampleUpdated();
	updateStretchPanel();
}

} // namespace gui

} // namespace lmms
