// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorModeActorPicker.h"
#include "ShowFlags/EditorShowFlags.h"

#include "ActorPickerElementUtils.h"
#include "ActorPickerViewportInteraction.h"
#include "Components/ActorComponent.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "Elements/Interfaces/TypedElementSelectionInterface.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "LevelEditorViewport.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"
#include "Widgets/SToolTip.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "PropertyPicker"

FEdModeActorPicker::FEdModeActorPicker()
{
}

void FEdModeActorPicker::Enter()
{
	FEdMode::Enter();
	GetModeManager()->OnEditorModeIDChanged().AddSP(this, &FEdModeActorPicker::OnEditorModeIDChanged);
	PickState = EPickState::NotOverViewport;
	HoveredActor.Reset();
	CursorDecoratorWindow = SWindow::MakeCursorDecorator();
	FSlateApplication::Get().AddWindow(CursorDecoratorWindow.ToSharedRef(), true);
	CursorDecoratorWindow->SetContent(
		SNew(SToolTip)
		.Text(this, &FEdModeActorPicker::GetCursorDecoratorText)
		);
		
	GetModeManager()->GetInteractiveToolsContext()->OnBuildViewportInteractions().AddSP(this, &FEdModeActorPicker::OnBuildViewportInteractions);
}

void FEdModeActorPicker::Tick(FEditorViewportClient* ViewportClient, float DeltaTime)
{
	if(CursorDecoratorWindow.IsValid())
	{
		CursorDecoratorWindow->MoveWindowTo(FSlateApplication::Get().GetCursorPos() + FSlateApplication::Get().GetCursorSize());
	}

	FEdMode::Tick(ViewportClient, DeltaTime);
}

bool FEdModeActorPicker::MouseEnter(FEditorViewportClient* ViewportClient, FViewport* Viewport,int32 x, int32 y)
{
	PickState = EPickState::OverViewport;
	HoveredActor.Reset();
	HoveredElementHandle.Release();
	UpdateWidgetVisibility(WidgetVisibilityState::StoreAndHide, ViewportClient);
	return FEdMode::MouseEnter(ViewportClient, Viewport, x, y);
}

bool FEdModeActorPicker::MouseLeave(FEditorViewportClient* ViewportClient, FViewport* Viewport)
{
	PickState = EPickState::NotOverViewport;
	HoveredActor.Reset();
	HoveredElementHandle.Release();
	UpdateWidgetVisibility(WidgetVisibilityState::Restore);
	return FEdMode::MouseLeave(ViewportClient, Viewport);
}

bool FEdModeActorPicker::MouseMove(FEditorViewportClient* ViewportClient, FViewport* Viewport, int32 x, int32 y)
{
	if (ViewportInteraction.IsValid())
	{
		return false;
	}

	if (ViewportClient == GCurrentLevelEditingViewportClient)
	{
		int32 HitX = Viewport->GetMouseX();
		int32 HitY = Viewport->GetMouseY();
		UpdateHoveredActor(Viewport->GetHitProxy(HitX, HitY));
	}
	else
	{
		PickState = EPickState::NotOverViewport;
		HoveredActor.Reset();
		HoveredElementHandle.Release();
	}

	return true;
}

bool FEdModeActorPicker::LostFocus(FEditorViewportClient* ViewportClient, FViewport* Viewport)
{
	if (ViewportClient == GCurrentLevelEditingViewportClient)
	{
		UpdateWidgetVisibility(WidgetVisibilityState::Restore);
		// Make sure actor picking mode is disabled once the active viewport loses focus
		RequestDeletion();
		return true;
	}

	return false;
}

bool FEdModeActorPicker::InputKey(FEditorViewportClient* ViewportClient, FViewport* Viewport, FKey Key, EInputEvent Event)
{
	if (ViewportClient == GCurrentLevelEditingViewportClient)
	{
		if (Key == EKeys::LeftMouseButton && Event == IE_Pressed && !ViewportInteraction.IsValid())
		{
			// See if we clicked on an actor
			int32 HitX = Viewport->GetMouseX();
			int32 HitY = Viewport->GetMouseY();
			OnTrySelectActor(Viewport->GetHitProxy(HitX, HitY));
			return true;
		}
		else if(Key == EKeys::Escape && Event == IE_Pressed)
		{
			UpdateWidgetVisibility(WidgetVisibilityState::Restore);
			RequestDeletion();
			return true;
		}
	}
	else
	{
		UpdateWidgetVisibility(WidgetVisibilityState::Restore);
		RequestDeletion();
	}

	return false;
}

bool FEdModeActorPicker::GetCursor(EMouseCursor::Type& OutCursor) const
{
	if((HoveredActor.IsValid() || HoveredElementHandle.IsSet()) && PickState == EPickState::OverActor)
	{
		OutCursor = EMouseCursor::EyeDropper;
	}
	else
	{
		OutCursor = EMouseCursor::SlashedCircle;
	}
	
	return true;
}

