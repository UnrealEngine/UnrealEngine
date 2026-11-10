// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckDriveManager.h"
#include "PlayCheckModule.h"
#include "Application/ThrottleManager.h"
#include "CollisionQueryParams.h"
#include "Components/InputComponent.h"
#include "Components/PrimitiveComponent.h"
#include "EnhancedActionKeyMapping.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptActor.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "InputAction.h"
#include "InputKeyEventArgs.h"
#include "InputModifiers.h"
#include "Internationalization/Regex.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectIterator.h"
#if WITH_EDITOR
#include "Editor.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckDriveManager)

namespace PlayCheckDrive
{
	// World clocks are doubles summed one delta at a time, so a budget of exactly N frames' worth of
	// seconds lands a hair short of its total.
	constexpr double SecondsTolerance = 1e-4;

	// A world-seconds wait whose world clock has not moved for this long fails, rather than outlive the tool call waiting on
	// it: play is paused, or the editor stopped ticking the world. Wall clock, which runs whether the world ticks or not. A
	// modal dialog holds the editor, and every wait with it, until it closes.
	constexpr double MaxStalledWaitWallSeconds = 10.0;

	constexpr double MaxPitchDegrees = 89.0;

	// How many finished drives are kept for a watch that arrives after the drive ended.
	constexpr int32 MaxFinishedDrives = 32;

	// Path-clearance probing for MeasureClearRun. The pawn's own collision shape is swept from where it
	// stands, so anything it would bump into blocks, however low; a Character's capsule is lifted by its
	// MaxStepHeight, because that is what it steps over rather than into. The floor is checked every step,
	// a little under a capsule radius so a gap cannot be crossed unnoticed; a floor more than MaxDrop
	// below the bottom of the pawn's shape counts as an edge. Measured from the bottom, not the origin,
	// so a tall shape still finds the floor it stands on.
	constexpr double ClearanceStep = 35.0;
	constexpr double ClearanceMaxDrop = 60.0;
	// CharacterMovement's own floor distance.
	constexpr double ClearanceFloorSkin = 2.4;

	// An aim's closed loop. How far a look value turns the view is unknown until measured: an axis is probed at AimFirstProbe, toward
	// the target and then away from it, growing AimProbeGrowth-fold each time neither turns the view AimMinVisibleTurnDegrees, up to
	// AimMaxLookValue, which is tried too. Once measured, each tick asks for AimLoopGain of the angle left, at most AimMaxTurnDegrees: a
	// brisk turn that reads as a person's on film (half a turn in about 30 ticks), and keeps the values near the range the scale was
	// measured in. An axis within half the tolerance is left alone.
	constexpr double AimFirstProbe = 1.0;
	constexpr double AimProbeGrowth = 8.0;
	constexpr double AimMaxLookValue = 100000.0;
	constexpr double AimMinVisibleTurnDegrees = 0.05;
	constexpr double AimLoopGain = 0.8;
	constexpr double AimMaxTurnDegrees = 6.0;

	// Ticks in a row an axis asked for a visible turn and the view did not turn, after which it counts as held (a pitch clamp).
	constexpr int32 AimStalledTicks = 3;

	double DegreesBetween(const FVector& FirstDirection, const FVector& SecondDirection)
	{
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FirstDirection | SecondDirection, -1.0, 1.0)));
	}

	const TCHAR* const PlayEndedError = TEXT("play ended, or the world changed, before it finished");

	void AddComponentBoundActions(const UEnhancedInputComponent& InputComponent, TSet<const UInputAction*>& OutBoundActions)
	{
		for (const TUniquePtr<FEnhancedInputActionEventBinding>& EventBinding : InputComponent.GetActionEventBindings())
		{
			OutBoundActions.Add(EventBinding->GetAction());
		}
		for (const FEnhancedInputActionValueBinding& ValueBinding : InputComponent.GetActionValueBindings())
		{
			OutBoundActions.Add(ValueBinding.GetAction());
		}
	}

	// Calls Visit for every input component Controller's input processing reads, the ones APlayerController::BuildInputStack
	// gathers: every one its pawn (or spectator) has and each level script's, while their input is enabled; its own, while its
	// input is enabled; and each one pushed onto its input stack (an actor or widget that enabled input for it). A component
	// can be visited twice.
	void ForEachInputComponentReadBy(const APlayerController& Controller, const TFunctionRef<void(const UInputComponent&)> Visit)
	{
		const APawn* const Pawn = Controller.GetPawnOrSpectator();
		if (Pawn != nullptr && Pawn->InputEnabled())
		{
			// Its InputComponent is read even when a game made it with another outer, which keeps it out of the pawn's components.
			if (Pawn->InputComponent != nullptr)
			{
				Visit(*Pawn->InputComponent);
			}
			for (const UInputComponent* const Component : TInlineComponentArray<UInputComponent*>(Pawn))
			{
				if (Component != Pawn->InputComponent)
				{
					Visit(*Component);
				}
			}
		}
		const UWorld* const World = Controller.GetWorld();
		check(World);
		for (const ULevel* const Level : World->GetLevels())
		{
			const ALevelScriptActor* const LevelScript = Level->GetLevelScriptActor();
			if (LevelScript != nullptr && LevelScript->InputEnabled() && LevelScript->InputComponent != nullptr)
			{
				Visit(*LevelScript->InputComponent);
			}
		}
		if (Controller.InputEnabled() && Controller.InputComponent != nullptr)
		{
			Visit(*Controller.InputComponent);
		}
		// The pushed stack is protected, so its components are picked out of every input component; the iterator reads them
		// from the class hash without touching other objects. A destroyed actor's component stays pushed until the stack is
		// next built, which skips it.
		for (TObjectIterator<UInputComponent> ComponentIterator; ComponentIterator; ++ComponentIterator)
		{
			if (IsValid(*ComponentIterator) && Controller.IsInputComponentInStack(*ComponentIterator))
			{
				Visit(**ComponentIterator);
			}
		}
	}

	TSet<const UInputAction*> GetBoundActions(const APlayerController& Controller)
	{
		TSet<const UInputAction*> BoundActions;
		ForEachInputComponentReadBy(Controller, [&BoundActions](const UInputComponent& Component)
		{
			if (const UEnhancedInputComponent* const EnhancedComponent = Cast<UEnhancedInputComponent>(&Component))
			{
				AddComponentBoundActions(*EnhancedComponent, BoundActions);
			}
		});
		return BoundActions;
	}

	FString DescribeAction(const FPlayCheckInputAction& Info)
	{
		TArray<FString> KeyNames;
		for (const FKey& Key : Info.Keys)
		{
			KeyNames.Add(Key.GetFName().ToString());
		}
		return FString::Printf(TEXT("%s (%s, %s, %s)"), *Info.Action->GetName(), FPlayCheckDriveManager::GetValueTypeName(*Info.Action),
			KeyNames.IsEmpty() ? TEXT("no keys") : *FString::Join(KeyNames, TEXT("/")),
			Info.bBound ? TEXT("bound") : TEXT("no binding found in the player's input stack"));
	}

	FString DescribeAll(const TArray<const FPlayCheckInputAction*>& Actions)
	{
		TArray<FString> Descriptions;
		for (const FPlayCheckInputAction* const Info : Actions)
		{
			Descriptions.Add(DescribeAction(*Info));
		}
		return Descriptions.IsEmpty() ? TEXT("none") : FString::Join(Descriptions, TEXT("; "));
	}

	FString NameStem(const FString& Name)
	{
		return Name.StartsWith(TEXT("IA_"), ESearchCase::IgnoreCase) ? Name.RightChop(3) : Name;
	}

	TSet<FString> NameWords(const FString& Name)
	{
		// Compiled once: a role resolve splits every mapped action's name, several roles per tool call.
		static const FRegexPattern WordPattern(TEXT("[A-Z]+(?![a-z])|[A-Z]?[a-z]+|\\d+"));
		TSet<FString> Words;
		TArray<FString> Parts;
		NameStem(Name).ParseIntoArray(Parts, TEXT("_"));
		for (const FString& Part : Parts)
		{
			FRegexMatcher Matcher(WordPattern, Part);
			while (Matcher.FindNext())
			{
				Words.Add(Matcher.GetCaptureGroup(0).ToLower());
			}
		}
		return Words;
	}

	EPlayCheckInputValueType ToRecordedValueType(const EInputActionValueType ValueType)
	{
		switch (ValueType)
		{
		case EInputActionValueType::Boolean:
			return EPlayCheckInputValueType::Boolean;
		case EInputActionValueType::Axis1D:
			return EPlayCheckInputValueType::Axis1D;
		case EInputActionValueType::Axis2D:
			return EPlayCheckInputValueType::Axis2D;
		case EInputActionValueType::Axis3D:
			return EPlayCheckInputValueType::Axis3D;
		}
		checkNoEntry();
		return EPlayCheckInputValueType::Boolean;
	}

	bool IsGamepadTriggerAxis(const FKey& Key)
	{
		return Key == EKeys::Gamepad_LeftTriggerAxis || Key == EKeys::Gamepad_RightTriggerAxis;
	}

	bool MapsGamepadTrigger(const FPlayCheckInputAction& Info)
	{
		return Info.Action->ValueType == EInputActionValueType::Axis1D && Info.Keys.ContainsByPredicate(&IsGamepadTriggerAxis);
	}

	// Whether a driven key reaches the action: mapped to it, or feeding the paired 2D axis mapped to it.
	bool KeyReachesAction(const FPlayCheckInputAction& Info, const FKey& Key)
	{
		if (Info.Keys.Contains(Key))
		{
			return true;
		}
		const FKey PairedKey = Key.GetPairedAxisKey();
		return PairedKey.IsValid() && Info.Keys.Contains(PairedKey);
	}

	// An injected action as the record describes it.
	FPlayCheckRecordedInputDesc MakeInjectedInput(const UInputAction& Action, const FString& AskedName, const int32 DeclarationIndex, const bool bTriggerAxis)
	{
		FPlayCheckRecordedInputDesc Input;
		Input.Name = Action.GetName();
		Input.AskedName = AskedName;
		Input.Path = Action.GetPathName();
		Input.Source = TEXT("enhanced_input");
		Input.ValueType = ToRecordedValueType(Action.ValueType);
		Input.bTriggerAxis = bTriggerAxis;
		Input.DeclarationIndex = DeclarationIndex;
		Input.bReadsGameRegistration = true;
		return Input;
	}

	// One of the direct fallback's recorded inputs, declared DeclarationOffset after the first index past every mapped action.
	struct FDirectInputKind
	{
		const TCHAR* Name;
		EPlayCheckInputValueType ValueType;
		int32 DeclarationOffset;
	};
	constexpr FDirectInputKind DirectMoveInput{ TEXT("direct_move"), EPlayCheckInputValueType::Axis2D, 0 };
	constexpr FDirectInputKind DirectTurnInput{ TEXT("direct_turn"), EPlayCheckInputValueType::Axis2D, 1 };
	constexpr FDirectInputKind DirectJumpInput{ TEXT("direct_jump"), EPlayCheckInputValueType::Boolean, 2 };

	FPlayCheckRecordedInputDesc MakeDirectInput(const FDirectInputKind& Kind, const int32 FirstDeclarationIndex)
	{
		FPlayCheckRecordedInputDesc Input;
		Input.Name = Kind.Name;
		Input.Source = TEXT("direct");
		Input.ValueType = Kind.ValueType;
		Input.DeclarationIndex = FirstDeclarationIndex + Kind.DeclarationOffset;
		return Input;
	}

	// The game's reading of one action a driven key reaches.
	struct FKeyReading
	{
		TWeakObjectPtr<const UInputAction> Action;
		FPlayCheckRecordedInputDesc RecordedInput;
	};

	// A driven key as the record describes it: named as the engine names the key, with no asset path and no game reading,
	// listing the path of every action it reaches.
	FPlayCheckRecordedInputDesc MakeKeyInput(const FKey& Key, const FString& AskedName, const int32 DeclarationIndex, const TConstArrayView<FKeyReading> Readings)
	{
		FPlayCheckRecordedInputDesc Input;
		Input.Name = Key.GetFName().ToString();
		Input.AskedName = AskedName;
		Input.Source = UE::PlayCheck::KeySource;
		Input.ValueType = Key.IsAxis1D() ? EPlayCheckInputValueType::Axis1D : EPlayCheckInputValueType::Boolean;
		Input.bTriggerAxis = IsGamepadTriggerAxis(Key);
		Input.DeclarationIndex = DeclarationIndex;
		for (const FKeyReading& Reading : Readings)
		{
			Input.ReachedActionPaths.Add(Reading.RecordedInput.Path);
		}
		return Input;
	}

	// The game's reading of an action while Key drives it, as the record describes it. It reads no game registration, so a
	// key's UnregisteredFrames stays 0.
	FPlayCheckRecordedInputDesc MakeKeyReachInput(const UInputAction& Action, const FKey& Key, const int32 MappedIndex, const bool bTriggerAxis)
	{
		FPlayCheckRecordedInputDesc Input;
		Input.Name = Action.GetName();
		Input.Path = Action.GetPathName();
		Input.Source = UE::PlayCheck::KeyReachSource;
		Input.ReachingKey = Key.GetFName().ToString();
		Input.ValueType = ToRecordedValueType(Action.ValueType);
		Input.bTriggerAxis = bTriggerAxis;
		Input.DeclarationIndex = MappedIndex;
		Input.bReadsGameRegistration = false;
		return Input;
	}

	// The legacy action and axis names an input component binds, apart: an action and an axis can share a name.
	void AddComponentBoundLegacyNames(const UInputComponent& InputComponent, TSet<FName>& OutBoundActions, TSet<FName>& OutBoundAxes)
	{
		for (int32 BindingIndex = 0; BindingIndex < InputComponent.GetNumActionBindings(); ++BindingIndex)
		{
			OutBoundActions.Add(InputComponent.GetActionBinding(BindingIndex).GetActionName());
		}
		for (const FInputAxisBinding& AxisBinding : InputComponent.AxisBindings)
		{
			OutBoundAxes.Add(AxisBinding.AxisName);
		}
	}

	void AddComponentBoundKeys(const UInputComponent& InputComponent, TArray<FKey>& OutKeys)
	{
		for (const FInputKeyBinding& KeyBinding : InputComponent.KeyBindings)
		{
			OutKeys.AddUnique(KeyBinding.Chord.Key);
		}
		for (const FInputAxisKeyBinding& AxisKeyBinding : InputComponent.AxisKeyBindings)
		{
			OutKeys.AddUnique(AxisKeyBinding.AxisKey);
		}
		for (const FInputVectorAxisBinding& VectorAxisBinding : InputComponent.VectorAxisBindings)
		{
			OutKeys.AddUnique(VectorAxisBinding.AxisKey);
		}
	}

	// The modifier keys a legacy mapping or a debug binding needs held, each as the left key of its pair.
	TArray<FKey> MakeModifierKeys(const bool bShift, const bool bCtrl, const bool bAlt, const bool bCmd)
	{
		TArray<FKey> Modifiers;
		if (bShift)
		{
			Modifiers.Add(EKeys::LeftShift);
		}
		if (bCtrl)
		{
			Modifiers.Add(EKeys::LeftControl);
		}
		if (bAlt)
		{
			Modifiers.Add(EKeys::LeftAlt);
		}
		if (bCmd)
		{
			Modifiers.Add(EKeys::LeftCommand);
		}
		return Modifiers;
	}

	FString JoinKeyNames(const TArray<FKey>& Keys)
	{
		return FString::JoinBy(Keys, TEXT("+"), [](const FKey& Key) { return Key.GetFName().ToString(); });
	}

	// The player input runs debug exec bindings only outside shipping builds, and not under -NoDebugExecBindings.
	bool AreDebugExecBindingsRun()
	{
#if UE_BUILD_SHIPPING
		return false;
#else
		static const bool bRun = !FParse::Param(FCommandLine::Get(), TEXT("NoDebugExecBindings"));
		return bRun;
#endif
	}

	// A button down, or pressed with the press not read yet, as the player input will read it on its next tick
	// (UPlayerInput::ProcessNonAxesKeys): more presses than releases waiting is down, fewer is up, as many keeps the state the
	// last tick left.
	bool IsButtonDownOrPending(const UPlayerInput& PlayerInput, const FKey& Key)
	{
		const FKeyState* const KeyState = PlayerInput.GetKeyState(Key);
		if (KeyState == nullptr)
		{
			return false;
		}
		const int32 PressDelta = KeyState->EventAccumulator[IE_Pressed].Num() - KeyState->EventAccumulator[IE_Released].Num();
		return PressDelta > 0 || (PressDelta == 0 && KeyState->bDown);
	}

	template<typename ObjectType>
	FString JoinClassNames(const TArray<TObjectPtr<ObjectType>>& Objects)
	{
		if (Objects.IsEmpty())
		{
			return TEXT("none");
		}
		return FString::JoinBy(Objects, TEXT(", "), [](const TObjectPtr<ObjectType>& Object) { return GetNameSafe(Object != nullptr ? Object->GetClass() : nullptr); });
	}

	// A continuous injection slot, for a message: its value and what it applies on top.
	FString DescribeInjectionSlot(const ::FInjectedInput& Slot)
	{
		return FString::Printf(TEXT("value %s, modifiers %s, triggers %s"), *Slot.RawValue.Get<FVector>().ToCompactString(),
			*JoinClassNames(Slot.Modifiers), *JoinClassNames(Slot.Triggers));
	}

	const UInputAction* Chosen(const FString& Role, const FPlayCheckInputAction& Info, const bool bWarnUnbound)
	{
		if (!Info.bBound && bWarnUnbound)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"'%ls' -> %ls: mapped, but no input component in the player's input stack (pawn, controller, or an actor or widget "
				"that enabled input) binds it. Injecting it may do nothing, unless the game reads the action another way, such as "
				"polling its value -- check the result", *Role, *Info.Action->GetName());
		}
		return Info.Action;
	}
}

// ============================================================================
// Channels: one input a drive holds for its own budget.
//
// BeginInput() makes tick N+1 carry the input, Sustain() carries one more tick, Stop() carries the
// final tick, FinishInput() runs once that tick has happened, and Abort() releases whatever is still
// held. A channel re-asserted as each tick consumes input has queued nothing ahead, so its Stop()
// carries no further tick and it finishes on the tick it stops. HandOverTo() gives a running channel's
// input to a new drive's channel on the same input without releasing it, and that channel's
// BeginInput() then neither presses again what is held nor applies again what is already queued.
// ============================================================================

struct FPlayCheckDriveManager::FChannel
{
	enum class EState : uint8
	{
		Pending,
		Running,
		Stopped,
		Finished,
	};

	FChannel(const FString& InName, const double InSeconds, const int32 InFrames)
		: Name(InName)
		, Seconds(InSeconds)
		, Frames(InFrames)
	{
	}

	virtual ~FChannel() = default;

	// Whether the tick after this one is the channel's last: its budget is then spent.
	bool IsLastFrame(const int64 FramesCovered, const double WorldSecondsElapsed, const double WorldDelta) const
	{
		if (Frames > 0 && FramesCovered >= Frames)
		{
			return true;
		}
		return Seconds > 0.0 && WorldSecondsElapsed + WorldDelta >= Seconds - PlayCheckDrive::SecondsTolerance;
	}

	// Whether the ticks that have already carried the input spent its budget.
	bool IsBudgetSpent(const int64 TicksCarried, const double WorldSecondsElapsed) const
	{
		if (Frames > 0 && TicksCarried >= Frames)
		{
			return true;
		}
		return Seconds > 0.0 && WorldSecondsElapsed >= Seconds - PlayCheckDrive::SecondsTolerance;
	}

	virtual bool BeginInput(bool bSingleFrame, FString& OutError) = 0;
	virtual bool Sustain(FString& OutError) { return true; }
	virtual bool Stop(FString& OutError) { return true; }
	virtual void FinishInput() {}
	virtual void Abort() {}

	// Whether input this channel applied is still queued for the next tick, which a cancel between ticks cannot take back.
	virtual bool HasQueuedInput() const { return !bReassertedAtConsumeTime; }

	// The tick that just ran has read whatever the channel queued for it. Called by Advance once that tick is recorded.
	virtual void OnTickCarried() {}

	// What Abort could not release at once, because the input it releases is still queued and the release would land on
	// the same tick: the manager runs it once that tick has run. Empty when Abort released everything.
	virtual TUniqueFunction<void()> TakeDeferredRelease() { return nullptr; }

	// How many ticks from now the game first reads the input released, when that is still to come: a new press of the same
	// input sent before then would land beside the release, or beside input still queued, and merge with it. 0 when nothing
	// waits to be read. Taken once.
	virtual int32 TakeUnreadReleaseTicks() { return 0; }

	// Whether Successor, a new drive's channel on the input this running channel holds (the same HeldKey, so the same kind of
	// channel), can take it over as it stands; false, with the reason, when it cannot.
	virtual bool CanHandOverTo(const FChannel& Successor, FString& OutReason) const
	{
		OutReason = TEXT("this kind of input cannot be handed over");
		return false;
	}

	// Gives the input this channel holds to Successor, which releases it from then on: this channel sends nothing and queues no
	// release, so the game sees one continuous hold. Successor's BeginInput then applies its own value over it.
	virtual void HandOverTo(FChannel& Successor) {}

	// What the drive's result should say about this input although the drive did not fail.
	virtual void GetNotes(TArray<FString>& OutNotes) const { OutNotes.Append(Notes); }

	// The input record's view of the channel, all a new kind of channel implements to be recorded and drawn: the
	// inputs it holds (usually one), and one state per described input, in the same order, for the tick that has
	// just run -- the last value the channel applied before this Advance. A channel that queues input ahead
	// reports what its previous Sustain or its BeginInput applied; one re-asserted at consume time, its value. A channel
	// may also describe the game's readings of what its input reaches, each after the input it belongs to, with one state
	// per reading like any other described input.
	virtual void DescribeRecordedInputs(TArray<FPlayCheckRecordedInputDesc>& OutInputs) const = 0;
	virtual void GetRecordedState(TArray<FPlayCheckRecordedInputState>& OutStates) const = 0;

	FString Name;
	double Seconds = 0.0;
	int32 Frames = 0;
	EState State = EState::Pending;

	// The key this channel holds in HeldInputs; a second drive on the same key takes the input over, or is refused.
	FString HeldKey;

	// An aim sets the value every tick, before Sustain sends it; such an input is neither taken over nor handed over.
	bool bSteered = false;

	// True when the input is applied as the tick consumes it rather than queued for the next tick.
	bool bReassertedAtConsumeTime = false;

	// The record's index of each input DescribeRecordedInputs described, set when the drive begins.
	TArray<int32> RecordedInputIndices;

	// The channel's recorded inputs have been closed.
	bool bRecordClosed = false;

	// Taken over from a running drive whose input was already queued for the next tick: BeginInput applies nothing for that tick,
	// whose value the old drive recorded as it handed over and which this channel only reads the game's registration of, and the
	// channel's own value lands on the tick after. Cleared once that tick has been carried.
	bool bNextTickTakenOver = false;

