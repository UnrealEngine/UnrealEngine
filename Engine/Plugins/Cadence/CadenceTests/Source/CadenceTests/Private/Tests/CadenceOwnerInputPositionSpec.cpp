// Copyright Epic Games, Inc. All Rights Reserved.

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

namespace UE::Cadence::Tests::Private::OwnerInputPositionSpec
{
	/** A pointer position in cm, as a screen-position action carries it while its button is down. */
	static const FVector PointerPosition(25.40, 14.29, 0.0);
	static constexpr double PositionTolerance = 0.01;

	static const TCHAR* KindName(const FCadenceTestOwnerInputRaise& Raise)
	{
		if (!Raise.bScheduled)
		{
			return TEXT("Unscheduled");
		}
		switch (Raise.Kind)
		{
		case ECadenceOwnerInputRaiseKind::Whole:
			return TEXT("Whole");
		case ECadenceOwnerInputRaiseKind::Part:
			return TEXT("Part");
		case ECadenceOwnerInputRaiseKind::WeightedMean:
			return TEXT("WeightedMean");
		case ECadenceOwnerInputRaiseKind::FrameEndLevel:
			return TEXT("FrameEndLevel");
		}
		return TEXT("Unknown");
	}

	static const TCHAR* EventName(ETriggerEvent Event)
	{
		switch (Event)
		{
		case ETriggerEvent::Started:
			return TEXT("Started");
		case ETriggerEvent::Triggered:
			return TEXT("Triggered");
		case ETriggerEvent::Ongoing:
			return TEXT("Ongoing");
		case ETriggerEvent::Completed:
			return TEXT("Completed");
		case ETriggerEvent::Canceled:
			return TEXT("Canceled");
		default:
			return TEXT("None");
		}
	}
}

/**
 * A player's own input whose value is a position (a pointer's screen position while its button is down, zero otherwise) reaches the
 * server's listeners with the position the owner raised: every Started and Triggered carries it exactly, whatever share of a server
 * frame the button was down for. Such an action is named in cadence.Input.PerPartActions; a level action that is not is raised as
 * its time-weighted mean over the server frame (cadence.VariableFrame.SubStepWeightLevels).
 */
BEGIN_DEFINE_SPEC(FCadenceOwnerInputPositionSpec, "Cadence.Tests.Input.OwnerPosition", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;
	TWeakObjectPtr<UCadenceTestOwnerInputComponent> ServerInput;
	TWeakObjectPtr<UCadenceTestOwnerInputComponent> ClientInput;

	/** The clicks the owner makes: each holds the button for the next entry of HoldFrames client frames, then leaves it up for GapFrames. */
	static constexpr int32 NumClicks = 20;
	static constexpr int32 DefaultGapFrames = 40;
	int32 GapFrames = DefaultGapFrames;
	int32 ClicksStarted = 0;
	int32 ClicksCompleted = 0;
	int32 HeldFramesLeft = 0;
	int32 GapFramesLeft = 0;
	bool bDown = false;
	float HeldSeconds = 0.0f;

	/** What another client's listeners were given for the owner's pointer action, forward frames only, in order. */
	struct FObserverEvent
	{
		ETriggerEvent Event = ETriggerEvent::None;
		FVector Value = FVector::ZeroVector;
	};
	TArray<FObserverEvent> ObserverEvents;
	FDelegateHandle ObserverHandle;
	TWeakObjectPtr<UCadenceInputSubsystem> ObserverCadenceInput;

	bool SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode, bool bWithObserver = false);
	/** Fails for every Started or Triggered the observer's listeners were given with a value that is not the pointer position. */
	void CheckObserverEvents(UE::Cadence::Tests::FFrameTimes::EMode Mode);
	/** One client frame of the owner's input: a press, a held frame, a release or nothing, then the send. */
	void StepOwnerInput();
	/** Runs every click and lets the last one arrive. */
	void RunClicks(UE::Cadence::Tests::FFrameTimes::EMode Mode);
	/** Fails for every Started or Triggered the server raised with a value that is not the pointer position, and for a click count that is off. */
	void CheckServerRaises(UE::Cadence::Tests::FFrameTimes::EMode Mode, bool bEveryClickTriggers = true);
END_DEFINE_SPEC(FCadenceOwnerInputPositionSpec)

