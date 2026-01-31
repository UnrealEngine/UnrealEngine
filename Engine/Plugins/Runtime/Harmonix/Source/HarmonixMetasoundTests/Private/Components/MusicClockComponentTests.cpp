// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HarmonixMetasound/Components/MusicClockComponent.h"
#include "HarmonixMetasound/Components/MusicTimerHandle.h"
#include "HarmonixMetasound/DataTypes/MusicTimeInterval.h"
#include "Tests/AutomationEditorCommon.h"

namespace HarmonixMetasound::MidiStream::Tests
{
	class FCheckFiredLatentCommand : public IAutomationLatentCommand
	{
	public:
		explicit FCheckFiredLatentCommand(FAutomationTestBase& InAutomationTestBase, TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> InFlag, bool InExpectedValue)
			: AutomationTestBase(InAutomationTestBase), Flag(MoveTemp(InFlag))
			, ExpectedValue(InExpectedValue)
		{
		}

		virtual bool Update() override
		{
			AutomationTestBase.TestEqual(TEXT("bFired flag was unexpected value"), Flag->load(std::memory_order_acquire), ExpectedValue);
			return true;
		}

	private:
		FAutomationTestBase& AutomationTestBase;
		TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> Flag;
		bool ExpectedValue = false;
	};


	class FWaitUntilFireLatentCommand : public IAutomationLatentCommand
	{
	public:
		FWaitUntilFireLatentCommand(TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> InFlag, float InTimeoutSeconds)
			: Flag(MoveTemp(InFlag))
			, StartTimeSeconds(FPlatformTime::Seconds())
			, TimeoutSeconds(InTimeoutSeconds)
		{
		}

		virtual bool Update() override
		{
			// Fired
			if (Flag->load(std::memory_order_acquire))
			{
				return true;
			}

			// Timeout
			if ((FPlatformTime::Seconds() - StartTimeSeconds) > TimeoutSeconds)
			{
				return true;
			}

			// Not fired yet
			return false;
		}

	private:
		TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> Flag;
		double StartTimeSeconds = 0.0;
		float TimeoutSeconds = 0.0f;
	};

	struct FMusicClockComponentHolder
	{
		TObjectPtr<UWorld> World = nullptr;
		TObjectPtr<AActor> Owner = nullptr;
		TObjectPtr<UMusicClockComponent> MusicClockComponent = nullptr;
		FMusicTimerHandle TimerHandle;
	};

	static FMusicClockComponentHolder CreateMusicClock(FAutomationTestBase& AutomationTestBase)
	{
		FMusicClockComponentHolder ComponentHolder;

		ComponentHolder.World = FAutomationEditorCommonUtils::CreateNewMap();
		AutomationTestBase.TestNotNull("World created", ComponentHolder.World.Get());

		ComponentHolder.Owner = ComponentHolder.World->SpawnActor<AActor>();
		AutomationTestBase.TestNotNull("Owner actor spawned", ComponentHolder.Owner.Get());

		bool bStart = true;
		bool bPersistAcrossLevelTransitions = false;
		UMidiFile* TempoMap = nullptr;
		ComponentHolder.MusicClockComponent = UMusicClockComponent::CreateWallClockDrivenMusicClock(ComponentHolder.World, TempoMap, bStart, bPersistAcrossLevelTransitions);

		return ComponentHolder;
	}