bool FEdModeActorPicker::UsesToolkits() const
{
	return false;
}

bool FEdModeActorPicker::IsCompatibleWith(FEditorModeID OtherModeID) const
{
	// We want to be able to perform this action with all the built-in editor modes
	return OtherModeID != FBuiltinEditorModes::EM_None;
}

void FEdModeActorPicker::ResetPickingDelegates()
{
	OnActorSelected = FOnActorSelected();
	OnElementSelected = FOnElementSelected();
	OnGetAllowedClasses = FOnGetAllowedClasses();
	OnShouldFilterActor = FOnShouldFilterActor();
	OnShouldFilterElement = FOnShouldFilterElement();
}

void FEdModeActorPicker::NotifyPickingCancelled()
{
	// A session that reuses the mode before its deferred Exit must not inherit this hover, whose filter result was the ended session's.
	HoveredActor.Reset();
	HoveredElementHandle.Release();
	HoveredPickedObject.Reset();
	HoveredElementDisplayName = FText();
	PickState = EPickState::NotOverViewport;

	// Taken out before it runs, so a callback that ends the mode again is not reported a second time.
	const FOnElementSelected ElementSelected = MoveTemp(OnElementSelected);
	ResetPickingDelegates();
	ElementSelected.ExecuteIfBound(FTypedElementHandle());
}

void FEdModeActorPicker::OnEditorModeIDChanged(const FEditorModeID& InModeID, const bool bIsEnteringMode)
{
	if (InModeID == GetID() && !bIsEnteringMode)
	{
		// Exit is deferred until the next mode-tools tick. Release the session now, while its caller is still alive.
		NotifyPickingCancelled();
	}
}

void FEdModeActorPicker::Exit()
{
	GetModeManager()->OnEditorModeIDChanged().RemoveAll(this);
	NotifyPickingCancelled();

	if (CursorDecoratorWindow.IsValid())
	{
		CursorDecoratorWindow->RequestDestroyWindow();
		CursorDecoratorWindow.Reset();
	}

	UpdateWidgetVisibility(WidgetVisibilityState::Restore);
	
	ViewportInteraction.Reset();
	GetModeManager()->GetInteractiveToolsContext()->OnBuildViewportInteractions().RemoveAll(this);
	
	FEdMode::Exit();
}

FText FEdModeActorPicker::GetCursorDecoratorText() const
{
	switch(PickState)
	{
	default:
	case EPickState::NotOverViewport:
		return LOCTEXT("PickActor_NotOverViewport", "Pick an actor by clicking on it in the active level viewport");
	case EPickState::OverViewport:
		return LOCTEXT("PickActor_NotOverActor", "Pick an actor by clicking on it");
	case EPickState::OverIncompatibleActor:
		{
			if(HoveredActor.IsValid())
			{
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("Actor"), FText::FromString(HoveredActor.Get()->GetActorNameOrLabel()));
				return FText::Format(LOCTEXT("PickActor_OverIncompatibleActor", "{Actor} is incompatible"), Arguments);
			}
			else if (HoveredElementHandle.IsSet())
			{
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("Element"), HoveredElementDisplayName);
				return FText::Format(LOCTEXT("PickElement_OverIncompatibleElement", "{Element} is incompatible"), Arguments);
			}
			else
			{
				return LOCTEXT("PickActor_NotOverActor", "Pick an actor by clicking on it");
			}
		}
	case EPickState::OverActor:
		{
			if(HoveredActor.IsValid())
			{
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("Actor"), FText::FromString(HoveredActor.Get()->GetActorNameOrLabel()));
				return FText::Format(LOCTEXT("PickActor_OverActor", "Pick {Actor}"), Arguments);
			}
			else if (HoveredElementHandle.IsSet())
			{
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("Element"), HoveredElementDisplayName);
				return FText::Format(LOCTEXT("PickActor_OverElement", "Pick {Element}"), Arguments);
			}
			else
			{
				return LOCTEXT("PickActor_NotOverActor", "Pick an actor by clicking on it");
			}
		}
	}
}

/**
 * @return Whether a viewport click on the hit actor that selects InSelectedActor stays within the hit actor's own hierarchy:
 * the actor itself, or an actor reached through its selection parents and, for a child actor, its parent actor.
 */
static bool IsSelectionWithinHitActor(const AActor& InHitActor, const AActor& InSelectedActor)
{
	if (&InHitActor == &InSelectedActor)
	{
		return true;
	}
	// Both links lead to attachment ancestors, so the recursion ends at the top of the hierarchy.
	const AActor* SelectionParent = InHitActor.GetSelectionParent();
	const AActor* ParentActor = InHitActor.GetParentActor();
	return (SelectionParent != nullptr && IsSelectionWithinHitActor(*SelectionParent, InSelectedActor))
		|| (ParentActor != nullptr && ParentActor != SelectionParent && IsSelectionWithinHitActor(*ParentActor, InSelectedActor));
}

