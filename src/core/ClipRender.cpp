/*
 * ClipRender.cpp - renders a MIDI clip to an audio clip, and turns it back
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

#include "ClipRender.h"

#include <algorithm>

#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QHash>

#include "AudioBuffer.h"
#include "AudioBusHandle.h"
#include "AudioEngine.h"
#include "AutomationClip.h"
#include "ConfigManager.h"
#include "EffectChain.h"
#include "Engine.h"
#include "GuiApplication.h"
#include "Instrument.h"
#include "InstrumentTrack.h"
#include "MidiClip.h"
#include "Mixer.h"
#include "MixerView.h"
#include "PathUtil.h"
#include "PatternStore.h"
#include "ProjectJournal.h"
#include "RenderManager.h"
#include "SampleClip.h"
#include "SampleTrack.h"
#include "Song.h"
#include "volume.h"

namespace lmms
{

RenderCapture::RenderCapture(const AudioBusHandle* bus, const MixerChannel* channel)
	: m_bus(bus)
	, m_channel(channel)
	, m_period(Engine::audioEngine()->framesPerPeriod())
{
}


RenderCapture::RenderCapture(InputOf input)
	: RenderCapture(nullptr)
{
	m_inputOf = input.channel;
}


void RenderCapture::beginPeriod()
{
	std::fill(m_period.begin(), m_period.end(), SampleFrame{});
}


namespace
{

//! Copies the first two channels of @a buffer, with a gain per frame
template<typename Gain>
void copyStereo(const AudioBuffer& buffer, std::vector<SampleFrame>& destination, const Gain& gain)
{
	const auto planar = buffer.groupBuffers(0);
	const auto left = planar.bufferPtr(0);
	const auto right = planar.bufferPtr(1);
	for (std::size_t frame = 0; frame < destination.size(); ++frame)
	{
		const float g = gain(frame);
		destination[frame] = SampleFrame{left[frame] * g, right[frame] * g};
	}
}

} // namespace


bool RenderCapture::busOutput(const AudioBusHandle* bus, mix_ch_t destination, const AudioBuffer& buffer)
{
	if (!m_channel)
	{
		if (bus == m_bus) { copyStereo(buffer, m_period, [](std::size_t) { return 1.f; }); }
		return true;
	}
	return bus == m_bus || destination != m_channel->index();
}


void RenderCapture::channelInput(const MixerChannel* channel, const AudioBuffer& buffer)
{
	if (channel == m_inputOf) { copyStereo(buffer, m_period, [](std::size_t) { return 1.f; }); }
}


void RenderCapture::channelOutput(const AudioBuffer& buffer, FloatModel& volume)
{
	const auto exact = volume.valueBuffer();
	const float fixed = volume.value();
	copyStereo(buffer, m_period, [&](std::size_t frame) { return exact ? exact->values()[frame] : fixed; });
}


namespace ClipRender
{

namespace
{

//! The project folder a save is writing to, empty outside of saving
QString s_savingFolder;

//! The folder of the open project, or an empty string if it has not been saved
QString projectFolder()
{
	const auto file = Engine::getSong()->projectFileName();
	if (file.isEmpty()) { return {}; }
	// a recovered project has no folder of its own yet
	const auto info = QFileInfo{file};
	if (info.absoluteFilePath() == QFileInfo{ConfigManager::inst()->recoveryFile()}.absoluteFilePath()) { return {}; }
	return info.absolutePath();
}


QString temporaryFolder()
{
	return QDir::tempPath() + "/lmms-renders";
}


QString inFolder(const QString& folder, const QString& projectDirectory)
{
	return QDir::cleanPath(QFileInfo{folder}.isAbsolute() ? folder : projectDirectory + "/" + folder);
}


bool isInside(const QString& file, const QString& folder)
{
	const auto relative = QDir{folder}.relativeFilePath(file);
	return !relative.startsWith("..") && !QFileInfo{relative}.isAbsolute();
}


//! @a stem.wav in @a folder, numbered so that nothing is overwritten
QString unusedPath(const QString& folder, const QString& stem)
{
	auto path = QString{"%1/%2.wav"}.arg(folder, stem);
	for (int number = 2; QFile::exists(path); ++number)
	{
		path = QString{"%1/%2_%3.wav"}.arg(folder, stem).arg(number);
	}
	return path;
}


std::vector<SampleClip*> renderedClips()
{
	std::vector<SampleClip*> result;
	const auto collect = [&result](const TrackContainer::TrackList& tracks)
	{
		for (const auto track : tracks)
		{
			if (track->type() != Track::Type::Sample) { continue; }
			for (const auto clip : track->getClips())
			{
				const auto sample = static_cast<SampleClip*>(clip);
				if (sample->renderOrigin()) { result.push_back(sample); }
			}
		}
	};
	collect(Engine::getSong()->tracks());
	collect(Engine::patternStore()->tracks());
	return result;
}


Track* findTrack(const QString& permanentId)
{
	if (permanentId.isEmpty()) { return nullptr; }
	for (const auto container : {static_cast<TrackContainer*>(Engine::getSong()),
		static_cast<TrackContainer*>(Engine::patternStore())})
	{
		for (const auto track : container->tracks())
		{
			if (track->existingPermanentId() == permanentId) { return track; }
		}
	}
	return nullptr;
}


Clip* findClip(const Track* track, jo_id_t id)
{
	for (const auto clip : track->getClips())
	{
		if (clip->id() == id) { return clip; }
	}
	return nullptr;
}


//! The settings of a track or clip, detached from the project
QDomDocument save(SerializingObject& object, const QString& tag)
{
	QDomDocument document;
	// saveSettings() itself is protected here
	auto parent = document.createElement(tag);
	auto element = object.saveState(document, parent);
	element.setTagName(tag);
	document.appendChild(element);
	return document;
}


//! Keeps the parts of a swap from becoming undo steps of their own
class QuietJournal
{
public:
	QuietJournal()
		: m_was(Engine::projectJournal()->isJournalling())
	{
		Engine::projectJournal()->setJournalling(false);
	}
	~QuietJournal() { Engine::projectJournal()->setJournalling(m_was); }
	QuietJournal(const QuietJournal&) = delete;
	QuietJournal& operator=(const QuietJournal&) = delete;

private:
	bool m_was;
};


//! A mixer channel with no effects that sends to where another one does
struct ChannelCopy
{
	QString name;
	std::optional<QColor> color;
	std::vector<std::pair<MixerChannel*, float>> sends;
	MixerChannel* made = nullptr;

	static int indexOf(const MixerChannel* channel)
	{
		const auto mixer = Engine::mixer();
		for (int i = 0; i < static_cast<int>(mixer->numChannels()); ++i)
		{
			if (mixer->mixerChannel(i) == channel) { return i; }
		}
		return -1;
	}

	int create()
	{
		const auto mixer = Engine::mixer();
		const auto view = gui::getGUI() ? gui::getGUI()->mixerView() : nullptr;
		const int index = view ? view->addNewChannel() : mixer->createChannel();
		made = mixer->mixerChannel(index);

		const auto guard = Engine::audioEngine()->requestChangesGuard();
		made->m_name = name;
		made->setColor(color);
		while (!made->m_sends.empty()) { mixer->deleteChannelSend(made->m_sends.front()); }
		for (const auto& [receiver, amount] : sends)
		{
			const int to = indexOf(receiver);
			if (to >= 0) { mixer->createChannelSend(index, to, amount); }
		}
		if (view) { view->refreshDisplay(); }
		return index;
	}

	//! Removes the channel again, unless something else has started to use it
	void remove()
	{
		const int index = made ? indexOf(made) : -1;
		made = nullptr;
		if (index <= 0) { return; }
		const auto mixer = Engine::mixer();
		const auto channel = mixer->mixerChannel(index);
		// in use by a track, fed by another channel, or given effects
		for (const auto container : {static_cast<TrackContainer*>(Engine::getSong()),
			static_cast<TrackContainer*>(Engine::patternStore())})
		{
			for (const auto track : container->tracks())
			{
				const auto instrument = dynamic_cast<InstrumentTrack*>(track);
				const auto sample = dynamic_cast<SampleTrack*>(track);
				const auto model = instrument ? instrument->mixerChannelModel()
					: sample ? sample->mixerChannelModel() : nullptr;
				if (model && model->value() == index) { return; }
			}
		}
		if (!channel->m_receives.empty() || !channel->m_fxChain.isEmpty()) { return; }
		if (const auto view = gui::getGUI() ? gui::getGUI()->mixerView() : nullptr) { view->deleteChannel(index); }
		else { mixer->deleteChannel(index); }
	}
};


/**
 * Swaps a MIDI clip on an instrument track for an audio clip on a sample track, or the other way round.
 * Each side is kept as saved settings while it is not in the song.
 */
