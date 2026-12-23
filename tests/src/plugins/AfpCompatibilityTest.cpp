/*
 * AfpCompatibilityTest.cpp - old AudioFileProcessor settings must keep producing the same samples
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

#include <QtTest>

#include <QCryptographicHash>
#include <QDataStream>
#include <QDomDocument>
#include <QFile>
#include <QTemporaryDir>

#include <algorithm>
#include <cstdio>
#include <vector>

#include "AudioEngine.h"
#include "AudioFileProcessor.h"
#include "Engine.h"
#include "InstrumentTrack.h"
#include "NotePlayHandle.h"
#include "SampleBuffer.h"
#include "Song.h"

namespace
{

struct Case
{
const char* name;
bool fromFile;
const char* overrides; // name=value pairs; an empty value removes the attribute
const char* expected;
};

const Case Cases[] = {
{"defaults", false, "", "2f2ba2c972e7aa20137e26c83750b65d282e17e9e0d3aac59397bf20a188f9fa"},
{"reversed_trimmed", false, "reversed=1 amp=150 sframe=0.1 eframe=0.9 lframe=0.1", "5fc1b9bbb9d1ac9ffe49e401872628b83a20e9c7eb349efc0fdad5fa1ce73bb0"},
{"loop", false, "looped=1 sframe=0.1 eframe=0.6 lframe=0.25", "3259d8c3a9628a61c5e1074ea9a3b1a896b30e9b6ed1c54c62796e3fd2751543"},
{"pingpong_sinc", false, "looped=2 eframe=0.6 lframe=0.25 interp=2", "9f0537e064416ec79f799045e840ee21ba3677a859581e13937ebef84b6dc6ad"},
{"stutter_zoh", false, "looped=1 stutter=1 eframe=0.7 interp=0", "8f7e748434556beca975eaeb8aa4ae8e821c286b7e8c0d8e9a93c6b0b1c09920"},
{"legacy_attributes", false, "looped=1 sframe=0.2 eframe=0.5 lframe= interp=", "f3353ba73605087bed960407cbd2e248459f7437bd5fa7b343bc67da95035158"},
{"file", true, "amp=80", "56c401b75596674c4ee80543a39925dfe4787f8b542277337614848701c6894f"},
{"file_reversed_loop", true, "reversed=1 looped=1 eframe=0.8 lframe=0.3", "1bd2bd4dda992028659999cfc0b4db00eac8bf2ca1cfa77afc308350220da9ba"},
};

QString embeddedSample()
{
std::vector<lmms::SampleFrame> frames;
for (int i = 0; i < 3000; ++i)
{
frames.emplace_back(static_cast<float>((i * 37) % 201 - 100) / 128.f,
static_cast<float>((i * 53) % 157 - 78) / 128.f);
}
return lmms::SampleBuffer{frames.data(), frames.size()}.toBase64();
}

bool writeWav(const QString& path)
{
QFile file(path);
if (!file.open(QIODevice::WriteOnly)) { return false; }

QDataStream out(&file);
out.setByteOrder(QDataStream::LittleEndian);
constexpr quint32 frames = 1500;
constexpr quint32 dataBytes = frames * 4;

out.writeRawData("RIFF", 4);
out << quint32{36 + dataBytes};
out.writeRawData("WAVEfmt ", 8);
out << quint32{16} << quint16{1} << quint16{2} << quint32{22050} << quint32{22050 * 4} << quint16{4} << quint16{16};
out.writeRawData("data", 4);
out << dataBytes;
for (int i = 0; i < static_cast<int>(frames); ++i)
{
out << static_cast<qint16>((i * 997) % 40001 - 20000) << static_cast<qint16>((i * 613) % 30011 - 15000);
}
return out.status() == QDataStream::Ok;
}

//! Loads the settings into a fresh instrument and plays two notes, one after the other
std::vector<lmms::SampleFrame> render(const Case& test, const QString& wavPath)
{
using namespace lmms;
InstrumentTrack track(Engine::getSong());
AudioFileProcessor afp(&track);

QDomDocument doc;
auto settings = doc.createElement("audiofileprocessor");
const auto attributes = QString("reversed=0 looped=0 amp=100 sframe=0 eframe=1 lframe=0 stutter=0 interp=1 ")
+ QString::fromLatin1(test.overrides);
for (const auto& pair : attributes.split(' ', Qt::SkipEmptyParts))
{
const auto name = pair.section('=', 0, 0);
const auto value = pair.section('=', 1);
if (value.isEmpty()) { settings.removeAttribute(name); }
else { settings.setAttribute(name, value); }
}
if (test.fromFile) { settings.setAttribute("src", wavPath); }
else { settings.setAttribute("sampledata", embeddedSample()); }
afp.loadSettings(settings);

const auto periodFrames = Engine::audioEngine()->framesPerPeriod();
std::vector<SampleFrame> period(periodFrames);
std::vector<SampleFrame> output;

for (const int transpose : {0, 7})
{
auto note = NotePlayHandlePool.construct(&track, f_cnt_t{0}, static_cast<f_cnt_t>(periodFrames) * 64,
Note(TimePos(192), TimePos(0), DefaultKey + transpose));
for (int i = 0; i < 16; ++i)
{
std::fill(period.begin(), period.end(), SampleFrame{});
afp.playNote(note, period.data());
output.insert(output.end(), period.begin(), period.end());
}
afp.deleteNotePluginData(note);
note->m_pluginData = nullptr;
NotePlayHandlePool.destroy(note);
}
return output;
}

//! Writes to stderr and flushes, so the line reaches the CI log even if the process stops right after
void logLine(const QString& line)
{
	std::fprintf(stderr, "AFP %s\n", qPrintable(line));
	std::fflush(stderr);
}

QByteArray hashOf(const std::vector<lmms::SampleFrame>& output)
{
const auto bytes = QByteArray(reinterpret_cast<const char*>(output.data()),
static_cast<int>(output.size() * sizeof(lmms::SampleFrame)));
return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

} // namespace

class AfpCompatibilityTest : public QObject
{
Q_OBJECT
private slots:
void initTestCase()
{
logLine("starting engine");
lmms::Engine::init(true);
logLine("engine started");
}

void cleanupTestCase()
{
lmms::Engine::destroy();
}

void oldSettingsProduceTheSameSamples()
{
QTemporaryDir dir;
QVERIFY(dir.isValid());
const auto wavPath = dir.filePath("source.wav");
QVERIFY(writeWav(wavPath));

QStringList actual;
bool matches = true;
for (const auto& test : Cases)
{
logLine(QString("case %1").arg(QString::fromLatin1(test.name)));
const auto output = render(test, wavPath);
const auto audible = std::any_of(output.begin(), output.end(),
[](const lmms::SampleFrame& frame) { return frame.left() != 0.f || frame.right() != 0.f; });
QVERIFY2(audible, test.name);

const auto hash = hashOf(output);
logLine(QString("hash %1 %2").arg(QString::fromLatin1(test.name), QString::fromLatin1(hash)));
QCOMPARE(hashOf(render(test, wavPath)), hash);
actual << QString("%1 %2").arg(QString::fromLatin1(test.name), QString::fromLatin1(hash));
matches = matches && hash == test.expected;
}

// The reference hashes come from the MSVC build. Other compilers may round differently.
#ifdef _MSC_VER
QVERIFY2(matches, qPrintable("output hashes:\n" + actual.join('\n')));
#else
Q_UNUSED(matches)
#endif
}

	void toolsAreSavedWithoutChangingTheOriginal()
	{
		using namespace lmms;
		InstrumentTrack track(Engine::getSong());
		AudioFileProcessor afp(&track);

		QDomDocument doc;
		auto input = doc.createElement("audiofileprocessor");
		afp.saveSettings(doc, input);
		input.setAttribute("sampledata", embeddedSample());
		const auto plain = input.cloneNode().toElement();
		afp.loadSettings(input);

		auto saved = doc.createElement("audiofileprocessor");
		afp.saveSettings(doc, saved);
		for (const auto name : {"normalize", "removedc", "swapstereo", "fadein", "fadeout"})
		{
			QVERIFY(!saved.hasAttribute(name));
		}

		input.setAttribute("normalize", "1");
		input.setAttribute("swapstereo", "1");
		input.setAttribute("fadein", "0.25");
		afp.loadSettings(input);

		saved = doc.createElement("audiofileprocessor");
		afp.saveSettings(doc, saved);
		QCOMPARE(saved.attribute("sampledata"), embeddedSample());
		QCOMPARE(saved.attribute("normalize"), QString("1"));
		QCOMPARE(saved.attribute("fadein"), QString("0.25"));
		QVERIFY(afp.sample().toBase64() != embeddedSample());

		afp.loadSettings(plain);
		QVERIFY(!afp.toolSettings().any());
		QCOMPARE(afp.sample().toBase64(), embeddedSample());
	}

	void stretchSettingsAreSavedAndAppliedOnLoad()
	{
		using namespace lmms;
		logLine("case stretch load");
		InstrumentTrack track(Engine::getSong());
		AudioFileProcessor afp(&track);
		const auto originalFrames = SampleBuffer::fromBase64(embeddedSample())->size();

		QDomDocument doc;
		auto input = doc.createElement("audiofileprocessor");
		afp.saveSettings(doc, input);
		input.setAttribute("sampledata", embeddedSample());
		const auto plain = input.cloneNode().toElement();
		afp.loadSettings(input);

		auto saved = doc.createElement("audiofileprocessor");
		afp.saveSettings(doc, saved);
		for (const auto name : {"stretchmode", "stretchsemitones", "stretchcents", "stretchtime"})
		{
			QVERIFY(!saved.hasAttribute(name));
		}

		input.setAttribute("stretchmode", "1");
		input.setAttribute("stretchsemitones", "3");
		input.setAttribute("stretchcents", "-20");
		input.setAttribute("stretchtime", "2");
		afp.loadSettings(input);

		// Loading must not leave anything running, or export could start too early
		QVERIFY(!afp.isProcessing());
		const auto ratio = TimeStretcher::isAvailable() ? 2 : 1;
		QCOMPARE(afp.sample().sampleSize(), originalFrames * ratio);
		QCOMPARE(afp.sample().endFrame(), static_cast<int>(originalFrames) * ratio);

		saved = doc.createElement("audiofileprocessor");
		afp.saveSettings(doc, saved);
		QCOMPARE(saved.attribute("sampledata"), embeddedSample());
		QCOMPARE(saved.attribute("stretchmode"), QString("1"));
		QCOMPARE(saved.attribute("stretchsemitones"), QString("3"));
		QCOMPARE(saved.attribute("stretchcents"), QString("-20"));
		QCOMPARE(saved.attribute("stretchtime"), QString("2"));

		// Settings without these attributes must give back exactly the old audio
		afp.loadSettings(plain);
		QVERIFY(!afp.stretchSettings().enabled);
		QCOMPARE(afp.sample().toBase64(), embeddedSample());
	}

	void stretchingRunsInTheBackground()
	{
		using namespace lmms;
		logLine("case stretch background");
		InstrumentTrack track(Engine::getSong());
		AudioFileProcessor afp(&track);

		QDomDocument doc;
		auto input = doc.createElement("audiofileprocessor");
		afp.saveSettings(doc, input);
		input.setAttribute("sampledata", embeddedSample());
		afp.loadSettings(input);
		const auto originalFrames = afp.sample().sampleSize();
		const auto available = TimeStretcher::isAvailable();

		afp.setStretchSettings({true, 0, 0, 2.0});
		// The old audio stays in place until the new audio is ready
		QCOMPARE(afp.isProcessing(), available);
		QCOMPARE(afp.sample().sampleSize(), originalFrames);

		// A newer request replaces the one still running
		afp.setStretchSettings({true, 0, 0, 3.0});
		TimeStretcher::finishPending();
		QVERIFY(!afp.isProcessing());
		QCOMPARE(afp.sample().sampleSize(), originalFrames * (available ? 3 : 1));

		// Without export asking for it, the result arrives through the event loop
		afp.setStretchSettings({true, 0, 0, 1.5});
		QTRY_VERIFY(!afp.isProcessing());
		QCOMPARE(afp.sample().sampleSize(), available ? originalFrames * 3 / 2 : originalFrames);

		afp.setStretchSettings({false, 0, 0, 1.5});
		QVERIFY(!afp.isProcessing());
		QCOMPARE(afp.sample().toBase64(), embeddedSample());

		// Destroying the instrument while it is working must be safe
		auto temporary = std::make_unique<AudioFileProcessor>(&track);
		temporary->loadSettings(input);
		temporary->setStretchSettings({true, 5, 0, 4.0});
		temporary.reset();
		TimeStretcher::finishPending();
	}
};

QTEST_GUILESS_MAIN(AfpCompatibilityTest)
#include "AfpCompatibilityTest.moc"