	TArray<FString> Notes;
};

namespace PlayCheckDrive
{
	// Enhanced Input re-asserts continuous injection at the top of ProcessInputStack, the same tick it is
	// consumed, unless this cvar turns that off; off, it is ticked after the world tick and every
	// injected input lands one tick later. Absent before the cvar existed, which is the late path.
	bool IsForcedInputAppliedAtConsumeTime()
	{
		const IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EnhancedInput.ApplyForcedInputAtConsumeTime"));
		return CVar != nullptr && CVar->GetBool();
	}

	// An Enhanced Input action held at a value. Named apart from Enhanced Input's own FInjectedInput, the slot it holds.
	struct FInjectedActionInput : FPlayCheckDriveManager::FChannel
	{
		FInjectedActionInput(UEnhancedInputLocalPlayerSubsystem& InSubsystem, APlayerController& InController, const UInputAction& InAction,
			const FVector& InValue, const double InSeconds, const int32 InFrames, const FString& InAskedName, const int32 InDeclarationIndex,
			const bool bInTriggerAxis)
			: FChannel(InAction.GetName(), InSeconds, InFrames)
			, Subsystem(&InSubsystem)
			, Controller(&InController)
			, Pawn(InController.GetPawn())
			, Action(&InAction)
			, Value(InValue)
			, RecordedInput(MakeInjectedInput(InAction, InAskedName, InDeclarationIndex, bInTriggerAxis))
		{
			// Per local player: two clients can hold the same action at once, each on its own subsystem.
			HeldKey = FString::Printf(TEXT("%s|%s"), *GetPathNameSafe(InController.GetLocalPlayer()), *InAction.GetPathName());
			bReassertedAtConsumeTime = IsForcedInputAppliedAtConsumeTime();
		}

		// Injection goes to the player, not the pawn, so without this a hold that spans a death and
		// respawn would carry on driving the new pawn.
		virtual bool Sustain(FString& OutError) override
		{
			const APlayerController* const LiveController = Controller.Get();
			const APawn* const LivePawn = LiveController != nullptr ? LiveController->GetPawn<APawn>() : nullptr;
			// Stale as well as different: a dead pawn and its unpossessed controller both read null.
			if (Pawn.IsStale() || LivePawn != Pawn.Get())
			{
				OutError = FString::Printf(TEXT("%s: %s now possesses %s instead of %s, so the input was released rather than drive a different pawn"),
					*Name, *GetNameSafe(LiveController), *GetNameSafe(LivePawn), Pawn.IsValid() ? *Pawn->GetName() : TEXT("the pawn it started on"));
				return false;
			}
			// The subsystem is the local player's, so once another controller has taken the local player (the debug camera
			// does), the injection drives that controller instead.
			if (LiveController == nullptr || LiveController->GetLocalPlayer() == nullptr)
			{
				OutError = LiveController == nullptr
					? FString::Printf(TEXT("%s: the player controller it drove went away"), *Name)
					: FString::Printf(TEXT("%s: %s no longer has the local player -- another controller took it (the debug camera does), so the injection ")
						TEXT("no longer drives %s"), *Name, *LiveController->GetName(), *GetNameSafe(LivePawn));
				return false;
			}
			if (!VerifyStillInjected(OutError))
			{
				return false;
			}
			SendSteeredValue();
			return true;
		}

		// Steered, the slot holds zero and only marks the action as this drive's, and the value, which changes every tick, goes as a
		// one-shot: the next tick reads it beside the slot's zero, whether forced input is applied at consume time or queued ahead.
		void SendSteeredValue()
		{
			if (!bSteered || Value.IsZero())
			{
				return;
			}
			UEnhancedInputLocalPlayerSubsystem* const LiveSubsystem = Subsystem.Get();
			const UInputAction* const LiveAction = Action.Get();
			check(LiveSubsystem);
			check(LiveAction);
			LiveSubsystem->InjectInputForAction(LiveAction, FInputActionValue(LiveAction->ValueType, Value), {}, {});
			bOneShotQueued = true;
		}

		// Whether the slot is still the one this drive started: the copy Enhanced Input made of its ownership token is the
		// slot's only modifier, and the slot holds this drive's value. Starting the slot again replaces its modifiers, which
		// drops the copy, so a slot restarted at this drive's own value is told apart from it too.
		bool IsOwnSlot(const ::FInjectedInput& Slot) const
		{
			return OwnershipToken.IsValid() && Slot.Modifiers.Num() == 1 && Slot.Modifiers[0] == OwnershipToken.Get()
				&& Slot.RawValue.Get<FVector>() == InjectedValue.Get<FVector>();
		}

		// Continuous injection is one slot per action on the player's subsystem, shared with every tool that injects:
		// one that stops the action, or starts or updates it at its own value, takes over what this drive applies without
		// telling it. False, with the reason, once the slot is no longer this drive's; it is then never stopped from here,
		// so a replacement runs on.
		bool VerifyStillInjected(FString& OutError)
		{
			if (!bContinuous)
			{
				return true;
			}
			const UEnhancedInputLocalPlayerSubsystem* const LiveSubsystem = Subsystem.Get();
			const UInputAction* const LiveAction = Action.Get();
			if (LiveSubsystem == nullptr)
			{
				bContinuous = false;
				OutError = FString::Printf(TEXT("%s: the player's Enhanced Input subsystem went away under it, and its injection with it"), *Name);
				return false;
			}
			if (LiveAction == nullptr)
			{
				bContinuous = false;
				OutError = FString::Printf(TEXT("%s: the input action was unloaded under it (its game feature or plugin went away)"), *Name);
				return false;
			}
			const ::FInjectedInput* const Slot = LiveSubsystem->GetActiveContinuousInputInjections().Find(LiveAction);
			if (Slot == nullptr)
			{
				bContinuous = false;
				OutError = FString::Printf(TEXT("%s: something other than PlayCheck stopped its injection (another input tool, a script or the game itself), ")
					TEXT("so the input it held is gone"), *Name);
				return false;
			}
			if (!IsOwnSlot(*Slot))
			{
				bContinuous = false;
				OutError = FString::Printf(TEXT("%s: something other than PlayCheck restarted or changed its injection (it now holds %s), so that injection ")
					TEXT("was left alone"), *Name, *DescribeInjectionSlot(*Slot));
				return false;
			}
			return true;
		}

		virtual bool BeginInput(const bool bSingleFrame, FString& OutError) override
		{
			UEnhancedInputLocalPlayerSubsystem* const LiveSubsystem = Subsystem.Get();
			const UInputAction* const LiveAction = Action.Get();
			check(LiveSubsystem);
			check(LiveAction);
			InjectedValue = FInputActionValue(LiveAction->ValueType, bSteered ? FVector::ZeroVector : Value);
			// Re-asserted at consume time, the continuous injection already drives N+1; a one-shot beside
			// it would be applied twice there, doubling an action that accumulates. Taken over queued ahead,
			// Enhanced Input has already queued the old drive's value from the slot for N+1, and a one-shot
			// would merge with it.
			if (bSteered)
			{
				SendSteeredValue();
			}
			else if (bSingleFrame || (!bReassertedAtConsumeTime && !bNextTickTakenOver))
			{
				LiveSubsystem->InjectInputForAction(LiveAction, InjectedValue, {}, {});
				bOneShotQueued = true;
			}
			if (!bSingleFrame)
			{
				// A Negate that negates no axis changes nothing; the copy Enhanced Input keeps of it marks the slot as this drive's.
				UInputModifierNegate* const Token = NewObject<UInputModifierNegate>();
				Token->bX = false;
				Token->bY = false;
				Token->bZ = false;
				LiveSubsystem->StartContinuousInputInjectionForAction(LiveAction, InjectedValue, { Token }, {});
				const ::FInjectedInput* const Slot = LiveSubsystem->GetActiveContinuousInputInjections().Find(LiveAction);
				check(Slot && Slot->Modifiers.Num() == 1);
				OwnershipToken = Slot->Modifiers[0];
				bContinuous = true;
			}
			return true;
		}

		// A change to the slot found here happened during the last tick. Re-asserted at consume time, that tick may have
		// consumed this drive's value before it, so the drive finishes with a note; queued ahead, the final tick still to
		// come carries the other tool's input, so the drive fails. A replacement is left alone either way.
		virtual bool Stop(FString& OutError) override
		{
			FString Interference;
			if (!VerifyStillInjected(Interference))
			{
				if (!bReassertedAtConsumeTime)
				{
					OutError = FString::Printf(TEXT("%s -- before its last tick, which now carries that input instead"), *Interference);
					return false;
				}
				Notes.Add(FString::Printf(TEXT("%s -- during its last tick, which may still have carried it"), *Interference));
			}
			// Queued ahead, the slot's zero already carries the final tick, which a steered value joins.
			if (!bReassertedAtConsumeTime)
			{
				SendSteeredValue();
			}
			ReleaseContinuous();
			return true;
		}

		// Only a slot still this drive's own, held for the pawn the new drive drives, is handed over: a slot something else has
		// stopped or restarted since the drive's last tick, or a hold that spans a respawn, fails the drive on its next tick, as it
		// would with no successor.
		virtual bool CanHandOverTo(const FChannel& Successor, FString& OutReason) const override
		{
			if (Pawn.IsStale() || static_cast<const FInjectedActionInput&>(Successor).Pawn.Get() != Pawn.Get())
			{
				OutReason = FString::Printf(TEXT("it holds the action for %s, which the player no longer possesses"),
					Pawn.IsValid() ? *Pawn->GetName() : TEXT("the pawn it started on"));
				return false;
			}
			const UEnhancedInputLocalPlayerSubsystem* const LiveSubsystem = Subsystem.Get();
			const UInputAction* const LiveAction = Action.Get();
			const ::FInjectedInput* const Slot = bContinuous && LiveSubsystem != nullptr && LiveAction != nullptr
				? LiveSubsystem->GetActiveContinuousInputInjections().Find(LiveAction)
				: nullptr;
			if (Slot == nullptr || !IsOwnSlot(*Slot))
			{
				OutReason = TEXT("something other than PlayCheck has stopped or changed its injection since its last tick");
				return false;
			}
			return true;
		}

		// The successor owns the slot from here, so a release before its BeginInput restarts the slot at its own value still stops
		// it, and this channel never stops it again.
		virtual void HandOverTo(FChannel& Successor) override
		{
			FInjectedActionInput& Next = static_cast<FInjectedActionInput&>(Successor);
			Next.bContinuous = bContinuous;
			Next.OwnershipToken = OwnershipToken;
			Next.InjectedValue = InjectedValue;
			Next.bOneShotQueued = bOneShotQueued;
			// What the next tick carries, should it still be this drive's.
			Next.TakenOverValue = bNextTickTakenOver ? TakenOverValue : Value;
			bContinuous = false;
			bOneShotQueued = false;
		}

		virtual void DescribeRecordedInputs(TArray<FPlayCheckRecordedInputDesc>& OutInputs) const override
		{
			OutInputs.Add(RecordedInput);
		}

		// The game registered the tick that just ran when its own reading of the action fired a trigger event and
		// the action is still mapped: injection creates an action instance even for an action no mapping holds, so
		// a mapping removed mid-drive counts as not registered. A value of zero fires no trigger, so it has no reading,
		// and neither does a tick whose value something else decided: a one-frame drive beside another tool's injection,
		// or a slot taken over before the tick consumed it. A tick the old drive's queued value carried after this drive took the
		// action over is read at that value.
		virtual void GetRecordedState(TArray<FPlayCheckRecordedInputState>& OutStates) const override
		{
			const FVector& CarriedValue = bNextTickTakenOver ? TakenOverValue : Value;
			FPlayCheckRecordedInputState& RecordedState = OutStates.AddDefaulted_GetRef();
			RecordedState.Value = CarriedValue;
			if (CarriedValue.IsNearlyZero() || bContested)
			{
				return;
			}
			const UEnhancedInputLocalPlayerSubsystem* const LiveSubsystem = Subsystem.Get();
			const UInputAction* const LiveAction = Action.Get();
			const UEnhancedPlayerInput* const PlayerInput = LiveSubsystem != nullptr ? LiveSubsystem->GetPlayerInput() : nullptr;
			if (PlayerInput == nullptr || LiveAction == nullptr)
			{
				return;
			}
			if (bContinuous && bReassertedAtConsumeTime)
			{
				const ::FInjectedInput* const Slot = LiveSubsystem->GetActiveContinuousInputInjections().Find(LiveAction);
				if (Slot == nullptr || !IsOwnSlot(*Slot))
				{
					return;
				}
			}
			const FInputActionInstance* const Instance = PlayerInput->FindActionInstanceData(LiveAction);
			const bool bMapped = PlayerInput->GetEnhancedActionMappingsView().ContainsByPredicate(
				[LiveAction](const FEnhancedActionKeyMapping& Mapping) { return Mapping.Action == LiveAction; });
			RecordedState.GameRegistered = Instance != nullptr && Instance->GetTriggerEvent() != ETriggerEvent::None && bMapped;
		}

		// A cancel, a teardown or another channel's failure lands without a Sustain, so the slot is checked here too: one
		// something else took over since is left alone. A subsystem gone with its local player took the slot with it, and
		// ReleaseContinuous reports a subsystem or an action that has gone. Input already queued (queued ahead, or a one-shot
		// not yet read) lands on the next tick and the release on the one after, so a new press sent now would land beside
		// the queued input and merge with it. Re-asserted at consume time with nothing queued, the next tick already reads
		// the release; a new press then follows it on the tick after without a tick between, as after any finished drive.
		virtual void Abort() override
		{
			const bool bApplying = State == EState::Running || State == EState::Stopped;
			UnreadReleaseTicks = bApplying && HasQueuedInput() ? 2 : 0;
			FString Interference;
			if (Subsystem.IsValid() && Action.IsValid() && !VerifyStillInjected(Interference))
			{
				Notes.Add(FString::Printf(TEXT("%s -- found as the drive ended"), *Interference));
			}
			ReleaseContinuous();
		}

		virtual int32 TakeUnreadReleaseTicks() override
		{
			const int32 Ticks = UnreadReleaseTicks;
			UnreadReleaseTicks = 0;
			return Ticks;
		}

		// Queued ahead, the continuous injection always has the next tick queued; re-asserted at consume time, only a one-shot
		// still to be read is.
		virtual bool HasQueuedInput() const override
		{
			return !bReassertedAtConsumeTime || bOneShotQueued;
		}

		virtual void OnTickCarried() override
		{
			bOneShotQueued = false;
		}

		// Stop the continuous injection on the subsystem it was started on. That subsystem lives as long
		// as its local player, so after a -game level change it is still the one holding the injection;
		// player 0 of whatever world plays now may be a different player under multi-client PIE.
		void ReleaseContinuous()
		{
			if (!bContinuous)
			{
				return;
			}
			bContinuous = false;
			const UInputAction* const LiveAction = Action.Get();
			UEnhancedInputLocalPlayerSubsystem* const LiveSubsystem = Subsystem.Get();
			if (LiveSubsystem == nullptr)
			{
				UE_LOGF(LogPlayCheck, Log, "%ls: no local player is left to release it on -- play ended, and the injection ended with it", *Name);
				return;
			}
			if (LiveAction == nullptr)
			{
				UE_LOGF(LogPlayCheck, Log, "%ls: its input action was unloaded, and the injection went with it", *Name);
				return;
			}
			LiveSubsystem->StopContinuousInputInjectionForAction(LiveAction);
		}

		TWeakObjectPtr<UEnhancedInputLocalPlayerSubsystem> Subsystem;
		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<APawn> Pawn;
		TWeakObjectPtr<const UInputAction> Action;
		FVector Value;

		// The value as the slot holds it, in the action's own type; set when the input begins.
		FInputActionValue InjectedValue;

		// Enhanced Input's copy of this drive's modifier in the slot it started.
		TWeakObjectPtr<UInputModifier> OwnershipToken;
		bool bContinuous = false;

		// A one-frame drive beside another tool's injection of the action, which Enhanced Input combines with it each tick.
		bool bContested = false;

		// The old drive's value the first tick carries, when this channel took the action over with that tick already queued.
		FVector TakenOverValue = FVector::ZeroVector;

		// A one-shot injection sent that no tick has read yet.
		bool bOneShotQueued = false;
		int32 UnreadReleaseTicks = 0;
		FPlayCheckRecordedInputDesc RecordedInput;
	};

	// A key pressed or moved as its device would, at the player controller: the key state real input builds, so every
	// mapping the player input evaluates runs -- legacy action and axis mappings, input-component key bindings and
	// Enhanced Input contexts -- whatever the UI input mode or the viewport focus. What sits above the controller (the
	// console, UI widgets, CommonUI actions, viewport input handlers) never sees it. Queued for the next tick like any
	// device input. An axis key carries a sample on every tick it is held, since a mouse axis with no sample reads 0, and
	// a zero sample after its last so a stick does not stay deflected; a button stays down from its press to its release.
	struct FKeyInput : FPlayCheckDriveManager::FChannel
	{
		enum class EReleaseOutcome : uint8
		{
			Sent,
			// A button something else had already released: another release would run its release bindings twice.
			AlreadyUp,
			// The controller has gone, and its key state with it.
			NoController,
		};

		FKeyInput(APlayerController& InController, const FKey& InKey, const double InValue, const double InSeconds, const int32 InFrames,
			const FString& InAskedName, const int32 InDeclarationIndex, const TArray<FKeyReading>& InReadings)
			: FChannel(InKey.GetFName().ToString(), InSeconds, InFrames)
			, Controller(&InController)
			, Pawn(InController.GetPawn())
			, Key(InKey)
			, Value(InValue)
			, RecordedInput(MakeKeyInput(InKey, InAskedName, InDeclarationIndex, InReadings))
			, Readings(InReadings)
		{
			// Per local player, as for actions: two clients can hold the same key at once.
			HeldKey = FString::Printf(TEXT("%s|key:%s"), *GetPathNameSafe(InController.GetLocalPlayer()), *Name);
		}

		// From the player's own platform user and primary device, so a project that filters input by platform user takes it.
		// A controller another controller has taken the local player from (the debug camera does) is sent straight to its
		// player input, so a release still lands: its own path resolves click events against a local player it no longer has.
		static void SendKeyEvent(APlayerController& LiveController, const FKey& KeyToSend, const EInputEvent Event, const float Amount)
		{
			const UWorld* const World = LiveController.GetWorld();
			check(World);
			check(LiveController.PlayerInput);
			const FPlatformUserId PlatformUser = LiveController.GetPlatformUserId();
			FInputKeyEventArgs EventArgs = FInputKeyEventArgs::CreateSimulated(KeyToSend, Event, Amount, -1,
				IPlatformInputDeviceMapper::Get().GetPrimaryInputDeviceForUser(PlatformUser));
			EventArgs.PlatformUser = PlatformUser;
			EventArgs.DeltaTime = World->GetDeltaSeconds();
			if (LiveController.GetLocalPlayer() == nullptr)
			{
				LiveController.PlayerInput->InputKey(EventArgs);
				return;
			}
			LiveController.InputKey(EventArgs);
		}

		// An axis key back to rest, a button up.
		static EReleaseOutcome ReleaseKey(const TWeakObjectPtr<APlayerController>& WeakController, const FKey& KeyToRelease, const FString& KeyName)
		{
			APlayerController* const LiveController = WeakController.Get();
			if (LiveController == nullptr)
			{
				UE_LOGF(LogPlayCheck, Log, "%ls: no player controller is left to release it on -- play ended, and the key state ended with it", *KeyName);
				return EReleaseOutcome::NoController;
			}
			check(LiveController->PlayerInput);
			if (!KeyToRelease.IsAxis1D() && !IsButtonDownOrPending(*LiveController->PlayerInput, KeyToRelease))
			{
				UE_LOGF(LogPlayCheck, Log, "%ls was already up, released by something other than PlayCheck -- no second release sent", *KeyName);
				return EReleaseOutcome::AlreadyUp;
			}
			SendKeyEvent(*LiveController, KeyToRelease, KeyToRelease.IsAxis1D() ? IE_Axis : IE_Released, 0.0f);
			return EReleaseOutcome::Sent;
		}

		// Queued for the controller's next input tick.
		void Send(APlayerController& LiveController, const EInputEvent Event, const float Amount)
		{
			SendKeyEvent(LiveController, Key, Event, Amount);
			bQueued = true;
		}

		// Taken over, a button is already down, and a second press would run its press bindings again; an axis sample the old
		// drive already queued for the next tick would be summed with a second one.
		virtual bool BeginInput(const bool bSingleFrame, FString& OutError) override
		{
			APlayerController* const LiveController = Controller.Get();
			check(LiveController);
			const bool bAlreadyApplied = Key.IsAxis1D() ? bNextTickTakenOver : bApplied;
			if (!bAlreadyApplied)
			{
				Send(*LiveController, Key.IsAxis1D() ? IE_Axis : IE_Pressed, static_cast<float>(Value));
			}
			bApplied = true;
			return true;
		}

		virtual bool Sustain(FString& OutError) override
		{
			APlayerController* const LiveController = RequireStillDriving(OutError);
			if (LiveController == nullptr)
			{
				return false;
			}
			if (Key.IsAxis1D())
			{
				Send(*LiveController, IE_Axis, static_cast<float>(Value));
			}
			return true;
		}

		// The final tick is checked as every other: Stop sends its last sample, or keeps a button down for it.
		virtual bool Stop(FString& OutError) override
		{
			return Sustain(OutError);
		}

		// As for an injected action: the key goes to the player, so a hold that spans a respawn is released rather than drive
		// the new pawn, and a controller whose local player another controller took no longer ticks its input. A button
		// neither down nor pressed for the next tick was released by something other than PlayCheck: the player input
		// flushes every held key when the input mode changes or the window loses focus. A controller gone while its world
		// plays on (a logout, a seamless travel) took the key state with it.
		APlayerController* RequireStillDriving(FString& OutError)
		{
			APlayerController* const LiveController = Controller.Get();
			if (LiveController == nullptr)
			{
				bApplied = false;
				OutError = FString::Printf(TEXT("%s: the player controller it drove went away"), *Name);
				return nullptr;
			}
			check(LiveController->PlayerInput);
			const APawn* const LivePawn = LiveController->GetPawn<APawn>();
			if (Pawn.IsStale() || LivePawn != Pawn.Get())
			{
				OutError = FString::Printf(TEXT("%s: %s now possesses %s instead of %s, so the key was released rather than drive a different pawn"),
					*Name, *LiveController->GetName(), *GetNameSafe(LivePawn), Pawn.IsValid() ? *Pawn->GetName() : TEXT("the pawn it started on"));
				return nullptr;
			}
			if (LiveController->GetLocalPlayer() == nullptr)
			{
				OutError = FString::Printf(TEXT("%s: %s no longer has the local player -- another controller took it (the debug camera does), so the key ")
					TEXT("no longer reaches the game"), *Name, *LiveController->GetName());
				return nullptr;
			}
			if (!Key.IsAxis1D() && !IsButtonDownOrPending(*LiveController->PlayerInput, Key))
			{
				bApplied = false;
				OutError = FString::Printf(TEXT("%s: something other than PlayCheck released the key (the player input flushes held keys when the input mode ")
					TEXT("changes or the window loses focus), so the input it held is gone"), *Name);
				return nullptr;
			}
			return LiveController;
		}

