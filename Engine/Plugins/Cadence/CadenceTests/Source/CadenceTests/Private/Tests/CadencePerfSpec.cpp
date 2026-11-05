// Copyright Epic Games, Inc. All Rights Reserved.
// Cadence.Perf: headless CPU and memory ladders over the state cache, the game-thread resim and the input, logged as CADENCEPERF records for run_perf.sh and compare_perf.py.

#include "CadenceMemoryTracker.h"
#include "CadencePerfCounters.h"
#include "CadencePerfSources.h"
#include "CadenceTestPawn.h"
#include "CadenceTestWorlds.h"

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerController.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformMisc.h"
#include "InputActionValue.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace UE::Cadence::Tests::Private::PerfSpec
{
	/** Frames per measured window, windows per scenario and warm-up frames; CADENCE_PERF_FRAMES, CADENCE_PERF_REPEATS and CADENCE_PERF_WARMUP in the environment override them. */
	struct FBudget
	{
		int32 Frames = 600;
		int32 Repeats = 3;
		int32 Warmup = 120;

		static FBudget Get()
		{
			FBudget Budget;
			auto ReadEnv = [](const TCHAR* Name, int32& InOut)
			{
				const FString Value = FPlatformMisc::GetEnvironmentVariable(Name);
				if (!Value.IsEmpty() && FCString::Atoi(*Value) > 0)
				{
					InOut = FCString::Atoi(*Value);
				}
			};
			ReadEnv(TEXT("CADENCE_PERF_FRAMES"), Budget.Frames);
			ReadEnv(TEXT("CADENCE_PERF_REPEATS"), Budget.Repeats);
			ReadEnv(TEXT("CADENCE_PERF_WARMUP"), Budget.Warmup);
			return Budget;
		}
	};

	enum class ESide : uint8
	{
		Server,
		Client,
		Observer,
		Count
	};

	static const TCHAR* SideName(ESide Side)
	{
		switch (Side)
		{
		case ESide::Server: return TEXT("server");
		case ESide::Client: return TEXT("client");
		case ESide::Observer: return TEXT("observer");
		default: return TEXT("unknown");
		}
	}

	/** The two frame models each ladder runs under: Fixed Tick with fixed frame times, Variable Tick with independent variable frame times. */
	struct FRunMode
	{
		ECadenceMode CadenceMode;
		FFrameTimes::EMode FrameMode;
		const TCHAR* Name;
	};

	static TConstArrayView<FRunMode> RunModes()
	{
		static const FRunMode Modes[] =
		{
			{ ECadenceMode::FixedTick, FFrameTimes::EMode::Fixed, TEXT("Fixed") },
			{ ECadenceMode::VariableTick, FFrameTimes::EMode::VariableIndependent, TEXT("Variable") },
			{ ECadenceMode::VariableTick, FFrameTimes::EMode::VariableFast, TEXT("VariableFast") },
		};
		return Modes;
	}

	static double Percentile(TArray<float>& Sorted, double Fraction)
	{
		if (Sorted.IsEmpty())
		{
			return 0.0;
		}
		const int32 Index = FMath::Clamp(FMath::RoundToInt32(Fraction * (Sorted.Num() - 1)), 0, Sorted.Num() - 1);
		return Sorted[Index];
	}

	static double MedianOf(TArray<double> Values)
	{
		if (Values.IsEmpty())
		{
			return 0.0;
		}
		Values.Sort();
		return Values[Values.Num() / 2];
	}

	/** Per side and phase, the milliseconds of every measured frame, summarised per window and reduced across windows by the median. */
	class FMeter
	{
	public:
		static constexpr int32 NumPhases = static_cast<int32>(EPerfPhase::Count);
		static constexpr int32 NumSides = static_cast<int32>(ESide::Count);

		void BeginWindow(TConstArrayView<const UCadenceSubsystem*> Cadences)
		{
			FWindow& Window = Windows.AddDefaulted_GetRef();
			for (int32 Side = 0; Side < NumSides; ++Side)
			{
				const UCadenceSubsystem* Cadence = Cadences.IsValidIndex(Side) ? Cadences[Side] : nullptr;
				Window.Sides[Side].bPresent = Cadence != nullptr;
				if (Cadence != nullptr)
				{
					Window.Sides[Side].Start = ReadTotals(*Cadence);
				}
			}
		}

		void Sample(TConstArrayView<const UCadenceSubsystem*> Cadences)
		{
			FWindow& Window = Windows.Last();
			++Window.Frames;
			for (int32 Side = 0; Side < NumSides; ++Side)
			{
				const UCadenceSubsystem* Cadence = Cadences.IsValidIndex(Side) ? Cadences[Side] : nullptr;
				if (Cadence == nullptr)
				{
					continue;
				}
				FSideWindow& SideWindow = Window.Sides[Side];
				const FCadencePerfCounters& Counters = Cadence->GetPerfCounters();
				for (int32 Phase = 0; Phase < NumPhases; ++Phase)
				{
					SideWindow.Ms[Phase].Add(static_cast<float>(FCadencePerfCounters::CyclesToMilliseconds(Counters.Frame[Phase].Cycles)));
					SideWindow.Calls[Phase] += Counters.Frame[Phase].Calls;
				}
				const UCadenceSubsystem::FCadenceDriverStats& Stats = Cadence->GetDriverStats();
				if (Stats.GameThreadResims > 0 || Stats.PhysicsResims > 0)
				{
					SideWindow.Spans.Add(static_cast<float>(Stats.LastResimSpanFrames));
				}
			}
		}

		void EndWindow(TConstArrayView<const UCadenceSubsystem*> Cadences)
		{
			FWindow& Window = Windows.Last();
			for (int32 Side = 0; Side < NumSides; ++Side)
			{
				const UCadenceSubsystem* Cadence = Cadences.IsValidIndex(Side) ? Cadences[Side] : nullptr;
				if (Cadence != nullptr)
				{
					Window.Sides[Side].End = ReadTotals(*Cadence);
				}
			}
		}

		/** One CADENCEPERF line per side and phase that ran, and one per resim count; every value is the median over the windows of the window's own statistic. */
		void Report(FAutomationTestBase& Test, const FString& Prefix) const
		{
			for (int32 Side = 0; Side < NumSides; ++Side)
			{
				if (Windows.IsEmpty() || !Windows[0].Sides[Side].bPresent)
				{
					continue;
				}
				const FString SidePrefix = FString::Printf(TEXT("%s|side=%s"), *Prefix, SideName(static_cast<ESide>(Side)));
				for (int32 Phase = 0; Phase < NumPhases; ++Phase)
				{
					TArray<double> Means;
					TArray<double> Medians;
					TArray<double> P95s;
					TArray<double> Maxes;
					TArray<double> Calls;
					uint64 TotalCalls = 0;
					for (const FWindow& Window : Windows)
					{
						const FSideWindow& SideWindow = Window.Sides[Side];
						TArray<float> Sorted = SideWindow.Ms[Phase];
						Sorted.Sort();
						double Sum = 0.0;
						for (const float Ms : Sorted)
						{
							Sum += Ms;
						}
						const int32 Frames = FMath::Max(1, Window.Frames);
						Means.Add(Sum / Frames);
						Medians.Add(Percentile(Sorted, 0.5));
						P95s.Add(Percentile(Sorted, 0.95));
						Maxes.Add(Sorted.IsEmpty() ? 0.0 : Sorted.Last());
						Calls.Add(static_cast<double>(SideWindow.Calls[Phase]) / Frames);
						TotalCalls += SideWindow.Calls[Phase];
					}
					if (TotalCalls == 0)
					{
						continue;
					}
					Test.AddInfo(FString::Printf(TEXT("CADENCEPERF|%s|phase=%s|mean=%.5f|median=%.5f|p95=%.5f|max=%.5f|calls=%.3f|frames=%d|repeats=%d"),
						*SidePrefix, PerfPhaseName(static_cast<EPerfPhase>(Phase)), MedianOf(Means), MedianOf(Medians), MedianOf(P95s), MedianOf(Maxes), MedianOf(Calls),
						Windows[0].Frames, Windows.Num()));
				}

				TArray<double> GTResims;
				TArray<double> HeadResims;
				TArray<double> ReplayFrames;
				TArray<double> PhysicsResims;
				TArray<double> SpanMeans;
				TArray<double> SpanMaxes;
				for (const FWindow& Window : Windows)
				{
					const FSideWindow& SideWindow = Window.Sides[Side];
					GTResims.Add(static_cast<double>(SideWindow.End.GTResims - SideWindow.Start.GTResims));
					HeadResims.Add(static_cast<double>(SideWindow.End.HeadResims - SideWindow.Start.HeadResims));
					ReplayFrames.Add(static_cast<double>(SideWindow.End.ReplayFrames - SideWindow.Start.ReplayFrames));
					PhysicsResims.Add(static_cast<double>(SideWindow.End.PhysicsResims - SideWindow.Start.PhysicsResims));
					double SpanSum = 0.0;
					double SpanMax = 0.0;
					for (const float Span : SideWindow.Spans)
					{
						SpanSum += Span;
						SpanMax = FMath::Max(SpanMax, static_cast<double>(Span));
					}
					SpanMeans.Add(SideWindow.Spans.IsEmpty() ? 0.0 : SpanSum / SideWindow.Spans.Num());
					SpanMaxes.Add(SpanMax);
				}
				Test.AddInfo(FString::Printf(TEXT("CADENCEPERF|%s|stat=GTResims|value=%.1f"), *SidePrefix, MedianOf(GTResims)));
				Test.AddInfo(FString::Printf(TEXT("CADENCEPERF|%s|stat=HeadResims|value=%.1f"), *SidePrefix, MedianOf(HeadResims)));
				Test.AddInfo(FString::Printf(TEXT("CADENCEPERF|%s|stat=ReplayFrames|value=%.1f"), *SidePrefix, MedianOf(ReplayFrames)));
				Test.AddInfo(FString::Printf(TEXT("CADENCEPERF|%s|stat=PhysicsResims|value=%.1f"), *SidePrefix, MedianOf(PhysicsResims)));
				Test.AddInfo(FString::Printf(TEXT("CADENCEPERF|%s|stat=ResimSpanMean|value=%.2f"), *SidePrefix, MedianOf(SpanMeans)));
				Test.AddInfo(FString::Printf(TEXT("CADENCEPERF|%s|stat=ResimSpanMax|value=%.1f"), *SidePrefix, MedianOf(SpanMaxes)));
			}
		}

	private:
		struct FTotals
		{
			uint64 GTResims = 0;
			uint64 HeadResims = 0;
			uint64 ReplayFrames = 0;
			uint64 PhysicsResims = 0;
		};

		struct FSideWindow
		{
			bool bPresent = false;
			TArray<float> Ms[NumPhases];
			uint64 Calls[NumPhases] = {};
			TArray<float> Spans;
			FTotals Start;
			FTotals End;
		};

		struct FWindow
		{
			FSideWindow Sides[NumSides];
			int32 Frames = 0;
		};

		static FTotals ReadTotals(const UCadenceSubsystem& Cadence)
		{
			const UCadenceSubsystem::FCadenceDriverStats& Stats = Cadence.GetDriverStats();
			FTotals Totals;
			Totals.GTResims = Stats.TotalGameThreadResims;
			Totals.HeadResims = Stats.TotalHeadGameThreadResims;
			Totals.ReplayFrames = Stats.TotalGTReplayFrames;
			Totals.PhysicsResims = Stats.TotalPhysicsResims;
			return Totals;
		}

		TArray<FWindow> Windows;
	};
}

