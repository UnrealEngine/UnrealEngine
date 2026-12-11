// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceTestOwnerInput.h"
#include "CadenceTestPawn.h"
#include "CadenceTestWorlds.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

/** Another client's listeners get the end of a player's hold with how long the hold lasted, also when the end arrived after the forward pass had passed its frame and is carried to the next one. */
BEGIN_DEFINE_SPEC(FCadenceObserverLateEndSpec, "Cadence.Tests.Input.ObserverLateEnd", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;
	TWeakObjectPtr<UCadenceTestOwnerInputComponent> ServerInput;
	TWeakObjectPtr<UCadenceTestOwnerInputComponent> ClientInput;
	TWeakObjectPtr<UCadenceInputSubsystem> ObserverCadenceInput;
	FDelegateHandle ObserverHandle;

	/** The holds the owner makes, each HoldFrames client frames long with GapFrames between two. */
	static constexpr int32 NumHolds = 30;
	static constexpr int32 HoldFrames = 6;
	static constexpr int32 GapFrames = 12;
	int32 HoldsStarted = 0;
	int32 HoldsCompleted = 0;
	int32 HeldFramesLeft = 0;
	int32 GapFramesLeft = 0;
	bool bDown = false;
	float HeldSeconds = 0.0f;
	float ShortestHoldSeconds = TNumericLimits<float>::Max();

	/** The ends the observer's listeners were given in forward frames, and those of them that said the hold lasted no time. */
	int32 ObserverEnds = 0;
	int32 ObserverEndsWithNoDuration = 0;
	float ShortestObserverEndSeconds = TNumericLimits<float>::Max();
	/** The amounts the observer's listeners were given with Triggered in forward frames, summed; what a cumulative action adds up to there. */
	double ObserverTriggeredAmount = 0.0;
	/** A different amount in every frame of a hold, as a cumulative action's are: the component's forward leaves out a repeat of the value it forwarded last. */
	bool bVaryAmounts = false;

	bool SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode);
	void StepOwnerInput();
	void ResetCounts();
	/** Runs every hold and lets the last release arrive. */
	void RunHolds();
END_DEFINE_SPEC(FCadenceObserverLateEndSpec)

bool FCadenceObserverLateEndSpec::SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode)
{
	using namespace UE::Cadence::Tests;

	ACadenceTestPawn::NextParams = FCadenceTestPawnParams();
	Fixture.LagFrames = 2;
	Fixture.FrameTimes.Reset(Mode);

	FFixtureOptions Options;
	Options.GameModeName = TEXT("/Script/CadenceTests.CadenceTestOwnerInputGameMode");
	Options.bConnectObserver = true;
	if (!Fixture.SetUp(*this, Options))
	{
		return false;
	}
	/** The carry alone delivers late input here: with a resim queued for it, the resim raises it and the forward frames this spec counts raise less. */
	Fixture.CVars.SetInt(TEXT("cadence.Input.ResimOnRemoteMispredict"), 0);
	if (!Fixture.TickUntilEngaged(300))
	{
		AddError(TEXT("Cadence didn't engage on the server and the clients within 300 ticks"));
		return false;
	}

	const bool bReady = Fixture.TickUntil([this]()
	{
		const APlayerController* ServerPC = Fixture.TestWorld->GetServerPlayerControllerOfClient(Fixture.ClientId);
		const APlayerController* ClientPC = Fixture.ClientContext.World ? Fixture.ClientContext.World->GetFirstPlayerController() : nullptr;
		const APlayerState* ServerPS = ServerPC ? ServerPC->PlayerState.Get() : nullptr;
		const APlayerState* ClientPS = ClientPC ? ClientPC->PlayerState.Get() : nullptr;
		ServerInput = ServerPS ? ServerPS->FindComponentByClass<UCadenceTestOwnerInputComponent>() : nullptr;
		ClientInput = ClientPS ? ClientPS->FindComponentByClass<UCadenceTestOwnerInputComponent>() : nullptr;
		const bool bObserverHasCopy = ServerInput.IsValid() && Fixture.TestWorld->IsServerObjectReplicated(ServerInput.Get())
			&& Fixture.TestWorld->FindReplicatedObjectOnClient(ServerInput.Get(), static_cast<uint32>(Fixture.ObserverId)) != nullptr;
		return ClientInput.IsValid() && bObserverHasCopy && ClientPC != nullptr && ClientPC->GetNetworkPhysicsTickOffsetAssigned();
	}, 300);
	if (!bReady)
	{
		AddError(TEXT("No owner input component on the server, the owning client and the observer, with a tick offset, within 300 ticks"));
		return false;
	}

	ObserverCadenceInput = Fixture.ObserverContext.World ? Fixture.ObserverContext.World->GetSubsystem<UCadenceInputSubsystem>() : nullptr;
	const APlayerController* ServerPC = Fixture.TestWorld->GetServerPlayerControllerOfClient(Fixture.ClientId);
	const int32 OwnerPlayerId = (ServerPC && ServerPC->PlayerState) ? ServerPC->PlayerState->GetPlayerId() : INDEX_NONE;
	if (!ObserverCadenceInput.IsValid() || OwnerPlayerId == INDEX_NONE)
	{
		AddError(TEXT("The observer has no Cadence input subsystem, or the owner no player id"));
		return false;
	}
	ObserverHandle = ObserverCadenceInput->OnClientRemoteInputFired.AddLambda(
		[this, OwnerPlayerId](const APlayerState& SourcePS, const UInputAction* Action, ETriggerEvent Event, const FCadenceInputEntry& Entry, uint64 LocalFrame, bool bResim)
		{
			if (bResim || SourcePS.GetPlayerId() != OwnerPlayerId || Action != UCadenceTestOwnerInputComponent::GetPointerAction())
			{
				return;
			}
			ObserverTriggeredAmount += (Event == ETriggerEvent::Triggered) ? Entry.Value.Get<FVector>().X : 0.0;
			if (Event != ETriggerEvent::Completed)
			{
				return;
			}
			++ObserverEnds;
			ObserverEndsWithNoDuration += Entry.ElapsedProcessedTime <= 0.0f ? 1 : 0;
			ShortestObserverEndSeconds = FMath::Min(ShortestObserverEndSeconds, Entry.ElapsedProcessedTime);
		});

	Fixture.Tick(30);
	return true;
}