		virtual void FinishInput() override
		{
			Release(TEXT("during its last tick, which may not have carried it"));
		}

		// The key state is the controller's own, so another controller's drive on a key of the same name is another input. A hold
		// that spans a respawn, or a button something else has released since the drive's last tick, fails the drive on its next
		// tick, as it would with no successor.
		virtual bool CanHandOverTo(const FChannel& Successor, FString& OutReason) const override
		{
			const FKeyInput& Next = static_cast<const FKeyInput&>(Successor);
			const APlayerController* const LiveController = Controller.Get();
			if (LiveController == nullptr || Next.Controller.Get() != LiveController)
			{
				OutReason = FString::Printf(TEXT("it holds the key on %s, and the new drive sends it to another player controller"), *GetNameSafe(LiveController));
				return false;
			}
			if (Pawn.IsStale() || Next.Pawn.Get() != Pawn.Get())
			{
				OutReason = FString::Printf(TEXT("it holds the key for %s, which %s no longer possesses"), Pawn.IsValid() ? *Pawn->GetName() : TEXT("the pawn it started on"),
					*LiveController->GetName());
				return false;
			}
			check(LiveController->PlayerInput);
			if (!Key.IsAxis1D() && !IsButtonDownOrPending(*LiveController->PlayerInput, Key))
			{
				OutReason = TEXT("something other than PlayCheck has released the button since its last tick");
				return false;
			}
			return true;
		}

		// The button stays down, or the sample queued, under the successor, which releases it from here on.
		virtual void HandOverTo(FChannel& Successor) override
		{
			FKeyInput& Next = static_cast<FKeyInput&>(Successor);
			Next.bApplied = bApplied;
			Next.bQueued = bQueued;
			bApplied = false;
			bQueued = false;
		}

		// Input still queued is read on the next tick whatever comes after it. An axis zero sent now would be summed with
		// the queued sample and read as the held value, and a stick, which keeps its last value while no sample comes,
		// would stay deflected; a release sent now would land on the press's own tick, which key state never reads as down.
		// So the release waits for the manager to send it once the queued tick has run.
		virtual void Abort() override
		{
			if (bApplied && HasQueuedInput())
			{
				bApplied = false;
				bReleaseDeferred = true;
				return;
			}
			Release(TEXT("as the drive ended"));
		}

		virtual TUniqueFunction<void()> TakeDeferredRelease() override
		{
			if (!bReleaseDeferred)
			{
				return nullptr;
			}
			bReleaseDeferred = false;
			return [WeakController = Controller, KeyToRelease = Key, KeyName = Name]()
			{
				if (ReleaseKey(WeakController, KeyToRelease, KeyName) == EReleaseOutcome::Sent)
				{
					UE_LOGF(LogPlayCheck, Verbose, "%ls released a tick after its drive ended, once its queued input had been read", *KeyName);
				}
			};
		}

		// A release sent now is read on the next tick.
		virtual int32 TakeUnreadReleaseTicks() override
		{
			const int32 Ticks = bUnreadRelease ? 1 : 0;
			bUnreadRelease = false;
			return Ticks;
		}

		// When says, for the note, where in the drive a button found already up was released.
		void Release(const TCHAR* const When)
		{
			if (!bApplied)
			{
				return;
			}
			bApplied = false;
			const EReleaseOutcome Outcome = ReleaseKey(Controller, Key, Name);
			bUnreadRelease = Outcome == EReleaseOutcome::Sent;
			if (Outcome == EReleaseOutcome::AlreadyUp)
			{
				Notes.Add(FString::Printf(TEXT("%s: something other than PlayCheck released the button %s (the player input flushes held keys when the ")
					TEXT("input mode changes or the window loses focus)"), *Name, When));
			}
		}

		// An axis key queues a sample for every tick it carries; a button only its press, after which it stays down. A
		// controller gone took whatever was queued with it.
		virtual bool HasQueuedInput() const override
		{
			return bQueued && Controller.IsValid();
		}

		// An axis sample sent for the tick that just ran is checked against the key state that tick left: other input on the
		// same key adds to it. A sample the drive it took the key over from queued carried that drive's value, not this one's.
		virtual void OnTickCarried() override
		{
			const APlayerController* const LiveController = Controller.Get();
			if (bQueued && Key.IsAxis1D() && LiveController != nullptr && !bNextTickTakenOver)
			{
				++CheckedSamples;
				if (!FMath::IsNearlyEqual(LiveController->PlayerInput->GetRawKeyValue(Key), static_cast<float>(Value)))
				{
					++MismatchedSamples;
				}
			}
			bQueued = false;
		}

		virtual void GetNotes(TArray<FString>& OutNotes) const override
		{
			FChannel::GetNotes(OutNotes);
			if (MismatchedSamples > 0)
			{
				// A steered key's value changes every tick, so no one value was sent.
				const FString Sent = bSteered ? FString(TEXT("value")) : FString::Printf(TEXT("%g"), Value);
				OutNotes.Add(FString::Printf(TEXT("%s: the key state read something other than the %s sent on %d of %d ticks -- other input on the same ")
					TEXT("key (a person moving the mouse, a connected pad) adds to it"), *Name, *Sent, MismatchedSamples, CheckedSamples));
			}
		}

		virtual void DescribeRecordedInputs(TArray<FPlayCheckRecordedInputDesc>& OutInputs) const override
		{
			OutInputs.Add(RecordedInput);
			for (const FKeyReading& Reading : Readings)
			{
				OutInputs.Add(Reading.RecordedInput);
			}
		}

		// An axis key's value or a button as 1 while down, then per reached action the value the game read on that tick (the
		// key's value after the mapping's and the action's modifiers): zero once the key is released, the controller or the
		// action has gone, or no live mapping of the key to the action is left. Never compared with a game registration.
		virtual void GetRecordedState(TArray<FPlayCheckRecordedInputState>& OutStates) const override
		{
			double RecordedValue = 0.0;
			if (bApplied)
			{
				RecordedValue = Key.IsAxis1D() ? Value : 1.0;
			}
			OutStates.AddDefaulted_GetRef().Value = FVector(RecordedValue, 0.0, 0.0);

			const APlayerController* const LiveController = Controller.Get();
			const UEnhancedPlayerInput* const PlayerInput = bApplied && LiveController != nullptr ? Cast<UEnhancedPlayerInput>(LiveController->PlayerInput) : nullptr;
			const FKey PairedKey = Key.GetPairedAxisKey();
			for (const FKeyReading& Reading : Readings)
			{
				FPlayCheckRecordedInputState& ReadingState = OutStates.AddDefaulted_GetRef();
				const UInputAction* const LiveAction = Reading.Action.Get();
				if (PlayerInput == nullptr || LiveAction == nullptr)
				{
					continue;
				}
				const bool bMapped = PlayerInput->GetEnhancedActionMappingsView().ContainsByPredicate(
					[this, LiveAction, &PairedKey](const FEnhancedActionKeyMapping& Mapping)
					{
						return Mapping.Action == LiveAction && (Mapping.Key == Key || (PairedKey.IsValid() && Mapping.Key == PairedKey));
					});
				const FInputActionInstance* const Instance = bMapped ? PlayerInput->FindActionInstanceData(LiveAction) : nullptr;
				if (Instance != nullptr)
				{
					ReadingState.Value = Instance->GetValue().Get<FVector>();
				}
			}
		}

		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<APawn> Pawn;
		FKey Key;
		double Value = 0.0;
		bool bApplied = false;

		// Something was sent since the last tick ran.
		bool bQueued = false;
		bool bReleaseDeferred = false;
		bool bUnreadRelease = false;

		// The ticks an axis sample was checked on, and those whose key state read something else.
		int32 CheckedSamples = 0;
		int32 MismatchedSamples = 0;
		FPlayCheckRecordedInputDesc RecordedInput;
		TArray<FKeyReading> Readings;
	};

	// The fallback: movement input and control rotation written straight onto the pawn.
	struct FDirectMotion : FPlayCheckDriveManager::FChannel
	{
		FDirectMotion(UWorld& InWorld, APlayerController& InController, APawn& InPawn, const FVector2D& InMove, const FVector2D& InTurn,
			const double InSeconds, const int32 InFrames, const int32 InFirstDeclarationIndex)
			: FChannel(TEXT("direct motion"), InSeconds, InFrames)
			, World(&InWorld)
			, Controller(&InController)
			, Pawn(&InPawn)
			, Move(InMove)
			, Turn(InTurn)
			, FirstDeclarationIndex(InFirstDeclarationIndex)
		{
			// Not an action, but held the same way: a second fallback on the same pawn would double its
			// movement input and turn rate.
			HeldKey = FString::Printf(TEXT("direct motion:%s"), *InPawn.GetPathName());
		}

		bool Apply(FString& OutError)
		{
			APlayerController* const LiveController = Controller.Get();
			APawn* const LivePawn = Pawn.Get();
			const UWorld* const LiveWorld = World.Get();
			if (LiveController == nullptr || LivePawn == nullptr || LiveWorld == nullptr || LiveController->GetPawn() != LivePawn)
			{
				OutError = FString::Printf(TEXT("%s is no longer possessed by %s"), *GetNameSafe(LivePawn), *GetNameSafe(LiveController));
				return false;
			}
			const FRotator Rotation = LiveController->GetControlRotation();
			if (!Move.IsZero())
			{
				const double YawRadians = FMath::DegreesToRadians(Rotation.Yaw);
				const double Right = Move.X;
				const double Forward = Move.Y;
				LivePawn->AddMovementInput(FVector(
					FMath::Cos(YawRadians) * Forward - FMath::Sin(YawRadians) * Right,
					FMath::Sin(YawRadians) * Forward + FMath::Cos(YawRadians) * Right,
					0.0), 1.0f, false);
			}
			if (!Turn.IsZero())
			{
				const double WorldDelta = LiveWorld->GetDeltaSeconds();
				const double CurrentPitch = FRotator::NormalizeAxis(Rotation.Pitch);
				const double Pitch = FMath::Clamp(CurrentPitch + Turn.Y * WorldDelta, -PlayCheckDrive::MaxPitchDegrees, PlayCheckDrive::MaxPitchDegrees);
				// The qualified call writes the rotation directly; a project override may restrict who can call it.
				LiveController->AController::SetControlRotation(FRotator(Pitch, Rotation.Yaw + Turn.X * WorldDelta, 0.0));
			}
			bQueued = true;
			return true;
		}

		// Taken over with the next tick's movement input and turn already applied, it applies its own first for the tick after: a
		// second application would add to the movement input and turn the view twice on one tick.
		virtual bool BeginInput(const bool bSingleFrame, FString& OutError) override { return bNextTickTakenOver || Apply(OutError); }
		virtual bool Sustain(FString& OutError) override { return Apply(OutError); }
		virtual bool Stop(FString& OutError) override { return Apply(OutError); }

		virtual bool HasQueuedInput() const override { return bQueued; }
		virtual void OnTickCarried() override { bQueued = false; }

		// Movement input and control rotation carry nothing from one tick to the next: the successor only needs to know whether the
		// next tick's have already been applied. A pawn its controller no longer possesses fails this drive on its next tick, as
		// Apply would with no successor, and so does a pawn the new drive moves for another controller.
		virtual bool CanHandOverTo(const FChannel& Successor, FString& OutReason) const override
		{
			const APlayerController* const LiveController = Controller.Get();
			const APawn* const LivePawn = Pawn.Get();
			if (LiveController == nullptr || LivePawn == nullptr || !World.IsValid() || LiveController->GetPawn() != LivePawn)
			{
				OutReason = FString::Printf(TEXT("%s is no longer possessed by %s"), *GetNameSafe(LivePawn), *GetNameSafe(LiveController));
				return false;
			}
			if (static_cast<const FDirectMotion&>(Successor).Controller.Get() != LiveController)
			{
				OutReason = FString::Printf(TEXT("it moves %s for %s, and the new drive moves it for another player controller"), *LivePawn->GetName(),
					*LiveController->GetName());
				return false;
			}
			return true;
		}

		virtual void HandOverTo(FChannel& Successor) override
		{
			static_cast<FDirectMotion&>(Successor).bQueued = bQueued;
			bQueued = false;
		}

		// Move and turn are recorded as two inputs, each only when non-zero; never compared with a game reading.
		virtual void DescribeRecordedInputs(TArray<FPlayCheckRecordedInputDesc>& OutInputs) const override
		{
			if (!Move.IsZero())
			{
				OutInputs.Add(MakeDirectInput(DirectMoveInput, FirstDeclarationIndex));
			}
			if (!Turn.IsZero())
			{
				OutInputs.Add(MakeDirectInput(DirectTurnInput, FirstDeclarationIndex));
			}
		}

		// Move as (right, forward); turn as (yaw, pitch) degrees per world second.
		virtual void GetRecordedState(TArray<FPlayCheckRecordedInputState>& OutStates) const override
		{
			if (!Move.IsZero())
			{
				OutStates.AddDefaulted_GetRef().Value = FVector(Move.X, Move.Y, 0.0);
			}
			if (!Turn.IsZero())
			{
				OutStates.AddDefaulted_GetRef().Value = FVector(Turn.X, Turn.Y, 0.0);
			}
		}

		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<APawn> Pawn;
		FVector2D Move;
		FVector2D Turn;
		int32 FirstDeclarationIndex = INDEX_NONE;

		// Applied since the last tick ran, for the next one.
		bool bQueued = false;
	};

	// The fallback: ACharacter::Jump, released once the tick that saw it has run.
	struct FDirectJump : FPlayCheckDriveManager::FChannel
	{
		FDirectJump(UWorld& InWorld, ACharacter& InCharacter, const int32 InFirstDeclarationIndex)
			: FChannel(TEXT("direct jump"), 0.0, 1)
			, World(&InWorld)
			, Character(&InCharacter)
			, FirstDeclarationIndex(InFirstDeclarationIndex)
		{
			HeldKey = FString::Printf(TEXT("direct jump:%s"), *InCharacter.GetPathName());
		}

		virtual bool BeginInput(const bool bSingleFrame, FString& OutError) override
		{
			ACharacter* const LiveCharacter = Character.Get();
			check(LiveCharacter);
			LiveCharacter->Jump();
			bPressed = true;
			return true;
		}

		virtual void FinishInput() override
		{
			if (ACharacter* const LiveCharacter = Character.Get())
			{
				LiveCharacter->StopJumping();
			}
			bPressed = false;
		}

		virtual void Abort() override
		{
			ACharacter* const LiveCharacter = Character.Get();
			if (bPressed && LiveCharacter != nullptr && World.IsValid())
			{
				LiveCharacter->StopJumping();
			}
			bPressed = false;
		}

		virtual void DescribeRecordedInputs(TArray<FPlayCheckRecordedInputDesc>& OutInputs) const override
		{
			OutInputs.Add(MakeDirectInput(DirectJumpInput, FirstDeclarationIndex));
		}

		virtual void GetRecordedState(TArray<FPlayCheckRecordedInputState>& OutStates) const override
		{
			OutStates.AddDefaulted_GetRef().Value = FVector(bPressed ? 1.0 : 0.0, 0.0, 0.0);
		}

		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<ACharacter> Character;
		bool bPressed = false;
		int32 FirstDeclarationIndex = INDEX_NONE;
	};
}

// ============================================================================
// Aims: the look steered every tick until the view is on its target.
// ============================================================================

struct FPlayCheckDriveManager::FAim
{
	// Yaw or pitch: how far a unit of its look value turns the view, as measured, and the value set for the next tick.
	struct FAxis
	{
		const TCHAR* Name = TEXT("");

		// What the axis's value is to the game: the action's x or y, or the key's name.
		FString InputName;

		// Signed: an inverted axis turns the view against its value. 0 until measured.
		double DegreesPerUnit = 0.0;
		double Probe = PlayCheckDrive::AimFirstProbe;

		// The probe goes against the angle left: each size is tried both ways before it grows.
		bool bProbeReversed = false;

		// Probed both ways up to AimMaxLookValue without the view turning: the axis is left alone from then on.
		bool bUnresponsive = false;

		// The value the next tick carries, and so, at the next advance, the value the tick that just ran carried.
		double Value = 0.0;
		int32 StalledTicks = 0;
	};

	// Reads the view and the target as the last tick left them. False, with the reason, once there is nothing to aim with or at.
	bool Measure(FRotator& OutViewRotation, FString& OutError);

	// Learns each axis's degrees per unit from the turn the view made for the value the tick that just ran carried.
	void Learn(const FRotator& ViewRotation);

	// Sets the values the next tick carries, on the axes and on the channels that send them.
	void Steer();
	void SetValues(double YawValue, double PitchValue);

	// Called by Advance once the tick has been recorded and before any channel sends its next value. False, with the reason, when
	// the aim cannot go on; bStopping says it is on target and its channels stop now.
	bool Advance(const FDrive& Drive, int64 Frame, FString& OutError);

	bool IsOnTarget() const { return ErrorDegrees >= 0.0 && ErrorDegrees <= ToleranceDegrees; }

	// On target, and still within the tolerance a tick from now, with the target moving on as it did over the last tick, were the view
	// to turn on as it did (input a game smooths, or a camera that lags, carries it on after the look stops); and, when a tick follows
	// the stop before the drive ends, were the view to stop there.
	bool IsSettledOnTarget(const FRotator& ViewRotation) const;

	// Why a drive that ended off target failed, FramesUsed ticks after it started.
	FString DescribeMiss(int64 FramesUsed) const;

	// Why an axis is no use: probed up to AimMaxLookValue without the view turning.
	FString DescribeUnresponsive(const FAxis& Axis) const;

	// What the aim measured of the game's look, for the result's notes.
	FString DescribeResponse() const;

	TWeakObjectPtr<APlayerController> Controller;
	TWeakObjectPtr<const AActor> TargetActor;
	bool bTargetsActor = false;
	FVector TargetLocation = FVector::ZeroVector;
	FString TargetName;
	double ToleranceDegrees = 1.0;

	// The channels steered: the look action, whose x and y are yaw and pitch, or the MouseX and MouseY keys.
	PlayCheckDrive::FInjectedActionInput* LookAction = nullptr;
	PlayCheckDrive::FKeyInput* YawKey = nullptr;
	PlayCheckDrive::FKeyInput* PitchKey = nullptr;

	FAxis Axes[2];
	FRotator LastViewRotation = FRotator::ZeroRotator;

	// The yaw and pitch the view turned over the tick that just ran.
	double LastTurn[2] = { 0.0, 0.0 };

	// The angle between the view and the target as last measured, its yaw and pitch still to turn, and the rotation that looks at it.
	double ErrorDegrees = -1.0;
	double AngleLeft[2] = { 0.0, 0.0 };
	FRotator WantedRotation = FRotator::ZeroRotator;

	// The point aimed at and the pawn's location as last measured, and the yaw and pitch the target moved across the view over the
	// last tick by its own motion and the pawn's, which the next value leads it by.
	TOptional<FVector> LastAimPoint;
	TOptional<FVector> LastPawnLocation;
	double TargetTurn[2] = { 0.0, 0.0 };

	// The drive's last advance comes a tick after the stop, when the look's input queues a tick ahead (a key, or forced input queued
	// after the world tick), so the result reads the view a tick later.
	bool bTrailingTick = true;

	// The world's real clock at the last advance: a frame the world did not tick (play paused in the editor) carries no turn to learn from.
	double LastWorldRealSeconds = 0.0;

	// On target: the channels stop, and the frame it was first found there.
	bool bStopping = false;
	int64 OnTargetFrame = INDEX_NONE;
};

// ============================================================================
// Drives and waits
// ============================================================================

struct FPlayCheckDriveManager::FDrive
{
	// Something the caller should know about how the drive's input will reach the game, found as it was prepared.
	struct FStartNote
	{
		FString Text;

		// Logged as a warning once per id over every drive, then as a plain log line; empty warns with every drive.
		FString WarnOnceId;

		// False for a note that only informs, such as how a hand-over landed, which is always a plain log line.
		bool bWarn = true;
	};

	int32 Id = 0;
	FString Description;
	// Logged when the drive begins, beside its start line.
	FString StartNote;
	TArray<FStartNote> StartNotes;
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<APlayerController> Controller;
	// The player the drive runs on, recorded when it is prepared so a result names it after the session has gone.
	FPlayCheckPlayerRef Player;
	TArray<TUniquePtr<FChannel>> Channels;

	// Set for an aim, which steers every channel the drive holds.
	TUniquePtr<FAim> Aim;
	int64 StartFrame = 0;
	int64 LastFrame = 0;
	double StartSeconds = 0.0;
	double StartRealSeconds = 0.0;
	double LastWorldSeconds = 0.0;
	FString CutShort;
	FString Failure;

	// Where the inputs it handed over to newer drives went, for its result. Not warnings: the caller asked for the hand-over.
	TArray<FString> HandOverNotes;
	bool bEnded = false;

	// Cancelled while RunningDrives was being walked; ended once the walk is done.
	bool bCancelRequested = false;
};

struct FPlayCheckDriveManager::FWait
{
	TWeakObjectPtr<UWorld> World;
	int64 StartFrame = 0;
	int64 LastFrame = 0;
	int64 TargetFrame = 0;
	double StartSeconds = 0.0;
	double StartRealSeconds = 0.0;
	double TargetSeconds = 0.0;
	// The world clock as last seen, and the wall clock when it last moved.
	double LastWorldSeconds = 0.0;
	double LastWorldAdvanceWallSeconds = 0.0;
	FOnWaitFinished OnFinished;
};

struct FPlayCheckDriveManager::FFinishedDrive
{
	FPlayCheckDriveResult Result;
	FString Error;
	TArray<FString> StartNotes;
};

// A release still to be sent or read. One a cancelled channel could not send at once (FChannel::TakeDeferredRelease) is sent
// on the first tick at or after AfterFrame, once the tick that reads the input it had queued has run. Every release then stays
// until the first tick at or after its AfterFrame, once the game has read it, and its channel's HeldKey stays refused until it goes.
struct FPlayCheckDriveManager::FDeferredRelease
{
	int64 AfterFrame = 0;
	TUniqueFunction<void()> SendRelease;
	FString HeldKey;
	bool bSent = false;
};

