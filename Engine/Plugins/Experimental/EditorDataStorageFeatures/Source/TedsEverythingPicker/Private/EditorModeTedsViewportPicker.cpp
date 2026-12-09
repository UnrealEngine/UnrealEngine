// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorModeTedsViewportPicker.h"
#include "ShowFlags/EditorShowFlags.h"

#include "TedsViewportPickerInteraction.h"
#include "EditorModeManager.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SToolTip.h"
#include "LevelEditorViewport.h"
#include "EditorModes.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"
#include "Widgets/SWindow.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TedsTypedElementBridgeInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "DataStorage/Features.h"

#define LOCTEXT_NAMESPACE "TedsViewportPicker"

const FEditorModeID EM_TedsViewportPicker(TEXT("EM_TedsViewportPicker"));

namespace UE::Editor::DataStorage::Picker
{
	void BeginTedsViewportPickingMode(
		FEditorModeTools* ModeTools,
		TFunction<bool(RowHandle)> Filter,
		TFunction<void(RowHandle)> OnSelected)
	{
		if (!ModeTools)
		{
			return;
		}

		ModeTools->ActivateMode(EM_TedsViewportPicker);

		FEdModeTedsViewportPicker* Mode = ModeTools->GetActiveModeTyped<FEdModeTedsViewportPicker>(EM_TedsViewportPicker);
		if (ensure(Mode))
		{
			Mode->RowFilterPredicate = MoveTemp(Filter);
			Mode->OnRowSelectedWithPicker = MoveTemp(OnSelected);
		}
	}
}

class FEdModeTedsViewportPicker::FEscapeKeyProcessor : public IInputProcessor
{
public:
	explicit FEscapeKeyProcessor(const TSharedRef<FEdModeTedsViewportPicker>& InMode)
		: WeakMode(InMode)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override
	{
	}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		if (InKeyEvent.GetKey() == EKeys::Escape)
		{
			if (const TSharedPtr<FEdModeTedsViewportPicker> Mode = WeakMode.Pin())
			{
				Mode->SuppressGizmoVisibility(false);
				Mode->RequestDeletion();
				return true;
			}
		}
		return false;
	}

	virtual const TCHAR* GetDebugName() const override
	{
		return TEXT("TedsViewportPickerEscapeKey");
	}

private:
	TWeakPtr<FEdModeTedsViewportPicker> WeakMode;
};

FEdModeTedsViewportPicker::FEdModeTedsViewportPicker()
{
}

void FEdModeTedsViewportPicker::Enter()
{
	FEdMode::Enter();
	PickState = UE::Editor::DataStorage::Picker::ETedsViewportPickState::NotOverViewport;
	HoveredRow = UE::Editor::DataStorage::InvalidRowHandle;
	CursorDecoratorWindow = SWindow::MakeCursorDecorator();
	FSlateApplication::Get().AddWindow(CursorDecoratorWindow.ToSharedRef(), true);
	CursorDecoratorWindow->SetContent(
		SNew(SToolTip)
		.Text(this, &FEdModeTedsViewportPicker::GetCursorDecoratorText)
		);

	if (UModeManagerInteractiveToolsContext* ModeManagerInteractiveToolsContext = GetModeManager()->GetInteractiveToolsContext())
	{
		ModeManagerInteractiveToolsContext->OnBuildViewportInteractions().AddSP(this, &FEdModeTedsViewportPicker::OnBuildViewportInteractions);
	}

	OnApplicationDeactivatedHandle = FSlateApplication::Get().OnApplicationActivationStateChanged()
			.AddSP(this, &FEdModeTedsViewportPicker::OnApplicationDeactivated);

	EscapeKeyProcessor = MakeShared<FEscapeKeyProcessor>(SharedThis(this));
	FSlateApplication::Get().RegisterInputPreProcessor(EscapeKeyProcessor);
}

void FEdModeTedsViewportPicker::Tick(FEditorViewportClient* ViewportClient, float DeltaTime)
{
	if (CursorDecoratorWindow.IsValid())
	{
		CursorDecoratorWindow->MoveWindowTo(FSlateApplication::Get().GetCursorPos() + FSlateApplication::Get().GetCursorSize());
	}

	FEdMode::Tick(ViewportClient, DeltaTime);
}

bool FEdModeTedsViewportPicker::MouseEnter(FEditorViewportClient* ViewportClient, FViewport* Viewport, int32 x, int32 y)
{
	PickState = UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverViewport;
	HoveredRow = UE::Editor::DataStorage::InvalidRowHandle;
	SuppressGizmoVisibility(true, ViewportClient);
	return FEdMode::MouseEnter(ViewportClient, Viewport, x, y);
}

bool FEdModeTedsViewportPicker::MouseLeave(FEditorViewportClient* ViewportClient, FViewport* Viewport)
{
	PickState = UE::Editor::DataStorage::Picker::ETedsViewportPickState::NotOverViewport;
	HoveredRow = UE::Editor::DataStorage::InvalidRowHandle;
	SuppressGizmoVisibility(false);
	return FEdMode::MouseLeave(ViewportClient, Viewport);
}