void FCadenceObserverLateEndSpec::StepOwnerInput()
{
	UCadenceTestOwnerInputComponent* Client = ClientInput.Get();
	if (Client == nullptr)
	{
		return;
	}
	const UInputAction* Action = UCadenceTestOwnerInputComponent::GetPointerAction();
	const FVector Held(bVaryAmounts ? static_cast<double>(HoldFrames - HeldFramesLeft) : 1.0, 0.0, 0.0);
	if (bDown)
	{
		HeldSeconds += Fixture.LastFrameSet.Client;
		if (HeldFramesLeft > 0)
		{
			--HeldFramesLeft;
			Client->ClientReportInput(Action, Held, ETriggerEvent::Triggered, HeldSeconds);
		}
		else
		{
			Client->ClientReportInput(Action, FVector::ZeroVector, ETriggerEvent::Completed, HeldSeconds);
			ShortestHoldSeconds = FMath::Min(ShortestHoldSeconds, HeldSeconds);
			bDown = false;
			++HoldsCompleted;
			GapFramesLeft = GapFrames;
		}
	}
	else if (GapFramesLeft > 0)
	{
		--GapFramesLeft;
	}
	else if (HoldsStarted < NumHolds)
	{
		HeldFramesLeft = HoldFrames - 1;
		HeldSeconds = 0.0f;
		bDown = true;
		++HoldsStarted;
		const FVector First(1.0, 0.0, 0.0);
		Client->ClientReportInput(Action, First, ETriggerEvent::Started, 0.0f);
		Client->ClientReportInput(Action, First, ETriggerEvent::Triggered, 0.0f);
	}
	Client->ClientSend();
}

void FCadenceObserverLateEndSpec::ResetCounts()
{
	HoldsStarted = 0;
	HoldsCompleted = 0;
	HeldFramesLeft = 0;
	GapFramesLeft = 0;
	bDown = false;
	ShortestHoldSeconds = TNumericLimits<float>::Max();
	ObserverEnds = 0;
	ObserverEndsWithNoDuration = 0;
	ShortestObserverEndSeconds = TNumericLimits<float>::Max();
	ObserverTriggeredAmount = 0.0;
}

void FCadenceObserverLateEndSpec::RunHolds()
{
	const FDelegateHandle PreActorTick = FWorldDelegates::OnWorldPreActorTick.AddLambda([this](UWorld* World, ELevelTick, float)
	{
		if (World == Fixture.ClientContext.World)
		{
			StepOwnerInput();
		}
	});
	for (int32 Tick = 0; Tick < 6000 && HoldsCompleted < NumHolds; ++Tick)
	{
		Fixture.Tick(1);
	}
	Fixture.Tick(120);
	FWorldDelegates::OnWorldPreActorTick.Remove(PreActorTick);
}

