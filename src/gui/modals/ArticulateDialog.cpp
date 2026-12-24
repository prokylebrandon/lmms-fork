/*
 * ArticulateDialog.cpp - legato and timing clean-up for notes
 */

#include "ArticulateDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <set>
#include <utility>

#include "Engine.h"
#include "MidiClip.h"
#include "Song.h"

namespace lmms::gui
{

namespace
{

//! The closest multiple of @a step to @a pos
int nearestLine(int pos, int step)
{
	return (pos + step / 2) / step * step;
}

//! Marks the starts that fill a quintuplet or septuplet, which no straight or triplet grid contains
std::vector<bool> findTuplets(const std::vector<int>& starts)
{
	std::vector<bool> tuplet(starts.size(), false);
	for (const int span : {24, 48, 96})
	{
		for (const int division : {5, 7})
		{
			const double step = static_cast<double>(span) / division;
			if (step < 4) { continue; } // too fine to tell apart from loose playing

			std::size_t first = 0;
			while (first < starts.size())
			{
				// the starts in this span, allowing one tick early
				const int spanStart = (starts[first] + 1) / span * span;
				std::size_t end = first;
				while (end < starts.size() && starts[end] < spanStart + span - 1) { ++end; }

				int matches = 0;
				int lastSlot = -1;
				bool fits = true;
				for (std::size_t i = first; i < end; ++i)
				{
					const int slot = static_cast<int>(std::lround((starts[i] - spanStart) / step));
					if (std::abs(starts[i] - spanStart - slot * step) > 1.0)
					{
						fits = false;
						break;
					}
					if (slot != lastSlot) { ++matches; } // notes of one chord share a slot
					lastSlot = slot;
				}
				if (fits && matches >= division - 1)
				{
					std::fill(tuplet.begin() + first, tuplet.begin() + end, true);
				}
				first = std::max(end, first + 1);
			}
		}
	}
	return tuplet;
}

} // namespace


ArticulateDialog::ArticulateDialog(MidiClip* clip, const NoteVector& selected, int gridTicks,
	std::function<void()> onChanged, QWidget* parent)
	: QDialog(parent)
	, m_clip(clip)
	, m_onChanged(std::move(onChanged))
{
	setWindowTitle(tr("Articulate / Legato"));

	for (Note* note : clip->notes())
	{
		// step notes have no length to articulate
		if (note->length() <= TimePos(0)) { continue; }
		const bool isSelected = std::find(selected.begin(), selected.end(), note) != selected.end();
		m_entries.push_back(Entry{*note, note, isSelected});
	}

	const auto addLength = [](QComboBox* combo, int division)
	{
		combo->addItem(QString("1/%1").arg(division), DefaultTicksPerBar / division);
	};

	m_legatoBox = new QGroupBox(tr("Legato: extend notes to the next note"));
	m_legatoBox->setCheckable(true);
	auto legatoForm = new QFormLayout(m_legatoBox);

	m_maxGapCombo = new QComboBox();
	m_maxGapCombo->addItem(tr("Any length"), std::numeric_limits<int>::max());
	for (const int division : {1, 2, 4, 8, 16}) { addLength(m_maxGapCombo, division); }
	m_maxGapCombo->setToolTip(tr("Longer gaps are kept as rests"));
	legatoForm->addRow(tr("Fill gaps up to:"), m_maxGapCombo);

	m_trimBox = new QCheckBox(tr("Also shorten notes that run past the next note"));
	legatoForm->addRow(m_trimBox);

	m_fitBox = new QGroupBox(tr("Fit to tempo: even out loose timing"));
	m_fitBox->setCheckable(true);
	m_fitBox->setChecked(false);
	m_fitBox->setToolTip(tr("For loosely played or converted notes. Gaps are rounded to whole or half steps, "
		"so triplets within them are not kept."));
	auto fitForm = new QFormLayout(m_fitBox);

	m_fitCombo = new QComboBox();
	m_fitCombo->addItem(tr("My own average (keep speed)"), 0);
	for (const int division : {2, 4, 8, 16}) { addLength(m_fitCombo, division); }
	fitForm->addRow(tr("Usual gap becomes:"), m_fitCombo);

	m_fitLabel = new QLabel();
	m_fitLabel->setWordWrap(true);
	fitForm->addRow(m_fitLabel);

	m_timingBox = new QGroupBox(tr("Tighten note starts"));
	m_timingBox->setCheckable(true);
	m_timingBox->setChecked(false);
	auto timingForm = new QFormLayout(m_timingBox);

	m_gridCombo = new QComboBox();
	for (const int division : {4, 8, 16, 32, 64}) { addLength(m_gridCombo, division); }
	const int gridIndex = m_gridCombo->findData(gridTicks);
	m_gridCombo->setCurrentIndex(gridIndex >= 0 ? gridIndex : m_gridCombo->findData(DefaultTicksPerBar / 16));
	timingForm->addRow(tr("Grid:"), m_gridCombo);

	m_tripletBox = new QCheckBox(tr("Include triplets of this grid"));
	m_tripletBox->setChecked(true);
	timingForm->addRow(m_tripletBox);

	m_windowSpin = new QSpinBox();
	m_windowSpin->setRange(1, DefaultTicksPerBar / 8);
	m_windowSpin->setSuffix(tr(" ticks"));
	m_windowSpin->setValue(std::max(1, m_gridCombo->currentData().toInt() / 4));
	m_windowSpin->setToolTip(tr("Notes further than this from a grid line are treated as intentional"));
	timingForm->addRow(tr("Only move notes within:"), m_windowSpin);

	auto commonForm = new QFormLayout();
	m_chordSpin = new QSpinBox();
	m_chordSpin->setRange(0, DefaultTicksPerBar / 16);
	m_chordSpin->setValue(2);
	m_chordSpin->setSuffix(tr(" ticks"));
	m_chordSpin->setToolTip(tr("Notes starting this close together count as one chord"));
	commonForm->addRow(tr("Chord spread:"), m_chordSpin);

	const bool hasSelection = std::any_of(m_entries.begin(), m_entries.end(),
		[](const Entry& entry) { return entry.selected; });
	m_allNotesBox = new QCheckBox(tr("Apply to all notes in the pattern"));
	m_allNotesBox->setChecked(!hasSelection);
	m_allNotesBox->setEnabled(hasSelection);

	m_previewBox = new QCheckBox(tr("Preview (untick to compare with the original)"));
	m_previewBox->setChecked(true);
	m_summary = new QLabel();

	m_playButton = new QPushButton(tr("Play preview"));
	m_playButton->setCheckable(true);
	auto applyButton = new QPushButton(tr("Apply"));
	auto cancelButton = new QPushButton(tr("Cancel"));
	for (auto button : {m_playButton, applyButton, cancelButton}) { button->setAutoDefault(false); }

	auto buttonsLayout = new QHBoxLayout();
	buttonsLayout->addWidget(m_playButton);
	buttonsLayout->addStretch();
	buttonsLayout->addWidget(applyButton);
	buttonsLayout->addWidget(cancelButton);

	auto mainLayout = new QVBoxLayout(this);
	mainLayout->addWidget(m_legatoBox);
	mainLayout->addWidget(m_fitBox);
	mainLayout->addWidget(m_timingBox);
	mainLayout->addLayout(commonForm);
	mainLayout->addWidget(m_allNotesBox);
	mainLayout->addWidget(m_previewBox);
	mainLayout->addWidget(m_summary);
	mainLayout->addLayout(buttonsLayout);

	for (auto box : {m_legatoBox, m_timingBox})
	{
		connect(box, &QGroupBox::toggled, this, [this]() { refresh(); });
	}
	for (auto box : {m_trimBox, m_tripletBox, m_allNotesBox, m_previewBox})
	{
		connect(box, &QCheckBox::toggled, this, [this]() { refresh(); });
	}
	connect(m_maxGapCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() { refresh(); });
	connect(m_fitBox, &QGroupBox::toggled, this, [this](bool on)
	{
		// loosely played chords need a wider spread, or their notes would be pulled apart
		if (on)
		{
			m_spreadBeforeFit = m_chordSpin->value();
			m_chordSpin->setValue(std::max(m_spreadBeforeFit, DefaultTicksPerBar / 32));
		}
		else { m_chordSpin->setValue(m_spreadBeforeFit); }
		refresh();
	});
	connect(m_fitCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() { refresh(); });
	connect(m_gridCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]()
	{
		m_windowSpin->setValue(std::max(1, m_gridCombo->currentData().toInt() / 4));
		refresh();
	});
	for (auto spin : {m_windowSpin, m_chordSpin})
	{
		connect(spin, qOverload<int>(&QSpinBox::valueChanged), this, [this]() { refresh(); });
	}
	connect(m_playButton, &QPushButton::toggled, this, [this](bool on)
	{
		if (on) { Engine::getSong()->playMidiClip(m_clip); }
		else { Engine::getSong()->stop(); }
	});
	connect(applyButton, &QPushButton::clicked, this, &ArticulateDialog::onApply);
	connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);

	refresh();
}


