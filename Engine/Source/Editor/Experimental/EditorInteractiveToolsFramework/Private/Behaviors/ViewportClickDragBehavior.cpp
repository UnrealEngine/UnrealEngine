// Copyright Epic Games, Inc. All Rights Reserved.

#include "Behaviors/ViewportClickDragBehavior.h"

#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

namespace UE::Editor::ViewportInteractions
{
	TAutoConsoleVariable<float> DragThresholdOverride(
		TEXT("Editor.ViewportInteractions.DragThresholdOverride"),
		-1.0f,
		TEXT("Set to a >= 0 value to override all drag threshold values.")
	);
}

void UViewportClickDragBehavior::Initialize(IViewportClickDragBehaviorTarget* InTarget)
{
	check(InTarget != nullptr);
	Target = InTarget;
	
	DefaultPriority = UE::Editor::ViewportInteractions::DRAG_PRIORITY;
	DragConfirmedPriority = UE::Editor::ViewportInteractions::DRAG_CONFIRMED_PRIORITY;
}

void UViewportClickDragBehavior::SetDragConfirmedPriority(FInputCapturePriority InDragConfirmedPriority)
{
	DragConfirmedPriority = InDragConfirmedPriority;
}

FInputCapturePriority UViewportClickDragBehavior::GetPriority()
{
	FInputCapturePriority BasePriority = DefaultPriority;
	
	if (HasMovedEnoughForDrag())
	{
		BasePriority = DragConfirmedPriority;
	}
	
	return BasePriority.MakeHigher(ActiveBindingComplexity);
}

FInputCaptureRequest UViewportClickDragBehavior::WantsCapture(const FInputDeviceState& InInputState)
{
	const FVector2D& MousePosition = GetMousePosition(InInputState);

	if (!MouseTraveledDistance.IsSet())
	{
		ActiveBindingComplexity = GetBindingComplexity(EInputStage::Start, InInputState);
		if (ActiveBindingComplexity > 0)
		{
			// Make sure behavior knows we are not dragging yet
			bDragging = false;

			// Traveled distance is 0.0f if mouse was just pressed
			MouseTraveledDistance = 0.0f;

			// Cache button down location
			MouseDownPosition = MousePosition;
		}
		else
		{
			return FInputCaptureRequest::Ignore();
		}
	}
	else
	{
		if (InInputState.IsFromDevice(EInputDevices::Mouse))
		{
			ActiveBindingComplexity = GetBindingComplexity(EInputStage::Continue, InInputState);
			if (ActiveBindingComplexity <= 0)
			{
				MouseTraveledDistance = TOptional<float>();
				return FInputCaptureRequest::Ignore();
			}
		}
		
		MouseTraveledDistance = static_cast<float>(FVector2D::Distance(MousePosition, MouseDownPosition));
	}

	const FInputRayHit HitResult = Target->CanBeginClickDragSequence(GetDeviceRay(InInputState));
	if (!HitResult.bHit)
	{
		MouseTraveledDistance = TOptional<float>();
		ActiveBindingComplexity = 0;
		return FInputCaptureRequest::Ignore();
	}
	
	return FInputCaptureRequest::Begin(this, EInputCaptureSide::Any, HitResult.HitDepth);
}

FInputCaptureUpdate UViewportClickDragBehavior::BeginCapture(const FInputDeviceState& InputState, EInputCaptureSide eSide)
{
	if (Target)
	{
		Target->OnBeginCapture(GetDeviceRay(InputState));
	}

	OnStateUpdatedInternal(InputState);
	return FInputCaptureUpdate::Begin(this, EInputCaptureSide::Any);
}

FInputCaptureUpdate UViewportClickDragBehavior::UpdateCapture(const FInputDeviceState& InputState, const FInputCaptureData& CaptureData)
{
	const FVector2D& MousePosition = GetMousePosition(InputState);

	// This happens when a keyboard event is routed to the active mouse capture for updating modifier states
	// The behavior should always continue here so that subsequent mouse updates can end capture more correctly	
	if (!InputState.IsFromDevice(EInputDevices::Mouse))
	{
		return FInputCaptureUpdate::Continue();
	}
	
	if (DidAnyBindingStateChange(InputState))
	{
		OnStateUpdatedInternal(InputState);
	}
	
	if (GetBindingComplexity(EInputStage::Continue, InputState) <= 0)
	{
		if (bDragging)
		{
			OnDragEndInternal(InputState, CaptureData);
			bDragging = false;
		}
		MouseTraveledDistance = TOptional<float>();
		return FInputCaptureUpdate::End();
	}
	
	MouseTraveledDistance = static_cast<float>(FVector2D::Distance(MousePosition, MouseDownPosition));

	if (!bDragging && HasMovedEnoughForDrag())
	{
		bDragging = true;
		OnDragStartInternal(InputState);
	}

	if (bDragging)
	{
		OnClickDragInternal(InputState, CaptureData);
	}
	
	return FInputCaptureUpdate::Continue();
}