/** CPU per phase and bytes per structure under synthetic load, one CADENCEPERF line each; nothing is judged here, compare_perf.py judges two runs against each other. */
BEGIN_DEFINE_SPEC(FCadencePerfSpec, "Cadence.Perf", EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)
	UE::Cadence::Tests::FFixture Fixture;
	UE::Cadence::Tests::FPerfSourceSet Sources;
	UE::Cadence::Tests::FPerfInputFeeder Feeder;
	UE::Cadence::Tests::Private::PerfSpec::FMeter Meter;
	UE::Cadence::Tests::Private::PerfSpec::FBudget Budget;
	FString Prefix;
	/** The server's replicated state stamp after each tick, newest last, so a feed can name the stamp of D ticks ago. */
	TArray<int64> ServerStamps;
	UEnhancedInputLocalPlayerSubsystem* ClientInput = nullptr;
	FVector2D Stick = FVector2D::ZeroVector;

	/** Worlds under Mode, Cadence engaged on every side; with a test pawn possessed and enrolled on both sides when asked. False with an error when it cannot. */
	bool SetUpWorlds(const UE::Cadence::Tests::Private::PerfSpec::FRunMode& Mode, bool bObserver, bool bTestPawn);
	void BeginScenario(const TCHAR* Spec, const TCHAR* Scenario, const UE::Cadence::Tests::Private::PerfSpec::FRunMode& Mode, const FString& Axis);
	const UCadenceSubsystem* CadenceOf(const UE::Net::FTestWorldInstance::FContext& Context) const;
	void GatherCadences(TArray<const UCadenceSubsystem*>& OutCadences) const;
	/** One fixture tick: PreTick before it, the server stamp recorded after it, PostTick after that, then the sample when measuring. */
	void TickOnce(TFunctionRef<void()> PreTick, TFunctionRef<void()> PostTick, bool bMeasure);
	/** The warm-up, then the measured windows, then the CPU and memory records. */
	void RunWindows(TFunctionRef<void(int32 TickIndex)> PreTick, TFunctionRef<void(int32 TickIndex)> PostTick);
	int64 StampAgo(int32 Ticks) const;
	void ReportMemory();
