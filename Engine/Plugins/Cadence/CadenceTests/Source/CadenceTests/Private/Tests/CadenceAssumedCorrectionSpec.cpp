// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceProxyMeasures.h"
#include "CadenceTestPawn.h"
#include "CadenceTestWorlds.h"

#include "Cadence/CadenceReports.h"
#include "Cadence/CadenceSubsystem.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "Misc/AutomationTest.h"
#include "Tests/NetTestHelpers.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace UE::Cadence::Tests::Private::AssumedCorrectionSpec
{
	static const TCHAR* ModeName(FFrameTimes::EMode Mode)
	{
		return Mode == FFrameTimes::EMode::Fixed ? TEXT("Fixed") : TEXT("VariableIndependent");
	}
}

/** A prediction the server never confirms, on a server that sends state only while it changes: an overshooting proxy and an owner-only change are corrected at the head from the last real state once unconfirmed, the other pawn dating the silence. */
BEGIN_DEFINE_SPEC(FCadenceAssumedCorrectionSpec, "Cadence.Tests.VariableFrame.AssumedCorrection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;
	UE::Cadence::Tests::Proxy::FProbe OwnerProbe;
	UE::Cadence::Tests::Proxy::FProbe ObserverProbe;
	TWeakObjectPtr<ACadenceTestPawn> ServerPawn;
	TWeakObjectPtr<ACadenceTestPawn> OwnerPawn;
	TWeakObjectPtr<ACadenceTestPawn> ProxyPawn;
	TWeakObjectPtr<ACadenceTestPawn> ServerObserverPawn;
	UEnhancedInputLocalPlayerSubsystem* OwnerInput = nullptr;
	UEnhancedInputLocalPlayerSubsystem* ObserverInput = nullptr;
	/** The sticks each client injects before every frame; zero injects nothing, which releases the action. */
	FVector2D OwnerStick = FVector2D::ZeroVector;
	FVector2D ObserverStick = FVector2D::ZeroVector;

	/** Three worlds under Cadence with pawns that push state only while it changes; the first client's pawn found on all three sides. */
	bool SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode, bool bResimOnRemoteMispredict);
	void Run(int32 NumFrames);
	static int32 NumAssumed(const UE::Cadence::Tests::Proxy::FProbe& Probe, const UObject* Object);
	static FString Describe(const UE::Cadence::Tests::Proxy::FProbe& Probe);
END_DEFINE_SPEC(FCadenceAssumedCorrectionSpec)

bool FCadenceAssumedCorrectionSpec::SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode, bool bResimOnRemoteMispredict)
{
	using namespace UE::Cadence::Tests;
	FCadenceTestPawnParams Params;
	Params.bPushOnlyWhileMoving = true;
	ACadenceTestPawn::NextParams = Params;
	OwnerStick = FVector2D::ZeroVector;
	ObserverStick = FVector2D::ZeroVector;

	Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);
	Fixture.CVars.SetInt(TEXT("cadence.StateCache.AssumeUnchanged"), 1);
	Fixture.CVars.SetInt(TEXT("cadence.Input.ResimOnRemoteMispredict"), bResimOnRemoteMispredict ? 1 : 0);
	/** CADENCE_ASSUMED_DIAG in the environment: every arrival, assumed correction and resim of every world in the log. */
	if (!FPlatformMisc::GetEnvironmentVariable(TEXT("CADENCE_ASSUMED_DIAG")).IsEmpty())
	{
		Fixture.CVars.SetInt(TEXT("cadence.StateCache.Debug.Log"), 1);
		Fixture.CVars.SetInt(TEXT("cadence.GTResim.Debug.Log"), 1);
	}
	Fixture.LagFrames = 3;
	Fixture.FrameTimes.Reset(Mode);

	FFixtureOptions Options;
	Options.GameModeName = TEXT("/Script/CadenceTests.CadenceTestGameMode");
	Options.bConnectObserver = true;
	if (!Fixture.SetUp(*this, Options))
	{
		return false;
	}
	if (!Fixture.TickUntilEngaged(300))
	{
		AddError(TEXT("Cadence didn't engage on the server, the owner and the observer within 300 ticks"));
		return false;
	}

	const bool bPawns = Fixture.TickUntil([this]()
	{
		const APlayerController* ServerPC = Fixture.TestWorld->GetServerPlayerControllerOfClient(Fixture.ClientId);
		const APlayerController* ServerObserverPC = Fixture.TestWorld->GetServerPlayerControllerOfClient(static_cast<uint32>(Fixture.ObserverId));
		ACadenceTestPawn* Server = ServerPC ? Cast<ACadenceTestPawn>(ServerPC->GetPawn()) : nullptr;
		ServerPawn = Server;
		OwnerPawn = Server ? Fixture.TestWorld->FindReplicatedObjectOnClient(Server, Fixture.ClientId) : nullptr;
		ProxyPawn = Server ? Fixture.TestWorld->FindReplicatedObjectOnClient(Server, static_cast<uint32>(Fixture.ObserverId)) : nullptr;
		ServerObserverPawn = ServerObserverPC ? Cast<ACadenceTestPawn>(ServerObserverPC->GetPawn()) : nullptr;
		return ServerPawn.IsValid() && OwnerPawn.IsValid() && ProxyPawn.IsValid() && ServerObserverPawn.IsValid()
			&& ServerPawn->IsEnrolled() && OwnerPawn->IsEnrolled() && ProxyPawn->IsEnrolled() && ServerObserverPawn->IsEnrolled() && ProxyPawn->GetLocalRole() == ROLE_SimulatedProxy;
	}, 300);
	if (!bPawns)
	{
		AddError(TEXT("No enrolled test pawn for both players on all sides within 300 ticks"));
		return false;
	}

	OwnerInput = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Fixture.ClientContext.World->GetFirstLocalPlayerFromController());
	ObserverInput = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Fixture.ObserverContext.World->GetFirstLocalPlayerFromController());
	if (OwnerInput == nullptr || ObserverInput == nullptr)
	{
		AddError(TEXT("A client has no Enhanced Input local player subsystem"));
		return false;
	}

	OwnerProbe.Start(Fixture.ClientContext.World);
	ObserverProbe.Start(Fixture.ObserverContext.World);
	/** The pawns' first pushes land and the leads settle before anything is measured. */
	Fixture.Tick(30);
	OwnerProbe.Reset();
	ObserverProbe.Reset();
	return true;
}

