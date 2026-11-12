// Copyright Epic Games, Inc. All Rights Reserved.
// Cadence.Tests.Coalescing.Input: an owner's stick that ramps and releases inside coalesced groups corrects no worse than under the
// frame-by-frame resim and ends where the server does: the server's input model over a group.

#include "CadenceProxyMeasures.h"
#include "CadenceTestPawn.h"
#include "CadenceTestWorlds.h"
#include "Cadence/CadenceReports.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "Misc/AutomationTest.h"
#include "Tests/NetTestHelpers.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

/** The owner drives a stick through ramps, holds and releases while every resim folds two or three recorded frames per step; the corrections it takes and where it ends are judged against the frame-by-frame resim and the server. */
BEGIN_DEFINE_SPEC(FCadenceCoalescedInputSpec, "Cadence.Tests.Coalescing.Input", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;
	UE::Cadence::Tests::Proxy::FProbe OwnerProbe;
	TWeakObjectPtr<ACadenceTestPawn> ServerPawn;
	TWeakObjectPtr<ACadenceTestPawn> OwnerPawn;
	UEnhancedInputLocalPlayerSubsystem* OwnerInput = nullptr;
	/** The stick the owner injects before every frame; zero injects nothing, which releases the action. */
	FVector2D OwnerStick = FVector2D::ZeroVector;
	/** With an observer: its pawn as the owner sees it, and the stick it injects. */
	TWeakObjectPtr<ACadenceTestPawn> ProxyPawn;
	UEnhancedInputLocalPlayerSubsystem* ObserverInput = nullptr;
	FVector2D ObserverStick = FVector2D::ZeroVector;

	struct FRunResult
	{
		double MaxCorrectionCm = 0.0;
		double SumCorrectionCm = 0.0;
		int32 NumCorrections = 0;
		uint64 Resims = 0;
		uint64 CoalescedFrames = 0;
		uint64 EdgeBoundaries = 0;
		double RestErrorCm = 0.0;
	};

	bool SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode, int32 ForceGroupFrames, bool bObserver = false, UE::Cadence::Tests::ECadenceMode CadenceMode = UE::Cadence::Tests::ECadenceMode::VariableTick);
	void Run(int32 NumFrames);
	bool Drive(UE::Cadence::Tests::FFrameTimes::EMode Mode, int32 ForceGroupFrames, FRunResult& Out);
	void Finish();
END_DEFINE_SPEC(FCadenceCoalescedInputSpec)

bool FCadenceCoalescedInputSpec::SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode, int32 ForceGroupFrames, bool bObserver, UE::Cadence::Tests::ECadenceMode CadenceMode)
{
	using namespace UE::Cadence::Tests;
	ACadenceTestPawn::NextParams = FCadenceTestPawnParams();
	OwnerStick = FVector2D::ZeroVector;
	ObserverStick = FVector2D::ZeroVector;
	Fixture.LagFrames = 3;
	Fixture.FrameTimes.Reset(Mode);
	FFixtureOptions Options;
	Options.GameModeName = TEXT("/Script/CadenceTests.CadenceTestGameMode");
	Options.CadenceMode = CadenceMode;
	Options.bConnectObserver = bObserver;
	if (!Fixture.SetUp(*this, Options))
	{
		return false;
	}
	Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);
	/** The forced group folds that many recorded frames into every resimulated step; 0 resims frame by frame. */
	Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.Enable"), ForceGroupFrames > 1 ? 1 : 0);
	Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.ForceGroupFrames"), ForceGroupFrames);
	/** Groups end at a landed state here: the rows judge the input-edge cuts against groups shaped by the landings (the default folds over them). */
	Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.FoldOverLandedStates"), 0);
	if (!Fixture.TickUntilEngaged(300))
	{
		AddError(TEXT("Cadence did not engage on the server and the owner within 300 ticks"));
		return false;
	}
	const bool bPawns = Fixture.TickUntil([this, bObserver]()
	{
		const APlayerController* ServerPC = Fixture.TestWorld->GetServerPlayerControllerOfClient(Fixture.ClientId);
		ACadenceTestPawn* Server = ServerPC ? Cast<ACadenceTestPawn>(ServerPC->GetPawn()) : nullptr;
		ServerPawn = Server;
		OwnerPawn = Server ? Fixture.TestWorld->FindReplicatedObjectOnClient(Server, Fixture.ClientId) : nullptr;
		bool bReady = ServerPawn.IsValid() && OwnerPawn.IsValid() && ServerPawn->IsEnrolled() && OwnerPawn->IsEnrolled();
		if (bObserver)
		{
			/** The observer's pawn as the owner sees it: the remote player whose input reaches the owner. */
			const APlayerController* ServerObserverPC = Fixture.TestWorld->GetServerPlayerControllerOfClient(static_cast<uint32>(Fixture.ObserverId));
			ACadenceTestPawn* ServerObserver = ServerObserverPC ? Cast<ACadenceTestPawn>(ServerObserverPC->GetPawn()) : nullptr;
			ProxyPawn = ServerObserver ? Fixture.TestWorld->FindReplicatedObjectOnClient(ServerObserver, Fixture.ClientId) : nullptr;
			bReady = bReady && ProxyPawn.IsValid() && ProxyPawn->IsEnrolled() && ProxyPawn->GetLocalRole() == ROLE_SimulatedProxy;
		}
		return bReady;
	}, 300);
	if (!bPawns)
	{
		AddError(TEXT("No enrolled test pawn on both sides within 300 ticks"));
		return false;
	}
	OwnerInput = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Fixture.ClientContext.World->GetFirstLocalPlayerFromController());
	ObserverInput = bObserver ? ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Fixture.ObserverContext.World->GetFirstLocalPlayerFromController()) : nullptr;
	if (OwnerInput == nullptr || (bObserver && ObserverInput == nullptr))
	{
		AddError(TEXT("A client has no Enhanced Input local player subsystem"));
		return false;
	}
	OwnerProbe.Start(Fixture.ClientContext.World);
	/** The first pushes land and the lead settles before anything is measured. */
	Fixture.Tick(30);
	OwnerProbe.Reset();
	return true;
}