END_DEFINE_SPEC(FCadencePerfSpec)

bool FCadencePerfSpec::SetUpWorlds(const UE::Cadence::Tests::Private::PerfSpec::FRunMode& Mode, bool bObserver, bool bTestPawn)
{
	using namespace UE::Cadence::Tests;
	ServerStamps.Reset();
	Stick = FVector2D::ZeroVector;
	ClientInput = nullptr;
	Fixture.LagFrames = 3;
	Fixture.FrameTimes.Reset(Mode.FrameMode);

	FFixtureOptions Options;
	Options.CadenceMode = Mode.CadenceMode;
	Options.bConnectObserver = bObserver;
	if (bTestPawn)
	{
		FCadenceTestPawnParams Params;
		Params.bPushOpaque = true;
		ACadenceTestPawn::NextParams = Params;
		Options.GameModeName = TEXT("/Script/CadenceTests.CadenceTestGameMode");
	}
	if (!Fixture.SetUp(*this, Options))
	{
		return false;
	}
	if (!Fixture.TickUntilEngaged(300))
	{
		AddError(TEXT("Cadence did not engage on every side within 300 ticks"));
		return false;
	}
	if (bTestPawn)
	{
		TWeakObjectPtr<ACadenceTestPawn> ServerPawn;
		TWeakObjectPtr<ACadenceTestPawn> ClientPawn;
		const bool bPawns = Fixture.TickUntil([this, &ServerPawn, &ClientPawn]()
		{
			const APlayerController* ServerPC = Fixture.TestWorld->GetServerPlayerControllerOfClient(Fixture.ClientId);
			ACadenceTestPawn* Server = ServerPC ? Cast<ACadenceTestPawn>(ServerPC->GetPawn()) : nullptr;
			ACadenceTestPawn* Client = Server ? Fixture.TestWorld->FindReplicatedObjectOnClient(Server, Fixture.ClientId) : nullptr;
			ServerPawn = Server;
			ClientPawn = Client;
			return Server != nullptr && Client != nullptr && Server->IsEnrolled() && Client->IsEnrolled();
		}, 300);
		if (!bPawns)
		{
			AddError(TEXT("No enrolled test pawn on both sides within 300 ticks"));
			return false;
		}
		ClientInput = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Fixture.ClientContext.World->GetFirstLocalPlayerFromController());
		if (ClientInput == nullptr)
		{
			AddError(TEXT("The client has no Enhanced Input local player subsystem"));
			return false;
		}
	}
	return true;
}

