// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopedCVar.h"
#include "HarmonixMetasound/MusicClock/MusicClock.h"
#include "HarmonixMetasound/MusicClock/TimeSource.h"
#include "HarmonixMetasound/MusicSource/MetasoundMusicSource.h"
#include "HarmonixMetasound/MusicSource/MusicSource.h"
#include "HarmonixMetasound/MusicSource/RuntimeMusicSource.h"
#include "HarmonixMetasound/Subsystems/MidiClockUpdateSubsystem.h"
#include "HarmonixMetasound/Components/MusicClockComponent.h"
#include "HarmonixMidi/MidiFile.h"
#include "HarmonixMidi/MusicTimeRange.h"
#include "Tests/AutomationEditorCommon.h"

// Friend of UMetasoundMusicSource, so a test can attach a hand-built clock history.
struct FMetasoundMusicSourceTestAccess
{
	static void SetClockHistory(UMetasoundMusicSource& Source, const UMidiClockUpdateSubsystem::FClockHistoryPtr& History)
	{
		Source.SetClockHistory(History);
	}
};

namespace HarmonixMetasound::MusicClock::Tests
{
	/**
	 * A manually-driven time source for testing.
	 * Allows precise control of time without depending on UWorld.
	 */
	class FManualTimeSource : public Harmonix::ITimeSource
	{
	public:
		virtual FString GetDisplayName() const override { return TEXT("ManualTimeSource"); }
		virtual TOptional<FVector> TryGetAudioSourceLocation() const override { return {}; }

		virtual void Update() override
		{
			if (State == Harmonix::ESourceState::Running)
			{
				CurrentTime += DeltaTimeToApply;
				LatestEvent = Harmonix::ESourceEvent::Advance;
				
				if (LoopRange.IsSet() && CurrentTime >= LoopRange->GetEnd())
				{
					CurrentTime = LoopRange->WrapTimeToRange(CurrentTime);
					LatestEvent = Harmonix::ESourceEvent::Loop;
				}
			}
			else
			{
				LatestEvent = Harmonix::ESourceEvent::None;
			}
			DeltaTimeToApply = 0.0;
		}

		virtual double GetCurrentTime() const override { return CurrentTime; }
		virtual float GetSpeed() const override { return Speed; }
		virtual Harmonix::ESourceState GetCurrentSourceState() const override { return State; }
		virtual Harmonix::ESourceEvent GetLatestSourceEvent() const override { return LatestEvent; }

		void Start()
		{
			CurrentTime = 0.0;
			State = Harmonix::ESourceState::Running;
			LatestEvent = Harmonix::ESourceEvent::Start;
		}

		void Stop()
		{
			State = Harmonix::ESourceState::Stopped;
			LatestEvent = Harmonix::ESourceEvent::Stop;
			CurrentTime = 0.0;
		}

		void Pause()
		{
			if (State == Harmonix::ESourceState::Running)
			{
				State = Harmonix::ESourceState::Paused;
				LatestEvent = Harmonix::ESourceEvent::Pause;
			}
		}

		void Continue()
		{
			if (State == Harmonix::ESourceState::Paused)
			{
				State = Harmonix::ESourceState::Running;
				LatestEvent = Harmonix::ESourceEvent::Continue;
			}
		}

		// ITimeSource optional transport
		virtual void RequestStart(float InStartTime = 0.f) override { Start(); }
		virtual void RequestStop() override { Stop(); }
		virtual void RequestPause() override { Pause(); }
		virtual void RequestContinue() override { Continue(); }

		virtual void RequestSetLoop(float StartSeconds, float LengthSeconds) override
		{
			LoopRange.Reset();
			if (LengthSeconds > 0.0f)
			{
				StartSeconds = FMath::Max(StartSeconds, 0.0f);
				LoopRange = Harmonix::FTimeRange(StartSeconds, LengthSeconds);
			}
		}

		virtual void RequestClearLoop() override
		{
			bLoopEnabled = false;
			LoopRange.Reset();
		}

		/** Queue a time delta to be applied on the next Update() call. */
		void AdvanceBy(double Seconds) { DeltaTimeToApply = Seconds; }

		virtual TOptional<Harmonix::FTimeRange> GetLoopRange() const override { return LoopRange; }

		float Speed = 1.0f;

	private:
		double CurrentTime = 0.0;
		double DeltaTimeToApply = 0.0;
		Harmonix::ESourceState State = Harmonix::ESourceState::Stopped;
		Harmonix::ESourceEvent LatestEvent = Harmonix::ESourceEvent::None;

		TOptional<Harmonix::FTimeRange> LoopRange;
		bool bLoopEnabled = false;
	};

	/**
	 * A manually-driven time source that cannot enforce a loop. It leaves the
	 * ITimeSource looping hooks at their defaults, so a requested loop region
	 * is silently dropped and time never wraps. Models the media/animation-driven
	 * sources RuntimeMusicSource accepts.
	 */
	class FNonLoopingTimeSource : public Harmonix::ITimeSource
	{
	public:
		virtual FString GetDisplayName() const override { return TEXT("NonLoopingTimeSource"); }
		virtual TOptional<FVector> TryGetAudioSourceLocation() const override { return {}; }

		virtual void Update() override
		{
			if (State == Harmonix::ESourceState::Running)
			{
				CurrentTime += DeltaTimeToApply;
				LatestEvent = Harmonix::ESourceEvent::Advance;
			}
			else
			{
				LatestEvent = Harmonix::ESourceEvent::None;
			}
			DeltaTimeToApply = 0.0;
		}

		virtual double GetCurrentTime() const override { return CurrentTime; }
		virtual float GetSpeed() const override { return 1.0f; }
		virtual Harmonix::ESourceState GetCurrentSourceState() const override { return State; }
		virtual Harmonix::ESourceEvent GetLatestSourceEvent() const override { return LatestEvent; }

		void Start()
		{
			CurrentTime = 0.0;
			State = Harmonix::ESourceState::Running;
			LatestEvent = Harmonix::ESourceEvent::Start;
		}

		void AdvanceBy(double Seconds) { DeltaTimeToApply = Seconds; }

	private:
		double CurrentTime = 0.0;
		double DeltaTimeToApply = 0.0;
		Harmonix::ESourceState State = Harmonix::ESourceState::Stopped;
		Harmonix::ESourceEvent LatestEvent = Harmonix::ESourceEvent::None;
	};

	/** Helper to create a source + clock pair with default 120bpm 4/4 maps. */
	struct FTestClockSetup
	{
		TSharedPtr<FManualTimeSource> TimeSource;
		URuntimeMusicSource* Source = nullptr;
		UMusicClock* Clock = nullptr;

		void Create(UObject* Outer)
		{
			TimeSource = MakeShared<FManualTimeSource>();
			Source = NewObject<URuntimeMusicSource>(Outer);
			Source->Initialize(TimeSource, nullptr);
			Clock = NewObject<UMusicClock>(Outer);
			Clock->SetSource(TScriptInterface<IMusicSource>(Source));
		}

		/** Advance time, update source, then update clock. Simulates one frame. */
		void Tick(double DeltaSeconds)
		{
			TimeSource->AdvanceBy(DeltaSeconds);
			Source->Update();
			++GFrameCounter;
			Clock->UpdateForGameFrame();
		}

		/** Update source and clock without advancing time. */
		void TickNoAdvance()
		{
			Source->Update();
			++GFrameCounter;
			Clock->UpdateForGameFrame();
		}

		void Start()
		{
			Source->Start();
			TickNoAdvance();
		}

		void Pause()
		{
			Source->Pause();
			TickNoAdvance();
		}

		void Continue()
		{
			Source->Continue();
		}

		void Stop()
		{
			Source->Stop();
			TickNoAdvance();
		}
	};

	// =========================================================================
	// Test 1: URuntimeMusicSource.BasicUpdate
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRuntimeMusicSourceBasicTest,
		"Harmonix.Metasound.MusicClock.RuntimeMusicSource.BasicUpdate",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRuntimeMusicSourceBasicTest::RunTest(const FString&)
	{
		TSharedRef<FManualTimeSource> TimeSource = MakeShared<FManualTimeSource>();
		URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>();
		Source->Initialize(TimeSource, nullptr);

		// Not started yet — state should be Stopped
		UTEST_EQUAL("Initial state is Stopped", Source->GetSourceState(), Harmonix::ESourceState::Stopped);

		TimeSource->Start();
		TimeSource->AdvanceBy(0.5);
		Source->Update();

		UTEST_EQUAL("State is Running after start", Source->GetSourceState(), Harmonix::ESourceState::Running);
		const TOptional<FMidiSongPos> First = Source->TryGetCurrentSongPos();
		UTEST_TRUE("Position is set", First.IsSet());
		UTEST_GREATER("Position advanced past 0", First->SecondsIncludingCountIn, 0.f);

		float FirstPos = First->SecondsIncludingCountIn;

		TimeSource->AdvanceBy(0.5);
		Source->Update();

		const TOptional<FMidiSongPos> Previous = Source->TryGetPreviousSongPos();
		const TOptional<FMidiSongPos> Current = Source->TryGetCurrentSongPos();
		UTEST_TRUE("Previous pos is set", Previous.IsSet());
		UTEST_TRUE("Current pos is set", Current.IsSet());
		UTEST_NEARLY_EQUAL("Previous pos holds prior frame's value",
			Previous->SecondsIncludingCountIn, FirstPos, 0.01f);
		UTEST_GREATER("Current pos advanced further",
			Current->SecondsIncludingCountIn, FirstPos);

		return true;
	}