//! Snaps chord by chord. A chord stays where it is if it is not close to a grid line, already sits on
//! a finer subdivision, belongs to a tuplet, or would have to meet or pass a neighbour.
void ArticulateDialog::tightenStarts(const std::vector<std::size_t>& order, std::vector<Timing>& result) const
{
	const int grid = m_gridCombo->currentData().toInt();
	const int triplet = m_tripletBox->isChecked() ? grid * 2 / 3 : grid;
	const int half = grid % 2 == 0 ? grid / 2 : grid;
	const int window = m_windowSpin->value();
	const int spread = m_chordSpin->value();

	std::vector<int> starts;
	starts.reserve(order.size());
	for (const auto i : order) { starts.push_back(result[i].pos); }
	const auto tuplet = findTuplets(starts);

	int previous = -1;
	for (std::size_t first = 0; first < order.size();)
	{
		std::size_t end = first + 1;
		while (end < order.size() && starts[end] - starts[first] <= spread) { ++end; }

		const int anchor = starts[first + (end - first) / 2];
		int target = -1;
		bool keep = false;
		for (std::size_t i = first; i < end; ++i)
		{
			if (tuplet[i]) { keep = true; }
			// a note already on a line decides where its chord goes
			if (starts[i] % grid == 0 || starts[i] % triplet == 0) { target = starts[i]; }
		}
		if (target < 0 && anchor % half != 0)
		{
			const int straightLine = nearestLine(anchor, grid);
			const int tripletLine = nearestLine(anchor, triplet);
			const int line = std::abs(tripletLine - anchor) < std::abs(straightLine - anchor)
				? tripletLine : straightLine;
			if (std::abs(line - anchor) <= window) { target = line; }
		}

		const int next = end < order.size() ? starts[end] : std::numeric_limits<int>::max();
		if (!keep && target > previous && target < next)
		{
			for (std::size_t i = first; i < end; ++i) { result[order[i]].pos = target; }
		}
		for (std::size_t i = first; i < end; ++i) { previous = std::max(previous, result[order[i]].pos); }
		first = end;
	}
}