class Swap : public JournalAction
{
public:
	//! The audio track was made for this swap and goes away with the audio
	bool wholeTrack = true;
	//! Whether doing the step puts audio in place of MIDI, or MIDI in place of audio
	bool toAudio = true;

	QString midiTrack;
	QDomDocument midiClip;
	jo_id_t midiId = 0;

	QString audioTrack;
	//! The track with its clip if wholeTrack, else the clip
	QDomDocument audio;
	jo_id_t audioTrackId = 0;
	jo_id_t audioClipId = 0;
	std::optional<ChannelCopy> channel;

	bool undo() override { return toAudio ? showMidi() : showAudio(); }
	bool redo() override { return toAudio ? showAudio() : showMidi(); }

	bool showAudio()
	{
		const auto source = findTrack(midiTrack);
		const auto clip = source ? findClip(source, midiId) : nullptr;
		if (!clip) { return false; }
		auto track = wholeTrack ? nullptr : findTrack(audioTrack);
		if (!wholeTrack && !track) { return false; }

		Engine::getSong()->stop();
		midiClip = save(*clip, "midiclip");

		if (wholeTrack)
		{
			const int index = channel ? channel->create() : -1;
			track = Track::create(audio.documentElement(), Engine::getSong());
			if (!track) { return false; }
			track->reclaimId(audioTrackId);
			if (const auto sample = dynamic_cast<SampleTrack*>(track); sample && index >= 0)
			{
				sample->mixerChannelModel()->setValue(index);
			}
			if (track->numOfClips() > 0) { track->getClip(0)->reclaimId(audioClipId); }
		}
		else
		{
			const auto added = track->createClip(TimePos{0});
			added->restoreState(audio.documentElement());
			added->reclaimId(audioClipId);
		}

		remove(clip);
		AutomationClip::resolveAllIDs();
		return true;
	}

