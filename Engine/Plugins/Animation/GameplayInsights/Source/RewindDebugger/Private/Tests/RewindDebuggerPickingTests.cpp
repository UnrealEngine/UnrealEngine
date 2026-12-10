// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "IActorPickerMode.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/ScopeExit.h"
#include "RewindDebugger.h"

namespace
{
	// Update Slate's pressed-button state without dispatching synthetic clicks to editor widgets.
	class FTestMouseInput : public IInputProcessor
	{
	public:
		virtual void Tick(float, FSlateApplication&, TSharedRef<ICursor>) override
		{
		}

		virtual bool HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent&) override
		{
			return true;
		}

		virtual bool HandleMouseButtonUpEvent(FSlateApplication&, const FPointerEvent&) override
		{
			return true;
		}
	};

	class FTestPickerMode : public IActorPickerMode
	{
	public:
		virtual void BeginActorPickingMode(FOnGetAllowedClasses, FOnShouldFilterActor, FOnActorSelected) const override
		{
			CancelPreviousSession();
			bActive = true;
		}

		virtual void BeginElementPickingMode(FOnShouldFilterElement, FOnElementSelected InSelected) const override
		{
			CancelPreviousSession();
			Selected = MoveTemp(InSelected);
			bActive = true;
		}

		virtual void EndActorPickingMode() const override
		{
			bActive = false;
			CancelPreviousSession();
		}

		virtual bool IsInActorPickingMode() const override
		{
			return bActive;
		}

	private:
		void CancelPreviousSession() const
		{
			FOnElementSelected Previous = MoveTemp(Selected);
			Selected.Unbind();
			Previous.ExecuteIfBound(FTypedElementHandle());
		}

		mutable bool bActive = false;
		mutable FOnElementSelected Selected;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRewindDebuggerPickingTest, "Editor.RewindDebugger.PickingRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRewindDebuggerPickingTest::RunTest(const FString& Parameters)
{
	FSlateApplication& Slate = FSlateApplication::Get();
	IActorPickerMode* PreviousPicker = IActorPickerMode::Get();
	if (!FRewindDebugger::Instance())
	{
		FRewindDebugger::Initialize();
	}
	FRewindDebugger& Debugger = *FRewindDebugger::Instance();
	// OnPIEStopped below also stops a local recording, which recording without PIE lets run with no play world.
	if (GEditor->PlayWorld || GEditor->bIsSimulatingInEditor || (PreviousPicker && PreviousPicker->IsInActorPickingMode())
		|| !Slate.GetPressedMouseButtons().IsEmpty() || Debugger.IsRecordingLocalSession())
	{
		AddError(TEXT("This test requires an idle editor without an active picking, play or recording session."));
		return false;
	}
	TGuardValue<bool> PickingGuard(Debugger.bIsPickingDebugTarget, false);
	TGuardValue<bool> EjectedGuard(Debugger.bPickingEjectedPIE, false);
	TGuardValue<bool> PossessGuard(Debugger.bPickingPossessQueued, false);
	// OnPIEStopped below also drops the display world, which an analysis already open may have had chosen.
	TGuardValue<bool> DisplayWorldGuard(Debugger.bDisplayWorldIdValid, Debugger.bDisplayWorldIdValid);
	const bool bWasToggleQueued = GEditor->IsToggleBetweenPIEandSIEQueued();
	FTestPickerMode Picker;
	IActorPickerMode::Set(&Picker);
	ON_SCOPE_EXIT
	{
		Picker.EndActorPickingMode();
		IActorPickerMode::Set(PreviousPicker);
		GEditor->bIsSimulatingInEditor = false;
		GEditor->bIsToggleBetweenPIEandSIEQueued = bWasToggleQueued;
	};

	// Stand in for an eject that has completed, without starting a play world.
	GEditor->bIsSimulatingInEditor = true;
	GEditor->CancelRequestToggleBetweenPIEandSIE();
	Debugger.BeginDebugTargetPicking(FRewindDebugger::FOnDebugTargetPicked());
	Debugger.bPickingEjectedPIE = true;
	Picker.BeginActorPickingMode(FOnGetAllowedClasses(), FOnShouldFilterActor(), FOnActorSelected());
	TestFalse(TEXT("The replaced debug-target session ended"), Debugger.bIsPickingDebugTarget);
	Debugger.RestorePIEAfterPicking();
	TestFalse(TEXT("A replacement picker is allowed to finish before possession"), GEditor->IsToggleBetweenPIEandSIEQueued());
	TestTrue(TEXT("The replacement picker remains active"), Picker.IsInActorPickingMode());
	Picker.EndActorPickingMode();
	Debugger.RestorePIEAfterPicking();
	TestTrue(TEXT("Finishing the replacement queues possession"), GEditor->IsToggleBetweenPIEandSIEQueued());
	GEditor->CancelRequestToggleBetweenPIEandSIE();
	Debugger.RestorePIEAfterPicking();
	TestFalse(TEXT("Possession is requested only once"), GEditor->IsToggleBetweenPIEandSIEQueued());

	// At shutdown no later call can retry, so another caller's picker does not hold the possess back.
	Debugger.bPickingEjectedPIE = true;
	Picker.BeginActorPickingMode(FOnGetAllowedClasses(), FOnShouldFilterActor(), FOnActorSelected());
	Debugger.RestorePIEAfterPicking(/*bCanDefer=*/false);
	TestTrue(TEXT("A restoration that cannot be deferred queues possession under another picker"), GEditor->IsToggleBetweenPIEandSIEQueued());
	GEditor->CancelRequestToggleBetweenPIEandSIE();
	Picker.EndActorPickingMode();

	// Mouse-down takes focus from the viewport; mouse-up can arrive several frames later.
	const TSharedRef<FTestMouseInput> MouseInput = MakeShared<FTestMouseInput>();
	Slate.RegisterInputPreProcessor(MouseInput, EInputPreProcessorType::Overlay);
	const FPointerEvent MouseDown(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex,
		FVector2f::ZeroVector, FVector2f::ZeroVector, TSet<FKey>{EKeys::LeftMouseButton},
		EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	const FPointerEvent MouseUp(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex,
		FVector2f::ZeroVector, FVector2f::ZeroVector, TSet<FKey>(),
		EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	ON_SCOPE_EXIT
	{
		if (Slate.GetPressedMouseButtons().Contains(EKeys::LeftMouseButton))
		{
			Slate.ProcessMouseButtonUpEvent(MouseUp);
		}
		Slate.UnregisterInputPreProcessor(MouseInput);
	};
	Debugger.BeginDebugTargetPicking(FRewindDebugger::FOnDebugTargetPicked());
	Debugger.bPickingEjectedPIE = true;
	Slate.ProcessMouseButtonDownEvent(nullptr, MouseDown);
	TestTrue(TEXT("Slate records the held mouse button"), Slate.GetPressedMouseButtons().Contains(EKeys::LeftMouseButton));
	Picker.EndActorPickingMode();
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Debugger.RestorePIEAfterPicking();
		TestFalse(TEXT("Holding the eyedropper does not possess between frames"), GEditor->IsToggleBetweenPIEandSIEQueued());
		TestTrue(TEXT("Restoration is still owed after mouse-down cancellation"), Debugger.bPickingEjectedPIE);
	}
	Slate.ProcessMouseButtonUpEvent(MouseUp);
	Debugger.BeginDebugTargetPicking(FRewindDebugger::FOnDebugTargetPicked());
	Debugger.RestorePIEAfterPicking();
	TestTrue(TEXT("The mouse-up picker remains active"), Picker.IsInActorPickingMode());
	TestFalse(TEXT("Restarting on mouse-up does not bounce through PIE"), GEditor->IsToggleBetweenPIEandSIEQueued());
	Picker.EndActorPickingMode();
	Debugger.RestorePIEAfterPicking();
	TestTrue(TEXT("Ending the restarted picker restores PIE"), GEditor->IsToggleBetweenPIEandSIEQueued());
	GEditor->CancelRequestToggleBetweenPIEandSIE();

	// Releasing outside the button must also settle restoration, even though no new picker starts.
	Debugger.BeginDebugTargetPicking(FRewindDebugger::FOnDebugTargetPicked());
	Debugger.bPickingEjectedPIE = true;
	Slate.ProcessMouseButtonDownEvent(nullptr, MouseDown);
	Picker.EndActorPickingMode();
	Debugger.RestorePIEAfterPicking();
	TestFalse(TEXT("A cancelled click waits for release"), GEditor->IsToggleBetweenPIEandSIEQueued());
	Slate.ProcessMouseButtonUpEvent(MouseUp);
	Debugger.RestorePIEAfterPicking();
	TestTrue(TEXT("Release without restarting still restores PIE"), GEditor->IsToggleBetweenPIEandSIEQueued());
	GEditor->CancelRequestToggleBetweenPIEandSIE();

	Debugger.BeginDebugTargetPicking(FRewindDebugger::FOnDebugTargetPicked());
	Debugger.bPickingEjectedPIE = true;
	Picker.BeginActorPickingMode(FOnGetAllowedClasses(), FOnShouldFilterActor(), FOnActorSelected());
	GEditor->bIsSimulatingInEditor = false;
	Debugger.OnSIESwitch(false);
	Debugger.RestorePIEAfterPicking();
	TestFalse(TEXT("Manual possession settles deferred restoration"), Debugger.bPickingEjectedPIE);
	TestFalse(TEXT("Manual possession does not cause another toggle"), GEditor->IsToggleBetweenPIEandSIEQueued());

	Debugger.BeginDebugTargetPicking(FRewindDebugger::FOnDebugTargetPicked());
	Debugger.bPickingEjectedPIE = true;
	GEditor->RequestToggleBetweenPIEandSIE();
	Picker.EndActorPickingMode();
	TestFalse(TEXT("Cancellation immediately withdraws an unprocessed eject"), GEditor->IsToggleBetweenPIEandSIEQueued());

	// Escape queued a possess and the eyedropper is clicked again before the editor tick processes it.
	GEditor->bIsSimulatingInEditor = true;
	GEditor->RequestToggleBetweenPIEandSIE();
	Debugger.BeginDebugTargetPicking(FRewindDebugger::FOnDebugTargetPicked());
	TestFalse(TEXT("Starting in SIE withdraws the queued possess"), GEditor->IsToggleBetweenPIEandSIEQueued());
	TestTrue(TEXT("The new session takes over the possess"), Debugger.bPickingEjectedPIE);
	Picker.EndActorPickingMode();
	Debugger.RestorePIEAfterPicking();
	TestTrue(TEXT("Ending the session queues the possess it took over"), GEditor->IsToggleBetweenPIEandSIEQueued());

	// The play session stops before the editor tick processes that possess.
	Debugger.OnPIEStopped(false);
	TestFalse(TEXT("Stopping PIE withdraws a possess that is still queued"), GEditor->IsToggleBetweenPIEandSIEQueued());
	TestFalse(TEXT("Stopping PIE leaves no possess queued"), Debugger.bPickingPossessQueued);

	// The play session stops while a session that ejected it is still running.
	Debugger.BeginDebugTargetPicking(FRewindDebugger::FOnDebugTargetPicked());
	Debugger.bPickingEjectedPIE = true;
	GEditor->RequestToggleBetweenPIEandSIE();
	Debugger.OnPIEStopped(false);
	TestFalse(TEXT("Stopping PIE ends the picking session"), Debugger.bIsPickingDebugTarget);
	TestFalse(TEXT("Stopping PIE clears the restoration obligation"), Debugger.bPickingEjectedPIE);
	TestFalse(TEXT("Stopping PIE withdraws the unprocessed eject"), GEditor->IsToggleBetweenPIEandSIEQueued());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