void FCadencePerfSpec::BeginScenario(const TCHAR* Spec, const TCHAR* Scenario, const UE::Cadence::Tests::Private::PerfSpec::FRunMode& Mode, const FString& Axis)
{
	Budget = UE::Cadence::Tests::Private::PerfSpec::FBudget::Get();
	Meter = UE::Cadence::Tests::Private::PerfSpec::FMeter();
	Prefix = FString::Printf(TEXT("spec=%s|scenario=%s|mode=%s|axis=%s"), Spec, Scenario, Mode.Name, *Axis);
}

const UCadenceSubsystem* FCadencePerfSpec::CadenceOf(const UE::Net::FTestWorldInstance::FContext& Context) const
{
	return UCadenceSubsystem::GetActiveFor(Context.World);
}

void FCadencePerfSpec::GatherCadences(TArray<const UCadenceSubsystem*>& OutCadences) const
{
	OutCadences.Reset();
	OutCadences.Add(CadenceOf(Fixture.ServerContext));
	OutCadences.Add(CadenceOf(Fixture.ClientContext));
	OutCadences.Add(Fixture.ObserverId != INDEX_NONE ? CadenceOf(Fixture.ObserverContext) : nullptr);
}

void FCadencePerfSpec::TickOnce(TFunctionRef<void()> PreTick, TFunctionRef<void()> PostTick, bool bMeasure)
{
	PreTick();
	Fixture.Tick(1);
	if (const UCadenceSubsystem* ServerCadence = CadenceOf(Fixture.ServerContext))
	{
		ServerStamps.Add(ServerCadence->GetReplicatedStateFrame(nullptr));
		if (ServerStamps.Num() > 1024)
		{
			ServerStamps.RemoveAt(0, ServerStamps.Num() - 1024, EAllowShrinking::No);
		}
	}
	PostTick();
	if (bMeasure)
	{
		TArray<const UCadenceSubsystem*> Cadences;
		GatherCadences(Cadences);
		Meter.Sample(Cadences);
	}
}