bool FPlayCheckDriveManager::FAim::Measure(FRotator& OutViewRotation, FString& OutError)
{
	const APlayerController* const LiveController = Controller.Get();
	if (LiveController == nullptr)
	{
		OutError = TEXT("the player controller it aimed went away");
		return false;
	}
	FVector AimPoint = TargetLocation;
	if (bTargetsActor)
	{
		const AActor* const Actor = TargetActor.Get();
		if (!IsValid(Actor))
		{
			OutError = FString::Printf(TEXT("%s, the actor it aimed at, is gone (destroyed, or its level streamed out)"), *TargetName);
			return false;
		}
		// The middle of its root shape (a character's capsule, a mesh), which animation does not move; for a root with no shape, the
		// middle of all its parts; for an actor with none, its location.
		const UPrimitiveComponent* const RootShape = Cast<UPrimitiveComponent>(Actor->GetRootComponent());
		if (RootShape != nullptr && !RootShape->Bounds.BoxExtent.IsNearlyZero())
		{
			AimPoint = RootShape->Bounds.Origin;
		}
		else
		{
			FVector BoundsOrigin;
			FVector BoundsExtent;
			Actor->GetActorBounds(false, BoundsOrigin, BoundsExtent);
			AimPoint = BoundsExtent.IsNearlyZero() ? Actor->GetActorLocation() : BoundsOrigin;
		}
	}
	// The view as the camera manager last updated it: where the player's window looks from, which a camera rig may offset from the pawn.
	FVector ViewLocation;
	LiveController->GetPlayerViewPoint(ViewLocation, OutViewRotation);
	const FVector ToTarget = AimPoint - ViewLocation;
	if (ToTarget.IsNearlyZero(1.0))
	{
		OutError = FString::Printf(TEXT("%s is at the player's view point itself (%s), so there is no direction to aim in"), *TargetName,
			*ViewLocation.ToCompactString());
		return false;
	}
	WantedRotation = ToTarget.Rotation();
	ErrorDegrees = PlayCheckDrive::DegreesBetween(OutViewRotation.Vector(), ToTarget.GetSafeNormal());
	AngleLeft[0] = FRotator::NormalizeAxis(WantedRotation.Yaw - OutViewRotation.Yaw);
	AngleLeft[1] = WantedRotation.Pitch - FRotator::NormalizeAxis(OutViewRotation.Pitch);
	// Where the target was, seen from where the view would be had only the pawn moved: what the view's own turning moves (a camera
	// boom swinging round) is left out, and what the target and the pawn moved is led.
	const APawn* const Pawn = LiveController->GetPawnOrSpectator();
	const FVector PawnLocation = Pawn != nullptr ? Pawn->GetActorLocation() : ViewLocation;
	const FVector PawnMove = PawnLocation - LastPawnLocation.Get(PawnLocation);
	const FRotator WantedBefore = (LastAimPoint.Get(AimPoint) - (ViewLocation - PawnMove)).Rotation();
	TargetTurn[0] = FRotator::NormalizeAxis(WantedRotation.Yaw - WantedBefore.Yaw);
	TargetTurn[1] = WantedRotation.Pitch - WantedBefore.Pitch;
	LastAimPoint = AimPoint;
	LastPawnLocation = PawnLocation;
	return true;
}

bool FPlayCheckDriveManager::FAim::IsSettledOnTarget(const FRotator& ViewRotation) const
{
	if (!IsOnTarget())
	{
		return false;
	}
	const FVector TargetNext = FRotator(WantedRotation.Pitch + TargetTurn[1], WantedRotation.Yaw + TargetTurn[0], 0.0).Vector();
	const FVector ViewTurnedOn = FRotator(ViewRotation.Pitch + LastTurn[1], ViewRotation.Yaw + LastTurn[0], 0.0).Vector();
	return (!bTrailingTick || PlayCheckDrive::DegreesBetween(ViewRotation.Vector(), TargetNext) <= ToleranceDegrees)
		&& PlayCheckDrive::DegreesBetween(ViewTurnedOn, TargetNext) <= ToleranceDegrees;
}

void FPlayCheckDriveManager::FAim::Learn(const FRotator& ViewRotation)
{
	const double Turned[2] = { FRotator::NormalizeAxis(ViewRotation.Yaw - LastViewRotation.Yaw), FRotator::NormalizeAxis(ViewRotation.Pitch - LastViewRotation.Pitch) };
	LastViewRotation = ViewRotation;
	LastTurn[0] = Turned[0];
	LastTurn[1] = Turned[1];
	for (int32 AxisIndex = 0; AxisIndex < 2; ++AxisIndex)
	{
		FAxis& Axis = Axes[AxisIndex];
		if (Axis.Value == 0.0)
		{
			Axis.StalledTicks = 0;
			continue;
		}
		const bool bVisible = FMath::Abs(Turned[AxisIndex]) >= PlayCheckDrive::AimMinVisibleTurnDegrees;
		if (Axis.DegreesPerUnit == 0.0)
		{
			if (bVisible)
			{
				Axis.DegreesPerUnit = Turned[AxisIndex] / Axis.Value;
				UE_LOGF(LogPlayCheck, Log, "aim at %ls: %ls %g turned the view %.3f degrees of %ls, so %.4g degrees per unit", *TargetName, *Axis.InputName,
					Axis.Value, Turned[AxisIndex], Axis.Name, Axis.DegreesPerUnit);
				continue;
			}
			// The other way next: before its direction is known, an axis can push a view held at a limit (a pitch clamp, an inverted
			// pitch) further into it, and only the other way turns it.
			if (!Axis.bProbeReversed)
			{
				Axis.bProbeReversed = true;
				continue;
			}
			Axis.bProbeReversed = false;
			if (Axis.Probe >= PlayCheckDrive::AimMaxLookValue)
			{
				Axis.bUnresponsive = true;
				UE_LOGF(LogPlayCheck, Log, "aim at %ls: %ls; the axis is left alone", *TargetName, *DescribeUnresponsive(Axis));
				continue;
			}
			Axis.Probe = FMath::Min(Axis.Probe * PlayCheckDrive::AimProbeGrowth, PlayCheckDrive::AimMaxLookValue);
			UE_LOGF(LogPlayCheck, Verbose, "aim at %ls: %ls %g turned the view %.3f degrees of %ls, too little to measure; probing with %g", *TargetName,
				*Axis.InputName, Axis.Value, Turned[AxisIndex], Axis.Name, Axis.Probe);
			continue;
		}
		// A value asking for less than a visible turn says nothing the noise of a moving camera would not drown.
		if (FMath::Abs(Axis.Value * Axis.DegreesPerUnit) < PlayCheckDrive::AimMinVisibleTurnDegrees)
		{
			Axis.StalledTicks = 0;
			continue;
		}
		if (!bVisible)
		{
			++Axis.StalledTicks;
			continue;
		}
		Axis.StalledTicks = 0;
		const double Measured = Turned[AxisIndex] / Axis.Value;
		Axis.DegreesPerUnit = Measured * Axis.DegreesPerUnit > 0.0 ? 0.5 * (Axis.DegreesPerUnit + Measured) : Measured;
	}
}

void FPlayCheckDriveManager::FAim::Steer()
{
	double Values[2] = { 0.0, 0.0 };
	for (int32 AxisIndex = 0; AxisIndex < 2; ++AxisIndex)
	{
		const FAxis& Axis = Axes[AxisIndex];
		if (Axis.bUnresponsive)
		{
			continue;
		}
		const double Left = AngleLeft[AxisIndex];
		const bool bNeedsTurn = FMath::Abs(Left) > 0.5 * ToleranceDegrees;
		if (Axis.DegreesPerUnit == 0.0)
		{
			Values[AxisIndex] = bNeedsTurn ? FMath::Sign(Left) * (Axis.bProbeReversed ? -1.0 : 1.0) * Axis.Probe : 0.0;
			continue;
		}
		// A moving target is led by the turn it made over the last tick, so the view keeps up with it rather than trailing it.
		const double Turn = FMath::Clamp((bNeedsTurn ? Left * PlayCheckDrive::AimLoopGain : 0.0) + TargetTurn[AxisIndex], -PlayCheckDrive::AimMaxTurnDegrees,
			PlayCheckDrive::AimMaxTurnDegrees);
		Values[AxisIndex] = FMath::Clamp(Turn / Axis.DegreesPerUnit, -PlayCheckDrive::AimMaxLookValue, PlayCheckDrive::AimMaxLookValue);
	}
	SetValues(Values[0], Values[1]);
}

void FPlayCheckDriveManager::FAim::SetValues(const double YawValue, const double PitchValue)
{
	Axes[0].Value = YawValue;
	Axes[1].Value = PitchValue;
	if (LookAction != nullptr)
	{
		LookAction->Value = FVector(YawValue, PitchValue, 0.0);
		return;
	}
	check(YawKey && PitchKey);
	YawKey->Value = YawValue;
	PitchKey->Value = PitchValue;
}

bool FPlayCheckDriveManager::FAim::Advance(const FDrive& Drive, const int64 Frame, FString& OutError)
{
	FRotator ViewRotation;
	if (!Measure(ViewRotation, OutError))
	{
		return false;
	}
	const bool bSteering = LookAction != nullptr
		? LookAction->State == FChannel::EState::Running
		: YawKey->State == FChannel::EState::Running || PitchKey->State == FChannel::EState::Running;
	// The world did not tick (play paused in the editor), or ticked paused, which runs no look bindings: nothing sent was read, so
	// nothing is learned, and no value is held over it, or the ones sent meanwhile would pile up for the tick that reads them.
	const UWorld* const World = Drive.World.Get();
	check(World);
	const double WorldRealSeconds = World->GetRealTimeSeconds();
	const bool bWorldTicked = WorldRealSeconds != LastWorldRealSeconds && !World->IsPaused();
	LastWorldRealSeconds = WorldRealSeconds;
	if (!bWorldTicked)
	{
		if (bSteering && !bStopping)
		{
			SetValues(0.0, 0.0);
		}
		return true;
	}
	Learn(ViewRotation);
	if (bStopping || !bSteering)
	{
		return true;
	}
	if (IsSettledOnTarget(ViewRotation))
	{
		SetValues(0.0, 0.0);
		bStopping = true;
		OnTargetFrame = Frame;
		UE_LOGF(LogPlayCheck, Log, "drive %d on player %d: on target on frame %lld, %.2f degrees from %ls after %lld frame(s)", Drive.Id, Drive.Player.Number,
			Frame, ErrorDegrees, *TargetName, Frame - Drive.StartFrame);
		return true;
	}
	// An axis that does not turn the view is left alone while the other closes the angle; with none left that can, the aim fails now.
	const FAxis* Unresponsive = nullptr;
	bool bAnyAxisTurns = false;
	for (int32 AxisIndex = 0; AxisIndex < 2; ++AxisIndex)
	{
		if (FMath::Abs(AngleLeft[AxisIndex]) <= 0.5 * ToleranceDegrees)
		{
			continue;
		}
		if (Axes[AxisIndex].bUnresponsive)
		{
			Unresponsive = &Axes[AxisIndex];
		}
		else
		{
			bAnyAxisTurns = true;
		}
	}
	if (Unresponsive != nullptr && !bAnyAxisTurns)
	{
		OutError = FString::Printf(TEXT("%s; it stopped %.2f degrees from %s (yaw %.2f, pitch %.2f left, tolerance %g)"), *DescribeUnresponsive(*Unresponsive),
			ErrorDegrees, *TargetName, AngleLeft[0], AngleLeft[1], ToleranceDegrees);
		return false;
	}
	Steer();
	UE_LOGF(LogPlayCheck, Verbose, "drive %d on player %d: frame %lld, %.2f degrees from %ls (yaw %.2f, pitch %.2f left); next %ls %g, %ls %g", Drive.Id,
		Drive.Player.Number, Frame, ErrorDegrees, *TargetName, AngleLeft[0], AngleLeft[1], *Axes[0].InputName, Axes[0].Value, *Axes[1].InputName, Axes[1].Value);
	return true;
}

FString FPlayCheckDriveManager::FAim::DescribeMiss(const int64 FramesUsed) const
{
	if (OnTargetFrame != INDEX_NONE)
	{
		return FString::Printf(TEXT("it was on target on frame %lld, but the view was %.2f degrees from %s (yaw %.2f, pitch %.2f) once its look input ")
			TEXT("stopped -- the target moved on, or something other than the look turns the view (camera lag or smoothing, the game itself)"), OnTargetFrame,
			ErrorDegrees, *TargetName, AngleLeft[0], AngleLeft[1]);
	}
	FString Stalled;
	for (const FAxis& Axis : Axes)
	{
		if (Axis.bUnresponsive)
		{
			Stalled += FString::Printf(TEXT("; %s"), *DescribeUnresponsive(Axis));
		}
		else if (Axis.StalledTicks >= PlayCheckDrive::AimStalledTicks)
		{
			Stalled += FString::Printf(TEXT("; the view stopped turning in %s, as at a limit the game holds it to"), Axis.Name);
		}
	}
	return FString::Printf(TEXT("its %lld frame(s) ran out %.2f degrees from %s (yaw %.2f, pitch %.2f left, tolerance %g)%s -- give it more frames or a ")
		TEXT("wider tolerance"), FramesUsed, ErrorDegrees, *TargetName, AngleLeft[0], AngleLeft[1], ToleranceDegrees, *Stalled);
}

FString FPlayCheckDriveManager::FAim::DescribeUnresponsive(const FAxis& Axis) const
{
	const APlayerController* const LiveController = Controller.Get();
	check(LiveController);
	const APawn* const Pawn = LiveController->GetPawn();
	const AActor* const ViewTarget = LiveController->GetViewTarget();
	const FString ViewHint = Pawn != nullptr && ViewTarget != Pawn
		? FString::Printf(TEXT("; the view is %s's, not the possessed pawn's (FrameActor moves it)"), *GetNameSafe(ViewTarget))
		: FString();
	return FString::Printf(TEXT("the view did not turn in %s for %s values up to %g either way (it is at pitch %.1f) -- the game does not turn ")
		TEXT("the view with this input%s%s, or holds it at a limit"), Axis.Name, *Axis.InputName, Axis.Probe, FRotator::NormalizeAxis(LastViewRotation.Pitch),
		LiveController->IsLookInputIgnored() ? TEXT("; the controller ignores look input (IgnoreLookInput)") : TEXT(""), *ViewHint);
}

FString FPlayCheckDriveManager::FAim::DescribeResponse() const
{
	TArray<FString> Measured;
	for (const FAxis& Axis : Axes)
	{
		Measured.Add(Axis.DegreesPerUnit != 0.0
			? FString::Printf(TEXT("%s %.4g degrees per unit of %s"), Axis.Name, Axis.DegreesPerUnit, *Axis.InputName)
			: FString::Printf(TEXT("%s not measured (%s)"), Axis.Name, *Axis.InputName));
	}
	return FString::Printf(TEXT("look response measured: %s"), *FString::Join(Measured, TEXT(", ")));
}

FPlayCheckDriveManager::FPlayCheckDriveManager() = default;
FPlayCheckDriveManager::~FPlayCheckDriveManager()
{
	// A manager destroyed with work still running (a test's own manager, or one never shut down) hands the throttles back.
	if (bThrottleLifted)
	{
		RunningDrives.Reset();
		RunningWaits.Reset();
		UpdateThrottleOptOut();
	}
}

FString FPlayCheckDriveManager::FInjectionRequest::GetInputName() const
{
	return Action != nullptr ? Action->GetName() : Key.GetFName().ToString();
}

bool FPlayCheckDriveManager::ValidateBudget(const TCHAR* const What, const double Seconds, const int32 Frames, FString& OutError)
{
	if (!FMath::IsFinite(Seconds) || Seconds < 0.0)
	{
		OutError = FString::Printf(TEXT("%s: seconds must be a finite number >= 0, got %g"), What, Seconds);
		return false;
	}
	if (Frames < 0)
	{
		OutError = FString::Printf(TEXT("%s: frames must be a whole number >= 0, got %d"), What, Frames);
		return false;
	}
	if (Seconds == 0.0 && Frames == 0)
	{
		OutError = FString::Printf(TEXT("%s: pass seconds > 0 (world seconds) or frames > 0; whichever is reached first ends it"), What);
		return false;
	}
	if (Seconds > MaxDriveSeconds)
	{
		OutError = FString::Printf(TEXT("%s: seconds must not exceed %g, got %g"), What, MaxDriveSeconds, Seconds);
		return false;
	}
	if (Frames > MaxDriveFrames)
	{
		OutError = FString::Printf(TEXT("%s: frames must not exceed %d, got %d"), What, MaxDriveFrames, Frames);
		return false;
	}
	return true;
}

FPlayCheckDriveManager::FPreparedDrive::FPreparedDrive() = default;
FPlayCheckDriveManager::FPreparedDrive::~FPreparedDrive() = default;
FPlayCheckDriveManager::FPreparedDrive::FPreparedDrive(FPreparedDrive&& Other) = default;
FPlayCheckDriveManager::FPreparedDrive& FPlayCheckDriveManager::FPreparedDrive::operator=(FPreparedDrive&& Other) = default;

int32 FPlayCheckDriveManager::StartInjection(UWorld& World, APlayerController& Controller, const TArray<FInjectionRequest>& Requests,
	const FString& Description, FString& OutError)
{
	TArray<FPreparedDrive> Batch;
	if (!PrepareInjection(World, Controller, Requests, Description, Batch.AddDefaulted_GetRef(), OutError))
	{
		return 0;
	}
	const TArray<int32> DriveIds = BeginBatch(MoveTemp(Batch), OutError);
	return DriveIds.IsEmpty() ? 0 : DriveIds[0];
}

int32 FPlayCheckDriveManager::StartDirect(UWorld& World, APlayerController& Controller, APawn& Pawn, const FVector2D& Move,
	const FVector2D& Turn, const bool bJump, const double Seconds, const int32 Frames, FString& OutError)
{
	TArray<FPreparedDrive> Batch;
	if (!PrepareDirect(World, Controller, Pawn, Move, Turn, bJump, Seconds, Frames, Batch.AddDefaulted_GetRef(), OutError))
	{
		return 0;
	}
	const TArray<int32> DriveIds = BeginBatch(MoveTemp(Batch), OutError);
	return DriveIds.IsEmpty() ? 0 : DriveIds[0];
}

void FPlayCheckDriveManager::RecordPlayer(FDrive& Drive, UWorld& World, APlayerController& Controller)
{
	Drive.World = &World;
	Drive.Controller = &Controller;
	// The player is what the input display and input record attribute a drive's inputs to, and what every result names.
	FPlayCheckPlayer Player;
	const bool bFoundPlayer = UE::PlayCheck::FindPlayerForWorld(World, Player);
	ensureMsgf(bFoundPlayer, TEXT("drive (%s): world %s belongs to no PIE or Game context"), *Drive.Description, *World.GetName());
	Player.World = &World;
	Player.Controller = &Controller;
	Drive.Player = UE::PlayCheck::MakePlayerRef(Player);
}