void FCadenceAssumedCorrectionSpec::Run(int32 NumFrames)
{
	for (int32 Index = 0; Index < NumFrames; ++Index)
	{
		if (!OwnerStick.IsNearlyZero())
		{
			OwnerInput->InjectInputForAction(ACadenceTestPawn::GetMoveAction(), FInputActionValue(OwnerStick), TArray<UInputModifier*>(), TArray<UInputTrigger*>());
		}
		if (!ObserverStick.IsNearlyZero())
		{
			ObserverInput->InjectInputForAction(ACadenceTestPawn::GetMoveAction(), FInputActionValue(ObserverStick), TArray<UInputModifier*>(), TArray<UInputTrigger*>());
		}
		Fixture.Tick(1);
	}
}

int32 FCadenceAssumedCorrectionSpec::NumAssumed(const UE::Cadence::Tests::Proxy::FProbe& Probe, const UObject* Object)
{
	int32 Num = 0;
	for (const FCadenceCorrectionReport& Correction : Probe.Corrections)
	{
		Num += (Correction.bAssumed && Correction.Object == Object) ? 1 : 0;
	}
	return Num;
}

FString FCadenceAssumedCorrectionSpec::Describe(const UE::Cadence::Tests::Proxy::FProbe& Probe)
{
	FString Text;
	for (const FCadenceCorrectionReport& Correction : Probe.Corrections)
	{
		Text += FString::Printf(TEXT(" [lf=%llu %s%s pos=%.1f]"), (unsigned long long)Correction.LocalFrame, *GetNameSafe(Correction.Object), Correction.bAssumed ? TEXT(" assumed") : TEXT(""), Correction.PosErrCm);
	}
	return Text;
}

