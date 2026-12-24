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
//! order and off-grid rhythms alone. "Fit to tempo" instead evens out loosely timed notes, either at their own
//! average speed or so that their usual gap becomes a chosen note value. The result is previewed live in the clip. "Apply" stores one undo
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

	struct Fit
	{
		std::vector<std::size_t> chords; //!< where each chord begins in the playing order
		std::vector<int> halves;         //!< half steps from each chord to the next
		double average = 0;              //!< average length of a full step, or 0 if there is nothing to fit
	};

	//! the notes to work on, as indices into m_entries, in playing order
	std::vector<std::size_t> playingOrder() const;
	//! the typical distance between two chords, or 0 if there are fewer than two
	double usualGap(const std::vector<std::size_t>& order) const;
	Fit planFit(const std::vector<std::size_t>& order) const;

	void reject() override;
	void onApply();
	std::vector<Timing> articulate() const;
	void tightenStarts(const std::vector<std::size_t>& order, std::vector<Timing>& result) const;
	void fitToTempo(const std::vector<std::size_t>& order, std::vector<Timing>& result) const;
	void showState(bool articulated);
	void refresh();
	void stopPreviewPlayback();

	MidiClip* m_clip;
	std::function<void()> m_onChanged;
	std::vector<Entry> m_entries;

	QGroupBox* m_legatoBox = nullptr;
	QComboBox* m_maxGapCombo = nullptr;
	QCheckBox* m_trimBox = nullptr;
	QGroupBox* m_fitBox = nullptr;
	QComboBox* m_fitCombo = nullptr;
	QLabel* m_fitLabel = nullptr;
	int m_spreadBeforeFit = 0;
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