bool FPlayCheckDriveManager::PrepareInjection(UWorld& World, APlayerController& Controller, const TArray<FInjectionRequest>& Requests,
	const FString& Description, FPreparedDrive& OutDrive, FString& OutError)
{
	check(!Requests.IsEmpty());
	TUniquePtr<FDrive> Drive = MakeUnique<FDrive>();
	Drive->Description = Description;
	RecordPlayer(*Drive, World, Controller);
	const int32 PlayerNumber = Drive->Player.Number;
	// Every input goes to a local player. A controller another controller has taken its local player from (the debug camera
	// does) belongs to nobody: its input is never processed, and every such controller's inputs would be held under one name.
	const ULocalPlayer* const LocalPlayer = Controller.GetLocalPlayer();
	if (LocalPlayer == nullptr)
	{
		OutError = FString::Printf(TEXT("player %d: %s has no local player (another controller may have taken it, as the debug camera does), so no ")
			TEXT("input sent to it reaches a player"), PlayerNumber, *Controller.GetName());
		return false;
	}
	UEnhancedInputLocalPlayerSubsystem* const Subsystem = GetEnhancedInputSubsystem(Controller);
	const bool bInjectsAction = Requests.ContainsByPredicate([](const FInjectionRequest& Request) { return Request.Action != nullptr; });
	if (bInjectsAction && Subsystem == nullptr)
	{
		OutError = FString::Printf(TEXT("player %d: %s's local player has no Enhanced Input subsystem to inject into"), PlayerNumber, *Controller.GetName());
		return false;
	}
	const bool bDrivesKey = Requests.ContainsByPredicate([](const FInjectionRequest& Request) { return Request.Key.IsValid(); });
	if (bDrivesKey && Controller.PlayerInput == nullptr)
	{
		OutError = FString::Printf(TEXT("player %d: %s has no player input yet, so there is no key state to drive"), PlayerNumber, *Controller.GetName());
		return false;
	}

	// The record orders inputs by where the player's applied mappings declare them; keys, which no mapping declares one
	// by one, after every mapped action.
	const TArray<FPlayCheckInputAction> MappedActions = GetActiveInputActions(Controller);
	const TArray<FPlayCheckDebugBinding> DebugBindings = bDrivesKey ? GetDebugBindings(Controller) : TArray<FPlayCheckDebugBinding>();
	TSet<const UInputAction*> NamedActions;
	TSet<FKey> NamedKeys;
	for (const FInjectionRequest& Request : Requests)
	{
		check((Request.Action != nullptr) != Request.Key.IsValid());
		// A budget that can never be spent would hold the input until the safety ceiling.
		FString BudgetError;
		if (!ValidateBudget(*Description, Request.Seconds, Request.Frames, BudgetError))
		{
			OutError = FString::Printf(TEXT("player %d: %s"), PlayerNumber, *BudgetError);
			return false;
		}
		bool bAlreadyNamed = false;
		if (Request.Key.IsValid())
		{
			NamedKeys.Add(Request.Key, &bAlreadyNamed);
			if (bAlreadyNamed)
			{
				OutError = FString::Printf(TEXT("player %d: %s: %s is named more than once; name each action and key once"), PlayerNumber, *Description,
					*Request.GetInputName());
				return false;
			}
			// The game's reading of every action the key reaches is recorded beside the key, so the display can light those
			// actions with what the game read rather than show the key on its own.
			const TArray<int32> ReachedIndices = FindReachedActions(MappedActions, Request.Key);
			TArray<PlayCheckDrive::FKeyReading> Readings;
			TArray<FString> ReachedNames;
			for (const int32 MappedIndex : ReachedIndices)
			{
				const FPlayCheckInputAction& Reached = MappedActions[MappedIndex];
				check(Reached.Action);
				Readings.Add({ Reached.Action, PlayCheckDrive::MakeKeyReachInput(*Reached.Action, Request.Key, MappedIndex, PlayCheckDrive::MapsGamepadTrigger(Reached)) });
				ReachedNames.Add(Reached.Action->GetName());
			}
			if (ReachedNames.IsEmpty())
			{
				UE_LOGF(LogPlayCheck, Verbose, "player %d: %ls: %ls reaches no mapped action, so it shows as a control of its own", PlayerNumber, *Description,
					*Request.Key.GetFName().ToString());
			}
			else
			{
				UE_LOGF(LogPlayCheck, Verbose, "player %d: %ls: %ls reaches %ls, whose readings are recorded beside it", PlayerNumber, *Description,
					*Request.Key.GetFName().ToString(), *FString::Join(ReachedNames, TEXT(", ")));
			}
			TUniquePtr<PlayCheckDrive::FKeyInput> Channel = MakeUnique<PlayCheckDrive::FKeyInput>(Controller, Request.Key, Request.Value.X, Request.Seconds,
				Request.Frames, Request.AskedName, MappedActions.Num(), Readings);
			// A drive's release would end that hold under its holder. A key PlayCheck holds is taken over or refused by BeginBatch,
			// and one it has just released is refused there, naming why.
			if (!Request.Key.IsAxis1D() && !HeldInputs.Contains(Channel->HeldKey) && !IsReleasePending(Channel->HeldKey)
				&& PlayCheckDrive::IsButtonDownOrPending(*Controller.PlayerInput, Request.Key))
			{
				OutError = FString::Printf(TEXT("player %d: %s is already held down by something other than PlayCheck (a person at the keyboard or pad, ")
					TEXT("another input tool); driving it would release it under them when the drive ends -- drive it once it is up"), PlayerNumber, *Channel->Name);
				return false;
			}
			// A real press runs the key's debug exec bindings, so a driven one does too; the axis samples a driven axis key sends
			// run none. Each is noted whatever modifiers are held now, since they may be held by the time it is pressed.
			if (!Request.Key.IsAxis1D())
			{
				for (const FPlayCheckDebugBinding& Binding : DebugBindings)
				{
					if (Binding.Key != Request.Key)
					{
						continue;
					}
					const FString WithModifiers = Binding.Modifiers.IsEmpty() ? FString() : FString::Printf(TEXT(" (with %s held)"), *PlayCheckDrive::JoinKeyNames(Binding.Modifiers));
					Drive->StartNotes.Add({
						.Text = FString::Printf(TEXT("%s has the debug exec binding '%s'%s, which a press runs as the real key's would when it is the ")
							TEXT("key's last binding the held modifiers match (-NoDebugExecBindings turns them off)"), *Channel->Name, *Binding.Command, *WithModifiers),
						.WarnOnceId = FString::Printf(TEXT("%s|%s"), *Channel->Name, *Binding.Command) });
				}
			}
			// The same input reaches the action twice, which Enhanced Input combines each tick. An axis key also feeds its paired
			// 2D axis (MouseX feeds Mouse2D), which may be the key mapped.
			for (const FInjectionRequest& Other : Requests)
			{
				const FPlayCheckInputAction* const Mapped = Other.Action != nullptr
					? MappedActions.FindByPredicate([&Other](const FPlayCheckInputAction& Candidate) { return Candidate.Action == Other.Action; })
					: nullptr;
				if (Mapped != nullptr && PlayCheckDrive::KeyReachesAction(*Mapped, Request.Key))
				{
					Drive->StartNotes.Add({ .Text = FString::Printf(TEXT("%s is mapped to %s, which this drive also injects: both reach the action, which ")
						TEXT("takes the larger of the two each tick, or their sum if it accumulates"), *Channel->Name, *Other.Action->GetName()) });
				}
			}
			Drive->Channels.Add(MoveTemp(Channel));
			continue;
		}
		// Every request that names no key names an action.
		check(Request.Action);
		NamedActions.Add(Request.Action, &bAlreadyNamed);
		if (bAlreadyNamed)
		{
			OutError = FString::Printf(TEXT("player %d: %s: %s is named more than once; name each action and key once"), PlayerNumber, *Description,
				*Request.GetInputName());
			return false;
		}
		const int32 MappedIndex = MappedActions.IndexOfByPredicate(
			[&Request](const FPlayCheckInputAction& Mapped) { return Mapped.Action == Request.Action; });
		const bool bTriggerAxis = MappedIndex != INDEX_NONE && PlayCheckDrive::MapsGamepadTrigger(MappedActions[MappedIndex]);
		TUniquePtr<PlayCheckDrive::FInjectedActionInput> Channel = MakeUnique<PlayCheckDrive::FInjectedActionInput>(*Subsystem, Controller, *Request.Action,
			Request.Value, Request.Seconds, Request.Frames, Request.AskedName, MappedIndex != INDEX_NONE ? MappedIndex : MappedActions.Num(), bTriggerAxis);
		// What something other than PlayCheck injects into the action's slot. A slot PlayCheck holds is taken over or refused by
		// BeginBatch, naming the drive.
		const ::FInjectedInput* const ForeignSlot = HeldInputs.Contains(Channel->HeldKey)
			? nullptr
			: Subsystem->GetActiveContinuousInputInjections().Find(Request.Action);
		if (ForeignSlot != nullptr)
		{
			if (!Channel->IsLastFrame(1, 0.0, World.GetDeltaSeconds()))
			{
				OutError = FString::Printf(TEXT("player %d: %s is already being injected by something other than PlayCheck (another input tool, a script ")
					TEXT("or the game itself; %s). Holding it would overwrite that injection, and that tool's own release would end this drive. PlayCheck ")
					TEXT("cannot stop it and ReleaseInputs does not -- wait for whatever injects it to stop"), PlayerNumber, *Request.Action->GetName(),
					*PlayCheckDrive::DescribeInjectionSlot(*ForeignSlot));
				return false;
			}
			// A one-frame drive is injected once, beside the slot, and Enhanced Input combines the two on that tick.
			if (Request.Action->ValueType == EInputActionValueType::Boolean && !ForeignSlot->RawValue.Get<FVector>().IsZero())
			{
				OutError = FString::Printf(TEXT("player %d: %s is already being injected pressed by something other than PlayCheck (%s), so a press would ")
					TEXT("merge with that one and the game would see no new press -- wait for whatever injects it to stop"), PlayerNumber,
					*Request.Action->GetName(), *PlayCheckDrive::DescribeInjectionSlot(*ForeignSlot));
				return false;
			}
			Channel->bContested = true;
			Drive->StartNotes.Add({ .Text = FString::Printf(TEXT("%s is also being injected by something other than PlayCheck (%s): Enhanced Input ")
				TEXT("combines the two on its one frame, so whether the game read this drive's value is not recorded"), *Channel->Name,
				*PlayCheckDrive::DescribeInjectionSlot(*ForeignSlot)) });
		}
		Drive->Channels.Add(MoveTemp(Channel));
	}

	// Input a real player could not give right now reaches the game anyway.
	if (Controller.ShouldSuppressLegacyInputDelegates())
	{
		Drive->StartNotes.Add({ .Text = FString::Printf(TEXT("%s's input mode (UI only, or a CommonUI menu) keeps a real player's input from the game, ")
			TEXT("and this drive's reaches it anyway%s"), *Controller.GetName(),
			bDrivesKey ? TEXT("; the mode mutes legacy bindings, so a driven key runs only its Enhanced Input mappings") : TEXT("")) });
	}
	if (LocalPlayer->ViewportClient != nullptr && LocalPlayer->ViewportClient->IgnoreInput())
	{
		Drive->StartNotes.Add({ .Text = TEXT("the game viewport ignores input (UGameViewportClient::SetIgnoreInput), so a real player's would not reach ")
			TEXT("the game; this drive's does") });
	}
	OutDrive.Drive = MoveTemp(Drive);
	return true;
}

bool FPlayCheckDriveManager::PrepareDirect(UWorld& World, APlayerController& Controller, APawn& Pawn, const FVector2D& Move,
	const FVector2D& Turn, const bool bJump, const double Seconds, const int32 Frames, FPreparedDrive& OutDrive, FString& OutError)
{
	TUniquePtr<FDrive> Drive = MakeUnique<FDrive>();
	Drive->Description = FString::Printf(TEXT("drive_direct move=%s turn=%s jump=%d"), *Move.ToString(), *Turn.ToString(), bJump ? 1 : 0);
	RecordPlayer(*Drive, World, Controller);
	const int32 PlayerNumber = Drive->Player.Number;
	if (!FMath::IsFinite(Move.X) || !FMath::IsFinite(Move.Y) || !FMath::IsFinite(Turn.X) || !FMath::IsFinite(Turn.Y))
	{
		OutError = FString::Printf(TEXT("player %d: drive_direct: move and turn must be finite, got move=%s turn=%s"), PlayerNumber, *Move.ToString(), *Turn.ToString());
		return false;
	}
	const bool bMoving = !Move.IsZero() || !Turn.IsZero();
	if (!bMoving && !bJump)
	{
		OutError = FString::Printf(TEXT("player %d: drive_direct: nothing to do -- pass a non-zero move or turn, or jump"), PlayerNumber);
		return false;
	}

	// Recorded after every mapped action: the direct fallback is in no mapping.
	const int32 DirectDeclarationIndex = GetActiveInputActions(Controller).Num();
	if (bMoving)
	{
		FString BudgetError;
		if (!ValidateBudget(TEXT("drive_direct"), Seconds, Frames, BudgetError))
		{
			OutError = FString::Printf(TEXT("player %d: %s"), PlayerNumber, *BudgetError);
			return false;
		}
		Drive->Channels.Add(MakeUnique<PlayCheckDrive::FDirectMotion>(World, Controller, Pawn, Move, Turn, Seconds, Frames, DirectDeclarationIndex));
	}
	if (bJump)
	{
		ACharacter* const Character = Cast<ACharacter>(&Pawn);
		if (Character == nullptr)
		{
			OutError = FString::Printf(TEXT("player %d: drive_direct jump: %s is a %s, not a Character, so it has no Jump"),
				PlayerNumber, *Pawn.GetName(), *Pawn.GetClass()->GetName());
			return false;
		}
		Drive->Channels.Add(MakeUnique<PlayCheckDrive::FDirectJump>(World, *Character, DirectDeclarationIndex));
	}
	Drive->StartNote = FString::Printf(TEXT("drive_direct moves %s directly (AddMovementInput, SetControlRotation, Jump) -- the project's input bindings do NOT run"),
		*Pawn.GetName());
	OutDrive.Drive = MoveTemp(Drive);
	return true;
}

bool FPlayCheckDriveManager::ValidateAimTolerance(const double ToleranceDegrees, FString& OutError)
{
	if (!FMath::IsFinite(ToleranceDegrees) || ToleranceDegrees < MinAimToleranceDegrees || ToleranceDegrees > MaxAimToleranceDegrees)
	{
		OutError = FString::Printf(TEXT("the tolerance must be %g..%g degrees, got %g"), MinAimToleranceDegrees, MaxAimToleranceDegrees, ToleranceDegrees);
		return false;
	}
	return true;
}

bool FPlayCheckDriveManager::PrepareAim(UWorld& World, APlayerController& Controller, const FAimRequest& Request, const FString& Description,
	FPreparedDrive& OutDrive, FString& OutError)
{
	FString ToleranceError;
	if (!ValidateAimTolerance(Request.ToleranceDegrees, ToleranceError))
	{
		OutError = FString::Printf(TEXT("%s: %s"), *Description, *ToleranceError);
		return false;
	}
	const UInputAction* const LookAction = Request.LookAction;
	if (LookAction != nullptr && LookAction->ValueType != EInputActionValueType::Axis2D && LookAction->ValueType != EInputActionValueType::Axis3D)
	{
		OutError = FString::Printf(TEXT("%s: %s is %s %s action, and an aim turns the view's yaw with a look action's x and its pitch with its y -- name a 2D look action"),
			*Description, *LookAction->GetName(), LookAction->ValueType == EInputActionValueType::Boolean ? TEXT("a") : TEXT("an"), GetValueTypeName(*LookAction));
		return false;
	}
	// A weak pointer never set aims at the location; one set to an actor since destroyed is refused.
	const bool bTargetsActor = !Request.Actor.IsExplicitlyNull();
	if (bTargetsActor && !Request.Actor.IsValid())
	{
		OutError = FString::Printf(TEXT("%s: the actor to aim at is gone"), *Description);
		return false;
	}
	if (!bTargetsActor && Request.Location.ContainsNaN())
	{
		OutError = FString::Printf(TEXT("%s: the location must be finite, got %s"), *Description, *Request.Location.ToString());
		return false;
	}

	TArray<FInjectionRequest> Requests;
	if (LookAction != nullptr)
	{
		FInjectionRequest& Look = Requests.AddDefaulted_GetRef();
		Look.Action = LookAction;
		Look.Frames = Request.Frames;
		Look.AskedName = Request.AskedName;
	}
	else
	{
		for (const FKey& Key : { EKeys::MouseX, EKeys::MouseY })
		{
			FInjectionRequest& Look = Requests.AddDefaulted_GetRef();
			Look.Key = Key;
			Look.Frames = Request.Frames;
			Look.AskedName = Key.GetFName().ToString();
		}
	}
	if (!PrepareInjection(World, Controller, Requests, Description, OutDrive, OutError))
	{
		return false;
	}

	FDrive& Drive = *OutDrive.Drive;
	TUniquePtr<FAim> Aim = MakeUnique<FAim>();
	Aim->Controller = &Controller;
	Aim->TargetActor = Request.Actor;
	Aim->bTargetsActor = bTargetsActor;
	Aim->TargetLocation = Request.Location;
	Aim->TargetName = bTargetsActor ? Request.Actor->GetName() : Request.Location.ToCompactString();
	Aim->ToleranceDegrees = Request.ToleranceDegrees;
	Aim->LastWorldRealSeconds = World.GetRealTimeSeconds();
	for (const TUniquePtr<FChannel>& Channel : Drive.Channels)
	{
		Channel->bSteered = true;
	}
	// PrepareInjection makes one channel per request, in order.
	if (LookAction != nullptr)
	{
		check(Drive.Channels.Num() == 1);
		Aim->LookAction = static_cast<PlayCheckDrive::FInjectedActionInput*>(Drive.Channels[0].Get());
		Aim->bTrailingTick = !Aim->LookAction->bReassertedAtConsumeTime;
		Aim->Axes[0] = { .Name = TEXT("yaw"), .InputName = FString::Printf(TEXT("%s x"), *LookAction->GetName()) };
		Aim->Axes[1] = { .Name = TEXT("pitch"), .InputName = FString::Printf(TEXT("%s y"), *LookAction->GetName()) };
	}
	else
	{
		check(Drive.Channels.Num() == 2);
		Aim->YawKey = static_cast<PlayCheckDrive::FKeyInput*>(Drive.Channels[0].Get());
		Aim->PitchKey = static_cast<PlayCheckDrive::FKeyInput*>(Drive.Channels[1].Get());
		Aim->Axes[0] = { .Name = TEXT("yaw"), .InputName = Aim->YawKey->Name };
		Aim->Axes[1] = { .Name = TEXT("pitch"), .InputName = Aim->PitchKey->Name };
	}

	FRotator ViewRotation;
	FString MeasureError;
	if (!Aim->Measure(ViewRotation, MeasureError))
	{
		OutError = FString::Printf(TEXT("player %d: %s: %s"), Drive.Player.Number, *Description, *MeasureError);
		OutDrive = FPreparedDrive();
		return false;
	}
	Aim->LastViewRotation = ViewRotation;
	// Whether it is on target is decided once a tick has run: a view on target now may not be once a moving target has moved on.
	Aim->Steer();
	UE_LOGF(LogPlayCheck, Log, "player %d: %ls: the view (%ls) is %.2f degrees from the target, %.2f of yaw and %.2f of pitch, steered through %ls and %ls",
		Drive.Player.Number, *Description, *ViewRotation.ToCompactString(), Aim->ErrorDegrees, Aim->AngleLeft[0], Aim->AngleLeft[1], *Aim->Axes[0].InputName,
		*Aim->Axes[1].InputName);
	Drive.Aim = MoveTemp(Aim);
	return true;
}

FString FPlayCheckDriveManager::DescribeHeldInput(const FDrive& Drive, const FChannel& Channel, int32& OutHolderId) const
{
	OutHolderId = 0;
	// Driven now, its first input would land on the tick that reads the release of the drive that just held it, or that drive's
	// queued input, and merge with it.
	if (const FDeferredRelease* const Pending = DeferredReleases.FindByPredicate(
		[&Channel](const FDeferredRelease& Deferred) { return Deferred.HeldKey == Channel.HeldKey; }))
	{
		// Waits complete after the releases of the same tick are dealt with. One sent goes on the first tick at or after its
		// AfterFrame; one not sent yet is sent on that tick and goes on the next.
		const int64 FramesToWait = FMath::Max<int64>(1, Pending->AfterFrame - static_cast<int64>(GFrameCounter)) + (Pending->bSent ? 0 : 1);
		return FString::Printf(TEXT("player %d's %s was just released by a drive that ended, and the game has not read the release yet -- ")
			TEXT("WaitFrames %lld, then drive it"), Drive.Player.Number, *Channel.Name, FramesToWait);
	}
	const int32* const HolderId = HeldInputs.Find(Channel.HeldKey);
	if (HolderId == nullptr)
	{
		return FString();
	}
	const TUniquePtr<FDrive>* const Holder = RunningDrives.FindByPredicate(
		[HolderId](const TUniquePtr<FDrive>& Running) { return Running->Id == *HolderId; });
	const UWorld* const World = Drive.World.Get();
	check(World);
	// A one-frame input on a held one would merge with it, so the game would see no new press; an input whose last tick is already
	// queued has its release coming after it.
	FString Reason;
	if (Channel.IsLastFrame(1, 0.0, World->GetDeltaSeconds()))
	{
		Reason = TEXT("a one-frame input (a press, a tap or a jump) cannot take over a held one");
	}
	else if (Holder == nullptr || (*Holder)->bEnded || (*Holder)->bCancelRequested)
	{
		Reason = TEXT("that drive is ending");
	}
	else
	{
		const TUniquePtr<FChannel>* const Held = (*Holder)->Channels.FindByPredicate(
			[&Channel](const TUniquePtr<FChannel>& Candidate) { return Candidate->HeldKey == Channel.HeldKey; });
		check(Held);
		if ((*Held)->State != FChannel::EState::Running)
		{
			Reason = TEXT("its last tick is already queued, and the release follows it");
		}
		else if ((*Held)->bSteered || Channel.bSteered)
		{
			Reason = TEXT("an aim steers its look every tick, so it neither takes over a held look nor hands its own over");
		}
		else if ((*Held)->CanHandOverTo(Channel, Reason))
		{
			OutHolderId = *HolderId;
			return FString();
		}
	}
	return FString::Printf(TEXT("player %d already holds %s in drive %d (%s), which cannot hand it over: %s -- WaitForDrive %d, or ReleaseInputs first"),
		Drive.Player.Number, *Channel.Name, *HolderId, Holder != nullptr ? *(*Holder)->Description : TEXT("?"), *Reason, *HolderId);
}

bool FPlayCheckDriveManager::IsReleasePending(const FString& HeldKey) const
{
	return DeferredReleases.ContainsByPredicate([&HeldKey](const FDeferredRelease& Deferred) { return Deferred.HeldKey == HeldKey; });
}

void FPlayCheckDriveManager::TakeReleases(const FDrive& Drive, FChannel& Channel)
{
	// The input it still has queued lands on the tick after the drive's last advanced one; its release follows.
	if (TUniqueFunction<void()> DeferredRelease = Channel.TakeDeferredRelease())
	{
		DeferredReleases.Add({ .AfterFrame = Drive.LastFrame + 1, .SendRelease = MoveTemp(DeferredRelease), .HeldKey = Channel.HeldKey });
	}
	else if (const int32 UnreadTicks = Channel.TakeUnreadReleaseTicks(); UnreadTicks > 0)
	{
		DeferredReleases.Add({ .AfterFrame = static_cast<int64>(GFrameCounter) + UnreadTicks, .HeldKey = Channel.HeldKey, .bSent = true });
		UE_LOGF(LogPlayCheck, Verbose, "drive %d on player %d released %ls; it is refused to a new drive until the game has read the release, %d tick(s) from now",
			Drive.Id, Drive.Player.Number, *Channel.Name, UnreadTicks);
	}
}

bool FPlayCheckDriveManager::HandOverInput(const FDrive& Predecessor, FChannel& Channel, FChannel& Successor)
{
	check(Channel.State == FChannel::EState::Running && Channel.HeldKey == Successor.HeldKey);
	const int64 Frame = static_cast<int64>(GFrameCounter);
	// Not advanced on this frame yet, the drive's input carried the tick that has just run, which its advance would have recorded.
	if (Predecessor.LastFrame < Frame)
	{
		RecordChannelTick(Predecessor, Channel, Frame, false);
		Channel.OnTickCarried();
		Channel.bNextTickTakenOver = false;
	}
	// Input already queued for the next tick lands on it whatever follows, as after a cancel: that tick is the old drive's, and the
	// new one applies nothing for it.
	const bool bNextTickTakenOver = Channel.HasQueuedInput();
	if (bNextTickTakenOver)
	{
		RecordChannelTick(Predecessor, Channel, Frame + 1, true);
	}
	Channel.HandOverTo(Successor);
	Channel.State = FChannel::EState::Finished;
	// Its record passes to the new drive with HandOverRecord once that drive has begun.
	Channel.bRecordClosed = true;
	Successor.bNextTickTakenOver = bNextTickTakenOver;
	HeldInputs.Remove(Successor.HeldKey);
	return bNextTickTakenOver;
}

void FPlayCheckDriveManager::HandOverRecord(const FDrive& Predecessor, const FChannel& Handed, const int32 SuccessorDriveId,
	const TConstArrayView<int32> SuccessorInputIndices, const int64 FirstFrameWithout)
{
	for (const int32 InputIndex : Handed.RecordedInputIndices)
	{
		if (SuccessorInputIndices.Contains(InputIndex))
		{
			InputRecorder.HandOverInput(Predecessor.Player.Number, Predecessor.Id, SuccessorDriveId, InputIndex);
		}
		else
		{
			InputRecorder.CloseInput(Predecessor.Player.Number, Predecessor.Id, InputIndex, FirstFrameWithout);
		}
	}
}