	FMusicClockComponentHolder StartTimer(FAutomationTestBase& AutomationTestBase, TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> bFired, FMusicTimeInterval Interval)
	{
		FMusicClockComponentHolder MusicClockComponentHolder = CreateMusicClock(AutomationTestBase);
		UMusicClockComponent* MusicClockComponent = MusicClockComponentHolder.MusicClockComponent;

		const ECalibratedMusicTimebase Timebase = ECalibratedMusicTimebase::RawAudioRenderTime;
		const FMusicTimestamp StartTime = MusicClockComponent->GetCurrentTimestamp(Timebase);
		const bool bLooping = false;

		auto Callback = TDelegate<void()>::CreateLambda([MusicClockComponent, StartTime, Interval, Timebase, &AutomationTestBase, bFired]()
		{
			if (const FTimeSignature* TimeSignature = MusicClockComponent->GetSongMaps().GetTimeSignatureAtTick(MusicClockComponent->GetTicksIncludingCountIn(Timebase)))
			{
				// Check what time we should have ended on
				FMusicTimestamp EndTime = StartTime;
				Harmonix::IncrementTimestampByInterval(EndTime, Interval, *TimeSignature);
				const FMusicTimestamp CurrentTime = MusicClockComponent->GetCurrentTimestamp(Timebase);
				AutomationTestBase.TestTrue("Timer triggered at the correct time", CurrentTime.Bar == EndTime.Bar && FMath::IsNearlyEqual(CurrentTime.Beat, EndTime.Beat, 0.5f));
			}

			bFired->store(true, std::memory_order_release);
		});

		MusicClockComponentHolder.TimerHandle = MusicClockComponent->AddTimerNative(Interval, StartTime, Timebase, bLooping, Callback);
		AutomationTestBase.TestTrue("Valid Timer Handle", MusicClockComponentHolder.TimerHandle.IsValid());

		return MusicClockComponentHolder;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMusicClockTimerBeatTest, "Harmonix.Metasound.Components.MusicClockComponent.Timer.TimerBeat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockTimerBeatTest::RunTest(const FString&)
	{
		FMusicTimeInterval Interval;
		Interval.Interval = EMidiClockSubdivisionQuantization::Beat;
		Interval.IntervalMultiplier = 25;

		TSharedRef<std::atomic<bool>> bFired = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
		FMusicClockComponentHolder Refs = StartTimer(*this, bFired, Interval);

		// Wait until the callback fires
		const float Timeout = 50.0f;
		AddCommand(new FWaitUntilFireLatentCommand(bFired, Timeout));
		AddCommand(new FCheckFiredLatentCommand(*this, bFired, true));

		// Latent command, test is not over.
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMusicClockTimerBarTest, "Harmonix.Metasound.Components.MusicClockComponent.Timer.TimerBar", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockTimerBarTest::RunTest(const FString&)
	{
		FMusicTimeInterval Interval;
		Interval.Interval = EMidiClockSubdivisionQuantization::Bar;
		Interval.IntervalMultiplier = 25;

		TSharedRef<std::atomic<bool>> bFired = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
		FMusicClockComponentHolder Refs = StartTimer(*this, bFired, Interval);

		// Wait until the callback fires
		const float Timeout = 50.0f;
		AddCommand(new FWaitUntilFireLatentCommand(bFired, Timeout));
		AddCommand(new FCheckFiredLatentCommand(*this, bFired, true));

		// Latent command, test is not over.
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMusicClockTimerNoteTest, "Harmonix.Metasound.Components.MusicClockComponent.Timer.TimerNote", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockTimerNoteTest::RunTest(const FString&)
	{
		FMusicTimeInterval Interval;
		Interval.Interval = EMidiClockSubdivisionQuantization::DottedEighthNote;
		Interval.IntervalMultiplier = 25;

		TSharedRef<std::atomic<bool>> bFired = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
		FMusicClockComponentHolder Refs = StartTimer(*this, bFired, Interval);

		// Wait until the callback fires
		const float Timeout = 50.0f;
		AddCommand(new FWaitUntilFireLatentCommand(bFired, Timeout));
		AddCommand(new FCheckFiredLatentCommand(*this, bFired, true));

		// Latent command, test is not over.
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMusicClockTimerOffsetTest, "Harmonix.Metasound.Components.MusicClockComponent.Timer.TimerOffsets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockTimerOffsetTest::RunTest(const FString&)
	{
		FMusicTimeInterval Interval;
		Interval.Interval = EMidiClockSubdivisionQuantization::Bar;
		Interval.IntervalMultiplier = 15;
		Interval.Offset = EMidiClockSubdivisionQuantization::Beat;
		Interval.OffsetMultiplier = 3;

		TSharedRef<std::atomic<bool>> bFired = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
		FMusicClockComponentHolder Refs = StartTimer(*this, bFired, Interval);

		// Wait until the callback fires
		const float Timeout = 50.0f;
		AddCommand(new FWaitUntilFireLatentCommand(bFired, Timeout));
		AddCommand(new FCheckFiredLatentCommand(*this, bFired, true));

		// Latent command, test is not over.
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMusicClockTimerPauseTest, "Harmonix.Metasound.Components.MusicClockComponent.Timer.TimerPause", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockTimerPauseTest::RunTest(const FString&)
	{
		FMusicTimeInterval Interval;
		Interval.Interval = EMidiClockSubdivisionQuantization::Bar;
		Interval.IntervalMultiplier = 15;

		TSharedRef<std::atomic<bool>> bFired = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);

		// Start timer and pause it
		FMusicClockComponentHolder Refs = StartTimer(*this, bFired, Interval);
		Refs.MusicClockComponent->PauseTimer(Refs.TimerHandle, true);

		// Timer is paused, we should timeout. 
		const float Timeout = 10.0f;
		AddCommand(new FWaitUntilFireLatentCommand(bFired, Timeout));
		AddCommand(new FCheckFiredLatentCommand(*this, bFired, false));

		// Unpause timer and wait to see if it resumes and fires
		Refs.MusicClockComponent->PauseTimer(Refs.TimerHandle, false);
		bFired->store(false, std::memory_order_relaxed);

		AddCommand(new FWaitUntilFireLatentCommand(bFired, Timeout));
		AddCommand(new FCheckFiredLatentCommand(*this, bFired, true));

		// Latent command, test is not over.
		return true;
	}
}

#endif