bool FCadenceOwnerInputPositionSpec::SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode, bool bWithObserver)
{
	using namespace UE::Cadence::Tests;

	ACadenceTestPawn::NextParams = FCadenceTestPawnParams();
	Fixture.LagFrames = 2;
	Fixture.FrameTimes.Reset(Mode);

	FFixtureOptions Options;
	Options.GameModeName = TEXT("/Script/CadenceTests.CadenceTestOwnerInputGameMode");
	Options.bConnectObserver = bWithObserver;
	if (!Fixture.SetUp(*this, Options))
	{
		return false;
	}
	if (!Fixture.TickUntilEngaged(300))
	{
		AddError(TEXT("Cadence didn't engage on the server and the clients within 300 ticks"));
		return false;
	}

	const bool bReady = Fixture.TickUntil([this, bWithObserver]()
	{
		const APlayerController* ServerPC = Fixture.TestWorld->GetServerPlayerControllerOfClient(Fixture.ClientId);
		const APlayerController* ClientPC = Fixture.ClientContext.World ? Fixture.ClientContext.World->GetFirstPlayerController() : nullptr;
		const APlayerState* ServerPS = ServerPC ? ServerPC->PlayerState.Get() : nullptr;
		const APlayerState* ClientPS = ClientPC ? ClientPC->PlayerState.Get() : nullptr;
		ServerInput = ServerPS ? ServerPS->FindComponentByClass<UCadenceTestOwnerInputComponent>() : nullptr;
		ClientInput = ClientPS ? ClientPS->FindComponentByClass<UCadenceTestOwnerInputComponent>() : nullptr;
		/** The observer has its copy of the owner's component, which hands the forwarded input to Cadence there. */
		const bool bObserverHasCopy = !bWithObserver || (ServerInput.IsValid() && Fixture.TestWorld->IsServerObjectReplicated(ServerInput.Get())
			&& Fixture.TestWorld->FindReplicatedObjectOnClient(ServerInput.Get(), static_cast<uint32>(Fixture.ObserverId)) != nullptr);
		/** The owner stamps its input with a server frame only once it knows its tick offset. */
		return ServerInput.IsValid() && ClientInput.IsValid() && bObserverHasCopy && ClientPC != nullptr && ClientPC->GetNetworkPhysicsTickOffsetAssigned();
	}, 300);
	if (!bReady)
	{
		AddError(TEXT("No owner input component on the server, the owning client and the observer, with a tick offset, within 300 ticks"));
		return false;
	}

	ObserverEvents.Reset();
	if (bWithObserver)
	{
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
				if (!bResim && SourcePS.GetPlayerId() == OwnerPlayerId && Action == UCadenceTestOwnerInputComponent::GetPointerAction())
				{
					ObserverEvents.Add({ Event, Entry.Value.Get<FVector>() });
				}
			});
	}

	/** The leads settle before anything is sent. */
	Fixture.Tick(30);
	return true;
}

void FCadenceOwnerInputPositionSpec::StepOwnerInput()
{
	using namespace UE::Cadence::Tests::Private::OwnerInputPositionSpec;

	UCadenceTestOwnerInputComponent* Client = ClientInput.Get();
	if (Client == nullptr)
	{
		return;
	}
	const UInputAction* Action = UCadenceTestOwnerInputComponent::GetPointerAction();
	/** The hold lengths, in client frames: a tap, short holds and longer ones, so presses and releases land everywhere in a server frame. */
	static const int32 HoldFrames[] = { 1, 2, 3, 5, 8 };

	if (bDown)
	{
		HeldSeconds += Fixture.LastFrameSet.Client;
		if (HeldFramesLeft > 0)
		{
			--HeldFramesLeft;
			Client->ClientReportInput(Action, PointerPosition, ETriggerEvent::Triggered, HeldSeconds);
		}
		else
		{
			/** The release: the action's value is zero again. */
			Client->ClientReportInput(Action, FVector::ZeroVector, ETriggerEvent::Completed, HeldSeconds);
			bDown = false;
			++ClicksCompleted;
			GapFramesLeft = GapFrames;
		}
	}
	else if (GapFramesLeft > 0)
	{
		--GapFramesLeft;
	}
	else if (ClicksStarted < NumClicks)
	{
		/** The press: the input stack reports Started and Triggered in the frame the value leaves zero. */
		HeldFramesLeft = HoldFrames[ClicksStarted % UE_ARRAY_COUNT(HoldFrames)] - 1;
		HeldSeconds = 0.0f;
		bDown = true;
		++ClicksStarted;
		Client->ClientReportInput(Action, PointerPosition, ETriggerEvent::Started, 0.0f);
		Client->ClientReportInput(Action, PointerPosition, ETriggerEvent::Triggered, 0.0f);
	}
	Client->ClientSend();
}

