#include <QtTest>

#include <memory>
#include <utility>
#include <vector>

#include "Engine.h"
#include "FadeCurve.h"
#include "SampleBuffer.h"
#include "SampleProcessor.h"

namespace
{

std::shared_ptr<const lmms::SampleBuffer> makeSource()
{
	std::vector<lmms::SampleFrame> frames{lmms::SampleFrame{0.5f, 0.1f}, lmms::SampleFrame{-0.25f, 0.3f}};
	return std::make_shared<const lmms::SampleBuffer>(std::move(frames), 44100, QStringLiteral("source.wav"));
}

} // namespace

class SampleProcessorTest : public QObject
{
	Q_OBJECT
private slots:
	void initTestCase() { lmms::Engine::init(true); }
	void cleanupTestCase() { lmms::Engine::destroy(); }

	void allOffReturnsTheSource()
	{
		const auto source = makeSource();
		QCOMPARE(lmms::SampleProcessor::process(source, {}).get(), source.get());
	}

	void normalizeAndSwapWorkOnACopy()
	{
		const auto source = makeSource();
		auto tools = lmms::SampleToolSettings{};
		tools.normalize = true;
		tools.swapStereo = true;
		const auto result = lmms::SampleProcessor::process(source, tools);

		QCOMPARE(result->data()[0].left(), 0.2f);
		QCOMPARE(result->data()[0].right(), 1.0f);
		QCOMPARE(result->audioFile(), source->audioFile());
		QCOMPARE(source->data()[0].left(), 0.5f);
	}

	void removesDcOffset()
	{
		auto tools = lmms::SampleToolSettings{};
		tools.removeDcOffset = true;
		const auto result = lmms::SampleProcessor::process(makeSource(), tools);

		QCOMPARE(result->data()[0].left(), 0.375f);
		QCOMPARE(result->data()[1].left(), -0.375f);
	}

	void fadeGainRamps()
	{
		QCOMPARE(lmms::fadeGain(0, 0, 100, 10, 10), 0.0f);
		QCOMPARE(lmms::fadeGain(5, 0, 100, 10, 10), 0.5f);
		QCOMPARE(lmms::fadeGain(50, 0, 100, 10, 10), 1.0f);
		QCOMPARE(lmms::fadeGain(99, 0, 100, 10, 10), 0.0f);
		QCOMPARE(lmms::fadeGain(-5, 0, 100, 0, 0), 1.0f);
	}
};

QTEST_GUILESS_MAIN(SampleProcessorTest)
#include "SampleProcessorTest.moc"