void FCadenceObserverLateEndSpec::Define()
{
	using namespace UE::Cadence::Tests;

	AfterEach([this]()
	{
		if (UCadenceInputSubsystem* Observer = ObserverCadenceInput.Get())
		{
			Observer->OnClientRemoteInputFired.Remove(ObserverHandle);
		}
		ObserverHandle.Reset();
		ObserverCadenceInput.Reset();
		ServerInput.Reset();
		ClientInput.Reset();
		Fixture.TearDown();
		ACadenceTestPawn::NextParams = FCadenceTestPawnParams();
	});

	for (const FFrameTimes::EMode Mode : { FFrameTimes::EMode::Fixed, FFrameTimes::EMode::VariableIndependent, FFrameTimes::EMode::VariableFast })
	{
		const FString Suffix = FString::Printf(TEXT(" (%s)"), FFrameTimes::Name(Mode));

		It(*(TEXT("another client's listeners get every amount of a cumulative action that the server's listeners got") + Suffix), [this, Mode]()
		{
			if (!TestNotNull(TEXT("cadence.Input.CumulativeActions exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.CumulativeActions"))))
			{
				return;
			}
			ResetCounts();
			bVaryAmounts = true;
			Fixture.CVars.SetString(TEXT("cadence.Input.CumulativeActions"), *UCadenceTestOwnerInputComponent::GetPointerAction()->GetName());
			if (!SetUpWorlds(Mode))
			{
				return;
			}
			RunHolds();

			double ServerTriggeredAmount = 0.0;
			if (const UCadenceTestOwnerInputComponent* Server = ServerInput.Get())
			{
				for (const FCadenceTestOwnerInputRaise& Raise : Server->ServerRaises)
				{
					ServerTriggeredAmount += (Raise.Action.Get() == UCadenceTestOwnerInputComponent::GetPointerAction() && Raise.Event == ETriggerEvent::Triggered) ? Raise.Value.X : 0.0;
				}
			}
			AddInfo(FString::Printf(TEXT("OBSERVERCUMULATIVE|%s|holds %d of %d frames|server amount %.2f|observer amount %.2f"), FFrameTimes::Name(Mode), HoldsCompleted, HoldFrames, ServerTriggeredAmount, ObserverTriggeredAmount));
			TestEqual(TEXT("the owner made every hold"), HoldsCompleted, NumHolds);
			TestTrue(FString::Printf(TEXT("the server's listeners got the amounts (%.2f)"), ServerTriggeredAmount), ServerTriggeredAmount > 0.0);
			if (Mode == FFrameTimes::EMode::VariableFast)
			{
				/** Several client frames in one server frame: the component's forward keeps one entry an action a send, so a few of the amounts never leave the server. */
				TestTrue(FString::Printf(TEXT("the observer's listeners got at least nine tenths of the amount, and no more than all of it (%.2f of %.2f)"), ObserverTriggeredAmount, ServerTriggeredAmount),
					ObserverTriggeredAmount >= 0.9 * ServerTriggeredAmount && ObserverTriggeredAmount <= ServerTriggeredAmount + 0.01);
			}
			else
			{
				TestEqual(TEXT("the observer's listeners got the same amount in forward frames"), ObserverTriggeredAmount, ServerTriggeredAmount, 0.01);
			}
		});

		It(*(TEXT("another client's listeners get the end of a hold with the hold's duration") + Suffix), [this, Mode]()
		{
			ResetCounts();
			bVaryAmounts = false;
			if (!SetUpWorlds(Mode))
			{
				return;
			}
			RunHolds();

			AddInfo(FString::Printf(TEXT("OBSERVERLATEEND|%s|holds %d, shortest %.4f s|ends on the observer %d, with no duration %d, shortest %.4f s"),
				FFrameTimes::Name(Mode), HoldsCompleted, ShortestHoldSeconds, ObserverEnds, ObserverEndsWithNoDuration, ShortestObserverEndSeconds));
			TestEqual(TEXT("the owner made every hold"), HoldsCompleted, NumHolds);
			TestTrue(FString::Printf(TEXT("the observer's listeners got an end for most holds (%d of %d)"), ObserverEnds, NumHolds), ObserverEnds * 2 >= NumHolds);
			TestEqual(FString::Printf(TEXT("none of them says its hold lasted no time (the shortest hold was %.4f s)"), ShortestHoldSeconds), ObserverEndsWithNoDuration, 0);
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
