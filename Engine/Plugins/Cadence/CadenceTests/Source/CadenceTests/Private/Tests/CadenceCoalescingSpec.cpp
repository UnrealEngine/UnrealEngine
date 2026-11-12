// Copyright Epic Games, Inc. All Rights Reserved.
// Cadence.Tests.Coalescing: a resim forced to coalesce integrates the same motion as one that resims frame by frame, never steps across a var payload, folds nothing inside the
// frame budget and everything past it under the time cap, waits a frame when it cannot fit, and does nothing when off.

#include "CadencePerfSources.h"
#include "CadenceTestWorlds.h"

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace UE::Cadence::Tests::Private::CoalescingSpec
{
	/** What one run gathers: N moving synthetic sources on the client fed a matching server transform every FeedInterval ticks from Depth ticks back, each at its slot's own instant; with bOpaque a var payload lands at that slot too and an older transform lands eight ticks before it, so the resim runs across the payload. */
	struct FRunResult
	{
		TArray<double> FinalX;
		uint64 CoalescedFrames = 0;
		uint64 ReplayFrames = 0;
		uint64 Resims = 0;
		int32 LargestGroup = 0;
		/** Var payload landing frames the resim across them left stale: a group stepped over a boundary. */
		int32 StaleBoundaries = 0;
		int32 Boundaries = 0;
		/** The cache's own count of captures a group marked stale though a state or a timeout correction had landed in them. */
		uint64 BoundaryCapturesMarkedStale = 0;
		/** The largest group of the run in recorded seconds, the frames folded because of the frame budget, the resims that waited for it, and the steps of the last resim that folded anything (a plain frame is 1). */
		double LargestGroupSeconds = 0.0;
		uint64 CoalescedByBudgetFrames = 0;
		uint64 DeferredForBudget = 0;
		/** Resims that waited for a spent predicts budget, resims that stopped short of the head for it, and steps that recorded a drop in the breaker's bucket. */
		uint64 DeferredForPredicts = 0;
		uint64 StoppedForPredicts = 0;
		uint64 RecordedDrops = 0;
		TArray<int32> LastGroups;
		double StepSeconds = 0.0;
		/** The deepest resim of the run in frames, and the groups that ended at a landed state. */
		int32 DeepestResim = 0;
		uint64 CutAtBoundary = 0;
		uint64 CutAtLandingWindow = 0;
	};

	/** A stand-in for the predicts circuit breaker: a per-tick budget, a bucket, and a charge every resim step appears to make. The drive reads it twice before the steps and every step reads it before and after, so the charge lands on the even reads past the second: what a step's after-read shows spent. */
	struct FFakeBreaker
	{
		double BudgetSeconds = 0.0;
		double ChargePerStepSeconds = 0.0;
		double Level = 0.0;
		double Capacity = 10.0;
		double Spent = 0.0;
		int32 Reads = 0;

		void NewTick()
		{
			Spent = 0.0;
			Reads = 0;
		}

		bool Read(UE::Cadence::FCadencePredictsBudgetState& Out)
		{
			++Reads;
			if (Reads > 2 && Reads % 2 == 0)
			{
				Spent += ChargePerStepSeconds;
			}
			Out.BudgetSeconds = BudgetSeconds;
			Out.RemainingSeconds = FMath::Max(BudgetSeconds - Spent, 0.0);
			Out.Level = Level;
			Out.Capacity = Capacity;
			Out.bAbortedThisFrame = Spent > BudgetSeconds;
			Out.bTripped = false;
			return true;
		}
	};
}

