/*
 * ArticulateDialog.h - legato and timing clean-up for notes
 */

#ifndef LMMS_GUI_ARTICULATE_DIALOG_H
#define LMMS_GUI_ARTICULATE_DIALOG_H

#include <QDialog>
#include <functional>
#include <vector>

#include "Note.h"

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QPushButton;
class QSpinBox;

namespace lmms
{
class MidiClip;

namespace gui
{

//! Extends notes up to the next note and optionally tightens their starts to a grid, leaving pitch,
//! order and off-grid rhythms alone. The result is previewed live in the clip. "Apply" stores one undo
//! checkpoint and "Cancel" restores the original notes.
class ArticulateDialog : public QDialog
{
public:
	//! @a selected may be empty, in which case every note of the clip is used
	ArticulateDialog(MidiClip* clip, const NoteVector& selected, int gridTicks,
		std::function<void()> onChanged, QWidget* parent = nullptr);

private:
	struct Entry
	{
		Note original;  //!< the note as it was before
		Note* current;  //!< the note that is currently in the clip
		bool selected;
	};

	struct Timing
	{
		int pos;
		int length;
	};

	void reject() override;
	void onApply();
	std::vector<Timing> articulate() const;
	void tightenStarts(const std::vector<std::size_t>& order, std::vector<Timing>& result) const;
	void showState(bool articulated);
	void refresh();
	void stopPreviewPlayback();

	MidiClip* m_clip;
	std::function<void()> m_onChanged;
	std::vector<Entry> m_entries;

	QGroupBox* m_legatoBox = nullptr;
	QComboBox* m_maxGapCombo = nullptr;
	QCheckBox* m_trimBox = nullptr;
	QGroupBox* m_timingBox = nullptr;
	QComboBox* m_gridCombo = nullptr;
	QCheckBox* m_tripletBox = nullptr;
	QSpinBox* m_windowSpin = nullptr;
	QSpinBox* m_chordSpin = nullptr;
	QCheckBox* m_allNotesBox = nullptr;
	QCheckBox* m_previewBox = nullptr;
	QLabel* m_summary = nullptr;
	QPushButton* m_playButton = nullptr;
};

} // namespace gui
} // namespace lmms

#endif // LMMS_GUI_ARTICULATE_DIALOG_H