	// =========================================================================
	// Test 2: URuntimeMusicSource.WithMidiFile
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRuntimeMusicSourceMidiFileTest,
		"Harmonix.Metasound.MusicClock.RuntimeMusicSource.WithMidiFile",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRuntimeMusicSourceMidiFileTest::RunTest(const FString&)
	{
		UMidiFile* MidiFile = NewObject<UMidiFile>();
		MidiFile->GetSongMaps()->EmptyAllMaps();
		MidiFile->GetSongMaps()->Init(Harmonix::Midi::Constants::GTicksPerQuarterNoteInt);
		MidiFile->GetSongMaps()->GetTempoMap().AddTempoInfoPoint(Harmonix::Midi::Constants::BPMToMidiTempo(90.0f), 0);
		MidiFile->GetSongMaps()->GetBarMap().AddTimeSignatureAtBarIncludingCountIn(0, 3, 4);

		TSharedRef<FManualTimeSource> TimeSource = MakeShared<FManualTimeSource>();
		URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>();
		Source->InitializeWithMidi(TimeSource, MidiFile);

		TimeSource->Start();
		// At 90bpm in 3/4 time: 1 bar = 3 beats = 2 seconds
		TimeSource->AdvanceBy(2.0);
		Source->Update();

		const TOptional<FMidiSongPos> SongPos = Source->TryGetCurrentSongPos();
		UTEST_TRUE("Position is set", SongPos.IsSet());
		const FMidiSongPos& Pos = *SongPos;
		UTEST_GREATER("Position advanced", Pos.SecondsIncludingCountIn, 0.f);
		UTEST_EQUAL("Time sig numerator is 3", Pos.TimeSignature.Numerator, 3);
		UTEST_EQUAL("Time sig denominator is 4", Pos.TimeSignature.Denominator, 4);
		UTEST_NEARLY_EQUAL("Approximately 1 bar elapsed", Pos.BarsIncludingCountIn, 1.0f, 0.15f);

		return true;
	}

	// =========================================================================
	// Test 3: URuntimeMusicSource.TransportStates
	// Behavioral contracts from the clock's point of view:
	//   - Stopped => no position
	//   - Paused  => time is frozen at the paused-at value
	//   - Continue => resumes from paused time
	//   - Stop    => clears the position
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRuntimeMusicSourceTransportTest,
		"Harmonix.Metasound.MusicClock.RuntimeMusicSource.TransportStates",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRuntimeMusicSourceTransportTest::RunTest(const FString&)
	{
		FTestClockSetup Setup;
		Setup.Create(GetTransientPackage());

		// --- Before start: no position, state is Stopped ---
		UTEST_EQUAL("Initial clock state is Stopped", Setup.Clock->GetState(), EMusicClockState::Stopped);
		UTEST_FALSE("No initial position", Setup.Clock->TryGetCurrentSongPos().IsSet());

		// --- Start and advance ---
		Setup.Start();
		Setup.Tick(1.0); // Advance 1 second

		UTEST_EQUAL("Clock is Running", Setup.Clock->GetState(), EMusicClockState::Running);
		const TOptional<FMidiSongPos> PosAfterOneSecond = Setup.Clock->TryGetCurrentSongPos();
		UTEST_TRUE("Position after advancing", PosAfterOneSecond.IsSet());
		const float TimeAfterOneSecond = PosAfterOneSecond->SecondsIncludingCountIn;
		UTEST_GREATER("Clock time > 0 after advancing", TimeAfterOneSecond, 0.f);

		// --- Pause: time freezes ---
		Setup.Pause();
		const TOptional<FMidiSongPos> PosAtPause = Setup.Clock->TryGetCurrentSongPos();
		UTEST_TRUE("Position at pause", PosAtPause.IsSet());
		const float TimeAtPause = PosAtPause->SecondsIncludingCountIn;
		UTEST_EQUAL("Clock is Paused", Setup.Clock->GetState(), EMusicClockState::Paused);
		UTEST_GREATER("Time at pause > 0", TimeAtPause, 0.f);

		// Tick again while paused — time should not advance
		Setup.TickNoAdvance();
		const TOptional<FMidiSongPos> PausedPos = Setup.Clock->TryGetCurrentSongPos();
		UTEST_TRUE("Position while paused", PausedPos.IsSet());
		UTEST_NEARLY_EQUAL("Time unchanged while paused", PausedPos->SecondsIncludingCountIn, TimeAtPause, 0.001f);
		UTEST_NEARLY_EQUAL("Delta beat is 0 while paused", Setup.Clock->GetDeltaBeat(), 0.f, KINDA_SMALL_NUMBER);

		// --- Continue: resumes from paused time ---
		Setup.Continue();
		Setup.Tick(0.5);
		UTEST_EQUAL("Clock is Running after continue", Setup.Clock->GetState(), EMusicClockState::Running);
		const TOptional<FMidiSongPos> ContinuedPos = Setup.Clock->TryGetCurrentSongPos();
		UTEST_TRUE("Position after continue", ContinuedPos.IsSet());
		UTEST_GREATER("Time advanced past pause point", ContinuedPos->SecondsIncludingCountIn, TimeAtPause);

		// --- Stop: clears the position ---
		Setup.Stop();
		UTEST_EQUAL("Clock is Stopped", Setup.Clock->GetState(), EMusicClockState::Stopped);
		UTEST_FALSE("No position after stop", Setup.Clock->TryGetCurrentSongPos().IsSet());

		// --- Restart: begins from 0 again ---
		Setup.Start();
		Setup.Tick(0.5);
		UTEST_EQUAL("Clock is Running after restart", Setup.Clock->GetState(), EMusicClockState::Running);
		const TOptional<FMidiSongPos> RestartedPos = Setup.Clock->TryGetCurrentSongPos();
		UTEST_TRUE("Position after restart", RestartedPos.IsSet());
		UTEST_GREATER("Time advancing from 0 after restart", RestartedPos->SecondsIncludingCountIn, 0.f);
		UTEST_LESS("Time is less than before stop (restarted fresh)", RestartedPos->SecondsIncludingCountIn, TimeAfterOneSecond);

		return true;
	}

	// =========================================================================
	// Test 4: UMusicClock.ReadOnlyView
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicClockReadOnlyViewTest,
		"Harmonix.Metasound.MusicClock.UMusicClock.ReadOnlyView",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockReadOnlyViewTest::RunTest(const FString&)
	{
		FTestClockSetup Setup;
		Setup.Create(GetTransientPackage());
		Setup.Start();

		// Advance 2 seconds at 120bpm 4/4 = 4 beats = 1 bar
		Setup.Tick(2.0);

		UMusicClock* Clock = Setup.Clock;

		UTEST_EQUAL("Clock is Running", Clock->GetState(), EMusicClockState::Running);
		const TOptional<FMidiSongPos> Pos = Clock->TryGetCurrentSongPos();
		UTEST_TRUE("Has a position", Pos.IsSet());
		UTEST_GREATER("Seconds > 0", Pos->SecondsIncludingCountIn, 0.f);
		UTEST_GREATER("Bars > 0", Pos->BarsIncludingCountIn, 0.f);
		UTEST_GREATER("Beats > 0", Pos->BeatsIncludingCountIn, 0.f);
		UTEST_NEARLY_EQUAL("Tempo is ~120", Pos->AuthoredTempo, 120.f, 1.f);
		UTEST_NEARLY_EQUAL("BPM is ~120", Pos->GetAuthoredBeatsPerMinute(), 120.f, 1.f);
		UTEST_NEARLY_EQUAL("Beats/sec is ~2", Pos->GetBeatsPerSecond(), 2.f, 0.1f);
		UTEST_GREATER("DeltaBeat > 0", Clock->GetDeltaBeat(), 0.f);
		UTEST_GREATER("DeltaBar > 0", Clock->GetDeltaBar(), 0.f);

		UTEST_EQUAL("Time sig num is 4", Pos->TimeSignature.Numerator, 4);
		UTEST_EQUAL("Time sig denom is 4", Pos->TimeSignature.Denominator, 4);

		UTEST_GREATER_EQUAL("Timestamp bar >= 1", Pos->Timestamp.Bar, 1);

		const ISongMapEvaluator* Maps = Clock->GetSongMaps();
		UTEST_NOT_NULL("Song maps available", Maps);

		return true;
	}