/** The coalesced resim against the frame-by-frame one on linear motion, where the summed dt must integrate to the same place: a group that dropped a frame or stepped one twice shows as a position difference; a group across a var payload shows as a stale capture at the payload's frame. */
BEGIN_DEFINE_SPEC(FCadenceCoalescingSpec, "Cadence.Tests.Coalescing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;
	UE::Cadence::Tests::FPerfSourceSet Sources;
	TArray<int64> ServerStamps;
	/** A test's own cvars, applied after the run's standard ones (the forced budget among them). */
	TFunction<void(UE::Cadence::Tests::FScopedCVars&)> ConfigureCVars;
	/** Called before every fixture tick of a run: a test's per-tick housekeeping, the stand-in breaker's new tick among it. */
	TFunction<void()> BeforeTick;
	/** The stand-in for the predicts circuit breaker a test installs with UseFakeBreaker; Finish removes it. */
	UE::Cadence::Tests::Private::CoalescingSpec::FFakeBreaker Fake;

	void UseFakeBreaker(double BudgetSeconds, double ChargePerStepSeconds, double Level = 0.0)
	{
		Fake = UE::Cadence::Tests::Private::CoalescingSpec::FFakeBreaker();
		Fake.BudgetSeconds = BudgetSeconds;
		Fake.ChargePerStepSeconds = ChargePerStepSeconds;
		Fake.Level = Level;
		UCadenceSubsystem::SetPredictsBudgetReaderForTests([this](const UWorld* World, UE::Cadence::FCadencePredictsBudgetState& Out) { return World == Fixture.ClientContext.World && Fake.Read(Out); });
		BeforeTick = [this]() { Fake.NewTick(); };
	}

	int64 StampAgo(int32 Ticks) const
	{
		const int32 Index = ServerStamps.Num() - 1 - Ticks;
		return ServerStamps.IsValidIndex(Index) ? ServerStamps[Index] : 0;
	}

	bool Run(UE::Cadence::Tests::FFrameTimes::EMode Mode, bool bCoalesce, bool bOpaque, int32 NumSources, int32 Depth, int32 FeedInterval, int32 Ticks, UE::Cadence::Tests::Private::CoalescingSpec::FRunResult& OutResult)
	{
		using namespace UE::Cadence::Tests;
		ServerStamps.Reset();
		Fixture.LagFrames = 3;
		Fixture.FrameTimes.Reset(Mode);
		FFixtureOptions Options;
		Options.CadenceMode = ECadenceMode::VariableTick;
		if (!Fixture.SetUp(*this, Options) || !Fixture.TickUntilEngaged(300))
		{
			AddError(TEXT("Cadence did not engage on both sides within 300 ticks"));
			return false;
		}
		/** The resim steps by the recorded world delta, as the forward tick did: with the physics clock, the client's dilation would make the resim re-derive every frame a little differently from the forward pass, and a capture a group stepped over would feed that difference back as server state. */
		Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.StepWithPhysicsClock"), 0);
		/** Matching server states resim rather than skip, so the two runs resim the same frames and the server states restore what the prediction already holds. */
		Fixture.CVars.SetString(TEXT("cadence.Resim.SkipWithinCm"), TEXT("0"));
		/** Every resim past the accurate head coalesces as far as the time cap allows, or none does; a test's own settings come after. */
		/** Two accurate head frames and groups that end at a landed state, the shape the tests judge (the defaults are one and folding over). */
		Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.AccurateHeadFrames"), 2);
		Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.FoldOverLandedStates"), 0);
		/** The landing window off: the shape tests judge the time cap and the budgets alone; the window's own case turns it on. */
		Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.LandingWindowGroupFrames"), 0);
		Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.Enable"), bCoalesce ? 1 : 0);
		Fixture.CVars.SetString(TEXT("cadence.Resim.Coalescing.BudgetMultiplier"), TEXT("0.000001"));
		/** Three physics steps of recorded time per group, the cap the shape tests judge against. */
		Fixture.CVars.SetString(TEXT("cadence.Resim.Coalescing.MaxStepMs"), *FString::Printf(TEXT("%.3f"), 3.0 * UCadenceSubsystem::GetPhysicsStepSeconds(Fixture.ClientContext.World) * 1000.0));
		/** The budget decides here, whatever a coalesced test pass (CADENCE_COALESCE_PASS) set on the fixture. */
		Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.ForceGroupFrames"), 0);
		if (ConfigureCVars)
		{
			ConfigureCVars(Fixture.CVars);
		}
		OutResult.StepSeconds = UCadenceSubsystem::GetPhysicsStepSeconds(Fixture.ClientContext.World);
		if (!Sources.Create(Fixture.ClientContext.World, NumSources, 30.0, bOpaque))
		{
			AddError(TEXT("Could not create the tracked sources on the client"));
			return false;
		}
		const UCadenceSubsystem* ClientCadence = Fixture.ClientContext.World->GetSubsystem<UCadenceSubsystem>();
		const UCadenceSubsystem* ServerCadence = Fixture.ServerContext.World->GetSubsystem<UCadenceSubsystem>();
		const UCadenceStateCacheSubsystem* Cache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
		if (ClientCadence == nullptr || ServerCadence == nullptr || Cache == nullptr)
		{
			AddError(TEXT("No Cadence subsystem and state cache on both sides"));
			return false;
		}
		const uint64 CoalescedBefore = ClientCadence->GetDriverStats().TotalCoalescedFrames;
		const uint64 CoalescedByBudgetBefore = ClientCadence->GetDriverStats().TotalCoalescedByBudgetFrames;
		const uint64 DeferredForBudgetBefore = ClientCadence->GetDriverStats().TotalResimDeferredForBudget;
		const uint64 DeferredForPredictsBefore = ClientCadence->GetDriverStats().TotalResimDeferredForPredicts;
		const uint64 StoppedForPredictsBefore = ClientCadence->GetDriverStats().TotalResimStoppedForPredicts;
		const uint64 RecordedDropsBefore = ClientCadence->GetDriverStats().TotalResimRecordedDrops;
		const uint64 ResimFramesBefore = ClientCadence->GetDriverStats().TotalGTReplayFrames;
		const uint64 ResimsBefore = ClientCadence->GetDriverStats().TotalGameThreadResims;
		const uint64 BoundaryStaleBefore = Cache->GetCounters().NumBoundaryCapturesMarkedStale;
		const uint64 CutAtBoundaryBefore = ClientCadence->GetDriverStats().TotalGroupsCutAtBoundary;
		const uint64 CutAtWindowBefore = ClientCadence->GetDriverStats().TotalGroupsCutAtLandingWindow;
		uint64 LastBoundaryFrame = TNumericLimits<uint64>::Max();
		bool bLastBoundaryStaleBefore = false;
		for (int32 Tick = 0; Tick < Ticks; ++Tick)
		{
			if (BeforeTick)
			{
				BeforeTick();
			}
			Fixture.Tick(1);
			ServerStamps.Add(ServerCadence->GetReplicatedStateFrame(nullptr));
			/** The resim from the older transform ran across the payload's capture this tick: it may not have marked it stale (a mark left by an earlier resim, before the payload landed, is not this one's). */
			if (LastBoundaryFrame != TNumericLimits<uint64>::Max())
			{
				++OutResult.Boundaries;
				OutResult.StaleBoundaries += (!bLastBoundaryStaleBefore && Cache->IsCaptureStale(LastBoundaryFrame)) ? 1 : 0;
				LastBoundaryFrame = TNumericLimits<uint64>::Max();
			}
			if (Tick % FeedInterval == 0)
			{
				const int64 Stamp = StampAgo(Depth);
				uint64 LocalFrame = 0;
				if (bOpaque && Cache->MapServerFrameToLocal(Stamp, LocalFrame))
				{
					LastBoundaryFrame = Cache->SnapToCaptureFrame(LocalFrame);
					bLastBoundaryStaleBefore = Cache->IsCaptureStale(LastBoundaryFrame);
				}
				Sources.FeedServerState(Stamp, 0.0, /*bAtSlotInstant*/ true);
				if (bOpaque)
				{
					if (Sources.FeedServerOpaque(Stamp) == 0)
					{
						LastBoundaryFrame = TNumericLimits<uint64>::Max();
					}
					Sources.FeedServerState(StampAgo(Depth + FeedInterval), 0.0, /*bAtSlotInstant*/ true);
				}
			}
			OutResult.LargestGroup = FMath::Max(OutResult.LargestGroup, ClientCadence->GetDriverStats().LastCoalesceMultiplier);
			OutResult.DeepestResim = FMath::Max(OutResult.DeepestResim, ClientCadence->GetDriverStats().LastResimSpanFrames);
			OutResult.LargestGroupSeconds = FMath::Max(OutResult.LargestGroupSeconds, ClientCadence->GetDriverStats().LastCoalesceStepSeconds);
			if (ClientCadence->GetDriverStats().LastCoalesceMultiplier > 1)
			{
				OutResult.LastGroups = TArray<int32>(ClientCadence->GetDriverStats().LastResimGroupFrames);
			}
		}
		OutResult.CoalescedFrames = ClientCadence->GetDriverStats().TotalCoalescedFrames - CoalescedBefore;
		OutResult.CoalescedByBudgetFrames = ClientCadence->GetDriverStats().TotalCoalescedByBudgetFrames - CoalescedByBudgetBefore;
		OutResult.DeferredForBudget = ClientCadence->GetDriverStats().TotalResimDeferredForBudget - DeferredForBudgetBefore;
		OutResult.DeferredForPredicts = ClientCadence->GetDriverStats().TotalResimDeferredForPredicts - DeferredForPredictsBefore;
		OutResult.StoppedForPredicts = ClientCadence->GetDriverStats().TotalResimStoppedForPredicts - StoppedForPredictsBefore;
		OutResult.RecordedDrops = ClientCadence->GetDriverStats().TotalResimRecordedDrops - RecordedDropsBefore;
		OutResult.ReplayFrames = ClientCadence->GetDriverStats().TotalGTReplayFrames - ResimFramesBefore;
		OutResult.Resims = ClientCadence->GetDriverStats().TotalGameThreadResims - ResimsBefore;
		OutResult.BoundaryCapturesMarkedStale = Cache->GetCounters().NumBoundaryCapturesMarkedStale - BoundaryStaleBefore;
		OutResult.CutAtBoundary = ClientCadence->GetDriverStats().TotalGroupsCutAtBoundary - CutAtBoundaryBefore;
		OutResult.CutAtLandingWindow = ClientCadence->GetDriverStats().TotalGroupsCutAtLandingWindow - CutAtWindowBefore;
		Sources.ReadLocations(OutResult.FinalX);
		return true;
	}

	void Finish()
	{
		Sources.Destroy();
		Fixture.TearDown();
		ConfigureCVars = nullptr;
		BeforeTick = nullptr;
		UCadenceSubsystem::SetPredictsBudgetReaderForTests(nullptr);
	}

	static double LargestDifference(const TArray<double>& A, const TArray<double>& B)
	{
		double MaxDiff = 0.0;
		for (int32 Index = 0; Index < A.Num() && Index < B.Num(); ++Index)
		{
			MaxDiff = FMath::Max(MaxDiff, FMath::Abs(A[Index] - B[Index]));
		}
		return MaxDiff;
	}
END_DEFINE_SPEC(FCadenceCoalescingSpec)

void FCadenceCoalescingSpec::Define()
{
	using namespace UE::Cadence::Tests;
	using namespace UE::Cadence::Tests::Private::CoalescingSpec;

	AfterEach([this]()
	{
		Finish();
	});

	for (const FFrameTimes::EMode Mode : { FFrameTimes::EMode::VariableIndependent, FFrameTimes::EMode::VariableFast })
	{
		const FString Suffix = FString::Printf(TEXT(" (%s)"), FFrameTimes::Name(Mode));
		It(*(TEXT("a forced coalesced resim integrates the same motion as the frame-by-frame resim") + Suffix), [this, Mode]()
		{
			FRunResult Coalesced;
			if (!Run(Mode, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Coalesced))
			{
				return;
			}
			Finish();
			FRunResult Plain;
			if (!Run(Mode, /*bCoalesce*/ false, /*bOpaque*/ false, 10, 16, 8, 300, Plain))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the forced resims coalesced frames (%llu of %llu resimulated, %llu resims)"), static_cast<unsigned long long>(Coalesced.CoalescedFrames), static_cast<unsigned long long>(Coalesced.ReplayFrames), static_cast<unsigned long long>(Coalesced.Resims)), Coalesced.CoalescedFrames > 0);
			TestTrue(FString::Printf(TEXT("the coalesced run resimulated fewer frames (%llu) than the plain one (%llu)"), static_cast<unsigned long long>(Coalesced.ReplayFrames), static_cast<unsigned long long>(Plain.ReplayFrames)), Coalesced.ReplayFrames < Plain.ReplayFrames);
			TestTrue(FString::Printf(TEXT("no group held more than three physics steps of recorded time (%.4f s of %.4f, largest %d frames)"), Coalesced.LargestGroupSeconds, 3.0 * Coalesced.StepSeconds, Coalesced.LargestGroup), Coalesced.LargestGroupSeconds <= 3.0 * Coalesced.StepSeconds + 1e-6);
			TestEqual(TEXT("the plain run coalesced nothing"), static_cast<int64>(Plain.CoalescedFrames), static_cast<int64>(0));
			TestEqual(TEXT("both runs kept every source"), Coalesced.FinalX.Num(), Plain.FinalX.Num());
			double MaxDiff = 0.0;
			for (int32 Index = 0; Index < Coalesced.FinalX.Num() && Index < Plain.FinalX.Num(); ++Index)
			{
				MaxDiff = FMath::Max(MaxDiff, FMath::Abs(Coalesced.FinalX[Index] - Plain.FinalX[Index]));
			}
			/** Linear motion at 30 cm/s with server states that agree, at their slots' own instants: a frame dropped or doubled is 0.3 cm and more; the float rounding of positions near 10 m, summed over different groups, stays under 0.1 cm. */
			TestTrue(FString::Printf(TEXT("the coalesced run ends where the plain one does (largest difference %.4f cm)"), MaxDiff), MaxDiff < 0.1);
			TestEqual(TEXT("no group stepped across a landed transform"), static_cast<int64>(Coalesced.BoundaryCapturesMarkedStale), static_cast<int64>(0));
		});

		It(*(TEXT("a forced coalesced resim never steps across a var payload") + Suffix), [this, Mode]()
		{
			FRunResult Coalesced;
			if (!Run(Mode, /*bCoalesce*/ true, /*bOpaque*/ true, 10, 16, 8, 300, Coalesced))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the forced resims coalesced frames (%llu of %llu resimulated)"), static_cast<unsigned long long>(Coalesced.CoalescedFrames), static_cast<unsigned long long>(Coalesced.ReplayFrames)), Coalesced.CoalescedFrames > 0);
			TestTrue(FString::Printf(TEXT("var payloads landed (%d)"), Coalesced.Boundaries), Coalesced.Boundaries > 0);
			TestEqual(FString::Printf(TEXT("the resims across the var payloads recaptured their captures, never stepped over them (%d of %d marked stale)"), Coalesced.StaleBoundaries, Coalesced.Boundaries), Coalesced.StaleBoundaries, 0);
			/** The cache's counter sees every mark, including one on a capture that was stale before the payload landed, which the transition above cannot. */
			TestEqual(TEXT("no group stepped across a landed payload or transform"), static_cast<int64>(Coalesced.BoundaryCapturesMarkedStale), static_cast<int64>(0));
		});
	}

	It(TEXT("with cadence.Resim.Coalescing.FoldOverLandedStates 1 a forced coalesced resim folds over var payloads and the sources still end where the plain run's do (variable tick independent)"), [this]()
	{
		ConfigureCVars = [](FScopedCVars& CVars)
		{
			CVars.SetInt(TEXT("cadence.Resim.Coalescing.FoldOverLandedStates"), 1);
		};
		FRunResult Folded;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ true, 10, 16, 8, 300, Folded))
		{
			return;
		}
		Finish();
		FRunResult Plain;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ false, /*bOpaque*/ true, 10, 16, 8, 300, Plain))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("var payloads landed (%d)"), Folded.Boundaries), Folded.Boundaries > 0);
		TestTrue(FString::Printf(TEXT("groups folded over landed payloads (%llu captures marked stale with a landing in them)"), static_cast<unsigned long long>(Folded.BoundaryCapturesMarkedStale)), Folded.BoundaryCapturesMarkedStale > 0);
		TestTrue(FString::Printf(TEXT("the resims folded frames (%llu)"), static_cast<unsigned long long>(Folded.CoalescedFrames)), Folded.CoalescedFrames > 0);
		const double MaxDiff = LargestDifference(Folded.FinalX, Plain.FinalX);
		TestTrue(FString::Printf(TEXT("the sources end where the plain run's do (largest difference %.4f cm)"), MaxDiff), MaxDiff < 0.1);
	});

	It(TEXT("with cadence.Resim.Coalescing.FoldOverLandedStates 1, no time cap and no accurate head the landing window keeps the groups small, so payloads landing every tick are judged against fresh captures and the resim depth stays at the plain run's (variable tick independent)"), [this]()
	{
		ConfigureCVars = [](FScopedCVars& CVars)
		{
			CVars.SetInt(TEXT("cadence.Resim.Coalescing.FoldOverLandedStates"), 1);
			CVars.SetInt(TEXT("cadence.Resim.Coalescing.AccurateHeadFrames"), 0);
			CVars.SetString(TEXT("cadence.Resim.Coalescing.MaxStepMs"), TEXT("0"));
			CVars.SetInt(TEXT("cadence.Resim.Coalescing.LandingWindowGroupFrames"), 2);
		};
		FRunResult Folded;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ true, 10, 16, 1, 300, Folded))
		{
			return;
		}
		Finish();
		FRunResult Plain;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ false, /*bOpaque*/ true, 10, 16, 1, 300, Plain))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("var payloads landed (%d)"), Folded.Boundaries), Folded.Boundaries > 0);
		TestTrue(FString::Printf(TEXT("the resims folded frames (%llu)"), static_cast<unsigned long long>(Folded.CoalescedFrames)), Folded.CoalescedFrames > 0);
		TestTrue(FString::Printf(TEXT("the landing window kept groups small (%llu cuts)"), static_cast<unsigned long long>(Folded.CutAtLandingWindow)), Folded.CutAtLandingWindow > 0);
		/** Without the window every landing fell in the one group's stale captures and rewound to its start, the depth growing a frame a frame until the ring aged it out. */
		TestTrue(FString::Printf(TEXT("the deepest coalesced resim spanned %d frames, the plain run's %d"), Folded.DeepestResim, Plain.DeepestResim), Folded.DeepestResim <= Plain.DeepestResim + 2);
		const double MaxDiff = LargestDifference(Folded.FinalX, Plain.FinalX);
		/** The landed states a group folds over are not restored, so between fresh captures the client's own integration stands where the plain run restored and aligned every landing: a sub-frame of motion apart, not a frame. */
		TestTrue(FString::Printf(TEXT("the sources end near where the plain run's do (largest difference %.4f cm)"), MaxDiff), MaxDiff < 1.0);
	});

	It(TEXT("with cadence.Resim.Coalescing.AccurateHeadFrames 0 the first step of a forced coalesced resim is already a group, sized from the running average (variable tick independent)"), [this]()
	{
		ConfigureCVars = [](FScopedCVars& CVars)
		{
			CVars.SetInt(TEXT("cadence.Resim.Coalescing.AccurateHeadFrames"), 0);
		};
		FRunResult Headless;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Headless))
		{
			return;
		}
		Finish();
		FRunResult Plain;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ false, /*bOpaque*/ false, 10, 16, 8, 300, Plain))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("a resim coalesced (steps of the last one that did: %d)"), Headless.LastGroups.Num()), Headless.LastGroups.Num() >= 1);
		if (Headless.LastGroups.Num() >= 1)
		{
			TestTrue(FString::Printf(TEXT("the first step folded frames (%d)"), Headless.LastGroups[0]), Headless.LastGroups[0] > 1);
		}
		const double MaxDiff = LargestDifference(Headless.FinalX, Plain.FinalX);
		TestTrue(FString::Printf(TEXT("the sources end where the plain run's do (largest difference %.4f cm)"), MaxDiff), MaxDiff < 0.1);
	});

	It(TEXT("a forced coalesced resim runs its accurate head frame by frame and folds the rest under the time cap (variable tick independent)"), [this]()
	{
		FRunResult Coalesced;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Coalesced))
		{
			return;
		}
		FString Shape;
		int32 Largest = 0;
		for (const int32 Group : Coalesced.LastGroups)
		{
			Shape += FString::Printf(TEXT("%d "), Group);
			Largest = FMath::Max(Largest, Group);
		}
		TestTrue(FString::Printf(TEXT("a resim coalesced (steps of the last one that did: %s)"), *Shape), Coalesced.LastGroups.Num() >= 3);
		if (Coalesced.LastGroups.Num() >= 3)
		{
			/** cadence.Resim.Coalescing.AccurateHeadFrames, 2 by default: the first two steps are plain frames, the second one's cost sizes the first group. */
			TestEqual(TEXT("the first frame resimulated alone"), Coalesced.LastGroups[0], 1);
			TestEqual(TEXT("the second frame resimulated alone"), Coalesced.LastGroups[1], 1);
			TestTrue(FString::Printf(TEXT("a later step folded frames (largest %d)"), Largest), Largest > 1);
		}
		TestTrue(FString::Printf(TEXT("no group held more than three physics steps of recorded time (%.4f s of %.4f)"), Coalesced.LargestGroupSeconds, 3.0 * Coalesced.StepSeconds), Coalesced.LargestGroupSeconds <= 3.0 * Coalesced.StepSeconds + 1e-6);
	});

	It(TEXT("a resim inside the frame budget folds nothing and one past it folds because of the budget (variable tick independent)"), [this]()
	{
		/** A budget no resim reaches: the frame's own multiplier is turned back to 1 so only the frame budget decides. */
		ConfigureCVars = [](FScopedCVars& CVars)
		{
			CVars.SetString(TEXT("cadence.Resim.Coalescing.BudgetMultiplier"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.FrameBudgetPhysicsSteps"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.FrameBudgetMs"), TEXT("100000"));
		};
		FRunResult Roomy;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Roomy))
		{
			return;
		}
		Finish();
		/** No room at all, and no waiting: every step past the accurate head folds what the time cap allows, because of the budget. */
		ConfigureCVars = [](FScopedCVars& CVars)
		{
			CVars.SetString(TEXT("cadence.Resim.Coalescing.BudgetMultiplier"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.FrameBudgetPhysicsSteps"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.FrameBudgetMs"), TEXT("0.001"));
			CVars.SetString(TEXT("cadence.Perf.BudgetReserveMs"), TEXT("0"));
			CVars.SetString(TEXT("cadence.Perf.ResimFloorMs"), TEXT("0"));
			CVars.SetString(TEXT("cadence.Perf.MaxBudgetDeferFrames"), TEXT("0"));
		};
		FRunResult Tight;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Tight))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("inside the budget the resims ran (%llu) and folded nothing (%llu frames)"), static_cast<unsigned long long>(Roomy.Resims), static_cast<unsigned long long>(Roomy.CoalescedFrames)), Roomy.Resims > 0 && Roomy.CoalescedFrames == 0);
		TestTrue(FString::Printf(TEXT("past the budget the resims ran (%llu) and folded frames because of it (%llu of %llu folded)"), static_cast<unsigned long long>(Tight.Resims), static_cast<unsigned long long>(Tight.CoalescedByBudgetFrames), static_cast<unsigned long long>(Tight.CoalescedFrames)), Tight.Resims > 0 && Tight.CoalescedByBudgetFrames > 0 && Tight.CoalescedByBudgetFrames == Tight.CoalescedFrames);
		TestEqual(TEXT("no resim waited for the budget with no waits allowed"), static_cast<int64>(Tight.DeferredForBudget), static_cast<int64>(0));
		const double MaxDiff = LargestDifference(Roomy.FinalX, Tight.FinalX);
		TestTrue(FString::Printf(TEXT("the sources end where the roomy run's do (largest difference %.4f cm)"), MaxDiff), MaxDiff < 0.1);
	});

	It(TEXT("a resim that cannot fit the frame budget waits a frame and a later frame serves it (variable tick independent)"), [this]()
	{
		ConfigureCVars = [](FScopedCVars& CVars)
		{
			CVars.SetString(TEXT("cadence.Resim.Coalescing.BudgetMultiplier"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.FrameBudgetPhysicsSteps"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.FrameBudgetMs"), TEXT("0.001"));
			CVars.SetString(TEXT("cadence.Perf.BudgetReserveMs"), TEXT("0"));
			CVars.SetString(TEXT("cadence.Perf.ResimFloorMs"), TEXT("0"));
			CVars.SetString(TEXT("cadence.Perf.MaxBudgetDeferFrames"), TEXT("2"));
		};
		FRunResult Waiting;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Waiting))
		{
			return;
		}
		Finish();
		FRunResult Plain;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ false, /*bOpaque*/ false, 10, 16, 8, 300, Plain))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("resims waited for the budget (%llu waits)"), static_cast<unsigned long long>(Waiting.DeferredForBudget)), Waiting.DeferredForBudget > 0);
		TestTrue(FString::Printf(TEXT("the waits were served within two frames (%llu resims ran, %llu waits)"), static_cast<unsigned long long>(Waiting.Resims), static_cast<unsigned long long>(Waiting.DeferredForBudget)), Waiting.Resims > 0 && Waiting.DeferredForBudget <= 2 * Waiting.Resims);
		const double MaxDiff = LargestDifference(Waiting.FinalX, Plain.FinalX);
		/** A wait re-queues the divergence at its object's newest server state: nothing is lost, the sources end where the plain run's do. */
		TestTrue(FString::Printf(TEXT("the sources end where the plain run's do (largest difference %.4f cm)"), MaxDiff), MaxDiff < 0.1);
	});

	/** The predicts budget, against a stand-in breaker (UseFakeBreaker): the fixture has no frame budget and the runs turn the frame's own multiplier back to 1, so the breaker's remainder alone sizes the groups; a step is charged a millisecond, and the fixture's resims run about 26 frames. */
	auto NoReserve = [](FScopedCVars& CVars)
	{
		CVars.SetString(TEXT("cadence.Resim.Coalescing.BudgetMultiplier"), TEXT("1"));
		CVars.SetString(TEXT("cadence.Perf.BudgetReserveMs"), TEXT("0"));
		CVars.SetInt(TEXT("cadence.Perf.PredictsBudgetStops"), 1);
	};
	/** Half a millisecond kept back, so a plan that spends the allowance to the last step still leaves the breaker something. */
	auto HalfReserve = [](FScopedCVars& CVars)
	{
		CVars.SetString(TEXT("cadence.Resim.Coalescing.BudgetMultiplier"), TEXT("1"));
		CVars.SetString(TEXT("cadence.Perf.BudgetReserveMs"), TEXT("0.5"));
		CVars.SetInt(TEXT("cadence.Perf.PredictsBudgetStops"), 1);
	};

	It(TEXT("a resim inside the predicts budget folds nothing and one past it folds because of the budget (variable tick independent)"), [this, HalfReserve]()
	{
		ConfigureCVars = HalfReserve;
		UseFakeBreaker(/*BudgetSeconds*/ 100.0, /*ChargePerStepSeconds*/ 0.001);
		FRunResult Roomy;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Roomy))
		{
			return;
		}
		Finish();
		/** 16 ms for a resim of about 26 frames at a millisecond a step: the accurate head's two steps, then groups sized to fit the 13.5 ms left after the reserve, under the three-step cap. */
		ConfigureCVars = HalfReserve;
		UseFakeBreaker(0.016, 0.001);
		FRunResult Tight;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Tight))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("inside the budget the resims ran (%llu) and folded nothing (%llu frames)"), static_cast<unsigned long long>(Roomy.Resims), static_cast<unsigned long long>(Roomy.CoalescedFrames)), Roomy.Resims > 0 && Roomy.CoalescedFrames == 0);
		TestTrue(FString::Printf(TEXT("past the budget the resims ran (%llu) and folded frames because of it (%llu of %llu folded)"), static_cast<unsigned long long>(Tight.Resims), static_cast<unsigned long long>(Tight.CoalescedByBudgetFrames), static_cast<unsigned long long>(Tight.CoalescedFrames)), Tight.Resims > 0 && Tight.CoalescedByBudgetFrames > 0);
		TestEqual(TEXT("no resim stopped short of the head"), static_cast<int64>(Tight.StoppedForPredicts), static_cast<int64>(0));
		TestEqual(TEXT("no resim waited"), static_cast<int64>(Tight.DeferredForPredicts + Tight.DeferredForBudget), static_cast<int64>(0));
		TestEqual(TEXT("no step recorded a drop"), static_cast<int64>(Tight.RecordedDrops), static_cast<int64>(0));
		const double MaxDiff = LargestDifference(Roomy.FinalX, Tight.FinalX);
		TestTrue(FString::Printf(TEXT("the sources end where the roomy run's do (largest difference %.4f cm)"), MaxDiff), MaxDiff < 0.1);
	});

	It(TEXT("a predicts budget spent before the drive defers the resim without counting it against the deferral cap (variable tick independent)"), [this, NoReserve]()
	{
		ConfigureCVars = NoReserve;
		UseFakeBreaker(0.0, 0.001);
		FRunResult Spent;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Spent))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("the resims waited for the predicts budget (%llu waits)"), static_cast<unsigned long long>(Spent.DeferredForPredicts)), Spent.DeferredForPredicts > 0);
		TestEqual(TEXT("no resim ran into the spent budget"), static_cast<int64>(Spent.Resims), static_cast<int64>(0));
		TestEqual(TEXT("the waits did not count against cadence.Perf.MaxBudgetDeferFrames"), static_cast<int64>(Spent.DeferredForBudget), static_cast<int64>(0));
	});

	It(TEXT("a predicts budget that runs out inside a resim stops it, keeps the head's prediction and leaves the rest to a later tick (variable tick independent)"), [this, NoReserve]()
	{
		/** 3.5 ms at a millisecond a step: the head's two steps and one group, then no step that could pay; stops never capped here. */
		ConfigureCVars = [NoReserve](FScopedCVars& CVars)
		{
			NoReserve(CVars);
			CVars.SetInt(TEXT("cadence.Perf.MaxBudgetDeferFrames"), 1000);
		};
		UseFakeBreaker(0.0035, 0.001);
		FRunResult Stopped;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Stopped))
		{
			return;
		}
		Finish();
		FRunResult Plain;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ false, /*bOpaque*/ false, 10, 16, 8, 300, Plain))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("resims stopped short of the head for the budget (%llu of %llu)"), static_cast<unsigned long long>(Stopped.StoppedForPredicts), static_cast<unsigned long long>(Stopped.Resims)), Stopped.Resims > 0 && Stopped.StoppedForPredicts > 0);
		TestEqual(TEXT("no step recorded a drop: a step that could not pay never ran"), static_cast<int64>(Stopped.RecordedDrops), static_cast<int64>(0));
		const double MaxDiff = LargestDifference(Stopped.FinalX, Plain.FinalX);
		TestTrue(FString::Printf(TEXT("the sources end where the plain run's do (largest difference %.4f cm)"), MaxDiff), MaxDiff < 0.1);
	});

	It(TEXT("past cadence.Perf.MaxBudgetDeferFrames stops in a row the resim runs through and the drop it records is the breaker's (variable tick independent)"), [this, NoReserve]()
	{
		/** The same 3.5 ms, two stops allowed: the third resim runs into the budget, records a drop and stops there. */
		ConfigureCVars = [NoReserve](FScopedCVars& CVars)
		{
			NoReserve(CVars);
			CVars.SetInt(TEXT("cadence.Perf.MaxBudgetDeferFrames"), 2);
		};
		UseFakeBreaker(0.0035, 0.001);
		FRunResult Capped;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Capped))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("resims stopped for the budget (%llu of %llu)"), static_cast<unsigned long long>(Capped.StoppedForPredicts), static_cast<unsigned long long>(Capped.Resims)), Capped.StoppedForPredicts > 0);
		TestTrue(FString::Printf(TEXT("past the cap a resim ran into the budget and recorded a drop (%llu)"), static_cast<unsigned long long>(Capped.RecordedDrops)), Capped.RecordedDrops > 0);
		TestTrue(FString::Printf(TEXT("at most two stops per drop (%llu stops, %llu drops)"), static_cast<unsigned long long>(Capped.StoppedForPredicts), static_cast<unsigned long long>(Capped.RecordedDrops)), Capped.StoppedForPredicts <= 2 * (Capped.RecordedDrops + 1));
	});

	It(TEXT("without the stops (cadence.Perf.PredictsBudgetStops 0) a budget that runs out inside a resim lets it run on to the head and records the drop (variable tick independent)"), [this]()
	{
		/** The same 3.5 ms at a millisecond a step, the default: no stop, no wait, every resim reaches the head and the step that crossed the budget recorded a drop. */
		ConfigureCVars = [](FScopedCVars& CVars)
		{
			CVars.SetString(TEXT("cadence.Resim.Coalescing.BudgetMultiplier"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.BudgetReserveMs"), TEXT("0"));
			CVars.SetInt(TEXT("cadence.Perf.PredictsBudgetStops"), 0);
		};
		UseFakeBreaker(0.0035, 0.001);
		FRunResult RanOn;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, RanOn))
		{
			return;
		}
		Finish();
		FRunResult Plain;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ false, /*bOpaque*/ false, 10, 16, 8, 300, Plain))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("the resims ran (%llu)"), static_cast<unsigned long long>(RanOn.Resims)), RanOn.Resims > 0);
		TestEqual(TEXT("no resim stopped short of the head"), static_cast<int64>(RanOn.StoppedForPredicts), static_cast<int64>(0));
		TestEqual(TEXT("no resim waited for the predicts budget"), static_cast<int64>(RanOn.DeferredForPredicts), static_cast<int64>(0));
		TestTrue(FString::Printf(TEXT("the steps that crossed the budget recorded drops (%llu)"), static_cast<unsigned long long>(RanOn.RecordedDrops)), RanOn.RecordedDrops > 0);
		TestTrue(FString::Printf(TEXT("the budget still folded frames (%llu)"), static_cast<unsigned long long>(RanOn.CoalescedByBudgetFrames)), RanOn.CoalescedByBudgetFrames > 0);
		const double MaxDiff = LargestDifference(RanOn.FinalX, Plain.FinalX);
		TestTrue(FString::Printf(TEXT("the sources end where the plain run's do (largest difference %.4f cm)"), MaxDiff), MaxDiff < 0.1);
	});

	It(TEXT("the breaker's bucket shrinks the predicts allowance by cadence.Resim.Coalescing.PressureWeight (variable tick independent)"), [this]()
	{
		/** No time cap, so the groups show the allowance alone: 8.5 ms with an empty bucket, half of it with the bucket half full, all of it again at weight 0. */
		auto NoCap = [](FScopedCVars& CVars)
		{
			CVars.SetString(TEXT("cadence.Resim.Coalescing.BudgetMultiplier"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.BudgetReserveMs"), TEXT("0"));
			CVars.SetString(TEXT("cadence.Resim.Coalescing.MaxStepMs"), TEXT("0"));
			CVars.SetInt(TEXT("cadence.Perf.PredictsBudgetStops"), 1);
		};
		ConfigureCVars = NoCap;
		UseFakeBreaker(0.0085, 0.001, /*Level*/ 0.0);
		FRunResult Empty;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Empty))
		{
			return;
		}
		Finish();
		ConfigureCVars = NoCap;
		UseFakeBreaker(0.0085, 0.001, /*Level*/ 5.0);
		FRunResult HalfFull;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, HalfFull))
		{
			return;
		}
		Finish();
		ConfigureCVars = [NoCap](FScopedCVars& CVars)
		{
			NoCap(CVars);
			CVars.SetString(TEXT("cadence.Resim.Coalescing.PressureWeight"), TEXT("0"));
		};
		UseFakeBreaker(0.0085, 0.001, /*Level*/ 5.0);
		FRunResult Weightless;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Weightless))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("an empty bucket folded frames because of the budget (%llu)"), static_cast<unsigned long long>(Empty.CoalescedByBudgetFrames)), Empty.CoalescedByBudgetFrames > 0);
		TestTrue(FString::Printf(TEXT("a half-full bucket folded more (%llu against %llu)"), static_cast<unsigned long long>(HalfFull.CoalescedByBudgetFrames), static_cast<unsigned long long>(Empty.CoalescedByBudgetFrames)), HalfFull.CoalescedByBudgetFrames > Empty.CoalescedByBudgetFrames);
		TestEqual(TEXT("at weight 0 the bucket changes nothing"), static_cast<int64>(Weightless.CoalescedByBudgetFrames), static_cast<int64>(Empty.CoalescedByBudgetFrames));
		TestEqual(TEXT("no resim stopped: pressure shrinks the allowance, not the budget"), static_cast<int64>(HalfFull.StoppedForPredicts), static_cast<int64>(0));
	});

	It(TEXT("cadence.Perf.UsePredictsBudget 0 ignores the predicts budget (variable tick independent)"), [this]()
	{
		ConfigureCVars = [](FScopedCVars& CVars)
		{
			CVars.SetInt(TEXT("cadence.Perf.UsePredictsBudget"), 0);
		};
		UseFakeBreaker(0.0, 0.001);
		FRunResult Ignored;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, Ignored))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("the resims ran (%llu)"), static_cast<unsigned long long>(Ignored.Resims)), Ignored.Resims > 0);
		TestEqual(TEXT("none waited for the predicts budget"), static_cast<int64>(Ignored.DeferredForPredicts + Ignored.StoppedForPredicts), static_cast<int64>(0));
	});

	It(TEXT("the lowest of the frame budget and the predicts budget decides (variable tick independent)"), [this]()
	{
		/** A roomy frame budget with a tight predicts budget folds; a tight frame budget with a roomy predicts budget folds too. */
		ConfigureCVars = [](FScopedCVars& CVars)
		{
			CVars.SetString(TEXT("cadence.Resim.Coalescing.BudgetMultiplier"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.FrameBudgetPhysicsSteps"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.FrameBudgetMs"), TEXT("100000"));
			CVars.SetString(TEXT("cadence.Perf.BudgetReserveMs"), TEXT("0.5"));
		};
		UseFakeBreaker(0.016, 0.001);
		FRunResult TightPredicts;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, TightPredicts))
		{
			return;
		}
		Finish();
		ConfigureCVars = [](FScopedCVars& CVars)
		{
			CVars.SetString(TEXT("cadence.Resim.Coalescing.BudgetMultiplier"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.FrameBudgetPhysicsSteps"), TEXT("1"));
			CVars.SetString(TEXT("cadence.Perf.FrameBudgetMs"), TEXT("0.001"));
			CVars.SetString(TEXT("cadence.Perf.BudgetReserveMs"), TEXT("0"));
			CVars.SetString(TEXT("cadence.Perf.ResimFloorMs"), TEXT("0"));
			CVars.SetString(TEXT("cadence.Perf.MaxBudgetDeferFrames"), TEXT("0"));
		};
		UseFakeBreaker(100.0, 0.001);
		FRunResult TightFrame;
		if (!Run(FFrameTimes::EMode::VariableIndependent, /*bCoalesce*/ true, /*bOpaque*/ false, 10, 16, 8, 300, TightFrame))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("a tight predicts budget under a roomy frame budget folded frames (%llu)"), static_cast<unsigned long long>(TightPredicts.CoalescedByBudgetFrames)), TightPredicts.CoalescedByBudgetFrames > 0);
		TestTrue(FString::Printf(TEXT("a tight frame budget under a roomy predicts budget folded frames (%llu)"), static_cast<unsigned long long>(TightFrame.CoalescedByBudgetFrames)), TightFrame.CoalescedByBudgetFrames > 0);
	});
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
