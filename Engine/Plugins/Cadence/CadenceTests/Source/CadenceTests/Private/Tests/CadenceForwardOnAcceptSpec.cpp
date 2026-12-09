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
#include "GameFramework/PlayerState.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace UE::Cadence::Tests::Private::ForwardOnAcceptSpec
{
	static const TCHAR* ModeName(FFrameTimes::EMode Mode)
	{
		return Mode == FFrameTimes::EMode::Fixed ? TEXT("Fixed") : TEXT("VariableIndependent");
	}

	static bool IsActive(const FCadenceInputEntry& Entry)
	{
		return Entry.TriggerEventMask != ETriggerEvent::None || Entry.Value.IsNonZero();
	}
}

/** The Cadence input flow forwards an owner's entry to the other clients when the server accepts it, not after it applied it: an observer holds the press no later, and sooner under independent frame times. */
BEGIN_DEFINE_SPEC(FCadenceForwardOnAcceptSpec, "Cadence.Tests.Input.ForwardOnAccept", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;
	TWeakObjectPtr<ACadenceTestPawn> ServerPawn;
	UEnhancedInputLocalPlayerSubsystem* OwnerInput = nullptr;
	int32 OwnerPlayerId = INDEX_NONE;
	static constexpr uint32 LagFrames = 3;
	bool SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode);
	/** The observer's newest entry of the owner's move action, or null, with its frame. */
	const FCadenceInputEntry* ObserverNewest(uint64& OutFrame) const;
	/** Holds the owner's stick until the observer holds an active entry of the owner's past AfterFrame: the ticks that took, or MaxTicks + 1. */
	int32 TicksUntilObserverHolds(uint64 AfterFrame, int32 MaxTicks, uint64& OutFrame);
END_DEFINE_SPEC(FCadenceForwardOnAcceptSpec)

bool FCadenceForwardOnAcceptSpec::SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode)
{
	using namespace UE::Cadence::Tests;

	ACadenceTestPawn::NextParams = FCadenceTestPawnParams();
	Fixture.LagFrames = LagFrames;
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
		const ACadenceTestPawn* Owner = Server ? Fixture.TestWorld->FindReplicatedObjectOnClient(Server, Fixture.ClientId) : nullptr;
		const ACadenceTestPawn* Proxy = Server ? Fixture.TestWorld->FindReplicatedObjectOnClient(Server, static_cast<uint32>(Fixture.ObserverId)) : nullptr;
		return Server != nullptr && Owner != nullptr && Proxy != nullptr && Server->IsEnrolled() && Owner->IsEnrolled() && Proxy->IsEnrolled() && Proxy->GetLocalRole() == ROLE_SimulatedProxy;
	}, 300);
	if (!bPawns)
	{
		AddError(TEXT("No enrolled test pawn for the first client on all sides within 300 ticks"));
		return false;
	}
	OwnerPlayerId = ServerPawn->GetPlayerState() ? ServerPawn->GetPlayerState()->GetPlayerId() : INDEX_NONE;
	OwnerInput = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Fixture.ClientContext.World->GetFirstLocalPlayerFromController());
	if (OwnerPlayerId == INDEX_NONE || OwnerInput == nullptr)
	{
		AddError(TEXT("The owner has no player id or no Enhanced Input local player subsystem"));
		return false;
	}

	/** The leads settle before anything is timed. */
	Fixture.Tick(30);
	return true;
}

const FCadenceInputEntry* FCadenceForwardOnAcceptSpec::ObserverNewest(uint64& OutFrame) const
{
	const UCadenceInputSubsystem* Observer = Fixture.ObserverContext.World ? Fixture.ObserverContext.World->GetSubsystem<UCadenceInputSubsystem>() : nullptr;
	return Observer ? Observer->ReadNewestEntry(OwnerPlayerId, ACadenceTestPawn::GetMoveAction(), OutFrame) : nullptr;
}