std::vector<std::size_t> ArticulateDialog::playingOrder() const
{
	std::vector<std::size_t> order;
	for (std::size_t i = 0; i < m_entries.size(); ++i)
	{
		if (m_allNotesBox->isChecked() || m_entries[i].selected) { order.push_back(i); }
	}
	std::stable_sort(order.begin(), order.end(), [this](std::size_t a, std::size_t b)
		{ return m_entries[a].original.pos() < m_entries[b].original.pos(); });
	return order;
}


//! The median gap, averaged with the gaps close to it
double ArticulateDialog::usualGap(const std::vector<std::size_t>& order) const
{
	const int spread = m_chordSpin->value();
	std::vector<int> gaps;
	int chordStart = -1;
	for (const auto i : order)
	{
		const int pos = m_entries[i].original.pos().getTicks();
		if (chordStart >= 0 && pos - chordStart <= spread) { continue; }
		if (chordStart >= 0) { gaps.push_back(pos - chordStart); }
		chordStart = pos;
	}
	if (gaps.empty()) { return 0; }

	std::sort(gaps.begin(), gaps.end());
	const int median = gaps[gaps.size() / 2];
	double sum = 0;
	int count = 0;
	for (const int gap : gaps)
	{
		if (std::abs(gap - median) * 4 > median) { continue; }
		sum += gap;
		++count;
	}
	return sum / count;
}