bool FEdModeTedsViewportPicker::MouseMove(FEditorViewportClient* ViewportClient, FViewport* Viewport, int32 x, int32 y)
{
	if (ViewportInteraction.IsValid())
	{
		return false;
	}

	if (IsPickingViewport(ViewportClient))
	{
		int32 HitX = Viewport->GetMouseX();
		int32 HitY = Viewport->GetMouseY();
		UpdateHovered(Viewport->GetHitProxy(HitX, HitY));
	}
	else
	{
		PickState = UE::Editor::DataStorage::Picker::ETedsViewportPickState::NotOverViewport;
		HoveredRow = UE::Editor::DataStorage::InvalidRowHandle;
	}

	return true;
}

bool FEdModeTedsViewportPicker::LostFocus(FEditorViewportClient* ViewportClient, FViewport* Viewport)
{
	if (IsPickingViewport(ViewportClient))
	{
		SuppressGizmoVisibility(false);
		// Make sure picking mode is disabled once the active viewport loses focus
		RequestDeletion();
		return true;
	}

	return false;
}

bool FEdModeTedsViewportPicker::InputKey(FEditorViewportClient* ViewportClient, FViewport* Viewport, FKey Key, EInputEvent Event)
{
	if (IsPickingViewport(ViewportClient))
	{
		if (Key == EKeys::LeftMouseButton && Event == IE_Pressed && !ViewportInteraction.IsValid())
		{
			// See if we clicked on a pickable object
			int32 HitX = Viewport->GetMouseX();
			int32 HitY = Viewport->GetMouseY();
			OnTrySelect(Viewport->GetHitProxy(HitX, HitY));
			return true;
		}
		else if (Key == EKeys::Escape && Event == IE_Pressed)
		{
			SuppressGizmoVisibility(false);
			RequestDeletion();
			return true;
		}
	}
	else
	{
		SuppressGizmoVisibility(false);
		RequestDeletion();
	}

	return false;
}

bool FEdModeTedsViewportPicker::GetCursor(EMouseCursor::Type& OutCursor) const
{
	OutCursor = (PickState == UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverObject) ? EMouseCursor::EyeDropper : EMouseCursor::SlashedCircle;
	return true;
}

bool FEdModeTedsViewportPicker::UsesToolkits() const
{
	return false;
}

bool FEdModeTedsViewportPicker::IsCompatibleWith(FEditorModeID OtherModeID) const
{
	// We want to be able to perform this action with all the built-in editor modes
	return OtherModeID != FBuiltinEditorModes::EM_None;
}

void FEdModeTedsViewportPicker::Exit()
{
	OnRowSelectedWithPicker.Reset();
	RowFilterPredicate.Reset();

	if (CursorDecoratorWindow.IsValid() && FSlateApplication::IsInitialized())
	{
		CursorDecoratorWindow->RequestDestroyWindow();
		CursorDecoratorWindow.Reset();
	}

	HoveredRow = UE::Editor::DataStorage::InvalidRowHandle;
	PickState = UE::Editor::DataStorage::Picker::ETedsViewportPickState::NotOverViewport;

	SuppressGizmoVisibility(false);

	ViewportInteraction.Reset();
	if (UModeManagerInteractiveToolsContext* ModeManagerInteractiveToolsContext = GetModeManager()->GetInteractiveToolsContext())
	{
		ModeManagerInteractiveToolsContext->OnBuildViewportInteractions().RemoveAll(this);
	}

	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(OnApplicationDeactivatedHandle);
		OnApplicationDeactivatedHandle.Reset();

		FSlateApplication::Get().UnregisterInputPreProcessor(EscapeKeyProcessor);
	}
	EscapeKeyProcessor.Reset();

	FEdMode::Exit();
}

FText FEdModeTedsViewportPicker::GetCursorDecoratorText() const
{
	switch (PickState)
	{
	default:
	case UE::Editor::DataStorage::Picker::ETedsViewportPickState::NotOverViewport:
		return LOCTEXT("Pick_NotOverViewport", "Pick an object by clicking on it in the active viewport");
	case UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverViewport:
		return LOCTEXT("Pick_NotOverObject", "Pick an object by clicking on it");
	case UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverIncompatibleObject:
		{
			const FText Label = GetRowDisplayLabel(HoveredRow);
			if (!Label.IsEmpty())
			{
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("Object"), Label);
				return FText::Format(LOCTEXT("Pick_OverIncompatibleObject", "{Object} is incompatible"), Arguments);
			}
			return LOCTEXT("Pick_NotOverObject", "Pick an object by clicking on it");
		}
	case UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverObject:
		{
			const FText Label = GetRowDisplayLabel(HoveredRow);
			if (!Label.IsEmpty())
			{
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("Object"), Label);
				return FText::Format(LOCTEXT("Pick_OverObject", "Pick {Object}"), Arguments);
			}
			return LOCTEXT("Pick_NotOverObject", "Pick an object by clicking on it");
		}
	}
}