void FCadenceOwnerInputPositionSpec::RunClicks(UE::Cadence::Tests::FFrameTimes::EMode Mode)
{
	using namespace UE::Cadence::Tests;

	ClicksStarted = 0;
	ClicksCompleted = 0;
	HeldFramesLeft = 0;
	GapFramesLeft = 0;
	bDown = false;

	/**
	 * The input is stepped inside each of the client's frames, where a player's input stack reports it: the server frame and the step
	 * fraction an input is stamped with are the frame's own there. Between two frames they belong to different frames.
	 */
	const FDelegateHandle PreActorTick = FWorldDelegates::OnWorldPreActorTick.AddLambda([this](UWorld* World, ELevelTick, float)
	{
		if (World == Fixture.ClientContext.World)
		{
			StepOwnerInput();
		}
	});
	for (int32 Tick = 0; Tick < 6000 && ClicksCompleted < NumClicks; ++Tick)
	{
		Fixture.Tick(1);
	}
	/** The last release arrives and is raised; StepOwnerInput only sends by now. */
	Fixture.Tick(120);
	FWorldDelegates::OnWorldPreActorTick.Remove(PreActorTick);
}

void FCadenceOwnerInputPositionSpec::CheckServerRaises(UE::Cadence::Tests::FFrameTimes::EMode Mode, bool bEveryClickTriggers)
{
	using namespace UE::Cadence::Tests;
	using namespace UE::Cadence::Tests::Private::OwnerInputPositionSpec;

	TestEqual(TEXT("the owner made every click"), ClicksCompleted, NumClicks);
	const UCadenceTestOwnerInputComponent* Server = ServerInput.Get();
	if (Server == nullptr)
	{
		AddError(TEXT("The server's owner input component is gone"));
		return;
	}

	const UInputAction* Action = UCadenceTestOwnerInputComponent::GetPointerAction();
	int32 NumRaises = 0;
	int32 NumScheduled = 0;
	int32 NumStarted = 0;
	int32 NumTriggered = 0;
	int32 NumCompleted = 0;
	int32 NumScaledStarted = 0;
	int32 NumScaledTriggered = 0;
	/** Raises Cadence made of a sub-step part, the path the weighting sits on; a late input is raised whole and proves nothing about it. */
	int32 NumPartRaises = 0;
	/** Events out of order: a Started while the button is down, a Triggered or a Completed while it is up. */
	int32 NumOutOfOrder = 0;
	bool bServerDown = false;
	FString Sequence;
	TArray<FString> Examples;
	for (const FCadenceTestOwnerInputRaise& Raise : Server->ServerRaises)
	{
		if (Raise.Action.Get() != Action)
		{
			continue;
		}
		++NumRaises;
		NumScheduled += Raise.bScheduled ? 1 : 0;
		NumPartRaises += (Raise.bScheduled && Raise.Kind == ECadenceOwnerInputRaiseKind::Part) ? 1 : 0;
		/** S, T and C for the events, lower case where the value is zero, with a dot between a press's end and the next. */
		const TCHAR* Letter = Raise.Event == ETriggerEvent::Started ? TEXT("S") : Raise.Event == ETriggerEvent::Triggered ? TEXT("T") : Raise.Event == ETriggerEvent::Completed ? TEXT("C.") : TEXT("?");
		Sequence += Raise.Value.IsNearlyZero() ? FString(Letter).ToLower() : FString(Letter);
		if (Raise.Event == ETriggerEvent::Started)
		{
			NumOutOfOrder += bServerDown ? 1 : 0;
			bServerDown = true;
		}
		else if (Raise.Event == ETriggerEvent::Completed || Raise.Event == ETriggerEvent::Canceled)
		{
			NumOutOfOrder += bServerDown ? 0 : 1;
			bServerDown = false;
		}
		else if (Raise.Event == ETriggerEvent::Triggered)
		{
			NumOutOfOrder += bServerDown ? 0 : 1;
		}
		NumStarted += Raise.Event == ETriggerEvent::Started ? 1 : 0;
		NumTriggered += Raise.Event == ETriggerEvent::Triggered ? 1 : 0;
		NumCompleted += Raise.Event == ETriggerEvent::Completed ? 1 : 0;
		const bool bCarriesPosition = Raise.Event == ETriggerEvent::Started || Raise.Event == ETriggerEvent::Triggered || Raise.Event == ETriggerEvent::Ongoing;
		if (bCarriesPosition && !Raise.Value.Equals(PointerPosition, PositionTolerance))
		{
			NumScaledStarted += Raise.Event == ETriggerEvent::Started ? 1 : 0;
			NumScaledTriggered += Raise.Event == ETriggerEvent::Triggered ? 1 : 0;
			if (Examples.Num() < 6)
			{
				Examples.Add(FString::Printf(TEXT("%s (%s) at (%.2f, %.2f), %.2f of the position"), EventName(Raise.Event), KindName(Raise), Raise.Value.X, Raise.Value.Y, Raise.Value.X / PointerPosition.X));
			}
		}
	}

	AddInfo(FString::Printf(TEXT("OWNERPOSITION|%s|clicks %d, %d frames apart|server raises %d (%d by Cadence, %d of a part)|Started %d, Triggered %d, Completed %d|off-position Started %d, Triggered %d|out of order %d"),
		FFrameTimes::Name(Mode), NumClicks, GapFrames, NumRaises, NumScheduled, NumPartRaises, NumStarted, NumTriggered, NumCompleted, NumScaledStarted, NumScaledTriggered, NumOutOfOrder));

	/** Without this the spec would pass on a server that never took the sub-step path. */
	TestTrue(TEXT("Cadence raised sub-step parts of the owner's input on the server (cadence.Input.ScheduleOwnerInput)"), NumPartRaises > 0);
	TestEqual(TEXT("the server raised one Started per click"), NumStarted, NumClicks);
	TestEqual(TEXT("the server raised one Completed per click"), NumCompleted, NumClicks);
	if (bEveryClickTriggers)
	{
		TestTrue(FString::Printf(TEXT("the server raised a Triggered for every click (%d)"), NumTriggered), NumTriggered >= NumClicks);
	}
	TestEqual(FString::Printf(TEXT("every press starts before it triggers and ends once, in that order (%s)"), *Sequence.Left(400)), NumOutOfOrder, 0);
	TestEqual(FString::Printf(TEXT("no Started carries a value other than the pointer position (%s)"), *FString::Join(Examples, TEXT("; "))), NumScaledStarted, 0);
	TestEqual(FString::Printf(TEXT("no Triggered carries a value other than the pointer position (%s)"), *FString::Join(Examples, TEXT("; "))), NumScaledTriggered, 0);
}