	// =========================================================================
	// Test 5: UMusicClock.StoppedHasNoPosition
	// A stopped clock has no position
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicClockStoppedNoPositionTest,
		"Harmonix.Metasound.MusicClock.UMusicClock.StoppedHasNoPosition",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockStoppedNoPositionTest::RunTest(const FString&)
	{
		FTestClockSetup Setup;
		Setup.Create(GetTransientPackage());

		// Before ever starting
		UTEST_FALSE("No position before start", Setup.Clock->TryGetCurrentSongPos().IsSet());

		// Run for a bit then stop
		Setup.Start();
		Setup.Tick(2.0);
		const TOptional<FMidiSongPos> RunningPos = Setup.Clock->TryGetCurrentSongPos();
		UTEST_TRUE("Position while running", RunningPos.IsSet());
		UTEST_GREATER("Time advanced while running", RunningPos->SecondsIncludingCountIn, 0.f);

		Setup.Stop();
		UTEST_FALSE("No position after stop", Setup.Clock->TryGetCurrentSongPos().IsSet());
		UTEST_NEARLY_EQUAL("DeltaBeat is 0 after stop", Setup.Clock->GetDeltaBeat(), 0.f, KINDA_SMALL_NUMBER);

		return true;
	}

	// =========================================================================
	// Test 5b: UMusicClock.DeltasAndRates
	// Deltas and rates come from the current and previous positions
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicClockDeltasAndRatesTest,
		"Harmonix.Metasound.MusicClock.UMusicClock.DeltasAndRates",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockDeltasAndRatesTest::RunTest(const FString&)
	{
		FTestClockSetup Setup;
		Setup.Create(GetTransientPackage());
		// The clock first sees the song a second in, so an unset previous position cannot read as zero.
		Setup.Source->Start();
		Setup.Tick(1.0);

		// 120bpm 4/4: 2 beats and half a bar per second.
		UTEST_EQUAL("No delta beat on the first frame with a position", Setup.Clock->GetDeltaBeat(), 0.f);
		UTEST_EQUAL("No delta bar on the first frame with a position", Setup.Clock->GetDeltaBar(), 0.f);
		const TOptional<FMidiSongPos> FirstPos = Setup.Clock->TryGetCurrentSongPos();
		UTEST_TRUE("Position on the first frame", FirstPos.IsSet());
		UTEST_NEARLY_EQUAL("Beats/sec on the first frame", FirstPos->GetBeatsPerSecond(), 2.f, 0.1f);
		UTEST_NEARLY_EQUAL("Bars/sec on the first frame", FirstPos->GetBarsPerSecond(), 0.5f, 0.025f);

		Setup.Tick(0.5);
		UTEST_NEARLY_EQUAL("Delta beat is one frame of beats", Setup.Clock->GetDeltaBeat(), 1.f, 0.05f);
		UTEST_NEARLY_EQUAL("Delta bar is one frame of bars", Setup.Clock->GetDeltaBar(), 0.25f, 0.0125f);

		Setup.Pause();
		UTEST_EQUAL("No delta beat while paused", Setup.Clock->GetDeltaBeat(), 0.f);
		UTEST_EQUAL("No delta bar while paused", Setup.Clock->GetDeltaBar(), 0.f);
		const TOptional<FMidiSongPos> PausedPos = Setup.Clock->TryGetCurrentSongPos();
		UTEST_TRUE("Position while paused", PausedPos.IsSet());
		UTEST_NEARLY_EQUAL("Beats/sec holds while paused", PausedPos->GetBeatsPerSecond(), 2.f, 0.1f);

		Setup.Stop();
		UTEST_FALSE("No position after stop", Setup.Clock->TryGetCurrentSongPos().IsSet());

		return true;
	}

	// =========================================================================
	// Test 6: UMusicClock.PositiveOffset
	// A second clock bound to the same source, with a +500ms offset, reads ahead.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicClockPositiveOffsetTest,
		"Harmonix.Metasound.MusicClock.UMusicClock.PositiveOffset",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockPositiveOffsetTest::RunTest(const FString&)
	{
		FTestClockSetup Setup;
		Setup.Create(GetTransientPackage());

		// A second clock on the same source, calibrated +500ms ahead.
		UMusicClock* OffsetClock = NewObject<UMusicClock>(GetTransientPackage());
		OffsetClock->SetSource(TScriptInterface<IMusicSource>(Setup.Source));
		OffsetClock->SetOffsetMs(500.f);

		Setup.Start();

		for (int32 i = 0; i < 10; ++i)
		{
			Setup.Tick(0.2);
			OffsetClock->UpdateForGameFrame();
		}

		const TOptional<FMidiSongPos> BasePos = Setup.Clock->TryGetCurrentSongPos();
		const TOptional<FMidiSongPos> OffsetPos = OffsetClock->TryGetCurrentSongPos();
		UTEST_TRUE("Base clock has a position", BasePos.IsSet());
		UTEST_TRUE("Offset clock has a position", OffsetPos.IsSet());
		const float BaseSeconds = BasePos->SecondsIncludingCountIn;
		const float OffsetSeconds = OffsetPos->SecondsIncludingCountIn;

		UTEST_GREATER("Offset clock is ahead of base", OffsetSeconds, BaseSeconds);
		float DiffMs = (OffsetSeconds - BaseSeconds) * 1000.f;
		UTEST_NEARLY_EQUAL("Offset is approximately 500ms", DiffMs, 500.f, 50.f);

		return true;
	}

	// =========================================================================
	// Test 7: UMusicClock.NegativeOffset
	// A clock with a -200ms offset reads behind the source.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicClockNegativeOffsetTest,
		"Harmonix.Metasound.MusicClock.UMusicClock.NegativeOffset",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockNegativeOffsetTest::RunTest(const FString&)
	{
		FTestClockSetup Setup;
		Setup.Create(GetTransientPackage());

		UMusicClock* OffsetClock = NewObject<UMusicClock>(GetTransientPackage());
		OffsetClock->SetSource(TScriptInterface<IMusicSource>(Setup.Source));
		OffsetClock->SetOffsetMs(-200.f);

		Setup.Start();

		for (int32 i = 0; i < 10; ++i)
		{
			Setup.Tick(0.2);
			OffsetClock->UpdateForGameFrame();
		}

		const TOptional<FMidiSongPos> BasePos = Setup.Clock->TryGetCurrentSongPos();
		const TOptional<FMidiSongPos> OffsetPos = OffsetClock->TryGetCurrentSongPos();
		UTEST_TRUE("Base clock has a position", BasePos.IsSet());
		UTEST_TRUE("Offset clock has a position", OffsetPos.IsSet());
		const float BaseSeconds = BasePos->SecondsIncludingCountIn;
		const float OffsetSeconds = OffsetPos->SecondsIncludingCountIn;

		UTEST_LESS("Offset clock is behind base", OffsetSeconds, BaseSeconds);
		float DiffMs = (BaseSeconds - OffsetSeconds) * 1000.f;
		UTEST_NEARLY_EQUAL("Offset is approximately 200ms", DiffMs, 200.f, 50.f);

		return true;
	}

	// =========================================================================
	// Test 8: UMusicClock.OffsetFanOut
	// One source feeding several clocks with independent offsets — each reads its
	// own calibrated time.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicClockOffsetFanOutTest,
		"Harmonix.Metasound.MusicClock.UMusicClock.OffsetFanOut",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockOffsetFanOutTest::RunTest(const FString&)
	{
		FTestClockSetup Setup;
		Setup.Create(GetTransientPackage());

		// Two calibrated clocks on the same source: +100ms and -50ms.
		UMusicClock* ClockAhead = NewObject<UMusicClock>(GetTransientPackage());
		ClockAhead->SetSource(TScriptInterface<IMusicSource>(Setup.Source));
		ClockAhead->SetOffsetMs(100.f);

		UMusicClock* ClockBehind = NewObject<UMusicClock>(GetTransientPackage());
		ClockBehind->SetSource(TScriptInterface<IMusicSource>(Setup.Source));
		ClockBehind->SetOffsetMs(-50.f);

		Setup.Start();

		for (int32 i = 0; i < 10; ++i)
		{
			Setup.Tick(0.2);
			ClockAhead->UpdateForGameFrame();
			ClockBehind->UpdateForGameFrame();
		}

		const TOptional<FMidiSongPos> BasePos = Setup.Clock->TryGetCurrentSongPos();
		const TOptional<FMidiSongPos> AheadPos = ClockAhead->TryGetCurrentSongPos();
		const TOptional<FMidiSongPos> BehindPos = ClockBehind->TryGetCurrentSongPos();
		UTEST_TRUE("Base clock has a position", BasePos.IsSet());
		UTEST_TRUE("Ahead clock has a position", AheadPos.IsSet());
		UTEST_TRUE("Behind clock has a position", BehindPos.IsSet());
		const float BaseSeconds = BasePos->SecondsIncludingCountIn;
		const float AheadSeconds = AheadPos->SecondsIncludingCountIn;
		const float BehindSeconds = BehindPos->SecondsIncludingCountIn;

		UTEST_NEARLY_EQUAL("Ahead clock is ~100ms ahead of base", (AheadSeconds - BaseSeconds) * 1000.f, 100.f, 30.f);
		UTEST_NEARLY_EQUAL("Behind clock is ~50ms behind base", (BaseSeconds - BehindSeconds) * 1000.f, 50.f, 30.f);
		// The two clocks are independent: their separation is the sum of the offsets.
		UTEST_NEARLY_EQUAL("Clocks are ~150ms apart", (AheadSeconds - BehindSeconds) * 1000.f, 150.f, 30.f);

		return true;
	}