void FEdModeTedsViewportPicker::UpdateHovered(const HHitProxy* HitProxy)
{
	using namespace UE::Editor::DataStorage;

	if (HitProxy)
	{
		if (const FTypedElementHandle HoveredElement = HitProxy->GetElementHandle())
		{
			RowHandle Row = InvalidRowHandle;
			if (UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance())
			{
				// Bridge the TEv1 handle to its TEDS row. Not every viewport object registers a bridge, so this can miss.
				// NOTE: If you hover over an actor, GetElementHandle will return the actor's component handle instead of the actor handle
				// TODO: Add an optional mapping function from TEv1 to TEDS row that can be used when the hitproxy TEv1 handle doesn't quite map
				// to the row we would want to select (e.g. giving a component when we want to select an actor)
				TTypedElement<ITedsTypedElementBridgeInterface> Bridge = Registry->GetElement<ITedsTypedElementBridgeInterface>(HoveredElement);
				if (Bridge)
				{
					Row = Bridge.GetRowHandle();

					if (Row != InvalidRowHandle)
					{
						HoveredRow = Row;
						PickState = IsRowValid(Row) ? UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverObject : UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverIncompatibleObject;
						return;
					}
				}
			}
		}
	}

	HoveredRow = InvalidRowHandle;
	PickState = UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverViewport;
}

void FEdModeTedsViewportPicker::ClearHovered()
{
	HoveredRow = UE::Editor::DataStorage::InvalidRowHandle;

	// Clear the over-object states but keep whether the cursor is over the viewport. That's tracked by MouseEnter/MouseLeave, and
	// MouseLeave can run before the hover ends, so this mustn't switch NotOverViewport back to OverViewport.
	if (PickState == UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverObject
		|| PickState == UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverIncompatibleObject)
	{
		PickState = UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverViewport;
	}
}

void FEdModeTedsViewportPicker::OnTrySelect(const HHitProxy* HitProxy)
{
	UpdateHovered(HitProxy);
	if (PickState == UE::Editor::DataStorage::Picker::ETedsViewportPickState::OverObject && HoveredRow != UE::Editor::DataStorage::InvalidRowHandle)
	{
		if (OnRowSelectedWithPicker.IsSet())
		{
			OnRowSelectedWithPicker(HoveredRow);
		}
		SuppressGizmoVisibility(false);
		RequestDeletion();
	}
}

bool FEdModeTedsViewportPicker::IsRowValid(UE::Editor::DataStorage::RowHandle Row) const
{
	if (Row == UE::Editor::DataStorage::InvalidRowHandle)
	{
		return false;
	}

	if (RowFilterPredicate.IsSet())
	{
		return RowFilterPredicate(Row);
	}

	return true;
}

FText FEdModeTedsViewportPicker::GetRowDisplayLabel(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;

	if (Row != InvalidRowHandle)
	{
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			if (const FTypedElementLabelColumn* LabelColumn = Storage->GetColumn<FTypedElementLabelColumn>(Row))
			{
				return FText::FromString(LabelColumn->Label);
			}
		}
	}

	return FText::GetEmpty();
}

// Handle events only from a viewport owned by the mode manager this pick was started on.
bool FEdModeTedsViewportPicker::IsPickingViewport(FEditorViewportClient* ViewportClient) const
{
	return ViewportClient && ViewportClient->GetModeTools() == FEdMode::GetModeManager();
}

void FEdModeTedsViewportPicker::OnBuildViewportInteractions(UViewportInteractionsBehaviorSource* Source)
{
	if (UTedsViewportPickerInteraction* Interaction = Cast<UTedsViewportPickerInteraction>(Source->AddInteraction(UTedsViewportPickerInteraction::StaticClass())))
	{
		ViewportInteraction = Interaction;
		Interaction->SetMode(SharedThis(this));
	}
}

void FEdModeTedsViewportPicker::SuppressGizmoVisibility(const bool bSuppress, FEditorViewportClient* InViewportClient)
{
	if (RestoreGizmoVisibilityFunc)
	{
		// restore any stored flags
		RestoreGizmoVisibilityFunc();
		RestoreGizmoVisibilityFunc.Reset();
	}

	if (bSuppress && InViewportClient)
	{
		// store ModeWidgets flag
		const bool bPreviousModeWidgets = InViewportClient->EngineShowFlags.As<FEditorShowFlags>().ModeWidgets;
		RestoreGizmoVisibilityFunc = [InViewportClient, bPreviousModeWidgets]()
		{
			if (GEditor->GetAllViewportClients().Contains(InViewportClient))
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

void FEdModeTedsViewportPicker::OnApplicationDeactivated(const bool bIsActive)
{
	// If focus leaves the app mid-pick, cancel like the other exit paths so we don't leave a stuck
	//  pick mode and a floating cursor-decorator window behind.
	if (!bIsActive)
	{
		SuppressGizmoVisibility(false);
		RequestDeletion();
	}
}

#undef LOCTEXT_NAMESPACE