void FCadenceCoalescedInputSpec::Run(int32 NumFrames)
{
	for (int32 Index = 0; Index < NumFrames; ++Index)
	{
		if (!OwnerStick.IsNearlyZero())
		{
			OwnerInput->InjectInputForAction(ACadenceTestPawn::GetMoveAction(), FInputActionValue(OwnerStick), TArray<UInputModifier*>(), TArray<UInputTrigger*>());
		}
		if (ObserverInput != nullptr && !ObserverStick.IsNearlyZero())
		{
			ObserverInput->InjectInputForAction(ACadenceTestPawn::GetMoveAction(), FInputActionValue(ObserverStick), TArray<UInputModifier*>(), TArray<UInputTrigger*>());
		}
		Fixture.Tick(1);
	}
}

bool FCadenceCoalescedInputSpec::Drive(UE::Cadence::Tests::FFrameTimes::EMode Mode, int32 ForceGroupFrames, FRunResult& Out)
{
	if (!SetUpWorlds(Mode, ForceGroupFrames))
	{
		return false;
	}
	const UCadenceSubsystem* ClientCadence = Fixture.ClientContext.World->GetSubsystem<UCadenceSubsystem>();
	if (ClientCadence == nullptr)
	{
		AddError(TEXT("No Cadence subsystem on the owner"));
		return false;
	}
	const UCadenceStateCacheSubsystem* Cache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
	const uint64 ResimsBefore = ClientCadence->GetDriverStats().TotalGameThreadResims;
	const uint64 CoalescedBefore = ClientCadence->GetDriverStats().TotalCoalescedFrames;
	const uint64 EdgesBefore = Cache != nullptr ? Cache->GetCounters().NumInputEdgeBoundaries : 0;

	/** Three cycles of a ramp, a full hold, a half hold and a release, each phase a few frames long so edges and level changes fall inside the groups. */
	for (int32 Cycle = 0; Cycle < 3; ++Cycle)
	{
		OwnerStick = FVector2D(0.3, 0.0);
		Run(5);
		OwnerStick = FVector2D(1.0, 0.0);
		Run(7);
		OwnerStick = FVector2D(0.5, 0.0);
		Run(4);
		OwnerStick = FVector2D(-0.4, 0.0);
		Run(3);
		OwnerStick = FVector2D::ZeroVector;
		Run(9);
	}
	/** Both sides come to rest before the rest error is read. */
	Run(40);

	for (const FCadenceCorrectionReport& Report : OwnerProbe.Corrections)
	{
		/** Positional corrections only: an opaque report carries no distance and would dilute the mean. */
		if (Report.Object != OwnerPawn.Get() || Report.bTimeoutCorrected || Report.bOpaque)
		{
			continue;
		}
		Out.MaxCorrectionCm = FMath::Max(Out.MaxCorrectionCm, Report.PosErrCm);
		Out.SumCorrectionCm += Report.PosErrCm;
		++Out.NumCorrections;
	}
	Out.Resims = ClientCadence->GetDriverStats().TotalGameThreadResims - ResimsBefore;
	Out.CoalescedFrames = ClientCadence->GetDriverStats().TotalCoalescedFrames - CoalescedBefore;
	Out.EdgeBoundaries = Cache != nullptr ? Cache->GetCounters().NumInputEdgeBoundaries - EdgesBefore : 0;
	Out.RestErrorCm = FVector::Dist(OwnerPawn->GetActorLocation(), ServerPawn->GetActorLocation());
	AddInfo(FString::Printf(TEXT("COALESCEINPUT|mode=%s|groups=%d|resims=%llu|coalesced=%llu|edges=%llu|corrections=%d|maxCorrection=%.3f|meanCorrection=%.3f|rest=%.3f"),
		UE::Cadence::Tests::FFrameTimes::Name(Mode), ForceGroupFrames, static_cast<unsigned long long>(Out.Resims), static_cast<unsigned long long>(Out.CoalescedFrames), static_cast<unsigned long long>(Out.EdgeBoundaries),
		Out.NumCorrections, Out.MaxCorrectionCm, Out.NumCorrections > 0 ? Out.SumCorrectionCm / Out.NumCorrections : 0.0, Out.RestErrorCm));
	return true;
}

