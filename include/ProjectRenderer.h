/*
 * ProjectRenderer.h - ProjectRenderer class for easily rendering projects
 *
 * Copyright (c) 2008-2009 Tobias Doerffel <tobydox/at/users.sourceforge.net>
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

#ifndef LMMS_PROJECT_RENDERER_H
#define LMMS_PROJECT_RENDERER_H

#include <atomic>
#include <span>
#include "AudioFileDevice.h"
#include "AudioEngine.h"
#include "OutputSettings.h"

#include "lmms_export.h"

namespace lmms
{


//! Takes the place of the master output as what a ProjectRenderer writes to its file
class RenderSource
{
public:
	virtual ~RenderSource() = default;
	//! Called before each period is rendered
	virtual void beginPeriod() = 0;
	//! What the period just rendered adds to the file
	virtual std::span<const SampleFrame> period() = 0;
};


class LMMS_EXPORT ProjectRenderer : public QThread
{
	Q_OBJECT
public:
	enum class ExportFileFormat : int
	{
		Wave,
		Flac,
		Ogg,
		MP3,
		Count
	} ;
	constexpr static auto NumFileFormats = static_cast<std::size_t>(ExportFileFormat::Count);

	struct FileEncodeDevice
	{
		bool isAvailable() const { return m_getDevInst != nullptr; }

		ExportFileFormat m_fileFormat;
		const char * m_description;
		const char * m_extension;
		AudioFileDeviceInstantiaton m_getDevInst;
	} ;

	ProjectRenderer(const OutputSettings& _os, ExportFileFormat _file_format, const QString& _out_file);
	~ProjectRenderer() override = default;

	//! Writes @a source instead of the master output. Call before startProcessing().
	void setSource(RenderSource* source) { m_source = source; }

	//! Frames written after the end of the song, while tails rang out. Only valid once the thread has finished.
	std::size_t tailFrames() const { return m_tailFrames; }

	bool isReady() const
	{
		return m_fileDev != nullptr;
	}

	//! True if writing to the output file failed while rendering.
	bool hasWriteError() const { return m_fileDev != nullptr && m_fileDev->hasWriteError(); }

	QString outputFile() const { return m_fileDev != nullptr ? m_fileDev->outputFile() : QString{}; }

	static ExportFileFormat getFileFormatFromExtension(
							const QString & _ext );

	static QString getFileExtensionFromFormat( ExportFileFormat fmt );

	static const std::array<FileEncodeDevice, 5> fileEncodeDevices;

public slots:
	void startProcessing();
	void abortProcessing();

	void updateConsoleProgress();


signals:
	void progressChanged( int );


private:
	void run() override;

	AudioFileDevice * m_fileDev;

	std::atomic<int> m_progress;
	std::atomic<bool> m_abort;
	RenderSource* m_source = nullptr;
	std::size_t m_tailFrames = 0;

} ;


} // namespace lmms

#endif // LMMS_PROJECT_RENDERER_H
