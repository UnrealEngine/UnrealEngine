// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceTickOffsetBuffer.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Cadence::Tests::Private::TickOffsetBufferTest
{
	static constexpr float Frame = 1.0f / 30.0f;

	/** A 30 Hz step, so the default ceiling of 90 ms is three steps; the static buffer at the ceiling, as the fixed tick's is; a shrink time of three seconds keeps the runs short. */
	static FCadenceTickOffsetBuffer::FSettings Settings(float MaxMs = 90.0f, float MinMs = 0.0f)
	{
		FCadenceTickOffsetBuffer::FSettings Result;
		Result.StepSeconds = Frame;
		Result.StaticMs = MaxMs;
		Result.MinMs = MinMs;
		Result.MaxMs = MaxMs;
		Result.GrowSteps = 0.2f;
		Result.ShrinkSeconds = 3.0f;
		return Result;
	}

	/** Seconds of frames that each carry Slack (unset = no arrival); returns the net change in steps. */
	static int32 Run(FCadenceTickOffsetBuffer& Buffer, const FCadenceTickOffsetBuffer::FSettings& InSettings, float Seconds, TOptional<int32> Slack)
	{
		int32 Change = 0;
		const int32 NumFrames = FMath::RoundToInt32(Seconds / InSettings.StepSeconds);
		for (int32 Index = 0; Index < NumFrames; ++Index)
		{
			Change += Buffer.Update(Slack, InSettings.StepSeconds, InSettings);
		}
		return Change;
	}

	/** What ReadSlack returns when there is nothing to read. */
	static constexpr int32 NoSample = 12345;

	/** The least slack Arrivals sampled since the last read. */
	static int32 ReadSlack(FCadenceInputArrivalSlack& Arrivals)
	{
		int32 Slack = 0;
		return Arrivals.Consume(Slack) ? Slack : NoSample;
	}

	/** Seconds of arrivals just in time, every LateEveryFrames-th one late; returns the net change in steps. */
	static int32 RunWithLate(FCadenceTickOffsetBuffer& Buffer, const FCadenceTickOffsetBuffer::FSettings& InSettings, float Seconds, int32 LateEveryFrames)
	{
		int32 Change = 0;
		const int32 NumFrames = FMath::RoundToInt32(Seconds / InSettings.StepSeconds);
		for (int32 Index = 0; Index < NumFrames; ++Index)
		{
			Change += Buffer.Update((Index % LateEveryFrames == 0) ? -1 : 0, InSettings.StepSeconds, InSettings);
		}
		return Change;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceTickOffsetBufferShrinkTest, "Cadence.Unit.TickOffsetBuffer.Shrink", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceTickOffsetBufferShrinkTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Tests::Private::TickOffsetBufferTest;
	const FCadenceTickOffsetBuffer::FSettings S = Settings();
	FCadenceTickOffsetBuffer Buffer;
	TestEqual(TEXT("unset reads the ceiling"), Buffer.GetSteps(S), 3);
	TestEqual(TEXT("the first update starts at the ceiling"), Buffer.Update(TOptional<int32>(), Frame, S), 0);
	TestEqual(TEXT("still the ceiling"), Buffer.GetMilliseconds(S), 90.0f);

	TestEqual(TEXT("less than the shrink time of slack leaves the step"), Run(Buffer, S, 2.5f, 2), 0);
	TestTrue(TEXT("while the milliseconds already came down inside it"), Buffer.GetMilliseconds(S) < 70.0f);
	TestEqual(TEXT("the shrink time of slack drops one step"), Run(Buffer, S, 1.0f, 2), -1);
	TestEqual(TEXT("two steps"), Buffer.GetSteps(S), 2);
	TestEqual(TEXT("a step per shrink time while the arrivals keep one to spare, down to the floor"), Run(Buffer, S, 6.5f, 5), -2);
	TestEqual(TEXT("the floor"), Buffer.GetSteps(S), 0);
	TestEqual(TEXT("never below the floor"), Run(Buffer, S, 10.0f, 5), 0);

	FCadenceTickOffsetBuffer JustInTime;
	TestEqual(TEXT("arrivals just in time never leave the step"), Run(JustInTime, S, 30.0f, 0), 0);

	FCadenceTickOffsetBuffer OneTight;
	Run(OneTight, S, 2.0f, 3);
	OneTight.Update(0, Frame, S);
	TestEqual(TEXT("one arrival without slack starts the shrink time again"), Run(OneTight, S, 2.5f, 3), 0);
	TestEqual(TEXT("and the buffer shrinks when it has passed"), Run(OneTight, S, 1.0f, 3), -1);

	FCadenceTickOffsetBuffer Idle;
	TestEqual(TEXT("no arrivals hold the buffer"), Run(Idle, S, 60.0f, TOptional<int32>()), 0);
	TestEqual(TEXT("at the ceiling it started from"), Idle.GetMilliseconds(S), 90.0f);

	FCadenceTickOffsetBuffer Paused;
	Run(Paused, S, 2.0f, 3);
	Run(Paused, S, 30.0f, TOptional<int32>());
	TestEqual(TEXT("the time an idle player sent nothing does not count as slack"), Run(Paused, S, 0.5f, 3), 0);
	TestEqual(TEXT("the arrivals after it do"), Run(Paused, S, 1.0f, 3), -1);

	FCadenceTickOffsetBuffer Floored;
	const FCadenceTickOffsetBuffer::FSettings WithFloor = Settings(90.0f, 60.0f);
	TestEqual(TEXT("the floor setting stops the shrink"), Run(Floored, WithFloor, 30.0f, 4), -1);
	TestEqual(TEXT("at its milliseconds"), Floored.GetMilliseconds(WithFloor), 60.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceTickOffsetBufferGrowTest, "Cadence.Unit.TickOffsetBuffer.Grow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceTickOffsetBufferGrowTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Tests::Private::TickOffsetBufferTest;
	const FCadenceTickOffsetBuffer::FSettings S = Settings(190.0f);
	FCadenceTickOffsetBuffer Buffer;
	Buffer.Follow(18.0f);
	TestEqual(TEXT("one step"), Buffer.GetSteps(S), 1);
	TestEqual(TEXT("a late arrival adds part of a step"), Buffer.Update(-2, Frame, S), 0);
	TestEqual(TEXT("as does the next"), Buffer.Update(-1, Frame, S), 0);
	TestEqual(TEXT("the third takes the buffer into the next step"), Buffer.Update(-1, Frame, S), 1);
	TestEqual(TEXT("under the static buffer a hitch's arrival is a late arrival like any other"), Buffer.Update(-40, Frame, S), 0);
	TestTrue(TEXT("and adds its part of a step"), Buffer.GetMilliseconds(S) > 44.0f);
	TestEqual(TEXT("lateness that lasts adds a step every few frames, up to the ceiling"), Run(Buffer, S, 1.0f, -1), 4);
	TestEqual(TEXT("the ceiling"), Buffer.GetSteps(S), 6);
	TestEqual(TEXT("nothing past the ceiling"), Buffer.Update(-80, Frame, S), 0);

	FCadenceTickOffsetBuffer Forgiving;
	Forgiving.Follow(40.0f);
	TestEqual(TEXT("a late arrival a second is forgiven by the arrivals in time between them"), RunWithLate(Forgiving, S, 30.0f, 30), 0);
	TestEqual(TEXT("a late arrival every third frame is not"), RunWithLate(Forgiving, S, 5.0f, 3), 4);

	/** A grow is not taken back before the arrivals had a step to spare for the shrink time. */
	FCadenceTickOffsetBuffer Grown;
	Grown.Follow(18.0f);
	Run(Grown, S, 0.1f, -1);
	TestEqual(TEXT("three late arrivals grew it a step"), Grown.GetSteps(S), 2);
	TestEqual(TEXT("slack for less than the shrink time keeps the step"), Run(Grown, S, 2.8f, 3), 0);
	TestEqual(TEXT("slack for all of it gives the step back"), Run(Grown, S, 0.6f, 3), -1);

	/** A late arrival that grew no step still says the step is one short: twice the shrink time of slack before the next shrink. */
	FCadenceTickOffsetBuffer Absorbed;
	Absorbed.Follow(40.0f);
	TestEqual(TEXT("a late arrival inside the step grows none"), Absorbed.Update(-1, Frame, S), 0);
	TestEqual(TEXT("slack for less than twice the shrink time does not shrink after it"), Run(Absorbed, S, 5.5f, 3), 0);
	TestEqual(TEXT("slack for twice the shrink time does"), Run(Absorbed, S, 1.0f, 3), -1);

	/** From the static buffer up, late input the ceiling could not have saved grows nothing, a hitch say; it still stops the shrinking. */
	FCadenceTickOffsetBuffer::FSettings AboveStatic = Settings(190.0f);
	AboveStatic.StaticMs = 30.0f;
	FCadenceTickOffsetBuffer Hitching;
	Hitching.Follow(40.0f);
	Run(Hitching, AboveStatic, 2.9f, 3);
	TestEqual(TEXT("an arrival too late for the ceiling to save grows nothing"), Hitching.Update(-40, Frame, AboveStatic), 0);
	TestEqual(TEXT("but starts the wait for a shrink again, twice as long"), Run(Hitching, AboveStatic, 5.5f, 3), 0);
	TestEqual(TEXT("after which the shrink comes"), Run(Hitching, AboveStatic, 1.0f, 3), -1);

	/** Under the static buffer every late arrival grows the buffer back, whether or not the ceiling could have saved it: the sizing is never worse than none. */
	const FCadenceTickOffsetBuffer::FSettings Shipped = Settings();
	FCadenceTickOffsetBuffer UnderStatic;
	UnderStatic.Follow(40.0f);
	TestEqual(TEXT("two steps late with one step to the ceiling still grows the buffer back to the static one"), Run(UnderStatic, Shipped, 1.0f, -2), 1);
	TestEqual(TEXT("where it stops"), Run(UnderStatic, Shipped, 1.0f, -2), 0);

	/** From the static buffer up, with one step of headroom, only an arrival one step late could have been saved. */
	FCadenceTickOffsetBuffer::FSettings OneStepOfHeadroom = Settings();
	OneStepOfHeadroom.StaticMs = 30.0f;
	FCadenceTickOffsetBuffer UnderCeiling;
	UnderCeiling.Follow(40.0f);
	TestEqual(TEXT("two steps late with one step of headroom grows nothing"), Run(UnderCeiling, OneStepOfHeadroom, 1.0f, -2), 0);
	TestEqual(TEXT("to the millisecond"), UnderCeiling.GetMilliseconds(OneStepOfHeadroom), 40.0f);
	TestEqual(TEXT("one step late grows the buffer into the ceiling's step"), Run(UnderCeiling, OneStepOfHeadroom, 1.0f, -1), 1);

	FCadenceTickOffsetBuffer Extreme;
	Extreme.Follow(18.0f);
	TestEqual(TEXT("the most negative slack does not overflow"), Extreme.Update(MIN_int32, Frame, S), 0);
	TestTrue(TEXT("and is one late arrival"), Extreme.GetMilliseconds(S) > 18.0f && Extreme.GetMilliseconds(S) < 30.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceTickOffsetBufferSettingsTest, "Cadence.Unit.TickOffsetBuffer.Settings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceTickOffsetBufferSettingsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Tests::Private::TickOffsetBufferTest;
	FCadenceTickOffsetBuffer::FSettings NoGrow = Settings(190.0f);
	NoGrow.GrowSteps = -1.0f;
	FCadenceTickOffsetBuffer Unmoved;
	Unmoved.Follow(18.0f);
	TestEqual(TEXT("a negative grow amount adds nothing"), Run(Unmoved, NoGrow, 1.0f, -1), 0);
	TestEqual(TEXT("to the millisecond"), Unmoved.GetMilliseconds(NoGrow), 18.0f);

	FCadenceTickOffsetBuffer::FSettings WholeStep = Settings(190.0f);
	WholeStep.GrowSteps = 1.0f;
	FCadenceTickOffsetBuffer AtOnce;
	AtOnce.Follow(18.0f);
	TestEqual(TEXT("a grow amount of a whole step adds one per late arrival"), AtOnce.Update(-1, Frame, WholeStep), 1);

	FCadenceTickOffsetBuffer::FSettings NoWait = Settings();
	NoWait.ShrinkSeconds = 0.0f;
	FCadenceTickOffsetBuffer Immediate;
	TestEqual(TEXT("no shrink time: a step per arrival with one to spare"), Run(Immediate, NoWait, 0.1f, 2), -3);
	FCadenceTickOffsetBuffer ImmediateInTime;
	TestEqual(TEXT("and still none for arrivals just in time"), Run(ImmediateInTime, NoWait, 1.0f, 0), 0);

	FCadenceTickOffsetBuffer::FSettings NoStep = Settings();
	NoStep.StepSeconds = 0.0f;
	FCadenceTickOffsetBuffer Still;
	TestEqual(TEXT("no step length: late input moves nothing"), Still.Update(-1, Frame, NoStep), 0);
	TestEqual(TEXT("the buffer keeps its milliseconds"), Still.GetMilliseconds(NoStep), 90.0f);
	TestEqual(TEXT("and has no steps"), Still.GetSteps(NoStep), 0);

	const FCadenceTickOffsetBuffer::FSettings FloorAboveCeiling = Settings(60.0f, 90.0f);
	FCadenceTickOffsetBuffer Capped;
	Capped.Update(TOptional<int32>(), Frame, FloorAboveCeiling);
	TestEqual(TEXT("a floor above the ceiling is the ceiling"), Capped.GetMilliseconds(FloorAboveCeiling), 60.0f);
	TestEqual(TEXT("where arrivals with slack leave the buffer"), Run(Capped, FloorAboveCeiling, 10.0f, 4), 0);

	const FCadenceTickOffsetBuffer::FSettings NegativeCeiling = Settings(-5.0f);
	FCadenceTickOffsetBuffer Empty;
	Empty.Update(-1, Frame, NegativeCeiling);
	TestEqual(TEXT("a negative ceiling is no buffer, late input or not"), Empty.GetMilliseconds(NegativeCeiling), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceInputArrivalSlackTest, "Cadence.Unit.TickOffsetBuffer.ArrivalSlack", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceInputArrivalSlackTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Tests::Private::TickOffsetBufferTest;
	FCadenceInputArrivalSlack Arrivals;
	Arrivals.NoteWindowEntry(10, true, FCadenceInputArrivalSlack::NoFrame);
	Arrivals.NoteWindowHead(10, FCadenceInputArrivalSlack::NoFrame);
	Arrivals.NoteEvent(10, FCadenceInputArrivalSlack::NoFrame);
	TestEqual(TEXT("nothing is sampled before input was applied"), ReadSlack(Arrivals), NoSample);
	Arrivals.NoteWindowEntry(10, true, 9);
	TestEqual(TEXT("but the frame has arrived: its re-send after the first apply is not a first arrival"), ReadSlack(Arrivals), NoSample);

	/** Frame 9 was applied: 10 is the next, so 11 has one step to spare. */
	Arrivals.NoteWindowEntry(11, true, 9);
	TestEqual(TEXT("a frame's first arrival is a sample of the steps it is ahead of the next frame applied"), ReadSlack(Arrivals), 1);
	TestEqual(TEXT("which is read once"), ReadSlack(Arrivals), NoSample);
	Arrivals.NoteWindowEntry(11, true, 10);
	Arrivals.NoteWindowEntry(10, true, 10);
	TestEqual(TEXT("the re-send of a frame, or of one before it, is not a sample"), ReadSlack(Arrivals), NoSample);
	Arrivals.NoteWindowHead(11, 10);
	TestEqual(TEXT("the window's newest frame is one each time it arrives"), ReadSlack(Arrivals), 0);
	Arrivals.NoteWindowHead(11, 11);
	TestEqual(TEXT("and late once its frame was applied"), ReadSlack(Arrivals), -1);

	/** A resumed window: frames 12 to 14 were idle and never sent, 15 is the press. */
	Arrivals.NoteWindowEntry(12, false, 14);
	Arrivals.NoteWindowEntry(13, false, 14);
	Arrivals.NoteWindowEntry(14, false, 14);
	TestEqual(TEXT("the idle frames a resumed window carries are not samples, however late"), ReadSlack(Arrivals), NoSample);
	Arrivals.NoteWindowEntry(15, true, 14);
	Arrivals.NoteWindowHead(15, 14);
	TestEqual(TEXT("the press that resumed it is"), ReadSlack(Arrivals), 0);

	/** The tail of a release: the window is still sent for the release in it, its newest frame idle. */
	Arrivals.NoteWindowEntry(16, false, 14);
	Arrivals.NoteWindowHead(16, 14);
	TestEqual(TEXT("an idle newest frame is a sample: it is the lead the client runs with"), ReadSlack(Arrivals), 1);

	/** A lost batch: frame 17 first arrives with frame 18's window, a frame later than it was sent. */
	Arrivals.NoteWindowEntry(17, true, 17);
	Arrivals.NoteWindowEntry(18, true, 17);
	Arrivals.NoteWindowHead(18, 17);
	TestEqual(TEXT("a frame recovered from a lost batch is sampled when it really arrived"), ReadSlack(Arrivals), -1);

	Arrivals.NoteWindowEntry(16, true, 18);
	Arrivals.NoteWindowHead(16, 18);
	TestEqual(TEXT("a batch that arrives after a newer one is not sampled"), ReadSlack(Arrivals), NoSample);

	Arrivals.NoteWindowHead(19, 18);
	TestEqual(TEXT("a newest frame that was refused as an entry is not sampled"), ReadSlack(Arrivals), NoSample);

	Arrivals.NoteEvent(13, 18);
	TestEqual(TEXT("an event is a sample even for a frame older than the newest"), ReadSlack(Arrivals), -6);
	Arrivals.NoteWindowHead(18, 18);
	TestEqual(TEXT("and does not move the newest frame back"), ReadSlack(Arrivals), -1);

	Arrivals.NoteEvent(22, 18);
	Arrivals.NoteEvent(20, 18);
	TestEqual(TEXT("the least slack since the last read is what is read"), ReadSlack(Arrivals), 1);

	/** Each action's window is a stream of its own: an idle frame of the stick's does not hide the first arrival of that frame's jump. */
	FCadenceInputArrivalSlack Stick;
	FCadenceInputArrivalSlack Jump;
	Stick.NoteWindowEntry(30, false, 30);
	Stick.NoteWindowEntry(31, true, 30);
	Jump.NoteWindowEntry(30, true, 30);
	TestEqual(TEXT("the stick's press is in time"), ReadSlack(Stick), 0);
	TestEqual(TEXT("and the jump recovered from the lost batch is late"), ReadSlack(Jump), -1);

	/** A client clock set back stamps new input on frames behind the newest that arrived, where it cannot be told from a re-send. */
	FCadenceInputArrivalSlack SetBack;
	SetBack.NoteWindowEntry(40, true, 38);
	SetBack.NoteWindowHead(40, 38);
	TestEqual(TEXT("before the clock is set back the frame is sampled"), ReadSlack(SetBack), 1);
	SetBack.NoteWindowEntry(39, true, 38);
	SetBack.NoteWindowHead(39, 38);
	TestEqual(TEXT("a frame behind the newest arrived is not sampled, new input or not"), ReadSlack(SetBack), NoSample);
	SetBack.NoteWindowEntry(40, true, 39);
	SetBack.NoteWindowHead(40, 39);
	TestEqual(TEXT("the stream is sampled again once the stamps reach the newest arrived"), ReadSlack(SetBack), 0);
	SetBack.NoteWindowEntry(41, true, 40);
	TestEqual(TEXT("and from there on as before"), ReadSlack(SetBack), 0);

	FCadenceInputArrivalSlack Extreme;
	Extreme.NoteEvent(0, MAX_uint32);
	TestEqual(TEXT("the wire's lowest stamp against its highest applied frame clamps"), ReadSlack(Extreme), MIN_int32);
	Extreme.NoteEvent(MAX_uint32, 0);
	TestEqual(TEXT("as does its highest against its lowest"), ReadSlack(Extreme), MAX_int32);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceTickOffsetBufferFollowTest, "Cadence.Unit.TickOffsetBuffer.Follow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceTickOffsetBufferFollowTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Tests::Private::TickOffsetBufferTest;
	const FCadenceTickOffsetBuffer::FSettings S = Settings();
	FCadenceTickOffsetBuffer Buffer;
	Run(Buffer, S, 2.9f, 2);
	Buffer.Follow(60.0f);
	TestEqual(TEXT("follows the other system's milliseconds"), Buffer.GetMilliseconds(S), 60.0f);
	TestEqual(TEXT("which are two steps"), Buffer.GetSteps(S), 2);
	TestEqual(TEXT("and measures afresh from there"), Run(Buffer, S, 2.9f, 2), 0);
	TestEqual(TEXT("then continues from it"), Run(Buffer, S, 0.5f, 2), -1);
	Buffer.Follow(290.0f);
	TestEqual(TEXT("a followed value above the ceiling comes back under it"), Buffer.Update(TOptional<int32>(), Frame, S), -6);
	Buffer.Reset();
	TestEqual(TEXT("reset reads the ceiling again"), Buffer.GetSteps(S), 3);

	const FCadenceTickOffsetBuffer::FSettings Lowered = Settings(30.0f);
	FCadenceTickOffsetBuffer Lower;
	Lower.Update(TOptional<int32>(), Frame, S);
	TestEqual(TEXT("a lowered ceiling takes the buffer down with it"), Lower.Update(TOptional<int32>(), Frame, Lowered), -2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceTickOffsetBufferStepsTest, "Cadence.Unit.TickOffsetBuffer.WholeSteps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadenceTickOffsetBufferStepsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Tests::Private::TickOffsetBufferTest;
	for (const float Hz : { 30.0f, 60.0f, 120.0f })
	{
		FCadenceTickOffsetBuffer::FSettings S = Settings();
		S.StepSeconds = 1.0f / Hz;
		const int32 MaxSteps = FCadenceTickOffsetBuffer::StepsFor(S.MaxMs, S.StepSeconds);
		TestEqual(*FString::Printf(TEXT("90 ms at %.0f Hz rounds up"), Hz), MaxSteps, FMath::CeilToInt(0.09f * Hz));

		/** Where the buffer rests inside a step must round up to that step, whatever the step length. */
		for (int32 Steps = 1; Steps <= MaxSteps; ++Steps)
		{
			FCadenceTickOffsetBuffer Buffer;
			Buffer.Follow(FMath::Min((static_cast<float>(Steps) - 0.5f) * S.StepSeconds * 1000.0f, S.MaxMs));
			Run(Buffer, S, 30.0f, 0);
			TestEqual(*FString::Printf(TEXT("%d steps at %.0f Hz rest at %.3f ms, inside the step"), Steps, Hz, Buffer.GetMilliseconds(S)), Buffer.GetSteps(S), Steps);
		}
	}
	TestEqual(TEXT("no step length gives no steps"), FCadenceTickOffsetBuffer::StepsFor(90.0f, 0.0f), 0);
	TestEqual(TEXT("a negative buffer gives no steps"), FCadenceTickOffsetBuffer::StepsFor(-5.0f, 1.0f / 30.0f), 0);
	return true;
}

#endif
