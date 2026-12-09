// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceTestPawn.h"
#include "CadenceTestWorlds.h"

#include "Cadence/CadenceInputSubsystem.h"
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

namespace UE::Cadence::Tests::Private::InputAcceptanceSpec
{
	static const TCHAR* ModeName(FFrameTimes::EMode Mode)
	{
		return Mode == FFrameTimes::EMode::Fixed ? TEXT("Fixed") : TEXT("VariableIndependent");
	}
}

/** What the server accepts of a client's input is what everyone holds: a stick past the bound reaches the server, the observers and the owner at the bound; a rejected entry reaches nobody and the owner's prediction is taken back. */
BEGIN_DEFINE_SPEC(FCadenceInputAcceptanceSpec, "Cadence.Tests.Input.Acceptance", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;
	TWeakObjectPtr<ACadenceTestPawn> ServerPawn;
	TWeakObjectPtr<ACadenceTestPawn> OwnerPawn;
	TWeakObjectPtr<ACadenceTestPawn> ProxyPawn;
	UEnhancedInputLocalPlayerSubsystem* OwnerInput = nullptr;
	FVector2D Stick = FVector2D::ZeroVector;
	/** The largest stick each side held while the owner pushed past the bound. */
	double ServerMaxStick = 0.0;
	double ProxyMaxStick = 0.0;

	bool SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode);
	void Run(int32 NumFrames);
	UCadenceInputSubsystem* ServerInputSubsystem() const;
END_DEFINE_SPEC(FCadenceInputAcceptanceSpec)

bool FCadenceInputAcceptanceSpec::SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode)
{
	using namespace UE::Cadence::Tests;
	ACadenceTestPawn::NextParams = FCadenceTestPawnParams();
	Stick = FVector2D::ZeroVector;
	ServerMaxStick = 0.0;
	ProxyMaxStick = 0.0;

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
		ACadenceTestPawn* Server = ServerPC ? Cast<ACadenceTestPawn>(ServerPC->GetPawn()) : nullptr;
		ServerPawn = Server;
		OwnerPawn = Server ? Fixture.TestWorld->FindReplicatedObjectOnClient(Server, Fixture.ClientId) : nullptr;
		ProxyPawn = Server ? Fixture.TestWorld->FindReplicatedObjectOnClient(Server, static_cast<uint32>(Fixture.ObserverId)) : nullptr;
		return ServerPawn.IsValid() && OwnerPawn.IsValid() && ProxyPawn.IsValid() && ServerPawn->IsEnrolled() && OwnerPawn->IsEnrolled() && ProxyPawn->IsEnrolled() && ProxyPawn->GetLocalRole() == ROLE_SimulatedProxy;
	}, 300);
	if (!bPawns)
	{
		AddError(TEXT("No enrolled test pawn on all three sides within 300 ticks"));
		return false;
	}

	OwnerInput = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Fixture.ClientContext.World->GetFirstLocalPlayerFromController());
	if (OwnerInput == nullptr)
	{
		AddError(TEXT("The owner has no Enhanced Input local player subsystem"));
		return false;
	}
	Fixture.Tick(30);
	return true;
}

void FCadenceInputAcceptanceSpec::Run(int32 NumFrames)
{
	for (int32 Index = 0; Index < NumFrames; ++Index)
	{
		if (!Stick.IsNearlyZero())
		{
			OwnerInput->InjectInputForAction(ACadenceTestPawn::GetMoveAction(), FInputActionValue(Stick), TArray<UInputModifier*>(), TArray<UInputTrigger*>());
		}
		Fixture.Tick(1);
		ServerMaxStick = FMath::Max(ServerMaxStick, FMath::Abs(ServerPawn->HeldInput.X));
		ProxyMaxStick = FMath::Max(ProxyMaxStick, FMath::Abs(ProxyPawn->HeldInput.X));
	}
}

UCadenceInputSubsystem* FCadenceInputAcceptanceSpec::ServerInputSubsystem() const
{
	return Fixture.ServerContext.World != nullptr ? Fixture.ServerContext.World->GetSubsystem<UCadenceInputSubsystem>() : nullptr;
}

