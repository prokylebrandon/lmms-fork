/*
 * RenderClipDialog.h - "Render as audio clip" and the actions on its result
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

#ifndef LMMS_GUI_RENDER_CLIP_DIALOG_H
#define LMMS_GUI_RENDER_CLIP_DIALOG_H

#include <QDialog>

class QCheckBox;

namespace lmms
{

class MidiClip;
class SampleClip;

namespace gui
{

//! Asks how to render a MIDI clip
class RenderClipDialog : public QDialog
{
	Q_OBJECT
public:
	RenderClipDialog(MidiClip* clip, QWidget* parent = nullptr);

	bool includeMixer() const;
	void accept() override;

private:
	QCheckBox* m_includeMixer;
};

//! Asks for the options, renders the clip and replaces it with the audio
void renderAsAudioClip(MidiClip* clip);
//! Turns a rendered clip back into its MIDI clip, asking for a track if the original is gone
void restoreMidiClip(SampleClip* clip);
void locateRenderedAudio(SampleClip* clip);

} // namespace gui

} // namespace lmms

#endif // LMMS_GUI_RENDER_CLIP_DIALOG_H