int32 FCadenceForwardOnAcceptSpec::TicksUntilObserverHolds(uint64 AfterFrame, int32 MaxTicks, uint64& OutFrame)
{
	using namespace UE::Cadence::Tests::Private::ForwardOnAcceptSpec;
	for (int32 Tick = 1; Tick <= MaxTicks; ++Tick)
	{
		OwnerInput->InjectInputForAction(ACadenceTestPawn::GetMoveAction(), FInputActionValue(FVector2D(1.0, 0.0)), TArray<UInputModifier*>(), TArray<UInputTrigger*>());
		Fixture.Tick(1);
		uint64 Frame = 0;
		const FCadenceInputEntry* Newest = ObserverNewest(Frame);
		if (Newest != nullptr && Frame > AfterFrame && IsActive(*Newest))
		{
			OutFrame = Frame;
			return Tick;
		}
	}
	return MaxTicks + 1;
}

void FCadenceForwardOnAcceptSpec::Define()
{
	using namespace UE::Cadence::Tests;
	using namespace UE::Cadence::Tests::Private::ForwardOnAcceptSpec;

	AfterEach([this]()
	{
		OwnerInput = nullptr;
		ServerPawn.Reset();
		Fixture.TearDown();
		ACadenceTestPawn::NextParams = FCadenceTestPawnParams();
	});

	for (const FFrameTimes::EMode Mode : { FFrameTimes::EMode::Fixed, FFrameTimes::EMode::VariableIndependent })
	{
		const FString Suffix = FString::Printf(TEXT(" (%s)"), ModeName(Mode));

		It(*(TEXT("the observer holds the owner's press sooner when the server forwards it on accept than after it applied it") + Suffix), [this, Mode]()
		{
			if (!SetUpWorlds(Mode))
			{
				return;
			}
			/** Both timings in one pair of worlds: the switch is read on the server at every accept and every fan-out. */
			Fixture.CVars.SetInt(TEXT("cadence.Input.ForwardOnAccept"), 1);
			uint64 FrameOn = 0;
			const int32 TicksOn = TicksUntilObserverHolds(0, 60, FrameOn);

			/** The release lands everywhere and the windows go quiet, so the next press is told apart from this one by its frame. */
			Fixture.Tick(60);
			uint64 QuietFrame = 0;
			ObserverNewest(QuietFrame);

			Fixture.CVars.SetInt(TEXT("cadence.Input.ForwardOnAccept"), 0);
			uint64 FrameOff = 0;
			const int32 TicksOff = TicksUntilObserverHolds(QuietFrame, 60, FrameOff);

			AddInfo(FString::Printf(TEXT("FORWARDONACCEPT|%s|lag %u ticks|on accept: %d ticks (sf=%llu)|after apply: %d ticks (sf=%llu)"), ModeName(Mode), LagFrames, TicksOn, (unsigned long long)FrameOn, TicksOff, (unsigned long long)FrameOff));
			TestTrue(FString::Printf(TEXT("the observer holds the press forwarded on accept within 60 ticks (%d)"), TicksOn), TicksOn <= 60);
			TestTrue(FString::Printf(TEXT("the observer holds the press from the applied window within 60 ticks (%d)"), TicksOff), TicksOff <= 60);
			/** The owner leads the server by a step under equal frame times, so completing the step costs the whole gain there; independent frame times leave it. */
			TestTrue(FString::Printf(TEXT("the press forwarded on accept arrives no later (%d ticks) than through the applied window (%d ticks)"), TicksOn, TicksOff), TicksOn <= TicksOff);
			if (Mode == FFrameTimes::EMode::VariableIndependent)
			{
				TestTrue(FString::Printf(TEXT("under independent frame times the press forwarded on accept arrives sooner (%d ticks) than through the applied window (%d ticks)"), TicksOn, TicksOff), TicksOn < TicksOff);
			}
			TestTrue(FString::Printf(TEXT("the press forwarded on accept arrives within two network lags, the owner's next frame that completes its step, and the tick boundaries between the owner's send, the server's forward and the observer's read (%d ticks)"), TicksOn), TicksOn <= static_cast<int32>(2 * LagFrames) + 5);
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