void FCadencePerfSpec::RunWindows(TFunctionRef<void(int32 TickIndex)> PreTick, TFunctionRef<void(int32 TickIndex)> PostTick)
{
	int32 TickIndex = 0;
	for (int32 Index = 0; Index < Budget.Warmup; ++Index, ++TickIndex)
	{
		TickOnce([&]() { PreTick(TickIndex); }, [&]() { PostTick(TickIndex); }, false);
	}
	TArray<const UCadenceSubsystem*> Cadences;
	for (int32 Repeat = 0; Repeat < Budget.Repeats; ++Repeat)
	{
		GatherCadences(Cadences);
		Meter.BeginWindow(Cadences);
		for (int32 Index = 0; Index < Budget.Frames; ++Index, ++TickIndex)
		{
			TickOnce([&]() { PreTick(TickIndex); }, [&]() { PostTick(TickIndex); }, true);
		}
		GatherCadences(Cadences);
		Meter.EndWindow(Cadences);
	}
	Meter.Report(*this, Prefix);
	ReportMemory();
}

int64 FCadencePerfSpec::StampAgo(int32 Ticks) const
{
	const int32 Index = ServerStamps.Num() - 1 - Ticks;
	return ServerStamps.IsValidIndex(Index) ? ServerStamps[Index] : 0;
}