TArray<int32> FPlayCheckDriveManager::BeginBatch(TArray<FPreparedDrive>&& Drives, FString& OutError)
{
	check(!Drives.IsEmpty());
	// A key a drive sends can run a debug binding whose command starts a drive: it would join a walk of RunningDrives under
	// way, or take an input a batch being begun has already checked.
	if (bWalkingDrives)
	{
		OutError = TEXT("a drive cannot start from inside the drive manager (a debug binding a driven key ran tried to start one) -- start it from a call of its own");
		UE_LOGF(LogPlayCheck, Warning, "%ls", *OutError);
		return TArray<int32>();
	}

	// An input a running drive of the same player holds that a drive of this batch takes over.
	struct FPlannedHandOver
	{
		int32 BatchIndex = INDEX_NONE;
		FString HeldKey;
		FString InputName;
		int32 PredecessorId = 0;
		bool bPerformed = false;
		bool bNextTickTakenOver = false;
	};

	// Every refusal is found before any input is applied or handed over: an injected press or a direct movement input
	// lands on the next tick, and cancelling the drive that applied it cannot take it back.
	TArray<FPlannedHandOver> HandOvers;
	TSet<FString> BatchHeld;
	for (int32 BatchIndex = 0; BatchIndex < Drives.Num(); ++BatchIndex)
	{
		check(Drives[BatchIndex].Drive.IsValid());
		const FDrive& Drive = *Drives[BatchIndex].Drive;
		for (const TUniquePtr<FChannel>& Channel : Drive.Channels)
		{
			int32 HolderId = 0;
			OutError = DescribeHeldInput(Drive, *Channel, HolderId);
			if (!OutError.IsEmpty())
			{
				UE_LOGF(LogPlayCheck, Log, "a batch of %d drive(s) was refused before any input was applied: %ls", Drives.Num(), *OutError);
				return TArray<int32>();
			}
			// Held keys carry the local player, which PrepareInjection requires, and a drive names each action and key once,
			// so only two drives for one player can share a key.
			if (BatchHeld.Contains(Channel->HeldKey))
			{
				OutError = FString::Printf(TEXT("player %d: %s is held by two drives of one batch -- give each player one drive"), Drive.Player.Number, *Channel->Name);
				UE_LOGF(LogPlayCheck, Log, "a batch of %d drive(s) was refused before any input was applied: %ls", Drives.Num(), *OutError);
				return TArray<int32>();
			}
			BatchHeld.Add(Channel->HeldKey);
			if (HolderId != 0)
			{
				HandOvers.Add({ .BatchIndex = BatchIndex, .HeldKey = Channel->HeldKey, .InputName = Channel->Name, .PredecessorId = HolderId });
			}
		}
	}

	const auto FindRunningDrive = [this](const int32 DriveId) -> FDrive&
	{
		const TUniquePtr<FDrive>* const Running = RunningDrives.FindByPredicate([DriveId](const TUniquePtr<FDrive>& Candidate) { return Candidate->Id == DriveId; });
		check(Running);
		return **Running;
	};
	const auto FindHeldChannel = [](const FDrive& Drive, const FString& HeldKey) -> FChannel&
	{
		const TUniquePtr<FChannel>* const Held = Drive.Channels.FindByPredicate([&HeldKey](const TUniquePtr<FChannel>& Candidate) { return Candidate->HeldKey == HeldKey; });
		check(Held);
		return **Held;
	};

	const int64 Frame = static_cast<int64>(GFrameCounter);
	TArray<int32> DriveIds;
	{
		TGuardValue<bool> Walking(bWalkingDrives, true);
		for (int32 BatchIndex = 0; BatchIndex < Drives.Num(); ++BatchIndex)
		{
			// Handed over just before the drive taking it begins, so a drive the batch never begins leaves its input where it was. The
			// new drive owns the input from here: should it fail to begin, ending it releases the input.
			FDrive& Successor = *Drives[BatchIndex].Drive;
			for (FPlannedHandOver& Planned : HandOvers)
			{
				if (Planned.BatchIndex != BatchIndex)
				{
					continue;
				}
				const FDrive& Predecessor = FindRunningDrive(Planned.PredecessorId);
				Planned.bNextTickTakenOver = HandOverInput(Predecessor, FindHeldChannel(Predecessor, Planned.HeldKey), FindHeldChannel(Successor, Planned.HeldKey));
				Planned.bPerformed = true;
				// Information, not a warning: the budget is kept, so the drive's own value covers one tick less than it.
				if (Planned.bNextTickTakenOver)
				{
					Successor.StartNotes.Add({
						.Text = FString::Printf(TEXT("%s: frame %lld still carried drive %d's value, queued before this drive took the input over, so this ")
							TEXT("drive's own value lands from frame %lld and covers one tick less than its budget"), *Planned.InputName, Frame + 1,
							Planned.PredecessorId, Frame + 2),
						.bWarn = false });
				}
			}
			const int32 DriveId = Begin(MoveTemp(Drives[BatchIndex].Drive), OutError);
			for (const FPlannedHandOver& Planned : HandOvers)
			{
				if (Planned.BatchIndex != BatchIndex)
				{
					continue;
				}
				FDrive& Predecessor = FindRunningDrive(Planned.PredecessorId);
				const FChannel& Handed = FindHeldChannel(Predecessor, Planned.HeldKey);
				const int64 FirstFrameWithout = Frame + (Planned.bNextTickTakenOver ? 2 : 1);
				if (DriveId == 0)
				{
					HandOverRecord(Predecessor, Handed, 0, TConstArrayView<int32>(), FirstFrameWithout);
					Predecessor.HandOverNotes.Add(FString::Printf(TEXT("%s was handed on frame %lld to a drive that then failed to begin, which released it"),
						*Planned.InputName, Frame));
					continue;
				}
				HandOverRecord(Predecessor, Handed, DriveId, FindHeldChannel(FindRunningDrive(DriveId), Planned.HeldKey).RecordedInputIndices, FirstFrameWithout);
				Predecessor.HandOverNotes.Add(FString::Printf(TEXT("%s was handed to drive %d on frame %lld, which holds it on at its own value for its own ")
					TEXT("budget, with no release between them"), *Planned.InputName, DriveId, Frame));
				const FString QueuedTick = Planned.bNextTickTakenOver
					? FString::Printf(TEXT("; drive %d's input already queued carries frame %lld, and drive %d's own lands from frame %lld"),
						Planned.PredecessorId, Frame + 1, DriveId, Frame + 2)
					: FString();
				UE_LOGF(LogPlayCheck, Log, "drive %d on player %d took %ls over from drive %d on frame %lld, with no release between them%ls", DriveId,
					Predecessor.Player.Number, *Planned.InputName, Planned.PredecessorId, Frame, *QueuedTick);
			}
			if (DriveId == 0)
			{
				break;
			}
			DriveIds.Add(DriveId);
		}
	}

	// A drive left holding nothing completes now, as a cancel would end it, so a WaitForDrive on it returns without waiting for a
	// tick; one with input left runs on.
	{
		TGuardValue<bool> Walking(bWalkingDrives, true);
		for (const FPlannedHandOver& Planned : HandOvers)
		{
			// Not handed over, or a drive two of whose inputs this batch took and which completed with the first.
			const int32 DriveIndex = Planned.bPerformed
				? RunningDrives.IndexOfByPredicate([&Planned](const TUniquePtr<FDrive>& Running) { return Running->Id == Planned.PredecessorId; })
				: INDEX_NONE;
			if (DriveIndex == INDEX_NONE)
			{
				continue;
			}
			FDrive& Predecessor = *RunningDrives[DriveIndex];
			const bool bHoldsInput = Predecessor.Channels.ContainsByPredicate(
				[](const TUniquePtr<FChannel>& Channel) { return Channel->State != FChannel::EState::Finished; });
			if (bHoldsInput || Predecessor.bCancelRequested)
			{
				continue;
			}
			// Not advanced on this frame, it carried the tick that has just run, which the hand-over recorded for it. A tick its queued
			// input still carries is left out of its result, as after a cancel.
			if (Predecessor.LastFrame < Frame)
			{
				const UWorld* const World = Predecessor.World.Get();
				check(World);
				Predecessor.LastFrame = Frame;
				Predecessor.LastWorldSeconds = World->GetTimeSeconds();
			}
			UE_LOGF(LogPlayCheck, Log, "drive %d (%ls) on player %d has handed over the last input it held, so it completes on frame %lld", Predecessor.Id,
				*Predecessor.Description, Predecessor.Player.Number, Predecessor.LastFrame);
			End(Predecessor, false);
			Finish(DriveIndex, Predecessor.CutShort.IsEmpty() ? EOutcome::Completed : EOutcome::CutShort, Predecessor.CutShort);
		}
	}

	if (DriveIds.Num() < Drives.Num())
	{
		// Only a direct channel whose pawn changed hands inside this one call fails to begin once every check
		// above passed; the drives this batch already began are ended.
		ensureMsgf(false, TEXT("a batch drive failed to begin after every check passed: %s"), *OutError);
		Cancel(DriveIds);
		return TArray<int32>();
	}
	FlushDeliveries();
	RunRequestedCancels();
	return DriveIds;
}

int32 FPlayCheckDriveManager::Begin(TUniquePtr<FDrive> Drive, FString& OutError)
{
	UWorld* const World = Drive->World.Get();
	check(World);

	Drive->Id = NextDriveId++;
	Drive->StartFrame = static_cast<int64>(GFrameCounter);
	Drive->LastFrame = Drive->StartFrame;
	Drive->StartSeconds = World->GetTimeSeconds();
	Drive->LastWorldSeconds = Drive->StartSeconds;
	// The engine's clock, not the world's real time, which stops with the world's tick: a drive on a world the editor stopped
	// ticking must still reach its ceiling.
	Drive->StartRealSeconds = EngineClockSeconds;
	const double WorldDelta = World->GetDeltaSeconds();

	for (const TUniquePtr<FChannel>& Channel : Drive->Channels)
	{
		check(!HeldInputs.Contains(Channel->HeldKey));
		HeldInputs.Add(Channel->HeldKey, Drive->Id);
	}
	for (const TUniquePtr<FChannel>& Channel : Drive->Channels)
	{
		const bool bSingleFrame = Channel->IsLastFrame(1, 0.0, WorldDelta);
		FString ChannelError;
		if (!Channel->BeginInput(bSingleFrame, ChannelError))
		{
			OutError = FString::Printf(TEXT("player %d: %s"), Drive->Player.Number, *ChannelError);
			End(*Drive, true);
			return 0;
		}
		Channel->State = bSingleFrame ? FChannel::EState::Stopped : FChannel::EState::Running;
	}

	// Recorded only once every channel has begun: a drive refused before this point records nothing.
	TArray<FPlayCheckRecordedInputDesc> RecordedInputs;
	TArray<int32> RecordedInputCounts;
	for (const TUniquePtr<FChannel>& Channel : Drive->Channels)
	{
		const int32 DescribedBefore = RecordedInputs.Num();
		Channel->DescribeRecordedInputs(RecordedInputs);
		RecordedInputCounts.Add(RecordedInputs.Num() - DescribedBefore);
	}
	const TArray<int32> RecordedIndices = InputRecorder.BeginDrive(Drive->Player.Number, Drive->Player.World, Drive->Id, Drive->StartFrame, RecordedInputs);
	int32 RecordedOffset = 0;
	for (int32 ChannelIndex = 0; ChannelIndex < Drive->Channels.Num(); ++ChannelIndex)
	{
		Drive->Channels[ChannelIndex]->RecordedInputIndices = TArray<int32>(RecordedIndices.GetData() + RecordedOffset, RecordedInputCounts[ChannelIndex]);
		RecordedOffset += RecordedInputCounts[ChannelIndex];
	}

	const int32 DriveId = Drive->Id;
	if (!Drive->StartNote.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Log, "%ls", *Drive->StartNote);
	}
	UE_LOGF(LogPlayCheck, Log, "drive %d (%ls) started on frame %lld for player %d (%ls, controller %ls)", DriveId, *Drive->Description,
		Drive->StartFrame, Drive->Player.Number, *Drive->Player.World, *Drive->Player.Controller);
	// Warned once the drive has begun, so a refused batch uses up no warn-once.
	for (const FDrive::FStartNote& Note : Drive->StartNotes)
	{
		bool bAlreadyWarned = false;
		if (!Note.WarnOnceId.IsEmpty())
		{
			WarnedStartNotes.Add(Note.WarnOnceId, &bAlreadyWarned);
		}
		if (bAlreadyWarned || !Note.bWarn)
		{
			UE_LOGF(LogPlayCheck, Log, "drive %d on player %d: %ls", DriveId, Drive->Player.Number, *Note.Text);
		}
		else
		{
			UE_LOGF(LogPlayCheck, Warning, "drive %d on player %d: %ls", DriveId, Drive->Player.Number, *Note.Text);
		}
	}
	RunningDrives.Add(MoveTemp(Drive));
	UpdateThrottleOptOut();
	return DriveId;
}

bool FPlayCheckDriveManager::Advance(FDrive& Drive, const int64 Frame)
{
	const UWorld* const World = Drive.World.Get();
	check(World);
	const int64 FramesCovered = Frame - Drive.StartFrame + 1;
	const double WorldSeconds = World->GetTimeSeconds();
	const double WorldDelta = World->GetDeltaSeconds();
	const double Elapsed = WorldSeconds - Drive.StartSeconds;
	const double RealElapsed = EngineClockSeconds - Drive.StartRealSeconds;
	const bool bPastCeiling = FramesCovered > MaxDriveFrames && RealElapsed > MaxDriveRealSeconds;
	Drive.LastFrame = Frame;
	Drive.LastWorldSeconds = WorldSeconds;

	// Every channel still Running or Stopped carried tick Frame, whichever way it applies its input, so the tick
	// is recorded before anything below changes a channel; a channel that finishes on this tick ends its input
	// from the next one, on every way out.
	RecordTicks(Drive, Frame);
	for (const TUniquePtr<FChannel>& Channel : Drive.Channels)
	{
		if (Channel->State == FChannel::EState::Running || Channel->State == FChannel::EState::Stopped)
		{
			Channel->OnTickCarried();
			Channel->bNextTickTakenOver = false;
		}
	}
	ON_SCOPE_EXIT
	{
		CloseRecordedInputs(Drive, Frame + 1, true);
	};

	// An aim reads the turn the tick made and sets what its channels send next, or stops them on target.
	if (Drive.Aim.IsValid() && !Drive.Aim->Advance(Drive, Frame, Drive.Failure))
	{
		return true;
	}
	const bool bAimStops = Drive.Aim.IsValid() && Drive.Aim->bStopping;

	// A channel that queued nothing for the next tick is done the moment it stops.
	const auto StopChannel = [&Drive](FChannel& Channel)
	{
		if (!Channel.Stop(Drive.Failure))
		{
			return false;
		}
		Channel.State = FChannel::EState::Stopped;
		if (Channel.bReassertedAtConsumeTime)
		{
			Channel.FinishInput();
			Channel.State = FChannel::EState::Finished;
		}
		return true;
	};

	for (const TUniquePtr<FChannel>& Channel : Drive.Channels)
	{
		if (Channel->State == FChannel::EState::Stopped)
		{
			Channel->FinishInput();
			Channel->State = FChannel::EState::Finished;
		}
		else if (Channel->State == FChannel::EState::Running)
		{
			const bool bBudgetEnds = bAimStops || (Channel->bReassertedAtConsumeTime
				? Channel->IsBudgetSpent(FramesCovered - 1, Elapsed)
				: Channel->IsLastFrame(FramesCovered, Elapsed, WorldDelta));
			if (bBudgetEnds)
			{
				if (!StopChannel(*Channel))
				{
					return true;
				}
			}
			else if (bPastCeiling)
			{
				Drive.CutShort = FString::Printf(
					TEXT("%s was cut short: %s reached the safety ceiling (%lld frames and %.0f real s) having spent %.3f of its %g world s -- ")
					TEXT("the world clock is paused or crawling under time dilation (budget a slow-motion drive in frames) -- so its input was released"),
					*Drive.Description, *Channel->Name, FramesCovered, RealElapsed, Elapsed, Channel->Seconds);
				UE_LOGF(LogPlayCheck, Warning, "%ls", *Drive.CutShort);
				if (!StopChannel(*Channel))
				{
					return true;
				}
			}
			else if (!Channel->Sustain(Drive.Failure))
			{
				return true;
			}
		}
	}
	// A finished channel's input is free for another drive while the rest of this one runs, once the game has read its
	// release: a one-frame jump beside a long move could otherwise not be pressed again until the move ended. The owner
	// check leaves a newer drive's hold alone.
	for (const TUniquePtr<FChannel>& Channel : Drive.Channels)
	{
		if (Channel->State != FChannel::EState::Finished)
		{
			continue;
		}
		TakeReleases(Drive, *Channel);
		if (const int32* const HolderId = HeldInputs.Find(Channel->HeldKey); HolderId != nullptr && *HolderId == Drive.Id)
		{
			HeldInputs.Remove(Channel->HeldKey);
			UE_LOGF(LogPlayCheck, Verbose, "drive %d released %ls on frame %lld; the rest of the drive runs on", Drive.Id, *Channel->Name, Frame);
		}
	}
	const bool bFinished = Drive.Channels.ContainsByPredicate([](const TUniquePtr<FChannel>& Channel) { return Channel->State == FChannel::EState::Finished; })
		&& !Drive.Channels.ContainsByPredicate([](const TUniquePtr<FChannel>& Channel) { return Channel->State != FChannel::EState::Finished; });
	// The view as the aim's last tick left it decides: off target, its frames ran out, or the view turned away once its look stopped.
	if (bFinished && Drive.Aim.IsValid() && !Drive.Aim->IsOnTarget())
	{
		Drive.Failure = Drive.Aim->DescribeMiss(Frame - Drive.StartFrame);
	}
	return bFinished;
}

void FPlayCheckDriveManager::RecordTicks(const FDrive& Drive, const int64 Frame)
{
	for (const TUniquePtr<FChannel>& Channel : Drive.Channels)
	{
		if (Channel->State == FChannel::EState::Running || Channel->State == FChannel::EState::Stopped)
		{
			RecordChannelTick(Drive, *Channel, Frame, false);
		}
	}
}

void FPlayCheckDriveManager::RecordChannelTick(const FDrive& Drive, FChannel& Channel, const int64 Frame, const bool bQueued)
{
	TArray<FPlayCheckRecordedInputState> States;
	Channel.GetRecordedState(States);
	check(States.Num() == Channel.RecordedInputIndices.Num());
	for (int32 StateIndex = 0; StateIndex < States.Num(); ++StateIndex)
	{
		FPlayCheckRecordedInputState& State = States[StateIndex];
		const int32 InputIndex = Channel.RecordedInputIndices[StateIndex];
		// A tick that input the drive it took over from had queued still carried was recorded as that drive's, queued, when it handed
		// over. Once it has run, the game's reading of it is this channel's to observe: it is the first tick this drive's budget counts.
		if (Channel.bNextTickTakenOver)
		{
			if (!bQueued && State.GameRegistered.IsSet())
			{
				InputRecorder.RecordRegistration(Drive.Player.Number, Drive.Id, InputIndex, Frame, State.GameRegistered.GetValue());
			}
			continue;
		}
		// A tick still to run has no game reading yet.
		if (bQueued)
		{
			State.GameRegistered.Reset();
		}
		InputRecorder.RecordTick(Drive.Player.Number, Drive.Id, InputIndex, Frame, State);
	}
}

void FPlayCheckDriveManager::CloseRecordedInputs(FDrive& Drive, const int64 FirstFrameWithout, const bool bFinishedChannelsOnly)
{
	for (const TUniquePtr<FChannel>& Channel : Drive.Channels)
	{
		if (Channel->bRecordClosed || (bFinishedChannelsOnly && Channel->State != FChannel::EState::Finished))
		{
			continue;
		}
		Channel->bRecordClosed = true;
		for (const int32 InputIndex : Channel->RecordedInputIndices)
		{
			InputRecorder.CloseInput(Drive.Player.Number, Drive.Id, InputIndex, FirstFrameWithout);
		}
	}
}

void FPlayCheckDriveManager::End(FDrive& Drive, const bool bAbort, const bool bQueuedInputLands)
{
	if (Drive.bEnded)
	{
		return;
	}
	Drive.bEnded = true;
	for (const TUniquePtr<FChannel>& Channel : Drive.Channels)
	{
		if (const int32* const HolderId = HeldInputs.Find(Channel->HeldKey); HolderId != nullptr && *HolderId == Drive.Id)
		{
			HeldInputs.Remove(Channel->HeldKey);
		}
	}
	// A cancel lands between ticks: a channel that queued its input for the next tick cannot take it back, so that tick
	// is recorded, with no game registration yet, and its input ends a tick later. A key's readings of the actions it
	// reaches carry the value the game last read there, since the queued tick has not run. A queued tick that input taken
	// over from another drive carries is that drive's, already recorded, and the span it holds on closes after it.
	if (bAbort && bQueuedInputLands)
	{
		const int64 QueuedFrame = Drive.LastFrame + 1;
		int32 QueuedChannels = 0;
		for (const TUniquePtr<FChannel>& Channel : Drive.Channels)
		{
			const bool bApplying = Channel->State == FChannel::EState::Running || Channel->State == FChannel::EState::Stopped;
			if (!bApplying || !Channel->HasQueuedInput() || Channel->bRecordClosed)
			{
				continue;
			}
			RecordChannelTick(Drive, *Channel, QueuedFrame, true);
			Channel->bRecordClosed = true;
			for (const int32 InputIndex : Channel->RecordedInputIndices)
			{
				InputRecorder.CloseInput(Drive.Player.Number, Drive.Id, InputIndex, QueuedFrame + 1);
			}
			++QueuedChannels;
		}
		if (QueuedChannels > 0)
		{
			UE_LOGF(LogPlayCheck, Verbose, "drive %d on player %d: %d channel(s) had queued input for frame %lld, which lands after the cancel and is recorded",
				Drive.Id, Drive.Player.Number, QueuedChannels, QueuedFrame);
		}
	}
	if (bAbort)
	{
		for (const TUniquePtr<FChannel>& Channel : Drive.Channels)
		{
			if (Channel->State != FChannel::EState::Finished)
			{
				Channel->Abort();
				Channel->State = FChannel::EState::Finished;
			}
		}
	}
	// Channels that finished on the drive's last advance, or failed it, and those just aborted.
	for (const TUniquePtr<FChannel>& Channel : Drive.Channels)
	{
		TakeReleases(Drive, *Channel);
	}
	// A drive failed, cancelled or torn down keeps every tick it recorded, and its input ends after the last one.
	CloseRecordedInputs(Drive, Drive.LastFrame + 1, false);
}

const TCHAR* FPlayCheckDriveManager::GetOutcomeName(const EOutcome Outcome)
{
	switch (Outcome)
	{
	case EOutcome::Completed:
		return TEXT("completed");
	case EOutcome::CutShort:
		return TEXT("cut_short");
	case EOutcome::Cancelled:
		return TEXT("cancelled");
	case EOutcome::Failed:
		return TEXT("failed");
	}
	checkNoEntry();
	return TEXT("");
}