void FCadenceOwnerInputPositionSpec::CheckObserverEvents(UE::Cadence::Tests::FFrameTimes::EMode Mode)
{
	using namespace UE::Cadence::Tests;
	using namespace UE::Cadence::Tests::Private::OwnerInputPositionSpec;

	int32 NumStarted = 0;
	int32 NumTriggered = 0;
	int32 NumCompleted = 0;
	int32 NumOffStarted = 0;
	int32 NumOffTriggered = 0;
	int32 NumOutOfOrder = 0;
	bool bDownThere = false;
	FString Sequence;
	TArray<FString> Examples;
	for (const FObserverEvent& Observed : ObserverEvents)
	{
		NumStarted += Observed.Event == ETriggerEvent::Started ? 1 : 0;
		NumTriggered += Observed.Event == ETriggerEvent::Triggered ? 1 : 0;
		NumCompleted += Observed.Event == ETriggerEvent::Completed ? 1 : 0;
		if (Observed.Event == ETriggerEvent::Started)
		{
			NumOutOfOrder += bDownThere ? 1 : 0;
			bDownThere = true;
		}
		else if (Observed.Event == ETriggerEvent::Completed || Observed.Event == ETriggerEvent::Canceled)
		{
			NumOutOfOrder += bDownThere ? 0 : 1;
			bDownThere = false;
		}
		else if (Observed.Event == ETriggerEvent::Triggered)
		{
			NumOutOfOrder += bDownThere ? 0 : 1;
		}
		const TCHAR* Letter = Observed.Event == ETriggerEvent::Started ? TEXT("S") : Observed.Event == ETriggerEvent::Triggered ? TEXT("T") : Observed.Event == ETriggerEvent::Completed ? TEXT("C.") : TEXT("?");
		Sequence += (Observed.Event != ETriggerEvent::Completed && Observed.Value.IsNearlyZero()) ? FString(Letter).ToLower() : FString(Letter);
		const bool bCarriesPosition = Observed.Event == ETriggerEvent::Started || Observed.Event == ETriggerEvent::Triggered || Observed.Event == ETriggerEvent::Ongoing;
		if (bCarriesPosition && !Observed.Value.Equals(PointerPosition, PositionTolerance))
		{
			NumOffStarted += Observed.Event == ETriggerEvent::Started ? 1 : 0;
			NumOffTriggered += Observed.Event == ETriggerEvent::Triggered ? 1 : 0;
			if (Examples.Num() < 6)
			{
				Examples.Add(FString::Printf(TEXT("%s at (%.2f, %.2f), %.2f of the position"), EventName(Observed.Event), Observed.Value.X, Observed.Value.Y, Observed.Value.X / PointerPosition.X));
			}
		}
	}

	AddInfo(FString::Printf(TEXT("OBSERVERPOSITION|%s|clicks %d|observer events %d|Started %d, Triggered %d, Completed %d|off-position Started %d, Triggered %d|out of order %d"),
		FFrameTimes::Name(Mode), NumClicks, ObserverEvents.Num(), NumStarted, NumTriggered, NumCompleted, NumOffStarted, NumOffTriggered, NumOutOfOrder));

	/** Values only: which events another client is given per click is not what this covers (the counts and the order are in the line above). */
	TestTrue(TEXT("the observer's listeners were given the pointer action with a position"), NumStarted + NumTriggered > 0);
	TestEqual(FString::Printf(TEXT("the observer is given no Started with a value other than the pointer position (%s)"), *FString::Join(Examples, TEXT("; "))), NumOffStarted, 0);
	TestEqual(FString::Printf(TEXT("the observer is given no Triggered with a value other than the pointer position (%s)"), *FString::Join(Examples, TEXT("; "))), NumOffTriggered, 0);
}