	bool showMidi()
	{
		const auto source = dynamic_cast<InstrumentTrack*>(findTrack(midiTrack));
		const auto track = dynamic_cast<SampleTrack*>(findTrack(audioTrack));
		const auto clip = track ? findClip(track, audioClipId) : nullptr;
		if (!source || !clip) { return false; }

		Engine::getSong()->stop();
		// an audio track that has since been given other work stays
		const bool removeTrack = wholeTrack && track->numOfClips() == 1;
		if (removeTrack)
		{
			audio = QDomDocument{};
			auto element = audio.createElement("track");
			audio.appendChild(element);
			track->saveSettings(audio, element);
		}
		else
		{
			audio = save(*clip, "sampleclip");
			wholeTrack = false;
		}

		const auto added = source->createClip(TimePos{0});
		added->restoreState(midiClip.documentElement());
		if (midiId) { added->reclaimId(midiId); }
		else { midiId = added->id(); }

		if (removeTrack)
		{
			delete track;
			if (channel) { channel->remove(); }
		}
		else { remove(clip); }
		AutomationClip::resolveAllIDs();
		return true;
	}

private:
	static void remove(Clip* clip)
	{
		const auto guard = Engine::audioEngine()->requestChangesGuard();
		delete clip;
	}
};

} // namespace