void FCadenceCoalescedInputSpec::Finish()
{
	OwnerProbe.Stop();
	OwnerInput = nullptr;
	ObserverInput = nullptr;
	Fixture.TearDown();
}

void FCadenceCoalescedInputSpec::Define()
{
	using namespace UE::Cadence::Tests;

	AfterEach([this]()
	{
		Finish();
	});

	for (const FFrameTimes::EMode Mode : { FFrameTimes::EMode::VariableIndependent, FFrameTimes::EMode::VariableFast })
	{
		const FString Suffix = FString::Printf(TEXT(" (%s)"), FFrameTimes::Name(Mode));
		It(*(TEXT("a stick that ramps and releases inside coalesced groups corrects no worse than frame by frame and rests with the server") + Suffix), [this, Mode]()
		{
			FRunResult Plain;
			if (!Drive(Mode, 0, Plain))
			{
				return;
			}
			Finish();
			FRunResult Pairs;
			if (!Drive(Mode, 2, Pairs))
			{
				return;
			}
			Finish();
			FRunResult Triples;
			if (!Drive(Mode, 3, Triples))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the plain run resimulated (%llu) and folded nothing (%llu)"), static_cast<unsigned long long>(Plain.Resims), static_cast<unsigned long long>(Plain.CoalescedFrames)), Plain.Resims > 0 && Plain.CoalescedFrames == 0);
			TestTrue(FString::Printf(TEXT("the paired run folded frames (%llu over %llu resims)"), static_cast<unsigned long long>(Pairs.CoalescedFrames), static_cast<unsigned long long>(Pairs.Resims)), Pairs.CoalescedFrames > 0);
			TestTrue(FString::Printf(TEXT("the tripled run folded frames (%llu over %llu resims)"), static_cast<unsigned long long>(Triples.CoalescedFrames), static_cast<unsigned long long>(Triples.Resims)), Triples.CoalescedFrames > 0);
			/** Every press and release of the drive became a resim boundary, so no group folded an edge with the frames before it. */
			TestTrue(FString::Printf(TEXT("the presses and releases marked their frames as boundaries (%llu)"), static_cast<unsigned long long>(Pairs.EdgeBoundaries)), Pairs.EdgeBoundaries >= 6);
			/** The level inside a group integrates as the server integrates its frame, so a group corrects within a frame's motion of the frame-by-frame resim: 2 cm at this pawn's speeds. */
			TestTrue(FString::Printf(TEXT("pairs correct no worse than frame by frame (largest %.3f vs %.3f cm)"), Pairs.MaxCorrectionCm, Plain.MaxCorrectionCm), Pairs.MaxCorrectionCm <= Plain.MaxCorrectionCm + 2.0);
			TestTrue(FString::Printf(TEXT("triples correct no worse than frame by frame (largest %.3f vs %.3f cm)"), Triples.MaxCorrectionCm, Plain.MaxCorrectionCm), Triples.MaxCorrectionCm <= Plain.MaxCorrectionCm + 2.0);
			/** The mean correction grows a little with the group (a level change integrates its fraction, the server's frames fall elsewhere): under a cm at this pawn's speeds. */
			const double PlainMean = Plain.NumCorrections > 0 ? Plain.SumCorrectionCm / Plain.NumCorrections : 0.0;
			const double PairsMean = Pairs.NumCorrections > 0 ? Pairs.SumCorrectionCm / Pairs.NumCorrections : 0.0;
			const double TriplesMean = Triples.NumCorrections > 0 ? Triples.SumCorrectionCm / Triples.NumCorrections : 0.0;
			TestTrue(FString::Printf(TEXT("pairs correct about as much on average (%.3f vs %.3f cm)"), PairsMean, PlainMean), PairsMean <= PlainMean + 0.75);
			TestTrue(FString::Printf(TEXT("triples correct about as much on average (%.3f vs %.3f cm)"), TriplesMean, PlainMean), TriplesMean <= PlainMean + 0.75);
			TestTrue(FString::Printf(TEXT("the plain run rests with the server (%.3f cm)"), Plain.RestErrorCm), Plain.RestErrorCm < 1.0);
			TestTrue(FString::Printf(TEXT("the paired run rests with the server (%.3f cm)"), Pairs.RestErrorCm), Pairs.RestErrorCm < 1.0);
			TestTrue(FString::Printf(TEXT("the tripled run rests with the server (%.3f cm)"), Triples.RestErrorCm), Triples.RestErrorCm < 1.0);
		});
	}

	It(TEXT("under the fixed tick presses and releases mark no edge frames (Fixed)"), [this]()
	{
		if (!SetUpWorlds(FFrameTimes::EMode::Fixed, 0, /*bObserver*/ false, ECadenceMode::FixedTick))
		{
			return;
		}
		const UCadenceStateCacheSubsystem* Cache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
		if (!TestNotNull(TEXT("the owner's state cache"), Cache))
		{
			return;
		}
		const uint64 EdgesBefore = Cache->GetCounters().NumInputEdgeBoundaries;
		/** Two presses and two releases: the fixed tick's resims never coalesce, so none of them is kept as an edge. */
		OwnerStick = FVector2D(1.0, 0.0);
		Run(10);
		OwnerStick = FVector2D::ZeroVector;
		Run(10);
		OwnerStick = FVector2D(0.5, 0.0);
		Run(10);
		OwnerStick = FVector2D::ZeroVector;
		Run(10);
		TestEqual(TEXT("no edge frame was marked"), static_cast<int64>(Cache->GetCounters().NumInputEdgeBoundaries - EdgesBefore), static_cast<int64>(0));
	});

	It(TEXT("a remote player's presses and releases do not cut the owner's groups unless asked (variable tick independent)"), [this]()
	{
		auto DriveWithObserver = [this](int32 CutAtRemoteEdges, uint64& OutCoalesced, uint64& OutEdges) -> bool
		{
			if (!SetUpWorlds(FFrameTimes::EMode::VariableIndependent, 2, /*bObserver*/ true))
			{
				return false;
			}
			Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.CutAtRemoteEdges"), CutAtRemoteEdges);
			const UCadenceSubsystem* ClientCadence = Fixture.ClientContext.World->GetSubsystem<UCadenceSubsystem>();
			const UCadenceStateCacheSubsystem* Cache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
			if (ClientCadence == nullptr || Cache == nullptr)
			{
				AddError(TEXT("No Cadence subsystem and state cache on the owner"));
				return false;
			}
			const uint64 CoalescedBefore = ClientCadence->GetDriverStats().TotalCoalescedFrames;
			const uint64 EdgesBefore = Cache->GetCounters().NumInputEdgeBoundaries;
			/** The owner holds one level, no edge after its press; the observer presses for four frames and releases for four, an edge every fourth frame once its forward reaches the owner. */
			OwnerStick = FVector2D(0.6, 0.0);
			for (int32 Frame = 0; Frame < 120; ++Frame)
			{
				ObserverStick = ((Frame / 4) % 2 == 0) ? FVector2D(1.0, 0.0) : FVector2D::ZeroVector;
				Run(1);
			}
			OutCoalesced = ClientCadence->GetDriverStats().TotalCoalescedFrames - CoalescedBefore;
			OutEdges = Cache->GetCounters().NumInputEdgeBoundaries - EdgesBefore;
			return true;
		};
		uint64 Coalesced0 = 0;
		uint64 Edges0 = 0;
		if (!DriveWithObserver(0, Coalesced0, Edges0))
		{
			return;
		}
		Finish();
		uint64 Coalesced1 = 0;
		uint64 Edges1 = 0;
		if (!DriveWithObserver(1, Coalesced1, Edges1))
		{
			return;
		}
		AddInfo(FString::Printf(TEXT("COALESCEINPUT|remoteEdges|cut0 coalesced=%llu edges=%llu|cut1 coalesced=%llu edges=%llu"), static_cast<unsigned long long>(Coalesced0), static_cast<unsigned long long>(Edges0), static_cast<unsigned long long>(Coalesced1), static_cast<unsigned long long>(Edges1)));
		TestTrue(FString::Printf(TEXT("the remote player's edges were marked (%llu)"), static_cast<unsigned long long>(Edges0)), Edges0 >= 20);
		TestTrue(FString::Printf(TEXT("by default the owner's groups still fold under a remote player's edges (%llu frames folded)"), static_cast<unsigned long long>(Coalesced0)), Coalesced0 > 0);
		TestTrue(FString::Printf(TEXT("asked to, the remote player's edges cut the groups (%llu folded against %llu)"), static_cast<unsigned long long>(Coalesced1), static_cast<unsigned long long>(Coalesced0)), Coalesced1 < Coalesced0);
	});
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