void FCadenceOwnerInputPositionSpec::Define()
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
		ObserverEvents.Reset();
		Fixture.BeforeFastClientFrame = nullptr;
		ServerInput.Reset();
		ClientInput.Reset();
		Fixture.TearDown();
		ACadenceTestPawn::NextParams = FCadenceTestPawnParams();
		GapFrames = DefaultGapFrames;
	});

	for (const FFrameTimes::EMode Mode : { FFrameTimes::EMode::Fixed, FFrameTimes::EMode::VariableIndependent, FFrameTimes::EMode::VariableFast })
	{
		const FString Suffix = FString::Printf(TEXT(" (%s)"), FFrameTimes::Name(Mode));

		/** A position action is listed in cadence.Input.PerPartActions, so the server raises each part of it and never a mean with zero. */
		It(*(TEXT("the server raises a pressed pointer's position as the owner raised it when the action is in cadence.Input.PerPartActions") + Suffix), [this, Mode]()
		{
			if (!TestNotNull(TEXT("cadence.Input.PerPartActions exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.PerPartActions"))) || !SetUpWorlds(Mode))
			{
				return;
			}
			/** The weighting on, whatever the machine's config says: the listed action is what keeps it off this input. */
			Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.SubStepWeightLevels"), 1);
			Fixture.CVars.SetString(TEXT("cadence.Input.PerPartActions"), *UCadenceTestOwnerInputComponent::GetPointerAction()->GetName());
			RunClicks(Mode);
			CheckServerRaises(Mode);
		});

		/** Another client raises the owner's input for its own copy of the player: it is given the position too, not a mean with zero. */
		It(*(TEXT("another client is given a pressed pointer's position as the owner raised it") + Suffix), [this, Mode]()
		{
			if (!TestNotNull(TEXT("cadence.Input.PerPartActions exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.PerPartActions"))) || !SetUpWorlds(Mode, /*bWithObserver*/ true))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.SubStepWeightLevels"), 1);
			Fixture.CVars.SetString(TEXT("cadence.Input.PerPartActions"), *UCadenceTestOwnerInputComponent::GetPointerAction()->GetName());
			RunClicks(Mode);
			CheckServerRaises(Mode);
			CheckObserverEvents(Mode);
		});

		/** The control: per-part raises carry the position, so a failure above is the weighting and not the spec's own input. */
		It(*(TEXT("with cadence.VariableFrame.SubStepWeightLevels 0 the server raises a pressed pointer's position as the owner raised it") + Suffix), [this, Mode]()
		{
			if (!SetUpWorlds(Mode))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.SubStepWeightLevels"), 0);
			RunClicks(Mode);
			CheckServerRaises(Mode);
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
