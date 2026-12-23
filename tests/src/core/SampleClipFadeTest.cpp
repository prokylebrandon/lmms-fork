/*
 * SampleClipFadeTest.cpp - clip fades and crossfades in the Song Editor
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

#include <QDomDocument>
#include <QtTest>

#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "AudioEngine.h"
#include "Engine.h"
#include "FadeCurve.h"
#include "SampleClip.h"
#include "SamplePlayHandle.h"
#include "SampleTrack.h"
#include "Song.h"

using namespace lmms;

namespace
{

//! A clip of constant level, one bar long
SampleClip* makeClip(SampleTrack& track, int position)
{
	const auto rate = Engine::audioEngine()->outputSampleRate();
	const auto length = TimePos::ticksPerBar();
	const auto frames = static_cast<std::size_t>(length * Engine::framesPerTick());
	auto data = std::vector<SampleFrame>(frames, SampleFrame{0.5f, 0.5f});

	auto clip = static_cast<SampleClip*>(track.createClip(position));
	clip->setSampleBuffer(std::make_shared<const SampleBuffer>(std::move(data), rate, "test.wav"));
	clip->changeLength(length);
	return clip;
}

//! The first period the clip plays
std::vector<SampleFrame> firstPeriod(SampleClip& clip)
{
	clip.updatePlaybackFades();
	clip.setSampleStartFrame(0);
	auto handle = SamplePlayHandle{&clip};
	auto buffer = std::vector<SampleFrame>(Engine::audioEngine()->framesPerPeriod());
	handle.play(buffer.data());
	return buffer;
}

} // namespace

class SampleClipFadeTest : public QObject
{
	Q_OBJECT
private slots:
	void initTestCase() { Engine::init(true); }
	void cleanupTestCase() { Engine::destroy(); }

	// QtTest's own messages may not reach the CI log
	void init() { log("start"); }
	void cleanup() { log(QTest::currentTestFailed() ? "FAILED" : "passed"); }

	void curvesKeepTheirEnds()
	{
		for (const auto curve : {-1.f, -0.5f, 0.f, 0.5f, 1.f})
		{
			QCOMPARE(fadeShape(0.0, curve), 0.0);
			QCOMPARE(fadeShape(1.0, curve), 1.0);
		}
		QCOMPARE(fadeShape(0.25, 0.f), 0.25);
		// Both sides of an equal-power crossfade add up to constant power
		const double in = fadeShape(0.3, EqualPowerFadeCurve);
		const double out = fadeShape(0.7, EqualPowerFadeCurve);
		QVERIFY(std::abs(in * in + out * out - 1.0) < 1e-9);
	}

	void clipsWithoutFadesPlayAndSaveAsBefore()
	{
		SampleTrack track(Engine::getSong());
		auto clip = makeClip(track, 0);

		for (const auto& frame : firstPeriod(*clip)) { QCOMPARE(frame.left(), 0.5f); }

		QDomDocument doc;
		auto saved = doc.createElement("sampleclip");
		clip->saveSettings(doc, saved);
		for (const auto name : {"fadein", "fadeout", "fadeincurve", "fadeoutcurve"})
		{
			QVERIFY(!saved.hasAttribute(name));
		}
	}

	void fadesShapeTheOutput()
	{
		SampleTrack track(Engine::getSong());
		auto clip = makeClip(track, 0);
		const int fadeTicks = clip->length() / 2;
		clip->setManualFades({fadeTicks, 0, 0.f, 0.f});

		const auto output = firstPeriod(*clip);
		const double fadeFrames = fadeTicks * static_cast<double>(Engine::framesPerTick());
		for (std::size_t i = 0; i < output.size(); ++i)
		{
			QVERIFY(std::abs(output[i].left() - 0.5 * static_cast<double>(i) / fadeFrames) < 1e-5);
		}
	}

	void fadesSurviveSaveAndCopy()
	{
		SampleTrack track(Engine::getSong());
		auto clip = makeClip(track, 0);
		clip->setManualFades({12, 24, -0.5f, 0.5f});

		QDomDocument doc;
		auto saved = doc.createElement("sampleclip");
		clip->saveSettings(doc, saved);
		auto loaded = static_cast<SampleClip*>(track.createClip(0));
		loaded->loadSettings(saved);
		const auto copy = std::unique_ptr<SampleClip>(clip->clone());

		for (const auto fades : {loaded->manualFades(), copy->manualFades()})
		{
			QCOMPARE(fades.in, 12);
			QCOMPARE(fades.out, 24);
			QCOMPARE(fades.inCurve, -0.5f);
			QCOMPARE(fades.outCurve, 0.5f);
		}

		// Loading settings without fades takes them away
		auto plain = doc.createElement("sampleclip");
		plain.setAttribute("len", 48);
		loaded->loadSettings(plain);
		QCOMPARE(loaded->manualFades().in, 0);
		QCOMPARE(loaded->manualFades().out, 0);
	}

	void automaticCrossfadeIsOptional()
	{
		SampleTrack track(Engine::getSong());
		const int bar = TimePos::ticksPerBar();
		auto first = makeClip(track, 0);
		auto second = makeClip(track, bar * 3 / 4);

		QVERIFY(!track.autoCrossfade());
		QCOMPARE(first->effectiveFades().out, 0);
		QCOMPARE(second->effectiveFades().in, 0);

		track.setAutoCrossfade(true);
		QCOMPARE(first->effectiveFades().out, bar / 4);
		QCOMPARE(first->effectiveFades().in, 0);
		QCOMPARE(second->effectiveFades().in, bar / 4);
		QCOMPARE(second->effectiveFades().inCurve, EqualPowerFadeCurve);

		// A fade set by hand wins
		second->setManualFades({10, 0, 0.f, 0.f});
		QCOMPARE(second->effectiveFades().in, 10);
		second->setManualFades({});

		// The crossfade follows a move
		second->movePosition(bar);
		QCOMPARE(first->effectiveFades().out, 0);
		QCOMPARE(second->effectiveFades().in, 0);
	}

	void crossfadeCanBeSetByHand()
	{
		SampleTrack track(Engine::getSong());
		const int bar = TimePos::ticksPerBar();
		auto first = makeClip(track, 0);
		auto second = makeClip(track, bar / 2);

		first->crossfadeWithOverlaps();
		QCOMPARE(first->manualFades().out, bar / 2);
		QCOMPARE(second->manualFades().in, bar / 2);
		QCOMPARE(first->manualFades().in, 0);
		QCOMPARE(second->manualFades().out, 0);
	}

	void trackSettingIsSavedOnlyWhenOn()
	{
		SampleTrack track(Engine::getSong());
		QDomDocument doc;

		auto off = doc.createElement("sampletrack");
		track.saveTrackSpecificSettings(doc, off, false);
		QVERIFY(!off.hasAttribute("autocrossfade"));

		track.setAutoCrossfade(true);
		auto on = doc.createElement("sampletrack");
		track.saveTrackSpecificSettings(doc, on, false);
		SampleTrack other(Engine::getSong());
		other.loadTrackSpecificSettings(on);
		QVERIFY(other.autoCrossfade());
		other.loadTrackSpecificSettings(off);
		QVERIFY(!other.autoCrossfade());
	}

private:
	static void log(const char* state)
	{
		std::fprintf(stderr, "Fade %s: %s\n", QTest::currentTestFunction(), state);
		std::fflush(stderr);
	}
};

QTEST_GUILESS_MAIN(SampleClipFadeTest)
#include "SampleClipFadeTest.moc"