/**
 * @return The element handed to an element picking client for a hit. Actor hits deliver the element of the actor a
 * viewport click would select, after the root selection parent climb, as actor picking does, since Align Grid To Actor
 * reads that element's transform directly. What a viewport click would select is delivered instead when that lies outside
 * the hit actor's own hierarchy, which is how the components of an entity proxy actor forward to the entity they draw, or
 * to the legacy proxy actor that stands in for it.
 */
static FTypedElementHandle GetHitElement(const HHitProxy& HitProxy, const UTypedElementRegistry& Registry, const UTypedElementSelectionSet* SelectionSet)
{
	FTypedElementHandle HitElement = HitProxy.GetElementHandle();
	if (!HitProxy.IsA(HActor::StaticGetType()))
	{
		return HitElement;
	}

	const AActor* Actor = static_cast<const HActor&>(HitProxy).Actor;
	if (Actor == nullptr)
	{
		return HitElement;
	}

	const AActor* PickedActor = Actor;
	if (HitElement && SelectionSet)
	{
		const FTypedElementHandle SelectionElement = SelectionSet->GetSelectionElement(HitElement, ETypedElementSelectionMethod::Primary);
		if (!SelectionElement)
		{
			// A viewport click on this component selects nothing, as for a proxy component of an entity with no readable ancestor.
			return FTypedElementHandle();
		}

		const TTypedElement<ITypedElementObjectInterface> ObjectElement = Registry.GetElement<ITypedElementObjectInterface>(SelectionElement);
		const UObject* SelectedObject = ObjectElement ? ObjectElement.GetObject() : nullptr;
		const AActor* SelectedActor = Cast<AActor>(SelectedObject);
		if (const UActorComponent* SelectedComponent = Cast<UActorComponent>(SelectedObject))
		{
			SelectedActor = SelectedComponent->GetOwner();
		}
		if (SelectedActor == nullptr || !IsSelectionWithinHitActor(*Actor, *SelectedActor))
		{
			return SelectionElement;
		}
		// For a child actor this is its parent actor, which is not its selection parent with per-instance properties.
		PickedActor = SelectedActor;
	}

	// A child actor with per-instance properties is a selection child that can have no selection parent.
	if (const AActor* RootSelectionParent = PickedActor->GetRootSelectionParent())
	{
		PickedActor = RootSelectionParent;
	}
	return UEngineElementsLibrary::AcquireEditorActorElementHandle(PickedActor);
}

void FEdModeActorPicker::UpdateHoveredActor(const HHitProxy* HitProxy)
{
	HoveredActor.Reset();

	if (HitProxy != nullptr && OnElementSelected.IsBound())
	{
		const UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
		if (Registry == nullptr)
		{
			HoveredElementHandle.Release();
			PickState = EPickState::OverViewport;
			return;
		}

		// The same selection set GetPickedObject consults, so the hit remap and the pick resolution agree.
		FTypedElementHandle ElementHandle = GetHitElement(*HitProxy, *Registry, GLevelEditorModeTools().GetEditorSelectionSet());
		UObject* PickedObject = ElementHandle ? UE::ActorPicker::GetPickedObject(ElementHandle) : nullptr;
		if (ElementHandle && ElementHandle == HoveredElementHandle && PickedObject == HoveredPickedObject.Get())
		{
			// Still over the element of the previous mouse move, resolving to the same object. Picking does not change the
			// selection, so its label and filter result stand, and the per-move cost stays at the resolution above.
			return;
		}

		HoveredElementHandle.Release();
		HoveredPickedObject.Reset();
		PickState = EPickState::OverViewport;
		if (!ElementHandle)
		{
			return;
		}

		HoveredElementDisplayName = UE::ActorPicker::GetPickedObjectDisplayName(PickedObject);
		PickState = IsElementValid(ElementHandle) ? EPickState::OverActor : EPickState::OverIncompatibleActor;
		HoveredElementHandle = MoveTemp(ElementHandle);
		HoveredPickedObject = PickedObject;
		return;
	}

	HoveredElementHandle.Release();
	PickState = EPickState::OverViewport;

	if (HitProxy != nullptr && HitProxy->IsA(HActor::StaticGetType()))
	{
		const HActor* ActorHit = static_cast<const HActor*>(HitProxy);
		if (ActorHit->Actor)
		{
			AActor* Actor = ActorHit->Actor;
			if (Actor->IsSelectionChild())
			{
				Actor = Actor->GetRootSelectionParent();
			}
			HoveredActor = Actor;
			PickState = IsActorValid(Actor) ? EPickState::OverActor : EPickState::OverIncompatibleActor;
		}
	}
}