	// =========================================================================
	// A RuntimeMusicSource must report its loop state honestly. Loop enforcement
	// lives on the ITimeSource: it wraps its own time and emits ESourceEvent::Loop.
	// A time source that cannot enforce a loop leaves RequestSetLoop a no-op, so
	// its time never wraps. GetLoopRegion() must reflect that — reporting the merely
	// requested bar region as active would make consumers (e.g. the offset clock)
	// wrap against a region playback never honors.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRuntimeMusicSourceNonLoopingSourceTest,
		"Harmonix.Metasound.MusicClock.URuntimeMusicSource.NonLoopingTimeSourceReportsNotLooping",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRuntimeMusicSourceNonLoopingSourceTest::RunTest(const FString&)
	{
		// At 120bpm 4/4 a 2-bar loop spans 0..4000ms.
		TSharedRef<FNonLoopingTimeSource> TimeSource = MakeShared<FNonLoopingTimeSource>();
		URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>(GetTransientPackage());
		Source->Initialize(TimeSource, nullptr); // Default 120bpm 4/4

		Source->SetLoopRegion(1, 2);
		
		UTEST_FALSE("Source reports no loop region when its time source can't loop", Source->GetLoopRegion().IsSet());

		// Drive time well past the requested loop end and confirm nothing wraps.
		TimeSource->Start();
		Source->Update();

		TimeSource->AdvanceBy(6.0); // 6000ms, past the 4000ms loop end
		Source->Update();

		UTEST_EQUAL("Source did not loop this frame", Source->LoopedThisFrame(), false);

		const TOptional<FMidiSongPos> SongPos = Source->TryGetCurrentSongPos();
		UTEST_TRUE("Position is set", SongPos.IsSet());
		const float PosMs = SongPos->SecondsIncludingCountIn * 1000.f;
		UTEST_TRUE("Time ran unbounded past the loop end (no wrap)", PosMs > 4000.f);

		return true;
	}

	// =========================================================================
	// Bars are 1-BASED. At 120bpm 4/4 a bar is 2 seconds, so a region of 4 bars
	// starting at bar 5 must reach the time source as 8.0s..16.0s: four whole bars
	// elapse before bar 5 begins. Resolving through BarIncludingCountInToTick
	// instead — a 0-based index — would push 10.0s, exactly one bar late. That
	// confusion was UE-384889, and this is the assertion that catches it.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRuntimeMusicSourceLoopRegionIsOneBasedTest,
		"Harmonix.Metasound.MusicClock.URuntimeMusicSource.LoopRegionBarsAreOneBased",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRuntimeMusicSourceLoopRegionIsOneBasedTest::RunTest(const FString&)
	{
		TSharedRef<FManualTimeSource> TimeSource = MakeShared<FManualTimeSource>();
		URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>(GetTransientPackage());
		Source->Initialize(TimeSource, nullptr); // Default 120bpm 4/4

		Source->SetLoopRegion(5, 4);

		const TOptional<Harmonix::FMusicTimeRange> ReportedRange = Source->GetLoopRegion();
		UTEST_TRUE("Source reports an active loop region", ReportedRange.IsSet());
		UTEST_EQUAL("Region still starts at bar 5", ReportedRange->GetStart().Bar, 5);
		UTEST_EQUAL("Region still ends at bar 9", ReportedRange->GetEnd().Bar, 9);
		UTEST_TRUE("A requested bar region reports bar aligned", ReportedRange->IsBarAligned());

		UTEST_TRUE("Time Source has LoopRange", TimeSource->GetLoopRange().IsSet());
		UTEST_NEARLY_EQUAL("Bar 5 pushed down as 8.0s, not 10.0s", TimeSource->GetLoopRange()->GetStart(), 8.0, 0.01);
		UTEST_NEARLY_EQUAL("4 bars pushed down as 8.0s", TimeSource->GetLoopRange()->GetLength(), 8.0, 0.01);

		return true;
	}

	// =========================================================================
	// A region requested before Initialize cannot be enforced yet — there is no
	// time source to enforce it — but it must not be
	// forgotten either. Initialize re-applies it, which is the behavior that
	// makes a bar region worth holding onto instead of resolved seconds.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRuntimeMusicSourceLoopRegionBeforeInitializeTest,
		"Harmonix.Metasound.MusicClock.URuntimeMusicSource.LoopRegionSetBeforeInitializeLandsOnInit",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRuntimeMusicSourceLoopRegionBeforeInitializeTest::RunTest(const FString&)
	{
		URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>(GetTransientPackage());

		// No time source yet, so nothing can be enforcing anything.
		Source->SetLoopRegion(1, 2);

		UTEST_FALSE("No loop reported before Initialize", Source->GetLoopRegion().IsSet());

		TSharedRef<FManualTimeSource> TimeSource = MakeShared<FManualTimeSource>();
		Source->Initialize(TimeSource, nullptr); // Default 120bpm 4/4

		const TOptional<Harmonix::FMusicTimeRange> ReportedRange = Source->GetLoopRegion();
		UTEST_TRUE("Loop reported once a time source exists", ReportedRange.IsSet());
		UTEST_EQUAL("Region kept its start bar across Initialize", ReportedRange->GetStart().Bar, 1);
		UTEST_EQUAL("Region kept its end bar across Initialize", ReportedRange->GetEnd().Bar, 3);

		UTEST_TRUE("Time source was given the loop on init", TimeSource->GetLoopRange().IsSet());
		UTEST_NEARLY_EQUAL("Loop starts at 0.0s", TimeSource->GetLoopRange()->GetStart(), 0.0, 0.01);
		UTEST_NEARLY_EQUAL("2 bars at 120bpm 4/4 is 4.0s", TimeSource->GetLoopRange()->GetLength(), 4.0, 0.01);

		return true;
	}

	// =========================================================================
	// A region of 0 or fewer bars is empty, not a loop.
	// Negative bar counts normalize to empty rather than being pushed down as a
	// negative duration.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRuntimeMusicSourceEmptyLoopRegionTest,
		"Harmonix.Metasound.MusicClock.URuntimeMusicSource.EmptyLoopRegionIsNotEnforced",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRuntimeMusicSourceEmptyLoopRegionTest::RunTest(const FString&)
	{
		TSharedRef<FManualTimeSource> TimeSource = MakeShared<FManualTimeSource>();
		URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>(GetTransientPackage());
		Source->Initialize(TimeSource, nullptr); // Default 120bpm 4/4

		Source->SetLoopRegion(5, 0);
		UTEST_FALSE("A zero-bar region is not a loop", Source->GetLoopRegion().IsSet());
		UTEST_EQUAL("Time source was not given a loop", TimeSource->GetLoopRange().IsSet(), false);

		Source->SetLoopRegion(5, -3);
		UTEST_FALSE("A negative-bar region is not a loop", Source->GetLoopRegion().IsSet());
		UTEST_EQUAL("Time source still has no loop", TimeSource->GetLoopRange().IsSet(), false);

		// And a real region can still be set afterwards.
		Source->SetLoopRegion(1, 2);
		UTEST_TRUE("A non-empty region still applies afterwards", Source->GetLoopRegion().IsSet());

		// Clearing puts it back.
		Source->ClearLoopRegion();
		UTEST_FALSE("Cleared region is not reported", Source->GetLoopRegion().IsSet());
		UTEST_EQUAL("Time source loop was cleared", TimeSource->GetLoopRange().IsSet(), false);

		return true;

	}

	// =========================================================================
	// The point of holding the region in bars: a tempo change re-derives its
	// duration instead of sliding the loop off the music. Bars 5-9 at 120bpm 4/4
	// is 8.0s..16.0s; at 60bpm the same four bars are 16.0s..32.0s. An
	// implementation that resolved to seconds once at request time would still be
	// pushing 8.0s here.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRuntimeMusicSourceLoopRegionSurvivesTempoTest,
		"Harmonix.Metasound.MusicClock.URuntimeMusicSource.LoopRegionSurvivesTempoChange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRuntimeMusicSourceLoopRegionSurvivesTempoTest::RunTest(const FString&)
	{
		TSharedRef<FManualTimeSource> TimeSource = MakeShared<FManualTimeSource>();
		URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>(GetTransientPackage());
		Source->Initialize(TimeSource, nullptr); // Default 120bpm 4/4

		Source->SetLoopRegion(5, 4);
		UTEST_TRUE("Source has loop region", TimeSource->GetLoopRange().IsSet());
		UTEST_NEARLY_EQUAL("At 120bpm bar 5 is 8.0s", TimeSource->GetLoopRange()->GetStart(), 8.0, 0.01);
		UTEST_NEARLY_EQUAL("At 120bpm 4 bars is 8.0s", TimeSource->GetLoopRange()->GetLength(), 8.0, 0.01);

		Source->SetTempo(60.f);

		const TOptional<Harmonix::FMusicTimeRange> ReportedRange = Source->GetLoopRegion();
		UTEST_TRUE("Still looping after a tempo change", ReportedRange.IsSet());
		UTEST_EQUAL("Region is still bar 5", ReportedRange->GetStart().Bar, 5);
		UTEST_EQUAL("Region still ends at bar 9", ReportedRange->GetEnd().Bar, 9);

		UTEST_TRUE("TimeSource has loop region", TimeSource->GetLoopRange().IsSet());
		UTEST_NEARLY_EQUAL("At 60bpm bar 5 is 16.0s", TimeSource->GetLoopRange()->GetStart(), 16.0, 0.01);
		UTEST_NEARLY_EQUAL("At 60bpm 4 bars is 16.0s", TimeSource->GetLoopRange()->GetLength(), 16.0, 0.01);

		return true;
	}