void FCadencePerfSpec::ReportMemory()
{
	using namespace UE::Cadence;
	using namespace UE::Cadence::Tests::Private::PerfSpec;
	TArray<const UCadenceSubsystem*> Cadences;
	GatherCadences(Cadences);
	for (int32 Side = 0; Side < Cadences.Num(); ++Side)
	{
		if (Cadences[Side] == nullptr)
		{
			continue;
		}
		FCadenceMemoryFootprint Footprint;
		Cadences[Side]->GetMemoryFootprint(Footprint);
		for (const FCadenceMemoryFootprint::FEntry& Entry : Footprint.Entries)
		{
			AddInfo(FString::Printf(TEXT("CADENCEPERF|%s|side=%s|mem=%s|bytes=%llu|count=%llu"), *Prefix, SideName(static_cast<ESide>(Side)), *Entry.Name.ToString(),
				static_cast<unsigned long long>(Entry.Bytes), static_cast<unsigned long long>(Entry.Count)));
		}
		AddInfo(FString::Printf(TEXT("CADENCEPERF|%s|side=%s|mem=Total|bytes=%llu|count=%d"), *Prefix, SideName(static_cast<ESide>(Side)),
			static_cast<unsigned long long>(Footprint.TotalBytes()), Footprint.Entries.Num()));
	}
#if ENABLE_LOW_LEVEL_MEM_TRACKER
	if (FLowLevelMemTracker::IsEnabled())
	{
		const int64 LLMBytes = FLowLevelMemTracker::Get().GetTagAmountForTracker(ELLMTracker::Default, LLM_TAG_NAME(Cadence), ELLMTagSet::None);
		AddInfo(FString::Printf(TEXT("CADENCEPERF|%s|side=process|mem=LLM.Cadence|bytes=%lld|count=0"), *Prefix, static_cast<long long>(LLMBytes)));
	}
#endif
}

