/*
 * ProjectRenderer.cpp - ProjectRenderer-class for easily rendering projects
 *
 * Copyright (c) 2009 Tobias Doerffel <tobydox/at/users.sourceforge.net>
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


#include <algorithm>
#include <cmath>
#include <vector>

#include <QFile>

#include "ProjectRenderer.h"
#include "Song.h"
#include "PerfLog.h"

#include "AudioFileWave.h"
#include "AudioFileOgg.h"
#include "AudioFileMP3.h"
#include "AudioFileFlac.h"
#include "TimeStretcher.h"


namespace lmms
{


const std::array<ProjectRenderer::FileEncodeDevice, 5> ProjectRenderer::fileEncodeDevices
{

	FileEncodeDevice{ ProjectRenderer::ExportFileFormat::Wave,
		QT_TR_NOOP("WAV (*.wav)"), ".wav", &AudioFileWave::getInst},
	FileEncodeDevice{ ProjectRenderer::ExportFileFormat::Flac,
		QT_TR_NOOP("FLAC (*.flac)"), ".flac", &AudioFileFlac::getInst},
	FileEncodeDevice{ ProjectRenderer::ExportFileFormat::Ogg,
		QT_TR_NOOP("OGG (*.ogg)"),
					".ogg",
#ifdef LMMS_HAVE_OGGVORBIS
					&AudioFileOgg::getInst
#else
					nullptr
#endif
									},
	FileEncodeDevice{ProjectRenderer::ExportFileFormat::MP3,
		QT_TR_NOOP("MP3 (*.mp3)"),
					".mp3",
#ifdef LMMS_HAVE_MP3LAME
					&AudioFileMP3::getInst
#else
					nullptr
#endif
									},
	// Insert your own file-encoder infos here.
	// Maybe one day the user can add own encoders inside the program.

	FileEncodeDevice{ ProjectRenderer::ExportFileFormat::Count, nullptr, nullptr, nullptr }

} ;

ProjectRenderer::ProjectRenderer(
	const OutputSettings& outputSettings, ExportFileFormat exportFileFormat, const QString& outputFilename)
	: QThread(Engine::audioEngine())
	, m_fileDev(nullptr)
	, m_progress(0)
	, m_abort(false)
{
	AudioFileDeviceInstantiaton audioEncoderFactory = fileEncodeDevices[static_cast<std::size_t>(exportFileFormat)].m_getDevInst;

	if (audioEncoderFactory)
	{
		bool successful = false;

		m_fileDev = audioEncoderFactory(
					outputFilename, outputSettings, DEFAULT_CHANNELS,
					Engine::audioEngine(), successful );
		if( !successful )
		{
			delete m_fileDev;
			m_fileDev = nullptr;
		}
	}
}




// Little help function for getting file format from a file extension
// (only for registered file-encoders).
ProjectRenderer::ExportFileFormat ProjectRenderer::getFileFormatFromExtension(
							const QString & _ext )
{
	int idx = 0;
	while( fileEncodeDevices[idx].m_fileFormat != ExportFileFormat::Count )
	{
		if( QString( fileEncodeDevices[idx].m_extension ) == _ext )
		{
			return( fileEncodeDevices[idx].m_fileFormat );
		}
		++idx;
	}

	return( ExportFileFormat::Wave ); // Default.
}




QString ProjectRenderer::getFileExtensionFromFormat(
		ExportFileFormat fmt )
{
	return fileEncodeDevices[static_cast<std::size_t>(fmt)].m_extension;
}




void ProjectRenderer::startProcessing()
{

	if( isReady() )
	{
		// Do not render while a sample is still waiting for its processed audio
		TimeStretcher::finishPending();

		// Have to do audio engine stuff with GUI-thread affinity in order to
		// make slots connected to sampleRateChanged()-signals being called immediately.
		Engine::audioEngine()->setAudioDevice(m_fileDev, false);

		start(
#ifndef LMMS_BUILD_WIN32
			QThread::HighPriority
#endif
						);

	}
}


void ProjectRenderer::run()
{
	PerfLogTimer perfLog("Project Render");

	const auto engine = Engine::audioEngine();
	const auto renderPeriod = [this, engine]() -> std::span<const SampleFrame>
	{
		if (!m_source) { return engine->renderNextPeriod(); }
		m_source->beginPeriod();
		engine->renderNextPeriod();
		return m_source->period();
	};
	const auto isLoud = [](std::span<const SampleFrame> buffer)
	{
		constexpr auto silenceThreshold = 0.001f; // about -60 dBFS, practically inaudible
		return std::any_of(buffer.begin(), buffer.end(), [](const SampleFrame& frame)
		{
			return std::abs(frame.left()) > silenceThreshold || std::abs(frame.right()) > silenceThreshold;
		});
	};

	if (m_source)
	{
		// Let what was playing before die down, so that it does not end up in the file
		const auto sampleRate = static_cast<std::size_t>(engine->outputSampleRate());
		auto renderedFrames = std::size_t{0};
		auto quietFrames = std::size_t{0};
		while (!m_abort && renderedFrames < 10 * sampleRate && quietFrames < sampleRate / 4)
		{
			const auto buffer = renderPeriod();
			renderedFrames += buffer.size();
			quietFrames = isLoud(buffer) ? 0 : quietFrames + buffer.size();
		}
	}

	Engine::getSong()->startExport();
	// The master output lags a period behind, so its first buffer is empty. A source has no such lag.
	if (!m_source) { engine->renderNextPeriod(); }

	m_progress = 0;

	// Now start processing
	engine->startProcessing();

	// Continually track and emit progress percentage to listeners.
	while (!Engine::getSong()->isExportDone() && !m_abort)
	{
		const auto buffer = renderPeriod();
		m_fileDev->writeBuffer(buffer.data(), buffer.size());
		if (m_fileDev->hasWriteError()) { break; }

		const int nprog = Engine::getSong()->getExportProgress();
		if (m_progress != nprog)
		{
			m_progress = nprog;
			emit progressChanged( m_progress );
		}
	}

	// Let reverb and delay tails ring out: stop the song from starting new notes,
	// then keep rendering until half a second of near-silence (30 seconds at most).
	if (!m_abort && !m_fileDev->hasWriteError() && Engine::getSong()->exportTail())
	{
		Engine::getSong()->endExportPlayback();

		const auto sampleRate = static_cast<std::size_t>(m_fileDev->getOutputSettings().getSampleRate());
		const auto maxFrames = 30 * sampleRate;
		const auto quietFramesNeeded = sampleRate / 2;

		auto renderedFrames = std::size_t{0};
		auto quietFrames = std::size_t{0};
		// With a source, silence is only written once something audible follows it
		auto held = std::vector<SampleFrame>{};
		while (!m_abort && renderedFrames < maxFrames && quietFrames < quietFramesNeeded)
		{
			const auto buffer = renderPeriod();
			const auto loud = isLoud(buffer);

			if (m_source && !loud) { held.insert(held.end(), buffer.begin(), buffer.end()); }
			else
			{
				if (!held.empty()) { m_fileDev->writeBuffer(held.data(), held.size()); }
				m_fileDev->writeBuffer(buffer.data(), buffer.size());
				m_tailFrames += held.size() + buffer.size();
				held.clear();
			}
			if (m_fileDev->hasWriteError()) { break; }

			renderedFrames += buffer.size();
			quietFrames = loud ? 0 : quietFrames + buffer.size();
		}
	}

	// Notify the audio engine of the end of processing.
	Engine::audioEngine()->stopProcessing();

	Engine::getSong()->stopExport();

	perfLog.end();

	// If the user aborted export-process, the file has to be deleted.
	const QString f = m_fileDev->outputFile();
	if( m_abort )
	{
		QFile( f ).remove();
	}
}




void ProjectRenderer::abortProcessing()
{
	m_abort = true;
	wait();
}



void ProjectRenderer::updateConsoleProgress()
{
	constexpr int cols = 50;
	static int rot = 0;
	auto buf = std::array<char, 80>{};
	auto prog = std::array<char, cols + 1>{};

	for( int i = 0; i < cols; ++i )
	{
		prog[i] = ( i*100/cols <= m_progress ? '-' : ' ' );
	}
	prog[cols] = 0;

	const auto activity = "|/-\\";
	std::fill(buf.begin(), buf.end(), 0);
	std::snprintf(buf.data(), buf.size(), "\r|%s|    %3d%%   %c  ", prog.data(), m_progress.load(),
							activity[rot] );
	rot = ( rot+1 ) % 4;

	fprintf( stderr, "%s", buf.data() );
	fflush( stderr );
}


} // namespace lmms