QString renderBlocker(const MidiClip* clip)
{
	const auto song = Engine::getSong();
	const auto track = clip->instrumentTrack();
	if (song->isExporting()) { return Job::tr("Wait for the running export to finish."); }
	if (track->trackContainer() != song) { return Job::tr("Clips in the Pattern Editor cannot be rendered."); }
	if (!track->instrument()) { return Job::tr("The track has no instrument."); }
	if (track->isMuted()) { return Job::tr("The track is muted. Unmute it, or end the solo of another track."); }
	if (clip->isMuted()) { return Job::tr("The clip is muted."); }
	if (clip->notes().empty()) { return Job::tr("The clip has no notes."); }
	return {};
}


QString mixerBlocker(InstrumentTrack* track)
{
	if (track->mixerChannelModel()->isAutomatedOrControlled())
	{
		return Job::tr("The track's mixer channel is automated or controlled.");
	}
	const int index = track->mixerChannelModel()->value();
	if (index == 0) { return Job::tr("The track goes straight to Master, whose effects are never baked in."); }
	const auto channel = Engine::mixer()->mixerChannel(index);
	if (channel->m_muteModel.value()) { return Job::tr("The mixer channel is muted."); }
	for (const auto route : channel->m_sends)
	{
		if (route->amount()->isAutomatedOrControlled())
		{
			return Job::tr("A send amount of the mixer channel is automated or controlled.");
		}
	}
	return {};
}


QString mixerNote(InstrumentTrack* track)
{
	const int index = track->mixerChannelModel()->value();
	if (index == 0) { return {}; }
	bool shared = !Engine::mixer()->mixerChannel(index)->m_receives.empty();
	for (const auto container : {static_cast<TrackContainer*>(Engine::getSong()),
		static_cast<TrackContainer*>(Engine::patternStore())})
	{
		for (const auto other : container->tracks())
		{
			if (other == track) { continue; }
			const auto instrument = dynamic_cast<InstrumentTrack*>(other);
			const auto sample = dynamic_cast<SampleTrack*>(other);
			const auto model = instrument ? instrument->mixerChannelModel()
				: sample ? sample->mixerChannelModel() : nullptr;
			shared = shared || (model && model->value() == index);
		}
	}
	return shared ? Job::tr("Other tracks or channels also feed this mixer channel. Its effects, such as a "
		"compressor or distortion, may sound different on this clip alone.") : QString{};
}


QString renderFolder()
{
	const auto folder = ConfigManager::inst()->value("paths", "renderfolder").trimmed();
	return folder.isEmpty() ? QStringLiteral("Audio") : QDir::fromNativeSeparators(folder);
}


void setRenderFolder(const QString& folder)
{
	ConfigManager::inst()->setValue("paths", "renderfolder", QDir::fromNativeSeparators(folder.trimmed()));
}


QString newRenderPath(const QString& trackName)
{
	const auto project = projectFolder();
	const auto folder = project.isEmpty() ? temporaryFolder() : inFolder(renderFolder(), project);
	if (!QDir{}.mkpath(folder)) { return {}; }

	// keep letters of any language, drop what file systems do not take
	QString name;
	for (const auto c : trackName)
	{
		if (c.unicode() >= 32 && !QStringLiteral("\\/:*?\"<>|").contains(c)) { name += c; }
	}
	name = name.trimmed().left(80);
	while (name.endsWith('.') || name.endsWith(' ')) { name.chop(1); }
	if (name.isEmpty()) { name = QStringLiteral("track"); }

	return unusedPath(folder, "Rendered_" + name);
}