void UViewportClickDragBehavior::ForceEndCapture(const FInputCaptureData& CaptureData)
{
	MouseTraveledDistance = TOptional<float>();
	ActiveBindingComplexity = 0;

	if (bDragging)
	{
		bDragging = false;
		OnDragEndInternal(FInputDeviceState(), CaptureData);
	}
}

void UViewportClickDragBehavior::SetBindings(const TArray<UE::Editor::ViewportInteractions::FButtonBinding>& InBindings)
{
	Bindings = InBindings;
	bRequiresTrigger = Algo::FindByPredicate(Bindings, [](const UE::Editor::ViewportInteractions::FButtonBinding& InBinding) { return InBinding.bTriggersStart; }) != nullptr;
}

FInputDeviceRay UViewportClickDragBehavior::GetDeviceRay(const FInputDeviceState& InInputDeviceState)
{
	if (InInputDeviceState.IsFromDevice(EInputDevices::Mouse))
	{
		const FVector2D& MousePosition = GetMousePosition(InInputDeviceState);
		const FRay& WorldRay = UsesUnboundedCursor() ? InInputDeviceState.Mouse.UnboundedWorldRay : InInputDeviceState.Mouse.WorldRay;

		return FInputDeviceRay(WorldRay, MousePosition);
	}

	return FInputDeviceRay(FRay(FVector::ZeroVector, FVector(0, 0, 1), true));
}

const FVector2D& UViewportClickDragBehavior::GetMousePosition(const FInputDeviceState& InInputDeviceState) const
{
	return UsesUnboundedCursor() ? InInputDeviceState.Mouse.UnboundedPosition2D : InInputDeviceState.Mouse.Position2D;
}

bool UViewportClickDragBehavior::UsesUnboundedCursor() const
{
	return UnboundedCursor.IsSet() ? UnboundedCursor.Get() : false;
}

void UViewportClickDragBehavior::SetUsesUnboundedCursor(TAttribute<bool> InUsesUnboundedCursor)
{
	UnboundedCursor = InUsesUnboundedCursor;
}

void UViewportClickDragBehavior::ResetDrag(const FInputDeviceState& InputState)
{
	if (bDragging)
	{
		OnDragEndInternal(InputState, {});
		bDragging = false;
	}
	
	MouseDownPosition = GetMousePosition(InputState);
	MouseTraveledDistance = 0.0f;
}

namespace UE::Editor::ViewportInteractions::Private
{
	FDeviceButtonState DownState(const FKey& InKey, bool bInDown)
	{
		FDeviceButtonState State(InKey);
		State.bDown = bInDown;
		return State;
	}
}

void UViewportClickDragBehavior::ProcessBinding(EInputStage Stage, const FInputDeviceState& InputDeviceState, const UE::Editor::ViewportInteractions::FButtonBinding& Binding, int32& OutComplexity, bool& bOutTrigger)
{
	if (TSharedPtr<FUICommandInfo> Command = Binding.Command.Pin())
	{
		for (uint32 i = 0; i < static_cast<uint8>(EMultipleKeyBindingIndex::NumChords); ++i)
		{
			EMultipleKeyBindingIndex ChordIndex = static_cast<EMultipleKeyBindingIndex>(i);
			const FInputChord& Chord = *Command->GetActiveChord(ChordIndex);
			if (Chord.IsValidChord())
			{
				// Use temporary state, as _either_ of the bound chords could be used
				int32 ChordComplexity = 0;
				bool bHasTrigger = false;
			
				ProcessBindingChord(Stage, InputDeviceState, Binding, Chord, ChordComplexity, bHasTrigger);
				if (ChordComplexity == INDEX_NONE)
				{
					continue;
				}
				
				if (ChordComplexity > 0)
				{
					OutComplexity += ChordComplexity;
					bOutTrigger = bOutTrigger || bHasTrigger; 
					return;
				}
			}
		}
		
		// No bound chord was valid, and this binding is required, so it fails
		if (Stage == EInputStage::Start ? Binding.bRequiredToStart : Binding.bRequiredToContinue)
		{
			OutComplexity = INDEX_NONE;
		}
	}
	else
	{
		ProcessBindingChord(Stage, InputDeviceState, Binding, Binding.Chord, OutComplexity, bOutTrigger);
	}
}

