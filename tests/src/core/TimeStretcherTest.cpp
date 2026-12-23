/*
 * TimeStretcherTest.cpp - pitch and time stretching of samples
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

#include <atomic>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <vector>

#include "TimeStretcher.h"

using lmms::SampleBuffer;
using lmms::SampleFrame;
using lmms::StretchSettings;
namespace TimeStretcher = lmms::TimeStretcher;

namespace
{

constexpr auto SampleRate = 44100;

//! One second of a sine wave on the left channel only
std::shared_ptr<const SampleBuffer> sine(double frequency, int frames = SampleRate)
{
	auto data = std::vector<SampleFrame>(frames);
	for (int i = 0; i < frames; ++i)
	{
		data[i] = SampleFrame{
			static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * frequency * i / SampleRate)), 0.f};
	}
	return std::make_shared<const SampleBuffer>(std::move(data), SampleRate, "sine.wav");
}

//! Measured from upward zero crossings, away from the ends where stretching is least exact
double frequencyOf(const SampleBuffer& buffer)
{
	const auto begin = buffer.size() / 4;
	const auto end = buffer.size() * 3 / 4;
	int crossings = 0;
	for (auto i = begin + 1; i < end; ++i)
	{
		if (buffer.data()[i - 1].left() < 0.f && buffer.data()[i].left() >= 0.f) { ++crossings; }
	}
	return crossings * static_cast<double>(SampleRate) / static_cast<double>(end - begin);
}

//! The engine in old libraries is noticeably less exact, above all when shortening or lowering
bool isNear(double measured, double expected)
{
	const auto tolerance = TimeStretcher::hasHighQualityEngine() ? 0.015 : 0.06;
	return std::abs(measured - expected) < expected * tolerance;
}

StretchSettings stretch(int semitones, int cents, double timeRatio)
{
	return {true, semitones, cents, timeRatio};
}

} // namespace

class TimeStretcherTest : public QObject
{
	Q_OBJECT
private slots:
	// QtTest's own messages may not reach the CI log
	void init() { log("start"); }
	void cleanup() { log(QTest::currentTestFailed() ? "FAILED" : "passed"); }

	void nothingToDoReturnsTheSource()
	{
		const auto source = sine(440);
		QCOMPARE(TimeStretcher::process(source, {}).get(), source.get());
		QCOMPARE(TimeStretcher::process(source, stretch(0, 0, 1.0)).get(), source.get());
		// Resample mode ignores the values
		QCOMPARE(TimeStretcher::process(source, {false, 5, 10, 2.0}).get(), source.get());
	}

	void withoutTheLibraryTheAudioIsLeftAlone()
	{
		if (TimeStretcher::isAvailable()) { QSKIP("Rubber Band is available"); }
		const auto source = sine(440);
		QCOMPARE(TimeStretcher::process(source, stretch(3, 0, 2.0)).get(), source.get());
	}

	void lengthFollowsTheTimeRatio()
	{
		if (!TimeStretcher::isAvailable()) { QSKIP("No Rubber Band"); }
		const auto source = sine(440);
		for (const auto ratio : {0.25, 0.5, 1.5, 4.0})
		{
			const auto result = TimeStretcher::process(source, stretch(0, 0, ratio));
			QVERIFY(result);
			QCOMPARE(result->size(), static_cast<std::size_t>(std::llround(SampleRate * ratio)));
			QCOMPARE(result->sampleRate(), source->sampleRate());
			QCOMPARE(result->audioFile(), source->audioFile());
			QVERIFY(isNear(frequencyOf(*result), 440));
		}
	}

	void pitchChangesWhileLengthStays()
	{
		if (!TimeStretcher::isAvailable()) { QSKIP("No Rubber Band"); }
		const auto source = sine(440);

		const auto up = TimeStretcher::process(source, stretch(12, 0, 1.0));
		QVERIFY(up);
		QCOMPARE(up->size(), source->size());
		QVERIFY(isNear(frequencyOf(*up), 880));

		const auto down = TimeStretcher::process(source, stretch(-11, -100, 1.0));
		QVERIFY(down);
		QCOMPARE(down->size(), source->size());
		QVERIFY(isNear(frequencyOf(*down), 220));

		// The silent channel stays silent
		for (const auto& frame : *up) { QVERIFY(std::abs(frame.right()) < 0.001f); }
	}

	void veryShortSamplesKeepAnExactLength()
	{
		if (!TimeStretcher::isAvailable()) { QSKIP("No Rubber Band"); }
		for (const auto frames : {1, 10, 500})
		{
			const auto result = TimeStretcher::process(sine(440, frames), stretch(2, 0, 2.0));
			QVERIFY(result);
			QCOMPARE(result->size(), static_cast<std::size_t>(frames * 2));
			for (const auto& frame : *result) { QVERIFY(std::isfinite(frame.left())); }
		}
	}

	void cancellingReturnsNothing()
	{
		if (!TimeStretcher::isAvailable()) { QSKIP("No Rubber Band"); }
		const auto cancel = std::atomic<bool>{true};
		QVERIFY(!TimeStretcher::process(sine(440), stretch(0, 0, 2.0), &cancel));
	}

	void pendingWorkIsFinishedOnce()
	{
		int calls = 0;
		const int first = 0;
		const int second = 0;
		TimeStretcher::addPending(&first, [&calls] { ++calls; });
		TimeStretcher::addPending(&second, [&calls] { calls += 10; });
		TimeStretcher::removePending(&second);
		TimeStretcher::finishPending();
		TimeStretcher::finishPending();
		QCOMPARE(calls, 1);
	}

private:
	static void log(const char* state)
	{
		std::fprintf(stderr, "Stretch %s: %s\n", QTest::currentTestFunction(), state);
		std::fflush(stderr);
	}
};

QTEST_GUILESS_MAIN(TimeStretcherTest)
#include "TimeStretcherTest.moc"