SampleClip* replaceWithAudio(MidiClip* clip, const QString& audioFile, bool includeMixer)
{
	const auto song = Engine::getSong();
	const auto source = clip->instrumentTrack();
	const int channelIndex = source->mixerChannelModel()->value();

	auto swap = std::make_shared<Swap>();
	swap->midiTrack = source->permanentId();
	swap->midiId = clip->id();
	swap->midiClip = save(*clip, "midiclip");

	// Where the audio goes. A channel whose effects are baked in must not be run through them again.
	int destination = channelIndex;
	if (includeMixer)
	{
		const auto channel = Engine::mixer()->mixerChannel(channelIndex);
		const auto& sends = channel->m_sends;
		const bool plain = sends.size() == 1 && sends.front()->receiverIndex() == 0
			&& sends.front()->amount()->value() == 1.f;
		destination = 0;
		if (!plain)
		{
			swap->channel = ChannelCopy{Job::tr("%1 (rendered)").arg(channel->m_name), channel->color(), {}};
			for (const auto route : sends)
			{
				swap->channel->sends.emplace_back(route->receiver(), route->amount()->value());
			}
		}
	}

	SampleClip* audio = nullptr;
	{
		const QuietJournal quiet;
		auto track = static_cast<SampleTrack*>(Track::create(Track::Type::Sample, song));
		track->setName(Job::tr("%1 (rendered)").arg(source->name()));
		track->setColor(source->color());

		audio = static_cast<SampleClip*>(track->createClip(clip->startPosition()));
		audio->setSampleFile(audioFile);
		if (audio->sampleFile().isEmpty())
		{
			delete track;
			return nullptr;
		}
		audio->setRenderOrigin(SampleClip::RenderOrigin{swap->midiClip.toString(-1), swap->midiTrack});
		audio->setColor(clip->color());

		if (swap->channel) { destination = swap->channel->create(); }
		track->mixerChannelModel()->setValue(destination);

		swap->audioTrack = track->permanentId();
		swap->audioTrackId = track->id();
		swap->audioClipId = audio->id();

		song->stop();
		const auto guard = Engine::audioEngine()->requestChangesGuard();
		delete clip;
	}

	Engine::projectJournal()->addAction(swap);
	song->setModified();
	return audio;
}


InstrumentTrack* sourceTrack(const SampleClip* clip)
{
	if (!clip->renderOrigin()) { return nullptr; }
	return dynamic_cast<InstrumentTrack*>(findTrack(clip->renderOrigin()->trackId));
}


MidiClip* restore(SampleClip* clip, InstrumentTrack* target)
{
	if (!clip->renderOrigin() || !target) { return nullptr; }
	auto midi = QDomDocument{};
	if (!midi.setContent(clip->renderOrigin()->midiClip)) { return nullptr; }

	const auto song = Engine::getSong();
	const auto track = static_cast<SampleTrack*>(clip->getTrack());

	// A track that holds nothing but this clip, and that nobody has changed, goes with it
	const bool untouched = track->numOfClips() == 1 && track->audioBusHandle()->effects()->isEmpty()
		&& track->volumeModel()->value() == DefaultVolume && !track->volumeModel()->isAutomatedOrControlled()
		&& track->panningModel()->value() == DefaultPanning && !track->panningModel()->isAutomatedOrControlled();

	auto swap = std::make_shared<Swap>();
	swap->toAudio = false;
	swap->wholeTrack = untouched;
	swap->midiTrack = target->permanentId();
	swap->audioTrack = track->permanentId();
	swap->audioTrackId = track->id();
	swap->audioClipId = clip->id();

	// where the audio's first frame now is, even if its left edge has been trimmed away
	const int origin = std::max(0,
		static_cast<int>(clip->startPosition()) + static_cast<int>(clip->startTimeOffset()));
	auto element = midi.documentElement();
	element.setAttribute("pos", origin);
	if (clip->isMuted()) { element.setAttribute("muted", 1); }
	swap->midiClip = midi;

	{
		const QuietJournal quiet;
		// this gives the restored clip its ID
		if (!swap->showMidi()) { return nullptr; }
	}
	Engine::projectJournal()->addAction(swap);
	song->setModified();
	return static_cast<MidiClip*>(findClip(target, swap->midiId));
}