	// =========================================================================
	// As above for meter: bars 5-9 in 3/4 at 120bpm span 6.0s..12.0s, because a
	// 3/4 bar is three beats rather than four. The bar numbers do not move.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FRuntimeMusicSourceLoopRegionSurvivesMeterTest,
		"Harmonix.Metasound.MusicClock.URuntimeMusicSource.LoopRegionSurvivesTimeSignatureChange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRuntimeMusicSourceLoopRegionSurvivesMeterTest::RunTest(const FString&)
	{
		TSharedRef<FManualTimeSource> TimeSource = MakeShared<FManualTimeSource>();
		URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>(GetTransientPackage());
		Source->Initialize(TimeSource, nullptr); // Default 120bpm 4/4

		Source->SetLoopRegion(5, 4);
		UTEST_TRUE("Time Source has loop region", TimeSource->GetLoopRange().IsSet());
		UTEST_NEARLY_EQUAL("In 4/4 bar 5 is 8.0s", TimeSource->GetLoopRange()->GetStart(), 8.0, 0.01);

		Source->SetTimeSignature(3, 4);

		const TOptional<Harmonix::FMusicTimeRange> ReportedRange = Source->GetLoopRegion();
		UTEST_TRUE("Still looping after a meter change", ReportedRange.IsSet());
		UTEST_EQUAL("Region is still bar 5", ReportedRange->GetStart().Bar, 5);
		UTEST_EQUAL("Region still ends at bar 9", ReportedRange->GetEnd().Bar, 9);

		UTEST_TRUE("TimeSource has loop range", TimeSource->GetLoopRange().IsSet());
		UTEST_NEARLY_EQUAL("In 3/4 bar 5 is 6.0s", TimeSource->GetLoopRange()->GetStart(), 6.0, 0.01);
		UTEST_NEARLY_EQUAL("In 3/4 4 bars is 6.0s", TimeSource->GetLoopRange()->GetLength(), 6.0, 0.01);

		return true;
	}

	// =========================================================================
	// A Metasound's transport belongs to its graph, so it cannot be told to loop.
	// Asking anyway must be an inert no-op rather than a crash or a phantom
	// region. Reporting a region a live graph IS looping needs an attached
	// generator, so it is covered by the converter unit tests instead.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundMusicSourceLoopControlTest,
		"Harmonix.Metasound.MusicClock.UMetasoundMusicSource.CannotBeToldToLoop",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundMusicSourceLoopControlTest::RunTest(const FString&)
	{
		UMetasoundMusicSource* Source = NewObject<UMetasoundMusicSource>(GetTransientPackage());

		UTEST_FALSE("Unconnected source reports no loop region", Source->GetLoopRegion().IsSet());

		Source->SetLoopRegion(5, 4);

		UTEST_FALSE("Request left the reported region unchanged", Source->GetLoopRegion().IsSet());

		return true;
	}

	// =========================================================================
	// Test 9: UMusicClock.OffsetLoopBoundaryWrap
	// A clock with a negative (-100ms) offset trails a looping source. Over a
	// 2-bar loop at 120bpm 4/4 (region 0..4000ms), driven at realistic frame
	// pacing, it must:
	//   - never report a spurious loop before the source itself has looped,
	//   - stay ~100ms behind the source on the first pass,
	//   - having wrapped around to near the loop end, report its own loop a frame
	//     or two AFTER the source loops (it trails, so its own time crosses the
	//     boundary later).
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicClockOffsetLoopBoundaryTest,
		"Harmonix.Metasound.MusicClock.UMusicClock.OffsetLoopBoundaryWrap",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockOffsetLoopBoundaryTest::RunTest(const FString&)
	{
		// At 120bpm 4/4: 1 bar = 2 seconds. 2 bars = 4 seconds = 4000ms.
		TSharedRef<FManualTimeSource> TimeSource = MakeShared<FManualTimeSource>();
		URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>(GetTransientPackage());
		Source->Initialize(TimeSource, nullptr); // Default 120bpm 4/4
		Source->SetLoopRegion(1, 2); // Loop from bar 1 for 2 bars

		const TOptional<Harmonix::FMusicTimeRange> ReportedRange = Source->GetLoopRegion();
		UTEST_TRUE("Source reports an active loop region", ReportedRange.IsSet());
		UTEST_EQUAL("Loop starts at bar 1", ReportedRange->GetStart().Bar, 1);
		UTEST_EQUAL("Loop ends at bar 3", ReportedRange->GetEnd().Bar, 3);

		// Derive the expected duration from the source's maps, the same way the offset clock does.
		const ISongMapEvaluator* Maps = Source->GetCurrentSongMapEvaluator();
		UTEST_NOT_NULL("Source has song maps", Maps);

		Harmonix::FTimeRange LoopRangeSeconds = ReportedRange->ToTimeRange(*Maps);
		UTEST_NEARLY_EQUAL("Loop length is ~4s", LoopRangeSeconds.GetLength(), 4.0, 0.10);

		// Base clock for reading the source's position in assertions.
		UMusicClock* BaseClock = NewObject<UMusicClock>(GetTransientPackage());
		BaseClock->SetSource(TScriptInterface<IMusicSource>(Source));

		// Calibrated clock on the same source, 100ms behind.
		UMusicClock* OffsetClock = NewObject<UMusicClock>(GetTransientPackage());
		OffsetClock->SetSource(TScriptInterface<IMusicSource>(Source));
		OffsetClock->SetOffsetMs(-100.f); // 100ms behind

		TFunction<void(double)> TickAll = [&](double DeltaSec)
		{
			TimeSource->AdvanceBy(DeltaSec);
			Source->Update();
			++GFrameCounter;
			BaseClock->UpdateForGameFrame();
			OffsetClock->UpdateForGameFrame();
		};

		TimeSource->Start();
		TickAll(0.0); // Process start

		// The first running frame has no previous position to compare against, so a
		// negative offset (time before the song start) must NOT register as a loop.
		UTEST_EQUAL("First frame does not report a spurious loop", OffsetClock->LoopedThisFrame(), false);

		// Drive ~1.5 laps at a constant 50ms/frame (realistic frame pacing) so the loop
		// boundary is crossed gradually rather than in one huge jump, recording where each
		// clock reports a loop discontinuity.
		const double FrameDelta = 0.05; // 50ms
		const int32 NumFrames = 120;    // 6s > one 4s lap

		int32 SourceLoopCount = 0;
		int32 OffsetLoopCount = 0;
		int32 FirstSourceLoopFrame = -1;
		int32 FirstOffsetLoopFrame = -1;
		bool  bOffsetLoopedBeforeSource = false;
		float FirstLapTrailMs = -1.f;        // base - offset separation, sampled mid first lap
		float MaxOffsetMsBeforeWrap = 0.f;   // how close to the loop end the offset reads before wrapping

		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			TickAll(FrameDelta);

			const TOptional<FMidiSongPos> BasePos = BaseClock->TryGetCurrentSongPos();
			const TOptional<FMidiSongPos> OffsetPos = OffsetClock->TryGetCurrentSongPos();

			if (BaseClock->LoopedThisFrame())
			{
				++SourceLoopCount;
				if (FirstSourceLoopFrame < 0) { FirstSourceLoopFrame = Frame; }
			}
			if (OffsetClock->LoopedThisFrame())
			{
				++OffsetLoopCount;
				if (FirstOffsetLoopFrame < 0) { FirstOffsetLoopFrame = Frame; }
				if (FirstSourceLoopFrame < 0) { bOffsetLoopedBeforeSource = true; }
			}

			// Sample the trailing distance mid first lap (~1000ms in, well past the offset).
			if (Frame == 20)
			{
				UTEST_TRUE("Both clocks have a position mid first lap", BasePos.IsSet() && OffsetPos.IsSet());
				FirstLapTrailMs = (BasePos->SecondsIncludingCountIn - OffsetPos->SecondsIncludingCountIn) * 1000.f;
			}

			// Track how close to the loop end the offset reads before it finally wraps.
			if (FirstOffsetLoopFrame < 0 && OffsetPos) { MaxOffsetMsBeforeWrap = FMath::Max(MaxOffsetMsBeforeWrap, OffsetPos->SecondsIncludingCountIn * 1000.f); }
		}