void FPlayCheckDriveManager::Finish(const int32 DriveIndex, const EOutcome Outcome, const FString& Error)
{
	check((Outcome == EOutcome::Completed) == Error.IsEmpty());
	TUniquePtr<FDrive> Drive = MoveTemp(RunningDrives[DriveIndex]);
	RunningDrives.RemoveAt(DriveIndex);

	FFinishedDrive Finished;
	// Named by player, so a caller waiting on the drives of several players can tell whose failed.
	Finished.Error = Error.IsEmpty() ? Error : FString::Printf(TEXT("player %d: %s"), Drive->Player.Number, *Error);
	Finished.Result.DriveId = Drive->Id;
	Finished.Result.Description = Drive->Description;
	for (const TUniquePtr<FChannel>& Channel : Drive->Channels)
	{
		Finished.Result.Inputs.Add(Channel->Name);
	}
	Finished.Result.StartFrame = Drive->StartFrame;
	Finished.Result.EndFrame = Drive->LastFrame;
	Finished.Result.Frames = static_cast<int32>(Drive->LastFrame - Drive->StartFrame);
	Finished.Result.WorldSeconds = Drive->LastWorldSeconds - Drive->StartSeconds;
	Finished.Result.PlayerNumber = Drive->Player.Number;
	Finished.Result.PlayerWorld = Drive->Player.World;
	Finished.Result.PlayerController = Drive->Player.Controller;

	InputRecorder.EndDrive(Drive->Player.Number, Drive->Id, Drive->LastFrame, GetOutcomeName(Outcome), Error);
	for (const TUniquePtr<FChannel>& Channel : Drive->Channels)
	{
		int32 UnregisteredTicks = 0;
		for (const int32 InputIndex : Channel->RecordedInputIndices)
		{
			UnregisteredTicks += InputRecorder.GetUnregisteredTicks(Drive->Player.Number, Drive->Id, InputIndex);
		}
		Finished.Result.UnregisteredFrames.Add(UnregisteredTicks);
	}

	// The start notes were logged when the drive began; what its channels found as it ran is logged here.
	for (const FDrive::FStartNote& Note : Drive->StartNotes)
	{
		Finished.StartNotes.Add(Note.Text);
	}
	Finished.Result.Notes = Finished.StartNotes;
	TArray<FString> ChannelNotes;
	for (const TUniquePtr<FChannel>& Channel : Drive->Channels)
	{
		Channel->GetNotes(ChannelNotes);
	}
	for (const FString& Note : ChannelNotes)
	{
		UE_LOGF(LogPlayCheck, Warning, "drive %d (%ls) on player %d: %ls", Drive->Id, *Drive->Description, Drive->Player.Number, *Note);
	}
	Finished.Result.Notes.Append(ChannelNotes);
	// Logged when the input was handed over.
	Finished.Result.Notes.Append(Drive->HandOverNotes);
	// What the aim measured tells a later look how far a value turns the view in this game.
	if (Drive->Aim.IsValid())
	{
		Finished.Result.AimErrorDegrees = Drive->Aim->ErrorDegrees;
		const FString Response = Drive->Aim->DescribeResponse();
		UE_LOGF(LogPlayCheck, Log, "drive %d (%ls) on player %d ended %.2f degrees from its target; %ls", Drive->Id, *Drive->Description, Drive->Player.Number,
			Drive->Aim->ErrorDegrees, *Response);
		Finished.Result.Notes.Add(Response);
	}
	// A drive that did not complete reaches its watchers as the error alone, so its notes travel with it.
	if (!Finished.Error.IsEmpty() && !Finished.Result.Notes.IsEmpty())
	{
		Finished.Error += FString::Printf(TEXT(" (notes: %s)"), *FString::Join(Finished.Result.Notes, TEXT("; ")));
	}

	if (Error.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Log, "drive %d (%ls) on player %d finished: %d frames (%lld..%lld), %.4f world s", Drive->Id, *Drive->Description,
			Drive->Player.Number, Finished.Result.Frames, Drive->StartFrame + 1, Drive->LastFrame, Finished.Result.WorldSeconds);
	}
	// Asked for, not a failure of the drive: its watchers still get the error.
	else if (Outcome == EOutcome::Cancelled)
	{
		UE_LOGF(LogPlayCheck, Log, "drive %d (%ls) on player %d was cancelled after %d frames; its input was released", Drive->Id, *Drive->Description,
			Drive->Player.Number, Finished.Result.Frames);
	}
	else
	{
		UE_LOGF(LogPlayCheck, Warning, "drive %d (%ls) on player %d failed: %ls", Drive->Id, *Drive->Description, Drive->Player.Number, *Error);
	}

	FinishedDrives.Add(Finished);
	if (FinishedDrives.Num() > PlayCheckDrive::MaxFinishedDrives)
	{
		FinishedDrives.RemoveAt(0);
	}
	Deliver(Finished);
}

void FPlayCheckDriveManager::Deliver(const FFinishedDrive& Finished)
{
	TArray<FOnDriveFinished> DriveWatchers;
	Watchers.MultiFind(Finished.Result.DriveId, DriveWatchers, true);
	Watchers.Remove(Finished.Result.DriveId);
	for (FOnDriveFinished& Watcher : DriveWatchers)
	{
		PendingDeliveries.Emplace([Watcher = MoveTemp(Watcher), Finished]() { Watcher(Finished.Result, Finished.Error); });
	}
}

void FPlayCheckDriveManager::FlushDeliveries()
{
	while (!PendingDeliveries.IsEmpty())
	{
		const TArray<TFunction<void()>> Deliveries = MoveTemp(PendingDeliveries);
		PendingDeliveries.Reset();
		for (const TFunction<void()>& Delivery : Deliveries)
		{
			Delivery();
		}
	}
}

void FPlayCheckDriveManager::UpdateThrottleOptOut()
{
	const bool bWanted = !RunningDrives.IsEmpty() || !RunningWaits.IsEmpty();
	if (bWanted == bThrottleLifted)
	{
		return;
	}
	bThrottleLifted = bWanted;
	// Slate's responsive mode otherwise stops PIE worlds ticking while the mouse is over an editor window.
	FSlateThrottleManager::Get().DisableThrottle(bWanted);
#if WITH_EDITOR
	// A -game process runs without GEditor, and without its background throttle.
	if (GEditor != nullptr)
	{
		if (bWanted)
		{
			EditorThrottleOptOutHandle = GEditor->ShouldDisableCPUThrottlingDelegates.Add_GetRef(
				UEditorEngine::FShouldDisableCPUThrottling::CreateLambda([]() { return true; })).GetHandle();
		}
		else if (EditorThrottleOptOutHandle.IsValid())
		{
			GEditor->ShouldDisableCPUThrottlingDelegates.RemoveAll([this](const UEditorEngine::FShouldDisableCPUThrottling& OptOut)
			{
				return OptOut.GetHandle() == EditorThrottleOptOutHandle;
			});
		}
	}
#endif
	if (!bWanted)
	{
		EditorThrottleOptOutHandle.Reset();
	}
	UE_LOGF(LogPlayCheck, Log, "drive manager: %ls the editor's background throttle and Slate's responsive throttle (%d drive(s), %d wait(s) running)",
		bWanted ? TEXT("lifted") : TEXT("handed back"), RunningDrives.Num(), RunningWaits.Num());
}

bool FPlayCheckDriveManager::WatchDrive(const int32 DriveId, FOnDriveFinished OnFinished)
{
	if (RunningDrives.ContainsByPredicate([DriveId](const TUniquePtr<FDrive>& Drive) { return Drive->Id == DriveId; }))
	{
		Watchers.Add(DriveId, MoveTemp(OnFinished));
		return true;
	}
	if (const FFinishedDrive* const Finished = FinishedDrives.FindByPredicate(
		[DriveId](const FFinishedDrive& Candidate) { return Candidate.Result.DriveId == DriveId; }))
	{
		// Copied first: a callback that reaches Finish can grow or shift FinishedDrives under the reference.
		const FFinishedDrive FinishedCopy = *Finished;
		OnFinished(FinishedCopy.Result, FinishedCopy.Error);
		return true;
	}
	return false;
}

TArray<FString> FPlayCheckDriveManager::GetStartNotes(const int32 DriveId) const
{
	TArray<FString> Notes;
	if (const TUniquePtr<FDrive>* const Running = RunningDrives.FindByPredicate([DriveId](const TUniquePtr<FDrive>& Drive) { return Drive->Id == DriveId; }))
	{
		for (const FDrive::FStartNote& Note : (*Running)->StartNotes)
		{
			Notes.Add(Note.Text);
		}
	}
	else if (const FFinishedDrive* const Finished = FinishedDrives.FindByPredicate(
		[DriveId](const FFinishedDrive& Candidate) { return Candidate.Result.DriveId == DriveId; }))
	{
		Notes = Finished->StartNotes;
	}
	return Notes;
}

void FPlayCheckDriveManager::WaitFrames(UWorld& World, const int32 Frames, FOnWaitFinished OnFinished)
{
	check(Frames > 0);
	TUniquePtr<FWait> Wait = MakeUnique<FWait>();
	Wait->World = &World;
	Wait->StartFrame = static_cast<int64>(GFrameCounter);
	Wait->LastFrame = Wait->StartFrame;
	Wait->TargetFrame = Wait->StartFrame + Frames;
	Wait->StartSeconds = World.GetTimeSeconds();
	Wait->StartRealSeconds = EngineClockSeconds;
	Wait->LastWorldSeconds = Wait->StartSeconds;
	Wait->LastWorldAdvanceWallSeconds = FPlatformTime::Seconds();
	Wait->OnFinished = MoveTemp(OnFinished);
	RunningWaits.Add(MoveTemp(Wait));
	UpdateThrottleOptOut();
}

void FPlayCheckDriveManager::WaitWorldSeconds(UWorld& World, const double Seconds, FOnWaitFinished OnFinished)
{
	check(Seconds > 0.0);
	TUniquePtr<FWait> Wait = MakeUnique<FWait>();
	Wait->World = &World;
	Wait->StartFrame = static_cast<int64>(GFrameCounter);
	Wait->LastFrame = Wait->StartFrame;
	Wait->StartSeconds = World.GetTimeSeconds();
	Wait->StartRealSeconds = EngineClockSeconds;
	Wait->LastWorldSeconds = Wait->StartSeconds;
	Wait->LastWorldAdvanceWallSeconds = FPlatformTime::Seconds();
	Wait->TargetSeconds = Seconds;
	Wait->OnFinished = MoveTemp(OnFinished);
	RunningWaits.Add(MoveTemp(Wait));
	UpdateThrottleOptOut();
}

void FPlayCheckDriveManager::FailWait(const int32 WaitIndex, const FString& Error)
{
	TUniquePtr<FWait> Wait = MoveTemp(RunningWaits[WaitIndex]);
	RunningWaits.RemoveAt(WaitIndex);
	UE_LOGF(LogPlayCheck, Warning, "wait failed: %ls", *Error);
	PendingDeliveries.Emplace([OnFinished = MoveTemp(Wait->OnFinished), LastFrame = Wait->LastFrame, Error]() { OnFinished(LastFrame, 0.0, Error); });
}

int32 FPlayCheckDriveManager::CancelWhere(const TFunctionRef<bool(const FDrive&)> ShouldCancel)
{
	// Ending a drive here would pull it out of the walk under way, which goes on to end or advance it by index.
	if (bWalkingDrives)
	{
		int32 RequestedCount = 0;
		for (const TUniquePtr<FDrive>& Drive : RunningDrives)
		{
			if (!Drive->bEnded && !Drive->bCancelRequested && ShouldCancel(*Drive))
			{
				Drive->bCancelRequested = true;
				++RequestedCount;
				UE_LOGF(LogPlayCheck, Log, "drive %d (%ls) on player %d is cancelled from inside the drive manager (a debug binding a driven key ran, say); "
					"it ends once the manager has finished what it is doing", Drive->Id, *Drive->Description, Drive->Player.Number);
			}
		}
		return RequestedCount;
	}
	int32 CancelledCount = 0;
	{
		TGuardValue<bool> Walking(bWalkingDrives, true);
		for (int32 DriveIndex = RunningDrives.Num() - 1; DriveIndex >= 0; --DriveIndex)
		{
			FDrive& Drive = *RunningDrives[DriveIndex];
			if (!ShouldCancel(Drive))
			{
				continue;
			}
			// A drive whose world has gone, or is going (one torn down during a walk is ended here), failed with its play.
			const bool bPlayEnded = !Drive.World.IsValid() || Drive.World->bIsTearingDown;
			End(Drive, true, !bPlayEnded);
			if (bPlayEnded)
			{
				Finish(DriveIndex, EOutcome::Failed, FString::Printf(TEXT("%s: %s"), *Drive.Description, PlayCheckDrive::PlayEndedError));
			}
			else
			{
				Finish(DriveIndex, EOutcome::Cancelled, FString::Printf(TEXT("%s was cancelled"), *Drive.Description));
			}
			++CancelledCount;
		}
	}
	FlushDeliveries();
	RunRequestedCancels();
	UpdateThrottleOptOut();
	return CancelledCount;
}

void FPlayCheckDriveManager::RunRequestedCancels()
{
	if (!bWalkingDrives && RunningDrives.ContainsByPredicate([](const TUniquePtr<FDrive>& Drive) { return Drive->bCancelRequested; }))
	{
		CancelWhere([](const FDrive& Drive) { return Drive.bCancelRequested; });
	}
}

int32 FPlayCheckDriveManager::ReleaseAll()
{
	return CancelWhere([](const FDrive&) { return true; });
}

int32 FPlayCheckDriveManager::Release(const TConstArrayView<int32> PlayerNumbers)
{
	const int32 CancelledCount = CancelWhere([PlayerNumbers](const FDrive& Drive) { return PlayerNumbers.Contains(Drive.Player.Number); });
	UE_LOGF(LogPlayCheck, Log, "released %d drive(s) of player(s) %ls; every other player's drives run on", CancelledCount,
		*FString::JoinBy(PlayerNumbers, TEXT(","), [](const int32 Number) { return FString::FromInt(Number); }));
	return CancelledCount;
}

int32 FPlayCheckDriveManager::Cancel(const TConstArrayView<int32> DriveIds)
{
	return CancelWhere([DriveIds](const FDrive& Drive) { return DriveIds.Contains(Drive.Id); });
}

TArray<FPlayCheckActiveDriveInfo> FPlayCheckDriveManager::GetActiveDrives() const
{
	TArray<FPlayCheckActiveDriveInfo> Active;
	for (const TUniquePtr<FDrive>& Drive : RunningDrives)
	{
		FPlayCheckActiveDriveInfo& Info = Active.AddDefaulted_GetRef();
		Info.DriveId = Drive->Id;
		Info.Description = FString::Printf(TEXT("drive %d: %s"), Drive->Id, *Drive->Description);
		Info.Player = Drive->Player;
		for (const TUniquePtr<FChannel>& Channel : Drive->Channels)
		{
			if (Channel->State == FChannel::EState::Running || Channel->State == FChannel::EState::Stopped)
			{
				Info.Inputs.Add(Channel->Name);
			}
		}
	}
	return Active;
}

void FPlayCheckDriveManager::Tick()
{
	const int64 Frame = static_cast<int64>(GFrameCounter);
	// Once per engine frame: some modal loops pump the core ticker many times inside one, with FApp's delta left from it.
	if (Frame != EngineClockFrame)
	{
		EngineClockFrame = Frame;
		EngineClockSeconds += FApp::GetDeltaTime();
	}
	// Destroyed in reverse: the walk ends before the deliveries and the cancels asked for during it run.
	ON_SCOPE_EXIT
	{
		FlushDeliveries();
		RunRequestedCancels();
		// A drive cancelled or a world torn down between ticks hands the throttles back here.
		UpdateThrottleOptOut();
	};
	TGuardValue<bool> Walking(bWalkingDrives, true);

	// A release is sent once the tick reading its channel's queued input has run, and its entry kept until the next tick, after
	// the game has read the release itself: a drive begun on the key in between would land its press on the release's tick.
	for (int32 ReleaseIndex = DeferredReleases.Num() - 1; ReleaseIndex >= 0; --ReleaseIndex)
	{
		FDeferredRelease& Deferred = DeferredReleases[ReleaseIndex];
		if (Frame < Deferred.AfterFrame)
		{
			continue;
		}
		if (Deferred.bSent)
		{
			DeferredReleases.RemoveAt(ReleaseIndex);
			continue;
		}
		Deferred.bSent = true;
		Deferred.AfterFrame = Frame + 1;
		// Moved out first: sending a key can reach code that adds to DeferredReleases.
		const TUniqueFunction<void()> SendRelease = MoveTemp(Deferred.SendRelease);
		SendRelease();
	}

	// A drive or a wait ends with its OWN world, never because another player's world is the default one.
	for (int32 DriveIndex = RunningDrives.Num() - 1; DriveIndex >= 0; --DriveIndex)
	{
		FDrive& Drive = *RunningDrives[DriveIndex];
		if (Frame <= Drive.LastFrame)
		{
			continue;
		}
		if (!Drive.World.IsValid() || Drive.World->bIsTearingDown)
		{
			End(Drive, true);
			Finish(DriveIndex, EOutcome::Failed, FString::Printf(TEXT("%s: %s"), *Drive.Description, PlayCheckDrive::PlayEndedError));
			continue;
		}
		if (!Advance(Drive, Frame))
		{
			continue;
		}
		if (!Drive.Failure.IsEmpty())
		{
			End(Drive, true);
			Finish(DriveIndex, EOutcome::Failed, FString::Printf(TEXT("%s failed: %s"), *Drive.Description, *Drive.Failure));
			continue;
		}
		End(Drive, false);
		Finish(DriveIndex, Drive.CutShort.IsEmpty() ? EOutcome::Completed : EOutcome::CutShort, Drive.CutShort);
	}

	for (int32 WaitIndex = RunningWaits.Num() - 1; WaitIndex >= 0; --WaitIndex)
	{
		FWait& Wait = *RunningWaits[WaitIndex];
		if (Frame <= Wait.LastFrame)
		{
			continue;
		}
		const UWorld* const World = Wait.World.Get();
		if (World == nullptr || World->bIsTearingDown)
		{
			FailWait(WaitIndex, PlayCheckDrive::PlayEndedError);
			continue;
		}
		Wait.LastFrame = Frame;
		const double WorldSeconds = World->GetTimeSeconds();
		const double Elapsed = WorldSeconds - Wait.StartSeconds;
		const bool bReached = Wait.TargetSeconds > 0.0
			? Elapsed >= Wait.TargetSeconds - PlayCheckDrive::SecondsTolerance
			: Frame >= Wait.TargetFrame;
		if (bReached)
		{
			TUniquePtr<FWait> Finished = MoveTemp(RunningWaits[WaitIndex]);
			RunningWaits.RemoveAt(WaitIndex);
			PendingDeliveries.Emplace([OnFinished = MoveTemp(Finished->OnFinished), Frame, Elapsed]() { OnFinished(Frame, Elapsed, FString()); });
			continue;
		}
		const double WallSeconds = FPlatformTime::Seconds();
		if (WorldSeconds != Wait.LastWorldSeconds)
		{
			Wait.LastWorldSeconds = WorldSeconds;
			Wait.LastWorldAdvanceWallSeconds = WallSeconds;
		}
		else if (Wait.TargetSeconds > 0.0 && WallSeconds - Wait.LastWorldAdvanceWallSeconds > PlayCheckDrive::MaxStalledWaitWallSeconds)
		{
			FailWait(WaitIndex, FString::Printf(
				TEXT("the wait for %g world s stopped at %.3f world s: the world clock has not moved for %.0f wall s -- play is paused or the world stopped ticking; WaitFrames counts frames while paused"),
				Wait.TargetSeconds, Elapsed, WallSeconds - Wait.LastWorldAdvanceWallSeconds));
			continue;
		}
		if (Frame - Wait.StartFrame > MaxDriveFrames && EngineClockSeconds - Wait.StartRealSeconds > MaxDriveRealSeconds)
		{
			FailWait(WaitIndex, FString::Printf(
				TEXT("the wait for %g world s was cut short at %.3f world s: the world clock is paused or running below about 0.5x -- wait in frames instead"),
				Wait.TargetSeconds, Elapsed));
		}
	}
}

void FPlayCheckDriveManager::OnWorldBeginTearDown(const UWorld& World)
{
	// A world torn down from inside a walk (a debug binding a driven key ran) has its drives ended once the walk is done.
	if (bWalkingDrives)
	{
		const int32 RequestedCount = CancelWhere([&World](const FDrive& Drive) { return Drive.World.Get() == &World; });
		UE_LOGF(LogPlayCheck, Log, "%ls began tearing down inside the drive manager; its %d drive(s) end once the manager has finished what it is doing",
			*World.GetName(), RequestedCount);
		return;
	}
	{
		TGuardValue<bool> Walking(bWalkingDrives, true);
		for (int32 DriveIndex = RunningDrives.Num() - 1; DriveIndex >= 0; --DriveIndex)
		{
			FDrive& Drive = *RunningDrives[DriveIndex];
			if (Drive.World.Get() == &World)
			{
				End(Drive, true);
				Finish(DriveIndex, EOutcome::Failed, FString::Printf(TEXT("%s: %s"), *Drive.Description, PlayCheckDrive::PlayEndedError));
			}
		}
	}
	for (int32 WaitIndex = RunningWaits.Num() - 1; WaitIndex >= 0; --WaitIndex)
	{
		if (RunningWaits[WaitIndex]->World.Get() == &World)
		{
			FailWait(WaitIndex, PlayCheckDrive::PlayEndedError);
		}
	}
	FlushDeliveries();
	RunRequestedCancels();
	UpdateThrottleOptOut();
}

void FPlayCheckDriveManager::Shutdown()
{
	{
		TGuardValue<bool> Walking(bWalkingDrives, true);
		while (!RunningDrives.IsEmpty())
		{
			const int32 DriveIndex = RunningDrives.Num() - 1;
			FDrive& Drive = *RunningDrives[DriveIndex];
			End(Drive, true);
			Finish(DriveIndex, EOutcome::Failed, FString::Printf(TEXT("%s: the PlayCheck module shut down"), *Drive.Description));
		}
	}
	while (!RunningWaits.IsEmpty())
	{
		FailWait(RunningWaits.Num() - 1, TEXT("the PlayCheck module shut down"));
	}
	// No later tick will send the releases still owed, so they are sent now, to whichever controllers are still alive to take them;
	// those already sent need no tick more here.
	const TArray<FDeferredRelease> Releases = MoveTemp(DeferredReleases);
	DeferredReleases.Reset();
	for (const FDeferredRelease& Deferred : Releases)
	{
		if (!Deferred.bSent)
		{
			Deferred.SendRelease();
		}
	}
	FlushDeliveries();
	UpdateThrottleOptOut();
}

// ============================================================================
// Input queries
// ============================================================================

UEnhancedInputLocalPlayerSubsystem* FPlayCheckDriveManager::GetEnhancedInputSubsystem(const APlayerController& Controller)
{
	return ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Controller.GetLocalPlayer());
}

TArray<FPlayCheckInputAction> FPlayCheckDriveManager::GetActiveInputActions(const APlayerController& Controller)
{
	TArray<FPlayCheckInputAction> ActiveActions;

	const UEnhancedInputLocalPlayerSubsystem* const Subsystem = GetEnhancedInputSubsystem(Controller);
	const UEnhancedPlayerInput* const PlayerInput = Subsystem != nullptr ? Subsystem->GetPlayerInput() : nullptr;
	if (PlayerInput == nullptr)
	{
		// Verbose: the live input display polls this for every driven player, and a tool call reports the empty result itself.
		UE_LOGF(LogPlayCheck, Verbose, "GetActiveInputActions: %ls has no Enhanced Input player input -- no actions", *Controller.GetName());
		return ActiveActions;
	}

	const TSet<const UInputAction*> BoundActions = PlayCheckDrive::GetBoundActions(Controller);

	// The live mappings, rebuilt from the applied contexts in descending priority, rather than the
	// contexts themselves: UEnhancedPlayerInput keeps those protected, and these carry player remaps.
	const TConstArrayView<const FEnhancedActionKeyMapping> Mappings = PlayerInput->GetEnhancedActionMappingsView();
	for (const FEnhancedActionKeyMapping& Mapping : Mappings)
	{
		const UInputAction* const MappedAction = Mapping.Action;
		if (MappedAction == nullptr)
		{
			continue;
		}
		FPlayCheckInputAction* ActiveAction = ActiveActions.FindByPredicate(
			[MappedAction](const FPlayCheckInputAction& Candidate) { return Candidate.Action == MappedAction; });
		if (ActiveAction == nullptr)
		{
			ActiveAction = &ActiveActions.AddDefaulted_GetRef();
			ActiveAction->Action = MappedAction;
			ActiveAction->bBound = BoundActions.Contains(MappedAction);
		}
		ActiveAction->Keys.AddUnique(Mapping.Key);
	}

	UE_LOGF(LogPlayCheck, Verbose, "GetActiveInputActions: %ls has %d mapping(s) over %d action(s); %d action(s) bound",
		*Controller.GetName(), Mappings.Num(), ActiveActions.Num(), BoundActions.Num());
	return ActiveActions;
}