void FCadencePerfSpec::Define()
{
	using namespace UE::Cadence::Tests;
	using namespace UE::Cadence::Tests::Private::PerfSpec;

	AfterEach([this]()
	{
		Sources.Destroy();
		Feeder.Destroy();
		ClientInput = nullptr;
		Fixture.TearDown();
	});

	for (const FRunMode& Mode : RunModes())
	{
		Describe(Mode.Name, [this, &Mode]()
		{
			Describe("StateCache", [this, &Mode]()
			{
				for (const int32 NumSources : { 1, 10, 100, 1000 })
				{
					for (const bool bMoving : { false, true })
					{
						const TCHAR* Scenario = bMoving ? TEXT("Moving") : TEXT("Idle");
						It(*FString::Printf(TEXT("%s sources, N=%d: a matching server state for every source every tick"), Scenario, NumSources), [this, &Mode, NumSources, bMoving, Scenario]()
						{
							BeginScenario(TEXT("StateCache"), Scenario, Mode, FString::Printf(TEXT("N:%d"), NumSources));
							if (!SetUpWorlds(Mode, /*bObserver*/ false, /*bTestPawn*/ false))
							{
								return;
							}
							/** The compare path alone: a matching state must not replay under the variable frame's resim-always rule. */
							Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.ResimAlways"), 0);
							if (!Sources.Create(Fixture.ClientContext.World, NumSources, bMoving ? 30.0 : 0.0))
							{
								AddError(TEXT("Could not create the tracked sources on the client"));
								return;
							}
							const int32 Lag = static_cast<int32>(Fixture.LagFrames);
							RunWindows([](int32) {}, [this, Lag](int32) { Sources.FeedServerState(StampAgo(Lag), 0.0); });
						});
					}
				}
			});

			Describe("Resim", [this, &Mode]()
			{
				for (const int32 Depth : { 8, 16, 32, 64, 128 })
				{
					for (const int32 NumSources : { 1, 10, 100 })
					{
						It(*FString::Printf(TEXT("depth %d ticks, N=%d: a diverged server state for every source every 8 ticks"), Depth, NumSources), [this, &Mode, Depth, NumSources]()
						{
							BeginScenario(TEXT("Resim"), TEXT("Diverged"), Mode, FString::Printf(TEXT("D:%d,N:%d"), Depth, NumSources));
							if (!SetUpWorlds(Mode, /*bObserver*/ false, /*bTestPawn*/ false))
							{
								return;
							}
							if (!Sources.Create(Fixture.ClientContext.World, NumSources, 30.0))
							{
								AddError(TEXT("Could not create the tracked sources on the client"));
								return;
							}
							/** A rung past the history depth asks for replays the rings cannot hold: the cache's age-out warnings are its answer, not a failure of the spec. */
							const UCadenceSubsystem* ClientCadence = Fixture.ClientContext.World->GetSubsystem<UCadenceSubsystem>();
							if (ClientCadence != nullptr && Depth >= ClientCadence->GetHistoryBudget().StepRecords)
							{
								AddExpectedMessage(TEXT("older than lf="), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, false);
							}
							RunWindows([](int32) {}, [this, Depth](int32 TickIndex)
							{
								if (TickIndex % 8 == 0)
								{
									Sources.FeedServerState(StampAgo(Depth), 10.0);
								}
							});
						});
					}
				}
			});

			Describe("Input", [this, &Mode]()
			{
				for (const int32 Lag : { 0, 4, 12 })
				{
					It(*FString::Printf(TEXT("one player's stick pulses through the server to an observer at lag %d"), Lag), [this, &Mode, Lag]()
					{
						BeginScenario(TEXT("Input"), TEXT("Pulses"), Mode, FString::Printf(TEXT("Lag:%d"), Lag));
						if (!SetUpWorlds(Mode, /*bObserver*/ true, /*bTestPawn*/ true))
						{
							return;
						}
						Fixture.LagFrames = static_cast<uint32>(Lag);
						/** A lag rung whose round trip nears the history depth can age a correction out of the fixed tick's step records: the cache's warning is the ladder's answer, not a failure. */
						AddExpectedMessage(TEXT("older than lf="), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, false);
						RunWindows([this](int32 TickIndex)
						{
							/** Held 20 frames, released 10: every press and release edge plus a held level. */
							Stick = (TickIndex % 30 < 20) ? FVector2D(1.0, 0.0) : FVector2D::ZeroVector;
							if (ClientInput != nullptr && !Stick.IsNearlyZero())
							{
								ClientInput->InjectInputForAction(ACadenceTestPawn::GetMoveAction(), FInputActionValue(Stick), TArray<UInputModifier*>(), TArray<UInputTrigger*>());
							}
						}, [](int32) {});
					});
				}

				for (const int32 NumPlayers : { 1, 16, 64 })
				{
					for (const int32 NumActions : { 1, 4 })
					{
						It(*FString::Printf(TEXT("the server ingests %d synthetic players with %d actions every frame"), NumPlayers, NumActions), [this, &Mode, NumPlayers, NumActions]()
						{
							BeginScenario(TEXT("Input"), TEXT("ServerIngest"), Mode, FString::Printf(TEXT("P:%d,A:%d"), NumPlayers, NumActions));
							if (!SetUpWorlds(Mode, /*bObserver*/ false, /*bTestPawn*/ false))
							{
								return;
							}
							if (!Feeder.Create(Fixture.ServerContext.World, NumPlayers, NumActions))
							{
								AddError(TEXT("Could not create the synthetic input feeder on the server"));
								return;
							}
							/** Ingested after the tick, inside the frame the sample reads, for the server's next frame to apply. */
							RunWindows([](int32) {}, [this](int32) { Feeder.IngestFrame(); });
						});
					}
				}
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