		UTEST_NEARLY_EQUAL("First lap: offset trails the source by ~100ms", FirstLapTrailMs, 100.f, 20.f);
		UTEST_GREATER("Source looped during the run", SourceLoopCount, 0);
		UTEST_GREATER("Offset clock looped during the run", OffsetLoopCount, 0);
		UTEST_FALSE("Offset clock never loops before the source does", bOffsetLoopedBeforeSource);
		// The offset clock trails the source, so it wraps a frame or two LATER — only once its
		// own (offset) time crosses the loop boundary, not on the frame the source loops.
		UTEST_GREATER("Offset clock loops after the source (it trails behind)", FirstOffsetLoopFrame, FirstSourceLoopFrame);
		UTEST_GREATER("Offset clock reads near the loop end before wrapping", MaxOffsetMsBeforeWrap, 3800.f);

		return true;
	}

	// =========================================================================
	// Test 10: UMidiClockUpdateSubsystem.TrackNewTypes
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSubsystemTrackNewTypesTest,
		"Harmonix.Metasound.MusicClock.Subsystem.TrackNewTypes",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSubsystemTrackNewTypesTest::RunTest(const FString&)
	{
		UTEST_NOT_NULL("GEngine exists", GEngine);
		UMidiClockUpdateSubsystem* Subsystem = GEngine->GetEngineSubsystem<UMidiClockUpdateSubsystem>();
		UTEST_NOT_NULL("Subsystem exists", Subsystem);

		TSharedRef<FManualTimeSource> TimeSource = MakeShared<FManualTimeSource>();
		URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>();
		Source->Initialize(TimeSource, nullptr);

		UMusicClock* Clock = NewObject<UMusicClock>();
		Clock->SetSource(TScriptInterface<IMusicSource>(Source));

		UMidiClockUpdateSubsystem::TrackMusicSource(Source);
		UMidiClockUpdateSubsystem::TrackMusicClock(Clock);

		TimeSource->Start();
		TimeSource->AdvanceBy(1.0);

		// Tick subsystem — should update source and clock
		Subsystem->TickForTesting();

		const TOptional<FMidiSongPos> SourcePos = Source->TryGetCurrentSongPos();
		UTEST_TRUE("Source position is set", SourcePos.IsSet());
		UTEST_GREATER("Source position advanced", SourcePos->SecondsIncludingCountIn, 0.f);
		const TOptional<FMidiSongPos> ClockPos = Clock->TryGetCurrentSongPos();
		UTEST_TRUE("Clock position is set", ClockPos.IsSet());
		UTEST_GREATER("Clock position advanced", ClockPos->SecondsIncludingCountIn, 0.f);

		// Unregister
		UMidiClockUpdateSubsystem::StopTrackingMusicClock(Clock);
		UMidiClockUpdateSubsystem::StopTrackingMusicSource(Source);

		TimeSource->AdvanceBy(1.0);
		Subsystem->TickForTesting();

		const TOptional<FMidiSongPos> ClockPosAfterUnregister = Clock->TryGetCurrentSongPos();
		UTEST_TRUE("Clock position still set after unregister", ClockPosAfterUnregister.IsSet());
		UTEST_NEARLY_EQUAL("Clock not updated after unregister", ClockPosAfterUnregister->SecondsIncludingCountIn, ClockPos->SecondsIncludingCountIn, 0.01f);

		return true;
	}

	// =========================================================================
	// UMetasoundMusicSource reads seeks and loops off the clock history's counts.
	// The anchors are stamped just behind real now, since the source looks the position up at FPlatformTime.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundMusicSourceSeekAndLoopTest,
		"Harmonix.Metasound.MusicClock.UMetasoundMusicSource.ReadsSeeksAndLoopsOffTheHistory",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundMusicSourceSeekAndLoopTest::RunTest(const FString&)
	{
		using namespace HarmonixMetasound::Analysis;

		IConsoleVariable* AnchoredCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"));
		UTEST_NOT_NULL("Anchored time CVar exists", AnchoredCVar);
		FScopedCVar<bool> AnchoredTime(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"), true);
		// A value set from the console outranks this one.
		UTEST_TRUE("Anchored time is on", AnchoredCVar->GetBool());

		const TSharedPtr<FSongMaps> Maps = MakeShared<FSongMaps>(120.0f, 4, 4);
		const UMidiClockUpdateSubsystem::FClockHistoryPtr History = MakeShared<FMidiClockSongPositionHistory>(64);
		History->UpdateMaps(Maps, 0, 0);

		const double Now = FPlatformTime::Seconds();
		auto Write = [&History, &Maps](double PlatformTime, double SongSeconds, bool bDiscontinuous, FJumpCounts JumpCounts)
		{
			const int32 Tick = FMath::RoundToInt32(Maps->SecondsToTick(static_cast<float>(SongSeconds)));
			FMidiClockSongPositionHistory::FScopedItemWriteRef Slot = History->Positions.GetNextAtomicWriteSlot();
			Slot->UpToTick = Tick;
			Slot->TempoMapTick = Tick;
			Slot->CurrentSpeed = 1.0f;
			Slot->CurrentTransportState = HarmonixMetasound::EMusicPlayerTransportState::Playing;
			Slot->AnchorPlatformTime = PlatformTime;
			Slot->bDiscontinuous = bDiscontinuous;
			Slot->JumpCounts = JumpCounts;
		};

		UMetasoundMusicSource* Source = NewObject<UMetasoundMusicSource>(GetTransientPackage());
		FMetasoundMusicSourceTestAccess::SetClockHistory(*Source, History);

		Write(Now - 0.20, 10.00, true, {});
		Write(Now - 0.15, 10.05, false, {});
		Source->Update();
		UTEST_FALSE("Attaching is not a seek", Source->SeekedThisFrame());
		UTEST_FALSE("Attaching is not a loop", Source->LoopedThisFrame());
		UTEST_TRUE("Anchored position is set", Source->TryGetCurrentSongPos().IsSet());

		Write(Now - 0.10, 2.00, true, { 0, 1 });
		Source->Update();
		UTEST_TRUE("A loop count change is a loop", Source->LoopedThisFrame());
		UTEST_FALSE("A loop is not a seek", Source->SeekedThisFrame());

		Source->Update();
		UTEST_FALSE("Reported once", Source->LoopedThisFrame());

		Write(Now - 0.05, 50.00, true, { 1, 1 });
		Source->Update();
		UTEST_TRUE("A seek count change is a seek", Source->SeekedThisFrame());
		UTEST_FALSE("A seek is not a loop", Source->LoopedThisFrame());
		return true;
	}

	// =========================================================================
	// A playing history with no anchor yet: the source runs with no position, and so does a clock offset from it.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundMusicSourceOffsetClockBeforeFirstAnchorTest,
		"Harmonix.Metasound.MusicClock.UMetasoundMusicSource.OffsetClockHasNoPositionBeforeTheFirstAnchor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundMusicSourceOffsetClockBeforeFirstAnchorTest::RunTest(const FString&)
	{
		using namespace HarmonixMetasound::Analysis;

		IConsoleVariable* AnchoredCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"));
		UTEST_NOT_NULL("Anchored time CVar exists", AnchoredCVar);
		FScopedCVar<bool> AnchoredTime(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"), true);
		// A value set from the console outranks this one.
		UTEST_TRUE("Anchored time is on", AnchoredCVar->GetBool());

		const TSharedPtr<FSongMaps> Maps = MakeShared<FSongMaps>(120.0f, 4, 4);
		const UMidiClockUpdateSubsystem::FClockHistoryPtr History = MakeShared<FMidiClockSongPositionHistory>(64);
		History->UpdateMaps(Maps, 0, 0);
		{
			const int32 Tick = FMath::RoundToInt32(Maps->MsToTick(1000.0f));
			FMidiClockSongPositionHistory::FScopedItemWriteRef Slot = History->Positions.GetNextAtomicWriteSlot();
			Slot->UpToTick = Tick;
			Slot->TempoMapTick = Tick;
			Slot->CurrentSpeed = 1.0f;
			Slot->CurrentTransportState = HarmonixMetasound::EMusicPlayerTransportState::Playing;
			Slot->AnchorPlatformTime = 0.0; // Not an anchor.
		}

		UMetasoundMusicSource* Source = NewObject<UMetasoundMusicSource>(GetTransientPackage());
		FMetasoundMusicSourceTestAccess::SetClockHistory(*Source, History);

		UMusicClock* OffsetClock = NewObject<UMusicClock>(GetTransientPackage());
		OffsetClock->SetSource(TScriptInterface<IMusicSource>(Source));
		OffsetClock->SetOffsetMs(-100.f);

		++GFrameCounter;
		Source->Update();
		OffsetClock->UpdateForGameFrame();

		UTEST_EQUAL("Source is running", Source->GetSourceState(), Harmonix::ESourceState::Running);
		UTEST_FALSE("Source has no position", Source->TryGetCurrentSongPos().IsSet());
		UTEST_EQUAL("Offset clock is stopped, with no song at its time", OffsetClock->GetState(), EMusicClockState::Stopped);
		UTEST_FALSE("Offset clock has no position", OffsetClock->TryGetCurrentSongPos().IsSet());
		UTEST_EQUAL("Offset clock has no delta", OffsetClock->GetDeltaBeat(), 0.f);
		return true;
	}

	// =========================================================================
	// A history looping from 2s to 4s at 120bpm, anchored on a line through SongSeconds at real time now.
	// Real time drives the lookups, so the tests below sleep to move along that line.
	// =========================================================================
	struct FLoopingTestHistory
	{
		TSharedPtr<FSongMaps> Maps = MakeShared<FSongMaps>(120.0f, 4, 4);
		UMidiClockUpdateSubsystem::FClockHistoryPtr History = MakeShared<HarmonixMetasound::Analysis::FMidiClockSongPositionHistory>(64);

		FLoopingTestHistory()
		{
			const int32 LoopStartTick = FMath::RoundToInt32(Maps->MsToTick(2000.0f));
			History->UpdateMaps(Maps, LoopStartTick, FMath::RoundToInt32(Maps->MsToTick(4000.0f)) - LoopStartTick);
		}

		// ShiftTicks puts the clock's own tick that far from SongSeconds, as a driven clock's sits from its driver's.
		void Write(double PlatformTime, double SongSeconds, bool bDiscontinuous, HarmonixMetasound::Analysis::FJumpCounts JumpCounts,
			HarmonixMetasound::EMusicPlayerTransportState Transport = HarmonixMetasound::EMusicPlayerTransportState::Playing,
			int32 ShiftTicks = 0)
		{
			const int32 Tick = FMath::RoundToInt32(Maps->MsToTick(SongSeconds * 1000.0));
			HarmonixMetasound::Analysis::FMidiClockSongPositionHistory::FScopedItemWriteRef Slot = History->Positions.GetNextAtomicWriteSlot();
			Slot->UpToTick = Tick + ShiftTicks;
			Slot->TempoMapTick = Tick;
			Slot->CurrentSpeed = 1.0f;
			Slot->CurrentTransportState = Transport;
			Slot->AnchorPlatformTime = PlatformTime;
			Slot->bDiscontinuous = bDiscontinuous;
			Slot->JumpCounts = JumpCounts;
		}

		// Two anchors putting the song at SongSecondsNow right now.
		void AnchorAt(double SongSecondsNow, int32 ShiftTicks = 0)
		{
			constexpr HarmonixMetasound::EMusicPlayerTransportState Playing = HarmonixMetasound::EMusicPlayerTransportState::Playing;
			const double Now = FPlatformTime::Seconds();
			Write(Now - 0.010, SongSecondsNow - 0.010, true, {}, Playing, ShiftTicks);
			Write(Now - 0.005, SongSecondsNow - 0.005, false, {}, Playing, ShiftTicks);
		}
	};

	// =========================================================================
	// The source reports a loop on the frame its position wraps, ahead of the anchor carrying the loop count,
	// wraps to the loop start, and does not report the loop again when the count arrives.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundMusicSourceLoopsWhereItWrapsTest,
		"Harmonix.Metasound.MusicClock.UMetasoundMusicSource.LoopsOnTheFrameItWraps",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundMusicSourceLoopsWhereItWrapsTest::RunTest(const FString&)
	{
		IConsoleVariable* AnchoredCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"));
		UTEST_NOT_NULL("Anchored time CVar exists", AnchoredCVar);
		FScopedCVar<bool> AnchoredTime(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"), true);
		// A value set from the console outranks this one.
		UTEST_TRUE("Anchored time is on", AnchoredCVar->GetBool());

		FLoopingTestHistory Looping;
		UMetasoundMusicSource* Source = NewObject<UMetasoundMusicSource>(GetTransientPackage());
		FMetasoundMusicSourceTestAccess::SetClockHistory(*Source, Looping.History);

		Looping.AnchorAt(3.80);
		Source->Update();
		UTEST_FALSE("Before the loop end, no loop", Source->LoopedThisFrame());

		// Past the loop end with no anchor after it yet, so the loop count has not changed. Long enough that the
		// projection holds at its 250ms cap, 4.045, however long the sleep runs.
		FPlatformProcess::Sleep(0.30f);
		Source->Update();
		UTEST_TRUE("The wrap is a loop", Source->LoopedThisFrame());
		const TOptional<FMidiSongPos> Wrapped = Source->TryGetCurrentSongPos();
		UTEST_TRUE("Position is set", Wrapped.IsSet());
		UTEST_NEARLY_EQUAL("Wrapped to just past the loop start", Wrapped->SecondsIncludingCountIn, 2.045f, 0.01f);

		// The anchor after the loop, carrying its count.
		const double Now = FPlatformTime::Seconds();
		Looping.Write(Now - 0.005, 2.06, true, { 0, 1 });
		Source->Update();
		UTEST_FALSE("The count arriving is not another loop", Source->LoopedThisFrame());
		UTEST_FALSE("Nor a seek", Source->SeekedThisFrame());
		return true;
	}

	// =========================================================================
	// A driven clock with its own loop, its tick a beat behind its driver's: position and loop wrap together,
	// on its own tick rather than its driver's.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundMusicSourceShiftedLoopTest,
		"Harmonix.Metasound.MusicClock.UMetasoundMusicSource.DrivenClockWrapsOnItsOwnTick",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundMusicSourceShiftedLoopTest::RunTest(const FString&)
	{
		IConsoleVariable* AnchoredCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"));
		UTEST_NOT_NULL("Anchored time CVar exists", AnchoredCVar);
		FScopedCVar<bool> AnchoredTime(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"), true);
		// A value set from the console outranks this one.
		UTEST_TRUE("Anchored time is on", AnchoredCVar->GetBool());

		FLoopingTestHistory Looping;
		UMetasoundMusicSource* Source = NewObject<UMetasoundMusicSource>(GetTransientPackage());
		FMetasoundMusicSourceTestAccess::SetClockHistory(*Source, Looping.History);
		const int32 OneBeatBack = -Looping.Maps->GetTicksPerQuarterNote();

		// The driver at 4.30, past the loop end, and the clock half a second behind at 3.80.
		Looping.AnchorAt(4.30, OneBeatBack);
		Source->Update();
		UTEST_FALSE("Before its own loop end, no loop", Source->LoopedThisFrame());
		const TOptional<FMidiSongPos> Before = Source->TryGetCurrentSongPos();
		UTEST_TRUE("Position is set", Before.IsSet());
		UTEST_NEARLY_EQUAL("Not wrapped on the driver's tick", Before->SecondsIncludingCountIn, 3.80f, 0.05f);

		// Held at the 250ms cap: the driver at 4.545, the clock at 4.045.
		FPlatformProcess::Sleep(0.30f);
		Source->Update();
		UTEST_TRUE("Its own wrap is a loop", Source->LoopedThisFrame());
		const TOptional<FMidiSongPos> Wrapped = Source->TryGetCurrentSongPos();
		UTEST_TRUE("Position is set after the wrap", Wrapped.IsSet());
		UTEST_NEARLY_EQUAL("Wrapped on the same frame", Wrapped->SecondsIncludingCountIn, 2.045f, 0.01f);
		return true;
	}

	// =========================================================================
	// An offset clock loops when its own position wraps: a lookahead before the source, and right after
	// SetOffsetMs too, while moving the offset back across the loop end is no loop.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicClockOffsetLoopPassTest,
		"Harmonix.Metasound.MusicClock.UMusicClock.OffsetClockLoopsWhereItsPositionWraps",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockOffsetLoopPassTest::RunTest(const FString&)
	{
		IConsoleVariable* AnchoredCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"));
		UTEST_NOT_NULL("Anchored time CVar exists", AnchoredCVar);
		FScopedCVar<bool> AnchoredTime(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"), true);
		// A value set from the console outranks this one.
		UTEST_TRUE("Anchored time is on", AnchoredCVar->GetBool());

		FLoopingTestHistory Looping;
		UMetasoundMusicSource* Source = NewObject<UMetasoundMusicSource>(GetTransientPackage());
		FMetasoundMusicSourceTestAccess::SetClockHistory(*Source, Looping.History);

		UMusicClock* OffsetClock = NewObject<UMusicClock>(GetTransientPackage());
		OffsetClock->SetSource(TScriptInterface<IMusicSource>(Source));
		OffsetClock->SetOffsetMs(300.f);

		auto Tick = [Source, OffsetClock]()
		{
			++GFrameCounter;
			Source->Update();
			OffsetClock->UpdateForGameFrame();
		};

		// Source at 3.50, the lookahead at 3.80.
		Looping.AnchorAt(3.50);
		Tick();
		UTEST_FALSE("Starting is no loop", OffsetClock->LoopedThisFrame());

		// Past the 250ms cap, so the source holds at 3.745 and the lookahead at 4.045 however long the sleep runs.
		FPlatformProcess::Sleep(0.30f);
		Tick();
		UTEST_FALSE("The source has not looped", Source->LoopedThisFrame());
		UTEST_TRUE("The lookahead has", OffsetClock->LoopedThisFrame());

		// Back to 3.645, before the loop end again. Moving the offset is no loop.
		OffsetClock->SetOffsetMs(-100.f);
		Tick();
		UTEST_FALSE("Moving the offset back across the loop end is no loop", OffsetClock->LoopedThisFrame());

		// Fresh anchors, a new offset, then a wrap on the very next frame: last frame at the new offset is at most
		// 3.95, and this one at least 4.05.
		Looping.AnchorAt(3.80);
		OffsetClock->SetOffsetMs(150.f);
		FPlatformProcess::Sleep(0.10f);
		Tick();
		UTEST_TRUE("A wrap right after a new offset is a loop", OffsetClock->LoopedThisFrame());
		UTEST_FALSE("And no seek", OffsetClock->SeekedThisFrame());
		return true;
	}

	// =========================================================================
	// A lagging clock has nothing before the first anchor, then plays on past the source's stop until it reaches it.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicClockLaggingTransportTest,
		"Harmonix.Metasound.MusicClock.UMusicClock.LaggingClockStartsAndStopsAtItsOwnTime",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockLaggingTransportTest::RunTest(const FString&)
	{
		IConsoleVariable* AnchoredCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"));
		UTEST_NOT_NULL("Anchored time CVar exists", AnchoredCVar);
		FScopedCVar<bool> AnchoredTime(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"), true);
		// A value set from the console outranks this one.
		UTEST_TRUE("Anchored time is on", AnchoredCVar->GetBool());

		FLoopingTestHistory Looping;
		UMetasoundMusicSource* Source = NewObject<UMetasoundMusicSource>(GetTransientPackage());
		FMetasoundMusicSourceTestAccess::SetClockHistory(*Source, Looping.History);

		UMusicClock* LaggingClock = NewObject<UMusicClock>(GetTransientPackage());
		LaggingClock->SetSource(TScriptInterface<IMusicSource>(Source));
		LaggingClock->SetOffsetMs(-100.f);

		auto Tick = [Source, LaggingClock]()
		{
			++GFrameCounter;
			Source->Update();
			LaggingClock->UpdateForGameFrame();
		};

		// Stamped just ahead of now, so the lagging lookup is before them however late the Tick runs.
		const double Start = FPlatformTime::Seconds();
		Looping.Write(Start + 0.050, 1.000, true, {});
		Looping.Write(Start + 0.055, 1.005, false, {});
		Tick();
		UTEST_EQUAL("The source runs", Source->GetSourceState(), Harmonix::ESourceState::Running);
		UTEST_EQUAL("100ms back there was no song yet", LaggingClock->GetState(), EMusicClockState::Stopped);
		UTEST_FALSE("So no position either", LaggingClock->TryGetCurrentSongPos().IsSet());

		FPlatformProcess::Sleep(0.20f);
		Tick();
		UTEST_EQUAL("It runs once it reaches the first anchor", LaggingClock->GetState(), EMusicClockState::Running);
		UTEST_TRUE("With a position", LaggingClock->TryGetCurrentSongPos().IsSet());

		// The stop, also just ahead of now, so the lagging clock is short of it however late the Tick runs.
		const double StopTime = FPlatformTime::Seconds() + 0.050;
		Looping.Write(StopTime, 1.30, false, {}, HarmonixMetasound::EMusicPlayerTransportState::Stopping);
		Tick();
		UTEST_EQUAL("The source stops", Source->GetSourceState(), Harmonix::ESourceState::Stopped);
		UTEST_EQUAL("The lagging clock plays on", LaggingClock->GetState(), EMusicClockState::Running);
		UTEST_TRUE("Still with a position", LaggingClock->TryGetCurrentSongPos().IsSet());

		FPlatformProcess::Sleep(0.20f);
		Tick();
		UTEST_EQUAL("It stops once it reaches the stop", LaggingClock->GetState(), EMusicClockState::Stopped);
		UTEST_FALSE("And has no position", LaggingClock->TryGetCurrentSongPos().IsSet());
		return true;
	}

	// =========================================================================
	// A lagging clock still in a pause the source has left is paused, holding its position, not stopped.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMusicClockLaggingPauseTest,
		"Harmonix.Metasound.MusicClock.UMusicClock.LaggingClockPausesAtItsOwnTime",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMusicClockLaggingPauseTest::RunTest(const FString&)
	{
		using HarmonixMetasound::EMusicPlayerTransportState;
		IConsoleVariable* AnchoredCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"));
		UTEST_NOT_NULL("Anchored time CVar exists", AnchoredCVar);
		FScopedCVar<bool> AnchoredTime(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"), true);
		// A value set from the console outranks this one.
		UTEST_TRUE("Anchored time is on", AnchoredCVar->GetBool());

		FLoopingTestHistory Looping;
		UMetasoundMusicSource* Source = NewObject<UMetasoundMusicSource>(GetTransientPackage());
		FMetasoundMusicSourceTestAccess::SetClockHistory(*Source, Looping.History);

		UMusicClock* LaggingClock = NewObject<UMusicClock>(GetTransientPackage());
		LaggingClock->SetSource(TScriptInterface<IMusicSource>(Source));
		LaggingClock->SetOffsetMs(-100.f);

		auto Tick = [Source, LaggingClock]()
		{
			++GFrameCounter;
			Source->Update();
			LaggingClock->UpdateForGameFrame();
		};

		// Playing well before now, then a pause from 300ms to 700ms ahead of now, so the source has resumed.
		// The first Tick can run up to 400ms late and still be short of the pause.
		const double Start = FPlatformTime::Seconds();
		Looping.Write(Start - 0.300, 1.00, true, {});
		Looping.Write(Start - 0.290, 1.01, false, {});
		Looping.Write(Start + 0.300, 1.60, false, {}, EMusicPlayerTransportState::Paused);
		Looping.Write(Start + 0.700, 1.60, false, {}, EMusicPlayerTransportState::Continuing);
		Tick();
		UTEST_EQUAL("The source runs", Source->GetSourceState(), Harmonix::ESourceState::Running);
		UTEST_EQUAL("The lagging clock is still playing", LaggingClock->GetState(), EMusicClockState::Running);

		// The lagging lookup lands in the pause, and stays short of the resume unless the Tick runs 350ms late.
		FPlatformProcess::Sleep(0.45f);
		Tick();
		UTEST_EQUAL("It pauses where the source paused", LaggingClock->GetState(), EMusicClockState::Paused);
		UTEST_TRUE("And keeps its position", LaggingClock->TryGetCurrentSongPos().IsSet());
		return true;
	}

	// =========================================================================
	// Continuing advances like Playing, so a source reading it keeps running.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundMusicSourceContinuingTest,
		"Harmonix.Metasound.MusicClock.UMetasoundMusicSource.ContinuingIsRunning",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundMusicSourceContinuingTest::RunTest(const FString&)
	{
		IConsoleVariable* AnchoredCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"));
		UTEST_NOT_NULL("Anchored time CVar exists", AnchoredCVar);
		FScopedCVar<bool> AnchoredTime(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"), true);
		// A value set from the console outranks this one.
		UTEST_TRUE("Anchored time is on", AnchoredCVar->GetBool());

		FLoopingTestHistory Looping;
		UMetasoundMusicSource* Source = NewObject<UMetasoundMusicSource>(GetTransientPackage());
		FMetasoundMusicSourceTestAccess::SetClockHistory(*Source, Looping.History);

		const double Now = FPlatformTime::Seconds();
		Looping.Write(Now - 0.010, 1.00, true, {}, HarmonixMetasound::EMusicPlayerTransportState::Continuing);
		Source->Update();
		UTEST_EQUAL("Continuing runs", Source->GetSourceState(), Harmonix::ESourceState::Running);
		UTEST_TRUE("With a position", Source->TryGetCurrentSongPos().IsSet());
		return true;
	}

	// =========================================================================
	// A new loop region the position is already past is not a loop: passes compare only under one region.
	// =========================================================================
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundMusicSourceLoopRegionChangeTest,
		"Harmonix.Metasound.MusicClock.UMetasoundMusicSource.NewLoopRegionIsNotALoop",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundMusicSourceLoopRegionChangeTest::RunTest(const FString&)
	{
		IConsoleVariable* AnchoredCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"));
		UTEST_NOT_NULL("Anchored time CVar exists", AnchoredCVar);
		FScopedCVar<bool> AnchoredTime(TEXT("au.MusicClockComponent.UseAnchoredAudioTime"), true);
		// A value set from the console outranks this one.
		UTEST_TRUE("Anchored time is on", AnchoredCVar->GetBool());

		FLoopingTestHistory Looping;
		UMetasoundMusicSource* Source = NewObject<UMetasoundMusicSource>(GetTransientPackage());
		FMetasoundMusicSourceTestAccess::SetClockHistory(*Source, Looping.History);

		Looping.AnchorAt(3.50);
		Source->Update();
		UTEST_FALSE("Inside the loop, no loop", Source->LoopedThisFrame());

		// Loop 1s to 2s now, which 3.5 is well past.
		const int32 OneSecondTicks = FMath::RoundToInt32(Looping.Maps->MsToTick(1000.0f));
		Looping.History->UpdateMaps(Looping.Maps, OneSecondTicks, OneSecondTicks);
		Source->Update();
		UTEST_FALSE("A new loop region is not a loop", Source->LoopedThisFrame());
		return true;
	}
}

#endif