TArray<int32> FPlayCheckDriveManager::FindReachedActions(const TConstArrayView<FPlayCheckInputAction> Actions, const FKey& Key)
{
	TArray<int32> ReachedIndices;
	for (int32 ActionIndex = 0; ActionIndex < Actions.Num(); ++ActionIndex)
	{
		if (PlayCheckDrive::KeyReachesAction(Actions[ActionIndex], Key))
		{
			ReachedIndices.Add(ActionIndex);
		}
	}
	return ReachedIndices;
}

TArray<FPlayCheckRecordedInputDesc> FPlayCheckDriveManager::DescribeDrivableInputs(const APlayerController& Controller,
	const TConstArrayView<FPlayCheckInputAction> Actions)
{
	TArray<FPlayCheckRecordedInputDesc> Inputs;
	for (int32 ActionIndex = 0; ActionIndex < Actions.Num(); ++ActionIndex)
	{
		const FPlayCheckInputAction& Info = Actions[ActionIndex];
		check(Info.Action);
		Inputs.Add(PlayCheckDrive::MakeInjectedInput(*Info.Action, FString(), ActionIndex, PlayCheckDrive::MapsGamepadTrigger(Info)));
	}
	// Only a controller with no Enhanced Input at all is driven through the fallback: one whose mappings are empty for now
	// (a context applied after its pawn spawns) is not.
	const UEnhancedInputLocalPlayerSubsystem* const Subsystem = GetEnhancedInputSubsystem(Controller);
	if (Actions.IsEmpty() && (Subsystem == nullptr || Subsystem->GetPlayerInput() == nullptr))
	{
		for (const PlayCheckDrive::FDirectInputKind* const Kind : { &PlayCheckDrive::DirectMoveInput, &PlayCheckDrive::DirectTurnInput, &PlayCheckDrive::DirectJumpInput })
		{
			Inputs.Add(PlayCheckDrive::MakeDirectInput(*Kind, 0));
		}
	}
	return Inputs;
}

const TCHAR* FPlayCheckDriveManager::GetValueTypeName(const UInputAction& Action)
{
	switch (Action.ValueType)
	{
	case EInputActionValueType::Boolean:
		return TEXT("Boolean");
	case EInputActionValueType::Axis1D:
		return TEXT("Axis1D");
	case EInputActionValueType::Axis2D:
		return TEXT("Axis2D");
	case EInputActionValueType::Axis3D:
		return TEXT("Axis3D");
	}
	checkNoEntry();
	return TEXT("");
}

const UInputAction* FPlayCheckDriveManager::ResolveAction(const FString& Role, const TArray<FPlayCheckInputAction>& Actions, FString& OutError,
	const bool bWarnUnbound)
{
	if (Role.IsEmpty())
	{
		OutError = TEXT("the action must name a role (move, look, jump) or an input action");
		return nullptr;
	}
	if (Actions.IsEmpty())
	{
		OutError = FString::Printf(TEXT("'%s': the local player has no applied Enhanced Input mapping context, so there is no action to inject -- ")
			TEXT("drive the keys its input is bound to instead (HoldKey, or a key input), and only for a pawn with no input bindings at all, ")
			TEXT("DriveDirect, which bypasses them"), *Role);
		return nullptr;
	}

	// An object path names one action. A simple name can name several, from different packages, and goes
	// through the same bound-action tie-break as a role rather than taking whichever is mapped first --
	// which is also what keeps ListInputActions' role names resolving to the action they were chosen as.
	TArray<const FPlayCheckInputAction*> AllActions;
	TArray<const FPlayCheckInputAction*> Named;
	for (const FPlayCheckInputAction& Info : Actions)
	{
		if (Info.Action->GetPathName() == Role)
		{
			return PlayCheckDrive::Chosen(Role, Info, bWarnUnbound);
		}
		if (Info.Action->GetName().Equals(Role, ESearchCase::IgnoreCase))
		{
			Named.Add(&Info);
		}
		AllActions.Add(&Info);
	}

	const FString LowerRole = Role.ToLower();
	const bool bWantsAxis = LowerRole == TEXT("move") || LowerRole == TEXT("look");
	const bool bWantsBoolean = LowerRole == TEXT("jump");
	const auto CarriesTheRoleValue = [bWantsAxis, bWantsBoolean](const FPlayCheckInputAction& Info)
	{
		const bool bIsBoolean = Info.Action->ValueType == EInputActionValueType::Boolean;
		return (!bWantsAxis || !bIsBoolean) && (!bWantsBoolean || bIsBoolean);
	};

	const FString Key = Role.Replace(TEXT("_"), TEXT("")).ToLower();
	TArray<const FPlayCheckInputAction*> Exact;
	TArray<const FPlayCheckInputAction*> Worded;
	for (const FPlayCheckInputAction& Info : Actions)
	{
		if (!CarriesTheRoleValue(Info))
		{
			continue;
		}
		if (PlayCheckDrive::NameStem(Info.Action->GetName()).Replace(TEXT("_"), TEXT("")).ToLower() == Key)
		{
			Exact.Add(&Info);
		}
		if (PlayCheckDrive::NameWords(Info.Action->GetName()).Contains(Key))
		{
			Worded.Add(&Info);
		}
	}

	for (const TArray<const FPlayCheckInputAction*>* const Candidates : { &Named, &Exact, &Worded })
	{
		if (Candidates->Num() == 1)
		{
			return PlayCheckDrive::Chosen(Role, *(*Candidates)[0], bWarnUnbound);
		}
		const TArray<const FPlayCheckInputAction*> Bound = Candidates->FilterByPredicate(
			[](const FPlayCheckInputAction* const Info) { return Info->bBound; });
		if (Bound.Num() == 1)
		{
			return PlayCheckDrive::Chosen(Role, *Bound[0], bWarnUnbound);
		}
		if (!Candidates->IsEmpty())
		{
			const TArray<const FPlayCheckInputAction*>& Ambiguous = Bound.IsEmpty() ? *Candidates : Bound;
			// Actions sharing a simple name are told apart only by their paths.
			OutError = FString::Printf(TEXT("'%s' is ambiguous: %s -- name one of them, e.g. '%s'"),
				*Role, *PlayCheckDrive::DescribeAll(Ambiguous),
				Candidates == &Named ? *Ambiguous[0]->Action->GetPathName() : *Ambiguous[0]->Action->GetName());
			return nullptr;
		}
	}
	OutError = FString::Printf(TEXT("no mapped action matches '%s'; mapped: %s -- pass the action's own name"),
		*Role, *PlayCheckDrive::DescribeAll(AllActions));
	return nullptr;
}

bool FPlayCheckDriveManager::ValueFromComponents(const UInputAction& Action, const FVector& Components, FVector& OutValue, FString& OutError)
{
	if (!FMath::IsFinite(Components.X) || !FMath::IsFinite(Components.Y) || !FMath::IsFinite(Components.Z))
	{
		OutError = FString::Printf(TEXT("%s: every component must be a finite number, got %s"), *Action.GetName(), *Components.ToString());
		return false;
	}
	const TCHAR* const ValueTypeName = GetValueTypeName(Action);
	const int32 UsedComponents = FMath::Max(1, static_cast<int32>(Action.ValueType));
	static const TCHAR* const ComponentLabels[] = { TEXT("x"), TEXT("y"), TEXT("z") };
	for (int32 Component = UsedComponents; Component < 3; ++Component)
	{
		if (Components[Component] != 0.0)
		{
			OutError = FString::Printf(TEXT("%s is %s %s action, which has no %s; got %s=%g"), *Action.GetName(),
				Action.ValueType == EInputActionValueType::Boolean ? TEXT("a") : TEXT("an"), ValueTypeName,
				ComponentLabels[Component], ComponentLabels[Component], Components[Component]);
			return false;
		}
	}
	if (Action.ValueType == EInputActionValueType::Boolean)
	{
		if (Components.X == 0.0)
		{
			OutError = FString::Printf(TEXT("%s is a Boolean action; press it with x != 0"), *Action.GetName());
			return false;
		}
		OutValue = FVector(1.0, 0.0, 0.0);
		return true;
	}
	OutValue = Components;
	return true;
}

bool FPlayCheckDriveManager::ResolveKey(const FString& Name, FKey& OutKey, FString& OutError)
{
	// Found, never added: a mistyped name does not grow the name table. An empty one is None, which is no key.
	const FKey Key{ FName(*Name, FNAME_Find) };
	if (!Key.IsValid())
	{
		OutError = FString::Printf(TEXT("'%s' is not a key: keys are named as the engine names them, e.g. W, SpaceBar, LeftShift, LeftMouseButton, ")
			TEXT("MouseX, MouseY, Gamepad_RightX, Gamepad_FaceButton_Bottom"), *Name);
		return false;
	}
	if (Key == EKeys::AnyKey)
	{
		OutError = TEXT("AnyKey stands for every key and cannot be pressed itself -- name the key");
		return false;
	}
	if (Key.IsTouch() || Key.IsGesture())
	{
		OutError = FString::Printf(TEXT("%s is a touch or gesture key, which carries a position the key channel does not drive"), *Key.GetFName().ToString());
		return false;
	}
	// The platform turns a real key into its virtual one; a virtual key sent itself reaches nothing mapped to the real one.
	if (Key.IsVirtual())
	{
		OutError = FString::Printf(TEXT("%s is a virtual key, which stands for whichever real key the platform maps to it (%s here) -- name that key"),
			*Key.GetFName().ToString(), *Key.GetVirtualKey().GetFName().ToString());
		return false;
	}
	if (Key.IsAxis2D() || Key.IsAxis3D())
	{
		// A paired axis is fed by its own axis keys; a motion key's vector has none.
		TArray<FKey> AllKeys;
		EKeys::GetAllKeys(AllKeys);
		TArray<FString> AxisKeyNames;
		for (const FKey& Candidate : AllKeys)
		{
			if (Candidate.IsAxis1D() && Candidate.GetPairedAxisKey() == Key)
			{
				AxisKeyNames.Add(Candidate.GetFName().ToString());
			}
		}
		OutError = AxisKeyNames.IsEmpty()
			? FString::Printf(TEXT("%s carries a vector the key channel does not drive"), *Key.GetFName().ToString())
			: FString::Printf(TEXT("%s is a paired axis, which its own axis keys feed -- drive those instead: %s"), *Key.GetFName().ToString(),
				*FString::Join(AxisKeyNames, TEXT(" and ")));
		return false;
	}
	// The engine's own key, so the name it is recorded and reported under keeps the engine's casing, not the caller's.
	OutKey = EKeys::GetKeyDetails(Key)->GetKey();
	return true;
}

bool FPlayCheckDriveManager::KeyValueFromComponents(const FKey& Key, const FVector& Components, FVector& OutValue, FString& OutError)
{
	const FString KeyName = Key.GetFName().ToString();
	if (!FMath::IsFinite(Components.X) || !FMath::IsFinite(Components.Y) || !FMath::IsFinite(Components.Z))
	{
		OutError = FString::Printf(TEXT("%s: every component must be a finite number, got %s"), *KeyName, *Components.ToString());
		return false;
	}
	if (Components.Y != 0.0 || Components.Z != 0.0)
	{
		OutError = FString::Printf(TEXT("%s is a key, which takes one value in x; got y=%g z=%g"), *KeyName, Components.Y, Components.Z);
		return false;
	}
	// Key state holds a float, which would turn a larger value into infinity.
	if (FMath::Abs(Components.X) > TNumericLimits<float>::Max())
	{
		OutError = FString::Printf(TEXT("%s: x must fit a float (at most %g either way), got %g"), *KeyName, TNumericLimits<float>::Max(), Components.X);
		return false;
	}
	if (Key.IsAxis1D())
	{
		OutValue = Components;
		return true;
	}
	if (Components.X == 0.0)
	{
		OutError = FString::Printf(TEXT("%s is a button; press it with x != 0"), *KeyName);
		return false;
	}
	OutValue = FVector(1.0, 0.0, 0.0);
	return true;
}

TArray<FPlayCheckLegacyMapping> FPlayCheckDriveManager::GetLegacyMappings(const APlayerController& Controller)
{
	TArray<FPlayCheckLegacyMapping> Mappings;
	const UPlayerInput* const PlayerInput = Controller.PlayerInput;
	if (PlayerInput == nullptr)
	{
		UE_LOGF(LogPlayCheck, Verbose, "GetLegacyMappings: %ls has no player input -- no legacy mappings", *Controller.GetName());
		return Mappings;
	}

	TSet<FName> BoundActions;
	TSet<FName> BoundAxes;
	PlayCheckDrive::ForEachInputComponentReadBy(Controller, [&BoundActions, &BoundAxes](const UInputComponent& Component)
	{
		PlayCheckDrive::AddComponentBoundLegacyNames(Component, BoundActions, BoundAxes);
	});

	const auto AddKey = [&Mappings](const FName Name, const bool bAxis, const bool bEngineDefined, const bool bBound, FPlayCheckLegacyKeyMapping&& KeyMapping)
	{
		FPlayCheckLegacyMapping* Mapping = Mappings.FindByPredicate([Name, bAxis, bEngineDefined](const FPlayCheckLegacyMapping& Candidate)
		{
			return Candidate.Name == Name && Candidate.bAxis == bAxis && Candidate.bEngineDefined == bEngineDefined;
		});
		if (Mapping == nullptr)
		{
			Mapping = &Mappings.AddDefaulted_GetRef();
			Mapping->Name = Name;
			Mapping->bAxis = bAxis;
			Mapping->bEngineDefined = bEngineDefined;
			Mapping->bBound = bBound;
		}
		const bool bAlreadyListed = Mapping->Keys.ContainsByPredicate([&KeyMapping](const FPlayCheckLegacyKeyMapping& Listed)
		{
			return Listed.Key == KeyMapping.Key && Listed.Scale == KeyMapping.Scale && Listed.Modifiers == KeyMapping.Modifiers;
		});
		if (!bAlreadyListed)
		{
			Mapping->Keys.Add(MoveTemp(KeyMapping));
		}
	};
	// The player input's own arrays hold the project's defaults as it rebuilt them, with the player's remaps applied; the engine's
	// own mappings (a DefaultPawn's, a spectator's) are kept apart and joined only when the key maps are built.
	const auto AddActionMappings = [&AddKey, &BoundActions](const TArray<FInputActionKeyMapping>& KeyMappings, const bool bEngineDefined)
	{
		for (const FInputActionKeyMapping& KeyMapping : KeyMappings)
		{
			AddKey(KeyMapping.ActionName, false, bEngineDefined, BoundActions.Contains(KeyMapping.ActionName),
				{ .Key = KeyMapping.Key, .Modifiers = PlayCheckDrive::MakeModifierKeys(KeyMapping.bShift, KeyMapping.bCtrl, KeyMapping.bAlt, KeyMapping.bCmd) });
		}
	};
	const auto AddAxisMappings = [&AddKey, &BoundAxes](const TArray<FInputAxisKeyMapping>& KeyMappings, const bool bEngineDefined)
	{
		for (const FInputAxisKeyMapping& KeyMapping : KeyMappings)
		{
			AddKey(KeyMapping.AxisName, true, bEngineDefined, BoundAxes.Contains(KeyMapping.AxisName), { .Key = KeyMapping.Key, .Scale = KeyMapping.Scale });
		}
	};
	AddActionMappings(PlayerInput->ActionMappings, false);
	AddActionMappings(UPlayerInput::GetEngineDefinedActionMappings(), true);
	AddAxisMappings(PlayerInput->AxisMappings, false);
	AddAxisMappings(UPlayerInput::GetEngineDefinedAxisMappings(), true);
	for (FPlayCheckLegacyMapping& Mapping : Mappings)
	{
		Mapping.bInverted = Mapping.bAxis && PlayerInput->InvertedAxis.Contains(Mapping.Name);
	}

	UE_LOGF(LogPlayCheck, Verbose, "GetLegacyMappings: %ls has %d legacy mapping(s); %d action and %d axis name(s) bound", *Controller.GetName(),
		Mappings.Num(), BoundActions.Num(), BoundAxes.Num());
	return Mappings;
}

TArray<FKey> FPlayCheckDriveManager::GetBoundKeys(const APlayerController& Controller)
{
	TArray<FKey> Keys;
	PlayCheckDrive::ForEachInputComponentReadBy(Controller, [&Keys](const UInputComponent& Component)
	{
		PlayCheckDrive::AddComponentBoundKeys(Component, Keys);
	});
	return Keys;
}

TArray<FPlayCheckDebugBinding> FPlayCheckDriveManager::GetDebugBindings(const APlayerController& Controller)
{
	TArray<FPlayCheckDebugBinding> Bindings;
	if (Controller.PlayerInput == nullptr || !PlayCheckDrive::AreDebugExecBindingsRun())
	{
		return Bindings;
	}
	for (const FKeyBind& Bind : Controller.PlayerInput->DebugExecBindings)
	{
		if (!Bind.bDisabled)
		{
			Bindings.Add({ .Key = Bind.Key, .Command = Bind.Command, .Modifiers = PlayCheckDrive::MakeModifierKeys(Bind.Shift, Bind.Control, Bind.Alt, Bind.Cmd) });
		}
	}
	return Bindings;
}

double FPlayCheckDriveManager::MeasureClearRun(const APawn& Pawn, const FVector2D& Direction, const double MaxDistance, FString& OutError)
{
	if (!FMath::IsFinite(Direction.X) || !FMath::IsFinite(Direction.Y))
	{
		OutError = FString::Printf(TEXT("measure_clear_run: the direction must be finite, got %s"), *Direction.ToString());
		return -1.0;
	}
	if (!FMath::IsFinite(MaxDistance) || MaxDistance <= 0.0 || MaxDistance > MaxClearanceDistance)
	{
		OutError = FString::Printf(TEXT("measure_clear_run: max_distance must be in (0, %g], got %g"), MaxClearanceDistance, MaxDistance);
		return -1.0;
	}
	const FVector2D Heading = Direction.GetSafeNormal();
	if (Heading.IsZero())
	{
		OutError = TEXT("measure_clear_run: the direction has no horizontal component to measure along");
		return -1.0;
	}

	UWorld* const World = Pawn.GetWorld();
	check(World);
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(PlayCheckClearRun), false, &Pawn);
	TArray<AActor*> AttachedActors;
	Pawn.GetAttachedActors(AttachedActors, true, true);
	QueryParams.AddIgnoredActors(AttachedActors);

	// The shape the pawn moves with, on the channel and responses it moves with.
	const UPrimitiveComponent* const Body = Cast<UPrimitiveComponent>(Pawn.GetRootComponent());
	if (Body == nullptr)
	{
		OutError = FString::Printf(TEXT("measure_clear_run: %s has no collision component at its root to sweep"), *Pawn.GetName());
		return -1.0;
	}
	FCollisionShape Shape = Body->GetCollisionShape();
	const double ShapeBottomBelowOrigin = Shape.GetExtent().Z;
	const FCollisionResponseParams ResponseParams(Body->GetCollisionResponseToChannels());
	const ECollisionChannel Channel = Body->GetCollisionObjectType();
	// Every shape rides a skin above where it rests, or one flush with the floor starts the sweep
	// penetrating it and measures nothing.
	double Lift = PlayCheckDrive::ClearanceFloorSkin;
	// A Character a project built without CharacterMovement (or with its own movement component) has no
	// step height to read, so it is swept at its full shape, as any other pawn is.
	const ACharacter* const Character = Cast<ACharacter>(&Pawn);
	const UCharacterMovementComponent* const CharacterMovement = Character != nullptr ? Character->GetCharacterMovement() : nullptr;
	if (Character != nullptr && CharacterMovement == nullptr)
	{
		UE_LOGF(LogPlayCheck, Log, "measure_clear_run: %ls is a Character with no CharacterMovementComponent -- sweeping its full shape with no step-height allowance",
			*Pawn.GetName());
	}
	if (Shape.IsCapsule() && CharacterMovement != nullptr)
	{
		const double StepHeight = CharacterMovement->MaxStepHeight;
		const double LiftedHalfHeight = FMath::Max(static_cast<double>(Shape.GetCapsuleRadius()), Shape.GetCapsuleHalfHeight() - StepHeight * 0.5);
		Lift = FMath::Max(Lift, Shape.GetCapsuleHalfHeight() - LiftedHalfHeight);
		Shape.SetCapsule(Shape.GetCapsuleRadius(), static_cast<float>(LiftedHalfHeight));
	}

	const FVector Origin = Pawn.GetActorLocation();
	const auto SweepAt = [&Origin, &Heading, Lift](const double Travelled)
	{
		return FVector(Origin.X + Heading.X * Travelled, Origin.Y + Heading.Y * Travelled, Origin.Z + Lift);
	};

	double Travelled = 0.0;
	FVector Previous = SweepAt(Travelled);
	while (Travelled < MaxDistance)
	{
		const double Step = FMath::Min(PlayCheckDrive::ClearanceStep, MaxDistance - Travelled);
		const FVector Here = SweepAt(Travelled + Step);
		FHitResult Hit;
		if (World->SweepSingleByChannel(Hit, Previous, Here, Body->GetComponentQuat(), Channel, Shape, QueryParams, ResponseParams))
		{
			UE_LOGF(LogPlayCheck, Log, "measure_clear_run: %ls blocked by %ls at %.1f uu", *Pawn.GetName(), *GetNameSafe(Hit.GetActor()),
				Hit.bStartPenetrating ? Travelled : Travelled + Hit.Distance);
			return Hit.bStartPenetrating ? Travelled : Travelled + Hit.Distance;
		}
		FHitResult Floor;
		if (!World->LineTraceSingleByChannel(Floor, Here, FVector(Here.X, Here.Y, Origin.Z - ShapeBottomBelowOrigin - PlayCheckDrive::ClearanceMaxDrop), Channel, QueryParams, ResponseParams))
		{
			UE_LOGF(LogPlayCheck, Log, "measure_clear_run: %ls reaches an edge at %.1f uu", *Pawn.GetName(), Travelled);
			return Travelled;
		}
		Travelled += Step;
		Previous = Here;
	}
	return MaxDistance;
}
