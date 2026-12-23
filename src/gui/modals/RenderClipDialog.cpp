/*
 * RenderClipDialog.cpp - "Render as audio clip" and the actions on its result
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

#include "RenderClipDialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QVBoxLayout>

#include "ClipRender.h"
#include "ConfigManager.h"
#include "Engine.h"
#include "InstrumentTrack.h"
#include "MidiClip.h"
#include "Mixer.h"
#include "SampleClip.h"
#include "Song.h"

namespace lmms::gui
{

namespace
{

QString renderTitle()
{
	return RenderClipDialog::tr("Render as audio clip");
}

} // namespace


RenderClipDialog::RenderClipDialog(MidiClip* clip, QWidget* parent)
	: QDialog(parent)
	, m_includeMixer(new QCheckBox(tr("Include mixer effects"), this))
{
	setWindowTitle(renderTitle());

	auto layout = new QVBoxLayout(this);
	layout->addWidget(m_includeMixer);

	const auto track = clip->instrumentTrack();
	const auto blocker = ClipRender::mixerBlocker(track);
	const auto text = blocker.isEmpty() ? ClipRender::mixerNote(track) : blocker;
	if (!text.isEmpty())
	{
		auto label = new QLabel(text, this);
		label->setWordWrap(true);
		label->setMinimumWidth(360);
		layout->addWidget(label);
	}
	m_includeMixer->setEnabled(blocker.isEmpty());
	m_includeMixer->setChecked(blocker.isEmpty()
		&& ConfigManager::inst()->value("app", "renderclipmixer", "0").toInt() != 0);

	auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
	buttons->addButton(tr("Render"), QDialogButtonBox::AcceptRole)->setDefault(true);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);
}


bool RenderClipDialog::includeMixer() const
{
	return m_includeMixer->isChecked();
}


void RenderClipDialog::accept()
{
	// a choice that was not offered does not replace the remembered one
	if (m_includeMixer->isEnabled())
	{
		ConfigManager::inst()->setValue("app", "renderclipmixer", m_includeMixer->isChecked() ? "1" : "0");
	}
	QDialog::accept();
}


void renderAsAudioClip(MidiClip* clip)
{
	const auto blocker = ClipRender::renderBlocker(clip);
	if (!blocker.isEmpty())
	{
		QMessageBox::information(nullptr, renderTitle(), blocker);
		return;
	}

	const auto guardedClip = QPointer<MidiClip>{clip};
	RenderClipDialog dialog(clip);
	if (dialog.exec() != QDialog::Accepted || !guardedClip) { return; }

	const auto track = clip->instrumentTrack();
	const bool includeMixer = dialog.includeMixer();
	const auto channel = includeMixer
		? Engine::mixer()->mixerChannel(track->mixerChannelModel()->value()) : nullptr;

	const auto path = ClipRender::newRenderPath(track->name());
	if (path.isEmpty())
	{
		QMessageBox::warning(nullptr, renderTitle(), RenderClipDialog::tr("Could not create the render folder."));
		return;
	}

	auto job = new ClipRender::Job(track->audioBusHandle(), channel, clip->startPosition(), clip->endPosition(),
		clip, path);
	auto progress = new QProgressDialog(RenderClipDialog::tr("Rendering \"%1\"...").arg(track->name()),
		RenderClipDialog::tr("Cancel"), 0, 100);
	progress->setWindowTitle(renderTitle());
	progress->setWindowModality(Qt::ApplicationModal);
	progress->setMinimumDuration(0);
	progress->setAutoClose(false);
	progress->setAutoReset(false);

	QObject::connect(job, &ClipRender::Job::progressChanged, progress, &QProgressDialog::setValue);
	QObject::connect(progress, &QProgressDialog::canceled, job, [job, progress]
	{
		job->cancel();
		progress->deleteLater();
		job->deleteLater();
	});
	QObject::connect(job, &ClipRender::Job::finished, job,
		[job, progress, guardedClip, path, includeMixer](bool succeeded)
	{
		progress->hide();
		progress->deleteLater();
		job->deleteLater();

		if (succeeded && guardedClip && ClipRender::replaceWithAudio(guardedClip, path, includeMixer)) { return; }
		QFile::remove(path);
		QMessageBox::warning(nullptr, renderTitle(),
			RenderClipDialog::tr("The clip could not be rendered. Nothing was changed."));
	});

	progress->show();
	job->start();
}


void restoreMidiClip(SampleClip* clip)
{
	const auto title = RenderClipDialog::tr("Restore original MIDI clip");
	const auto song = Engine::getSong();
	if (song->isExporting() || !clip->renderOrigin()) { return; }

	const auto guardedClip = QPointer<SampleClip>{clip};
	auto track = ClipRender::sourceTrack(clip);
	if (!track)
	{
		std::vector<InstrumentTrack*> tracks;
		QStringList names;
		for (const auto candidate : song->tracks())
		{
			if (const auto instrument = dynamic_cast<InstrumentTrack*>(candidate))
			{
				tracks.push_back(instrument);
				names << QString{"%1. %2"}.arg(tracks.size()).arg(instrument->name());
			}
		}
		if (tracks.empty())
		{
			QMessageBox::information(nullptr, title,
				RenderClipDialog::tr("The original track is gone. Add an instrument track first."));
			return;
		}
		bool chosen = false;
		const auto name = QInputDialog::getItem(nullptr, title,
			RenderClipDialog::tr("The original track is gone. Put the clip on:"), names, 0, false, &chosen);
		if (!chosen || !guardedClip) { return; }
		track = tracks[names.indexOf(name)];
	}

	// other pieces of the same render, such as the rest of a split clip, would play along
	const auto origin = *clip->renderOrigin();
	bool othersLeft = false;
	for (const auto other : song->tracks())
	{
		if (other->type() != Track::Type::Sample) { continue; }
		for (const auto candidate : other->getClips())
		{
			const auto sample = static_cast<SampleClip*>(candidate);
			othersLeft = othersLeft || (sample != clip && sample->renderOrigin()
				&& sample->renderOrigin()->midiClip == origin.midiClip);
		}
	}

	if (!ClipRender::restore(clip, track))
	{
		QMessageBox::warning(nullptr, title, RenderClipDialog::tr("The MIDI clip could not be restored."));
		return;
	}
	if (othersLeft)
	{
		QMessageBox::information(nullptr, title, RenderClipDialog::tr("Other audio clips from the same render "
			"are still in the song. Mute or delete them, or they will play along with the MIDI clip."));
	}
}


void locateRenderedAudio(SampleClip* clip)
{
	const auto title = RenderClipDialog::tr("Locate rendered audio");
	const auto guardedClip = QPointer<SampleClip>{clip};
	const auto file = QFileDialog::getOpenFileName(nullptr, title, QFileInfo{clip->audioPath()}.absolutePath(),
		RenderClipDialog::tr("Audio files (*.wav *.flac *.ogg *.mp3)"));
	if (file.isEmpty() || !guardedClip) { return; }

	clip->addJournalCheckPoint();
	if (!clip->relocate(file))
	{
		QMessageBox::warning(nullptr, title, RenderClipDialog::tr("Could not read that file."));
		return;
	}
	Engine::getSong()->setModified();
}

} // namespace lmms::gui