//! Groups the notes into chords and counts the half steps between them. Gaps are counted one by one,
//! so uneven playing does not add up to notes drifting out of place.
ArticulateDialog::Fit ArticulateDialog::planFit(const std::vector<std::size_t>& order) const
{
	Fit fit;
	const double gap = usualGap(order);
	if (gap <= 0) { return fit; }

	const auto startOf = [this, &order](std::size_t i)
		{ return static_cast<int>(m_entries[order[i]].original.pos().getTicks()); };
	// notes much closer than the usual gap belong to the same chord
	const int spread = std::max(m_chordSpin->value(), static_cast<int>(gap / 4));
	int total = 0;
	for (std::size_t first = 0; first < order.size();)
	{
		std::size_t end = first + 1;
		while (end < order.size() && startOf(end) - startOf(first) <= spread) { ++end; }

		const int halves = end == order.size() ? 0
			: std::max(1, static_cast<int>(std::lround((startOf(end) - startOf(first)) * 2 / gap)));
		fit.chords.push_back(first);
		fit.halves.push_back(halves);
		total += halves;
		first = end;
	}

	// the whole passage divided by its step count, so it keeps its overall length
	fit.average = total > 0 ? (startOf(fit.chords.back()) - startOf(0)) * 2. / total : gap;
	return fit;
}


//! Places the chords evenly and matches the note lengths to the new spacing
void ArticulateDialog::fitToTempo(const std::vector<std::size_t>& order, std::vector<Timing>& result) const
{
	const auto fit = planFit(order);
	if (fit.average <= 0) { return; }

	const int target = m_fitCombo->currentData().toInt(); // 0 keeps the notes' own speed
	const bool keepSpeed = target == 0;
	const double half = (keepSpeed ? fit.average : target) / 2;
	const int origin = keepSpeed ? result[order.front()].pos : nearestLine(result[order.front()].pos, target);
	const auto at = [origin, half](int halves) { return origin + static_cast<int>(std::lround(halves * half)); };

	int step = 0;
	for (std::size_t chord = 0; chord < fit.chords.size(); ++chord)
	{
		const std::size_t first = fit.chords[chord];
		const bool last = chord + 1 == fit.chords.size();
		const std::size_t end = last ? order.size() : fit.chords[chord + 1];
		const int next = last ? 0 : static_cast<int>(m_entries[order[end]].original.pos().getTicks());
		const int halves = fit.halves[chord];

		for (std::size_t i = first; i < end; ++i)
		{
			auto& timing = result[order[i]];
			// a note that ended before the next chord must still do so
			const bool endedBeforeNext = !last && timing.pos + timing.length <= next;
			if (keepSpeed)
			{
				// whole or half steps, so that lengths are even too
				int length = std::max(1, static_cast<int>(std::lround(timing.length * 2 / fit.average)));
				if (endedBeforeNext) { length = std::min(length, halves); }
				timing.length = at(step + length) - at(step);
			}
			else
			{
				timing.length = static_cast<int>(std::lround(timing.length * target / fit.average));
				if (endedBeforeNext) { timing.length = std::min(timing.length, at(step + halves) - at(step)); }
			}
			timing.length = std::max(1, timing.length);
			timing.pos = at(step);
		}
		step += halves;
	}
}