QString storedPath(const QString& file)
{
	if (file.isEmpty()) { return file; }
	const auto absolute = QDir::cleanPath(PathUtil::toAbsolute(file));
	if (!s_savingFolder.isEmpty() && isInside(absolute, s_savingFolder))
	{
		return PathUtil::basePrefix(PathUtil::Base::LocalDir) + QDir{s_savingFolder}.relativeFilePath(absolute);
	}
	return absolute;
}


SaveScope::SaveScope(const QString& projectFile)
{
	const auto project = QFileInfo{projectFile}.absolutePath();
	const auto folder = inFolder(renderFolder(), project);
	// Renders in an absolute render folder stay where they are
	const bool fixedFolder = QFileInfo{renderFolder()}.isAbsolute();

	auto copies = QHash<QString, QString>{};
	for (const auto clip : renderedClips())
	{
		if (clip->isAudioMissing()) { continue; }
		const auto file = QDir::cleanPath(PathUtil::toAbsolute(clip->audioPath()));
		if (!QFile::exists(file) || isInside(file, project) || (fixedFolder && isInside(file, folder))) { continue; }

		if (!copies.contains(file))
		{
			if (!QDir{}.mkpath(folder)) { continue; }
			const auto copy = unusedPath(folder, QFileInfo{file}.completeBaseName());
			// if copying fails the clip keeps the full path to the original
			if (!QFile::copy(file, copy)) { continue; }
			copies.insert(file, copy);
		}
		m_moved.push_back({clip, clip->audioPath()});
		clip->relocate(copies.value(file));
	}
	s_savingFolder = project;
}


SaveScope::~SaveScope()
{
	s_savingFolder.clear();
	if (m_succeeded) { return; }
	for (const auto& moved : m_moved) { moved.clip->relocate(moved.previous); }
}


Job::Job(const AudioBusHandle* bus, const MixerChannel* channel, const TimePos& begin, const TimePos& end,
		const Clip* onlyClip, const QString& path)
	: m_capture(bus, channel)
	, m_begin(begin)
	, m_end(end)
	, m_onlyClip(onlyClip)
	, m_path(path)
{
}


Job::~Job()
{
	if (m_manager) { cancel(); }
}


void Job::start()
{
	const auto song = Engine::getSong();
	song->stop();
	m_previousPosition = song->getPlayPos(Song::PlayMode::Song);

	song->setExportLoop(false);
	song->setRenderBetweenMarkers(false);
	song->setExportTail(true);
	song->setLoopRenderCount(1);
	song->setExportRange(m_begin, m_end, m_onlyClip);
	Engine::audioEngine()->setRenderCapture(&m_capture);

	const auto settings = OutputSettings(Engine::audioEngine()->outputSampleRate(), static_cast<bitrate_t>(0),
		OutputSettings::BitDepth::Depth32Bit);
	m_manager = std::make_unique<RenderManager>(settings, ProjectRenderer::ExportFileFormat::Wave, m_path);
	m_manager->setSource(&m_capture);

	connect(m_manager.get(), &RenderManager::progressChanged, this, &Job::progressChanged);
	// queued, because the manager is deleted in there
	connect(m_manager.get(), &RenderManager::finished, this,
		[this] { end(m_manager && !m_manager->failed()); }, Qt::QueuedConnection);
	m_manager->renderProject();
}


void Job::cancel()
{
	if (!m_manager) { return; }
	m_manager->abortProcessing();
	disconnect(m_manager.get(), nullptr, this, nullptr);
	end(false);
}


void Job::end(bool succeeded)
{
	if (!m_manager) { return; }
	// closes the file and goes back to the audio device
	m_manager.reset();
	Engine::audioEngine()->setRenderCapture(nullptr);
	const auto song = Engine::getSong();
	song->clearExportRange();
	song->setPlayPos(m_previousPosition.getTicks(), Song::PlayMode::Song);

	succeeded = succeeded && QFileInfo::exists(m_path);
	if (!succeeded) { QFile::remove(m_path); }
	emit finished(succeeded);
}


} // namespace ClipRender

} // namespace lmms