void FEdModeActorPicker::OnTrySelectActor(const HHitProxy* HitProxy)
{
	UpdateHoveredActor(HitProxy);

	bool bSelected = false;

	if (OnElementSelected.IsBound())
	{
		// Asked afresh for the click rather than read from the hover cache: the filter may depend on state that moved since.
		if (HoveredElementHandle.IsSet())
		{
			PickState = IsElementValid(HoveredElementHandle) ? EPickState::OverActor : EPickState::OverIncompatibleActor;
		}
		if (PickState == EPickState::OverActor)
		{
			const FTypedElementHandle ElementToSelect = MoveTemp(HoveredElementHandle);

			// Taken out before it runs, so the mode exit below does not report this session as cancelled on top of the pick.
			const FOnElementSelected ElementSelected = MoveTemp(OnElementSelected);
			ResetPickingDelegates();
			ElementSelected.Execute(ElementToSelect);
			ensureMsgf(!OnElementSelected.IsBound() && !OnActorSelected.IsBound(),
				TEXT("Starting a picking session from inside a picking callback is not supported: the mode exit below would cancel it."));
			bSelected = true;
		}
	}
	else if (PickState == EPickState::OverActor && HoveredActor.IsValid())
	{
		// Taken out before it runs, as above: a callback that ends the picker resets the delegates synchronously.
		const FOnActorSelected ActorSelected = MoveTemp(OnActorSelected);
		ResetPickingDelegates();
		ActorSelected.ExecuteIfBound(HoveredActor.Get());
		bSelected = true;
	}

	if (bSelected)
	{
		UpdateWidgetVisibility(WidgetVisibilityState::Restore);
		RequestDeletion();
	}
}

bool FEdModeActorPicker::IsActorValid(const AActor *const Actor) const
{
	bool bIsValid = false;

	if(Actor)
	{
		bool bHasValidClass = true;
		if(OnGetAllowedClasses.IsBound())
		{
			bHasValidClass = false;

			TArray<const UClass*> AllowedClasses;
			OnGetAllowedClasses.Execute(AllowedClasses);
			for(const UClass* AllowedClass : AllowedClasses)
			{
				if ((AllowedClass->IsChildOf(UInterface::StaticClass()) && Actor->GetClass()->ImplementsInterface(AllowedClass)) ||
					Actor->IsA(AllowedClass))
				{
					bHasValidClass = true;
					break;
				}
			}
		}

		bool bHasValidActor = true;
		if(OnShouldFilterActor.IsBound())
		{
			bHasValidActor = OnShouldFilterActor.Execute(Actor);
		}

		bIsValid = bHasValidClass && bHasValidActor;
	}

	return bIsValid;
}

bool FEdModeActorPicker::IsElementValid(const FTypedElementHandle& InElementHandle) const
{
	return !OnShouldFilterElement.IsBound() || OnShouldFilterElement.Execute(InElementHandle);
}

void FEdModeActorPicker::OnBuildViewportInteractions(UViewportInteractionsBehaviorSource* Source)
{
	UE_LOGF(LogTemp, Log, "Building Actor Picker interactions")
	if (UActorPickerViewportInteraction* Interaction = Cast<UActorPickerViewportInteraction>(Source->AddInteraction(UActorPickerViewportInteraction::StaticClass())))
	{
		ViewportInteraction = Interaction;
		Interaction->SetMode(SharedThis(this));
	}
}

void FEdModeActorPicker::UpdateWidgetVisibility(const WidgetVisibilityState InState, FEditorViewportClient* InViewportClient)
{
	if (WidgetVisibilityFunction)
	{
		// restore any stored flags
		WidgetVisibilityFunction();
		WidgetVisibilityFunction.Reset();
	}
	
	if (InState == WidgetVisibilityState::StoreAndHide && InViewportClient)
	{
		// store ModeWidgets flag
		const bool bPreviousModeWidgets = InViewportClient->EngineShowFlags.As<FEditorShowFlags>().ModeWidgets;
		WidgetVisibilityFunction = [InViewportClient, bPreviousModeWidgets]()
		{
			if (InViewportClient)
			{
				InViewportClient->EngineShowFlags.AsMutable<FEditorShowFlags>().SetModeWidgets(bPreviousModeWidgets);		
				InViewportClient->Invalidate(false, false);
			}
		};

		// disable ModeWidgets flag in that vpc
		InViewportClient->EngineShowFlags.AsMutable<FEditorShowFlags>().SetModeWidgets(false);
		InViewportClient->Invalidate(false, false);
	}
}

#undef LOCTEXT_NAMESPACE