std::vector<ArticulateDialog::Timing> ArticulateDialog::articulate() const
{
	std::vector<Timing> result;
	result.reserve(m_entries.size());
	for (const auto& entry : m_entries)
	{
		result.push_back(Timing{static_cast<int>(entry.original.pos().getTicks()),
			static_cast<int>(entry.original.length().getTicks())});
	}

	const auto order = playingOrder();
	const bool fit = m_fitBox->isChecked();

	if (fit) { fitToTempo(order, result); }
	else if (m_timingBox->isChecked())
	{
		tightenStarts(order, result);

		// moving a start must not make two notes of the same key overlap
		std::map<int, std::size_t> lastOfKey;
		for (const auto i : order)
		{
			const auto& note = m_entries[i].original;
			const auto found = lastOfKey.find(note.key());
			if (found != lastOfKey.end())
			{
				const auto j = found->second;
				const auto& before = m_entries[j].original;
				const bool overlapped = before.pos() + before.length() > note.pos();
				if (!overlapped && result[j].pos + result[j].length > result[i].pos)
				{
					result[j].length = std::max(1, result[i].pos - result[j].pos);
				}
			}
			lastOfKey[note.key()] = i;
		}
	}

	// every start of every key, to stop notes running into ones outside the selection
	std::map<int, std::set<int>> keyStarts;
	for (std::size_t i = 0; i < m_entries.size(); ++i)
	{
		keyStarts[m_entries[i].original.key()].insert(result[i].pos);
	}

	if (fit)
	{
		// re-spaced notes must not run into the next note of the same key
		for (const auto i : order)
		{
			const auto& positions = keyStarts[m_entries[i].original.key()];
			const auto later = positions.upper_bound(result[i].pos);
			if (later != positions.end()) { result[i].length = std::min(result[i].length, *later - result[i].pos); }
		}
	}

	if (!m_legatoBox->isChecked()) { return result; }

	const int maxGap = m_maxGapCombo->currentData().toInt();
	// fitted chords share one start exactly, and may be as close as the chord spread
	const int spread = fit ? 0 : m_chordSpin->value();

	for (std::size_t first = 0; first < order.size();)
	{
		std::size_t end = first + 1;
		while (end < order.size() && result[order[end]].pos - result[order[first]].pos <= spread) { ++end; }
		if (end == order.size()) { break; } // nothing follows the last chord

		const int next = result[order[end]].pos;
		for (std::size_t i = first; i < end; ++i)
		{
			auto& timing = result[order[i]];
			const int wanted = next - timing.pos;
			if (wanted > timing.length && wanted - timing.length <= maxGap)
			{
				// never run into a later note of the same key, even one outside the selection
				const auto& positions = keyStarts[m_entries[order[i]].original.key()];
				const auto later = positions.upper_bound(timing.pos);
				const int limit = later == positions.end() ? wanted : std::min(wanted, *later - timing.pos);
				timing.length = std::max(timing.length, limit);
			}
			else if (wanted < timing.length && m_trimBox->isChecked())
			{
				timing.length = std::max(1, wanted);
			}
		}
		first = end;
	}
	return result;
}


//! Writes either the original or the articulated version of every note into the clip
void ArticulateDialog::showState(bool articulated)
{
	std::vector<Timing> timings;
	if (articulated) { timings = articulate(); }

	for (std::size_t i = 0; i < m_entries.size(); ++i)
	{
		auto& entry = m_entries[i];
		Note note(entry.original);
		if (articulated)
		{
			note.setPos(TimePos(timings[i].pos));
			note.setLength(TimePos(timings[i].length));
		}
		if (note.pos() == entry.current->pos() && note.length() == entry.current->length()) { continue; }

		m_clip->removeNote(entry.current);
		entry.current = m_clip->addNote(note, false);
	}

	if (m_onChanged) { m_onChanged(); }
}


void ArticulateDialog::refresh()
{
	const auto timings = articulate();
	int changed = 0;
	for (std::size_t i = 0; i < m_entries.size(); ++i)
	{
		const auto& original = m_entries[i].original;
		if (timings[i].pos != static_cast<int>(original.pos().getTicks())
			|| timings[i].length != static_cast<int>(original.length().getTicks()))
		{
			++changed;
		}
	}
	m_summary->setText(tr("Notes changed: %1").arg(changed));

	const bool fit = m_fitBox->isChecked();
	m_timingBox->setEnabled(!fit);

	const double average = fit ? planFit(playingOrder()).average : 0;
	const int target = m_fitCombo->currentData().toInt();
	if (!fit) { m_fitLabel->clear(); }
	else if (average <= 0) { m_fitLabel->setText(tr("Needs at least two notes or chords.")); }
	else if (target == 0)
	{
		m_fitLabel->setText(tr("Average step: %1 ticks. Your speed and the tempo stay as they are.")
			.arg(average, 0, 'f', 1));
	}
	else
	{
		const double tempo = Engine::getSong()->getTempo() * target / average;
		m_fitLabel->setText(tr("Average step now: %1 ticks. To keep the same speed, set the tempo to about %2 BPM.")
			.arg(average, 0, 'f', 1).arg(std::lround(tempo)));
	}
	m_fitLabel->setVisible(fit);

	showState(m_previewBox->isChecked());
}


void ArticulateDialog::onApply()
{
	stopPreviewPlayback();

	// the checkpoint holds the original notes, so one undo reverts the whole operation
	showState(false);
	m_clip->addJournalCheckPoint();
	showState(true);

	accept();
}


void ArticulateDialog::reject()
{
	stopPreviewPlayback();
	showState(false);
	QDialog::reject();
}


void ArticulateDialog::stopPreviewPlayback()
{
	if (m_playButton->isChecked()) { m_playButton->setChecked(false); }
}

} // namespace lmms::gui