void FCadenceAssumedCorrectionSpec::Define()
{
	using namespace UE::Cadence::Tests;
	using namespace UE::Cadence::Tests::Private::AssumedCorrectionSpec;

	AfterEach([this]()
	{
		OwnerProbe.Stop();
		ObserverProbe.Stop();
		OwnerInput = nullptr;
		ObserverInput = nullptr;
		ServerPawn.Reset();
		OwnerPawn.Reset();
		ProxyPawn.Reset();
		ServerObserverPawn.Reset();
		Fixture.TearDown();
		ACadenceTestPawn::NextParams = FCadenceTestPawnParams();
	});

	for (const FFrameTimes::EMode Mode : { FFrameTimes::EMode::Fixed, FFrameTimes::EMode::VariableIndependent })
	{
		const FString Suffix = FString::Printf(TEXT(" (%s)"), ModeName(Mode));

		It(*(TEXT("a proxy that overshoots the owner's stop comes to rest at the stop with no server state for it") + Suffix), [this, Mode]()
		{
			/** The input mispredict resim off: the state path alone takes the overshoot back, an assumed correction or a replay another source's state caused, which re-fires the release from the ring. */
			if (!SetUpWorlds(Mode, /*bResimOnRemoteMispredict*/ false))
			{
				return;
			}
			/** The observer's own pawn keeps moving: its states keep arriving on the observer and date the silence of the stopped proxy. */
			ObserverStick = FVector2D(0.0, 1.0);
			OwnerStick = FVector2D(1.0, 0.0);
			Run(45);
			OwnerStick = FVector2D::ZeroVector;
			Run(15);
			const double ServerStopX = ServerPawn->GetActorLocation().X;
			const double ProxyOvershootX = ProxyPawn->GetActorLocation().X;
			ObserverProbe.Reset();
			Run(90);
			AddInfo(FString::Printf(TEXT("ASSUMED|proxy|server stop %.1f, proxy %.1f fifteen frames after the release, %.1f ninety frames later; corrections:%s"), ServerStopX, ProxyOvershootX, ProxyPawn->GetActorLocation().X, *Describe(ObserverProbe)));

			TestTrue(FString::Printf(TEXT("the server pawn stayed where it stopped (%.1f -> %.1f)"), ServerStopX, ServerPawn->GetActorLocation().X), FMath::IsNearlyEqual(ServerPawn->GetActorLocation().X, ServerStopX, 0.5));
			const double RestError = FMath::Abs(ProxyPawn->GetActorLocation().X - ServerPawn->GetActorLocation().X);
			TestTrue(FString::Printf(TEXT("the proxy rests within 3 cm of the server pawn (%.2f cm, overshot by %.1f, %d assumed correction(s))"), RestError, ProxyOvershootX - ServerStopX, NumAssumed(ObserverProbe, ProxyPawn.Get())), RestError < 3.0);
		});

		It(*(TEXT("a change only the owner predicts is corrected with no server state for it") + Suffix), [this, Mode]()
		{
			if (!SetUpWorlds(Mode, /*bResimOnRemoteMispredict*/ true))
			{
				return;
			}
			/** The observer's own pawn keeps moving to date the silence; the owner drives once, so a stamped server state stands as its baseline, then stops. */
			ObserverStick = FVector2D(0.0, 1.0);
			OwnerStick = FVector2D(1.0, 0.0);
			Run(30);
			OwnerStick = FVector2D::ZeroVector;
			Run(45);
			const double ServerX = ServerPawn->GetActorLocation().X;
			OwnerProbe.Reset();
			/** From here the server ignores the owner's stick: the owner predicts a drive from input it recorded, which every replay repeats, and the server never makes it. */
			ServerPawn->Params.bServerIgnoresInput = true;
			OwnerStick = FVector2D(1.0, 0.0);
			bool bMoved = false;
			for (int32 Frame = 0; Frame < 60 && !bMoved; ++Frame)
			{
				Run(1);
				bMoved = OwnerPawn->GetActorLocation().X - ServerX > 30.0;
			}
			AddInfo(FString::Printf(TEXT("ASSUMED|owner|server %.1f, owner %.1f once it moved, stick %.2f; corrections:%s"), ServerX, OwnerPawn->GetActorLocation().X, OwnerPawn->HeldInput.X, *Describe(OwnerProbe)));
			if (!TestTrue(FString::Printf(TEXT("the owner's pawn moved on the stick the server ignores (server %.1f, owner %.1f, stick %.2f)"), ServerX, OwnerPawn->GetActorLocation().X, OwnerPawn->HeldInput.X), bMoved))
			{
				return;
			}
			/** The stick stays held, so the owner predicts the drive again after every correction: the nearest it comes to the server shows the correction. */
			double Nearest = FMath::Abs(OwnerPawn->GetActorLocation().X - ServerX);
			for (int32 Frame = 0; Frame < 120; ++Frame)
			{
				Run(1);
				Nearest = FMath::Min(Nearest, FMath::Abs(OwnerPawn->GetActorLocation().X - ServerX));
			}
			AddInfo(FString::Printf(TEXT("ASSUMED|owner|server %.1f, owner %.1f at the end, nearest %.1f; corrections:%s"), ServerX, OwnerPawn->GetActorLocation().X, Nearest, *Describe(OwnerProbe)));

			TestTrue(FString::Printf(TEXT("the server pawn never moved (%.1f -> %.1f)"), ServerX, ServerPawn->GetActorLocation().X), FMath::IsNearlyEqual(ServerPawn->GetActorLocation().X, ServerX, 0.5));
			TestTrue(FString::Printf(TEXT("the owner's pawn was corrected at the head as assumed:%s"), *Describe(OwnerProbe)), NumAssumed(OwnerProbe, OwnerPawn.Get()) > 0);
			TestTrue(FString::Printf(TEXT("the owner's pawn came back to within 12 cm of the server pawn at least once (nearest %.2f cm)"), Nearest), Nearest < 12.0);
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