void UViewportClickDragBehavior::ProcessBindingChord(EInputStage Stage, const FInputDeviceState& InputDeviceState, const UE::Editor::ViewportInteractions::FButtonBinding& Binding, const FInputChord& Chord, int32& OutComplexity, bool& bOutTrigger)
{
	const FDeviceButtonState State = InputDeviceState.GetButtonState(Chord.Key);
	
	const bool bRequired = Stage == EInputStage::Start ? Binding.bRequiredToStart : Binding.bRequiredToContinue;
	
#define CHECK_REQUIRED(value) if (value) { ++OutComplexity; } else if (bRequired) { OutComplexity = INDEX_NONE; return; }

	CHECK_REQUIRED(State.bDown);
	
	if (Chord.NeedsShift())
	{
		CHECK_REQUIRED(InputDeviceState.bShiftKeyDown);
	}
	
	if (Chord.NeedsAlt())
	{
		CHECK_REQUIRED(InputDeviceState.bAltKeyDown);
	}
	
	if (Chord.NeedsControl())
	{
		CHECK_REQUIRED(InputDeviceState.bCtrlKeyDown);
	}
	
	if (Chord.NeedsCommand())
	{
		CHECK_REQUIRED(InputDeviceState.bCmdKeyDown);
	}
	
#undef CHECK_REQUIRED
	
	bOutTrigger = bOutTrigger || (Binding.bTriggersStart && (Stage == EInputStage::Start ? State.bPressed : State.bDown));
}

int32 UViewportClickDragBehavior::GetBindingComplexity(EInputStage Stage, const FInputDeviceState& InputDeviceState)
{
	int32 Complexity = 0;
	bool bHasTrigger = false;

	for (const UE::Editor::ViewportInteractions::FButtonBinding& Binding : Bindings)
	{
		ProcessBinding(Stage, InputDeviceState, Binding, Complexity, bHasTrigger);
		if (Complexity == INDEX_NONE)
		{
			return INDEX_NONE;
		}
	}
	
	return (!bRequiresTrigger || bHasTrigger) ? Complexity : INDEX_NONE;
}

bool UViewportClickDragBehavior::DidAnyBindingStateChange(const FInputDeviceState& InputDeviceState) const
{
	for (const UE::Editor::ViewportInteractions::FButtonBinding& Binding : Bindings)
	{
		if (TSharedPtr<FUICommandInfo> Command = Binding.Command.Pin())
		{
			for (uint32 i = 0; i < static_cast<uint8>(EMultipleKeyBindingIndex::NumChords); ++i)
			{
				EMultipleKeyBindingIndex ChordIndex = static_cast<EMultipleKeyBindingIndex>(i);
				const FInputChord& Chord = *Command->GetActiveChord(ChordIndex);
				if (Chord.IsValidChord())
				{
					const FDeviceButtonState State = InputDeviceState.GetButtonState(Chord.Key);
					if (State.bPressed || State.bReleased) return true;
				}
			}
		}
		else
		{
			const FDeviceButtonState State = InputDeviceState.GetButtonState(Binding.Chord.Key);
			if (State.bPressed || State.bReleased) return true;
		}
	}
	
	return false;
}

void UViewportClickDragBehavior::OnDragStartInternal(const FInputDeviceState& InputState)
{
	Target->OnDragStart(GetDeviceRay(InputState));
}

void UViewportClickDragBehavior::OnClickDragInternal(const FInputDeviceState& InputState, const FInputCaptureData& Data)
{
	Target->OnDrag(GetDeviceRay(InputState));
}

void UViewportClickDragBehavior::OnDragEndInternal(const FInputDeviceState& InputState, const FInputCaptureData& Data)
{
	Target->OnDragEnd(GetDeviceRay(InputState));
}

void UViewportClickDragBehavior::OnStateUpdatedInternal(const FInputDeviceState& InInputDeviceState)
{
	Target->OnStateUpdated(InInputDeviceState);
}

bool UViewportClickDragBehavior::HasMovedEnoughForDrag() const
{
	if (const float* TraveledDistance = MouseTraveledDistance.GetPtrOrNull())
	{
		const float Override = UE::Editor::ViewportInteractions::DragThresholdOverride.GetValueOnAnyThread();
		const float EffectiveThreshold = Override >= 0.0f ? Override : DragDistanceThreshold;
	
		if (*TraveledDistance > EffectiveThreshold)
		{
			return true;
		}
	}

	return false;
}