void FCadenceInputAcceptanceSpec::Define()
{
	using namespace UE::Cadence::Tests;
	using namespace UE::Cadence::Tests::Private::InputAcceptanceSpec;

	AfterEach([this]()
	{
		if (UCadenceInputSubsystem* ServerInput = ServerInputSubsystem())
		{
			ServerInput->ValidateServerInputHook.Unbind();
		}
		OwnerInput = nullptr;
		ServerPawn.Reset();
		OwnerPawn.Reset();
		ProxyPawn.Reset();
		Fixture.TearDown();
	});

	for (const FFrameTimes::EMode Mode : { FFrameTimes::EMode::Fixed, FFrameTimes::EMode::VariableIndependent })
	{
		const FString Suffix = FString::Printf(TEXT(" (%s)"), ModeName(Mode));

		It(*(TEXT("a stick past the action's bound is held at the bound by the server, the observer and the owner") + Suffix), [this, Mode]()
		{
			Fixture.CVars.SetString(TEXT("cadence.Input.ActionMaxMagnitude"), TEXT("IA_CadenceTestsMove:1.0"));
			if (!SetUpWorlds(Mode))
			{
				return;
			}
			const double ServerXBefore = ServerPawn->GetActorLocation().X;
			Stick = FVector2D(3.0, 0.0);
			Run(60);
			const double ServerSpeed = (ServerPawn->GetActorLocation().X - ServerXBefore) / (60.0 * FFrameTimes::FixedSeconds);
			TestTrue(FString::Printf(TEXT("the server never held more than the bound (%.2f)"), ServerMaxStick), ServerMaxStick <= 1.0 + UE_KINDA_SMALL_NUMBER);
			TestTrue(FString::Printf(TEXT("the server held the bound (%.2f)"), ServerPawn->HeldInput.X), FMath::IsNearlyEqual(ServerPawn->HeldInput.X, 1.0, 0.01));
			TestTrue(FString::Printf(TEXT("the observer's proxy never held more than the bound (%.2f)"), ProxyMaxStick), ProxyMaxStick <= 1.0 + UE_KINDA_SMALL_NUMBER);
			TestTrue(FString::Printf(TEXT("the server pawn drove at the bound's speed, not the stick's (%.0f cm/s of %.0f)"), ServerSpeed, ServerPawn->Params.MaxSpeed), ServerSpeed < 1.5 * ServerPawn->Params.MaxSpeed);

			Stick = FVector2D::ZeroVector;
			Run(45);
			const double RestError = FMath::Abs(OwnerPawn->GetActorLocation().X - ServerPawn->GetActorLocation().X);
			TestTrue(FString::Printf(TEXT("the owner rests where the server stopped once the echo took its over-stick back (%.2f cm)"), RestError), RestError < 3.0);
			TestTrue(TEXT("every side is idle after the release"), FMath::IsNearlyZero(ServerPawn->HeldInput.X) && FMath::IsNearlyZero(ProxyPawn->HeldInput.X) && FMath::IsNearlyZero(OwnerPawn->HeldInput.X));
		});

		It(*(TEXT("an entry the project hook rejects reaches nobody and the owner's prediction of it is taken back") + Suffix), [this, Mode]()
		{
			if (!SetUpWorlds(Mode))
			{
				return;
			}
			UCadenceInputSubsystem* ServerInput = ServerInputSubsystem();
			if (!TestNotNull(TEXT("the server has the Cadence input subsystem"), ServerInput))
			{
				return;
			}
			ServerInput->ValidateServerInputHook.BindLambda([](int32, const UInputAction* Action, uint64, FCadenceInputEntry&) { return Action != ACadenceTestPawn::GetMoveAction(); });

			const double ServerXBefore = ServerPawn->GetActorLocation().X;
			Stick = FVector2D(1.0, 0.0);
			Run(60);
			TestTrue(FString::Printf(TEXT("the server never held the rejected stick (%.2f)"), ServerMaxStick), FMath::IsNearlyZero(ServerMaxStick));
			TestTrue(FString::Printf(TEXT("the observer's proxy never held the rejected stick (%.2f)"), ProxyMaxStick), FMath::IsNearlyZero(ProxyMaxStick));
			TestTrue(FString::Printf(TEXT("the server pawn never moved (%.1f -> %.1f)"), ServerXBefore, ServerPawn->GetActorLocation().X), FMath::IsNearlyEqual(ServerPawn->GetActorLocation().X, ServerXBefore, 0.5));

			Stick = FVector2D::ZeroVector;
			Run(45);
			const double RestError = FMath::Abs(OwnerPawn->GetActorLocation().X - ServerXBefore);
			TestTrue(FString::Printf(TEXT("the owner is back where the server kept it (%.2f cm)"), RestError), RestError < 3.0);
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
