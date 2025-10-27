// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDragTools/DuplicateDragSelectionInteraction.h"
#include "ContextObjectStore.h"
#include "Editor/UnrealEdEngine.h"
#include "EditorDragTools/DragToolInteraction.h"
#include "EditorGizmos/EditorTransformGizmo.h"
#include "EditorGizmos/EditorTransformGizmoUtil.h"
#include "EditorInteractiveGizmoManager.h"
#include "EditorModeManager.h"
#include "Elements/Framework/TypedElementCommonActions.h"
#include "ILevelEditor.h"
#include "InteractiveGizmo.h"
#include "InteractiveGizmoManager.h"
#include "InteractiveToolManager.h"
#include "LevelEditorViewport.h"
#include "ScopedTransaction.h"
#include "Tools/AssetEditorContextInterface.h"
#include "UnrealEdGlobals.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

#define LOCTEXT_NAMESPACE "EditorDuplicateDragSelection"

UDuplicateDragSelectionInteraction::UDuplicateDragSelectionInteraction()
{
	ToolType = UE::Editor::ViewportInteractions::DuplicateDrag;
	InteractionName = TEXT("Duplicate Drag");
	GroupName = UE::Editor::ViewportInteractions::DragToolsGroupName;
}

void UDuplicateDragSelectionInteraction::RegisterProxyDelegates()
{
	if (TransformGizmo)
	{
		// Register Proxy Delegates
		if (TObjectPtr<UTransformProxy> TransformProxy = TransformGizmo->ActiveTarget)
		{
			TransformProxy->OnBeginTransformEdit.AddUObject(
				this, &UDuplicateDragSelectionInteraction::OnGizmoMovementBegin
			);

			TransformProxy->OnEndTransformEdit.AddUObject(
				this, &UDuplicateDragSelectionInteraction::OnGizmoMovementEnd
			);
		}
	}
}

void UDuplicateDragSelectionInteraction::Reset()
{
	if (TransformGizmo)
	{
		// Unregister Proxy delegates
		if (TObjectPtr<UTransformProxy> TransformProxy = TransformGizmo->ActiveTarget)
		{
			TransformProxy->OnBeginTransformEdit.RemoveAll(this);
			TransformProxy->OnEndTransformEdit.RemoveAll(this);
			TransformProxy->OnTransformChanged.RemoveAll(this);
		}

		TransformGizmo = nullptr;
	}
}

void UDuplicateDragSelectionInteraction::OnGizmoCreatedDelegate(UTransformGizmo* InTransformGizmo)
{
	if (!TransformGizmo)
	{
		TransformGizmo = Cast<UEditorTransformGizmo>(InTransformGizmo);

		RegisterProxyDelegates();
	}
}

void UDuplicateDragSelectionInteraction::OnUsesNewTRSGizmosChanged(bool bInUseNewTRSGizmos)
{
	if (!bInUseNewTRSGizmos)
	{
		DuplicateTransaction.Reset();
		Reset();
	}
}

void UDuplicateDragSelectionInteraction::Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource)
{
	Super::Initialize(InViewportInteractionsBehaviorSource);

	if (const FEditorModeTools* const ModeTools = GetModeTools())
	{
		if (const UModeManagerInteractiveToolsContext* const InteractiveToolsContext = ModeTools->GetInteractiveToolsContext())
		{
			ToolManager = InteractiveToolsContext->ToolManager;
		}
	}
	
	if (!ToolManager)
	{
		UE_LOG(LogTemp, Error, TEXT("No ToolManager found for UDuplicateDragSelectionInteraction."));
		return;
	}

	// Map to modifier key state change
	GetViewportInteractionsBehaviorSource()->OnAltKeyStateChanged().AddUObject(this, &UDuplicateDragSelectionInteraction::OnModifierKeyChanged);

	// New TRS Gizmos are already enabled - let's retrieve the Transform Gizmo, from which we register to drag Begin and End delegates
	if (UEditorInteractiveGizmoManager::UsesNewTRSGizmos())
	{
		const TArray<UInteractiveGizmo*> Gizmos =
		ToolManager->GetPairedGizmoManager()->FindAllGizmosOfType("EditorTransformGizmoBuilder");

		if (!Gizmos.IsEmpty())
		{
			TransformGizmo = Cast<UEditorTransformGizmo>(Gizmos[0]);
		}

		RegisterProxyDelegates();
	}

	// If New TRS Gizmos are not enabled, we need to be able to know as soon as they are enabled
	// This allows to retrieve the Transform Gizmo, from which we register to drag Begin and End delegates
	if (UContextObjectStore* ContextStore = ToolManager->GetContextObjectStore())
	{
		if (UEditorTransformGizmoContextObject* ContextObject =
				ContextStore->FindContext<UEditorTransformGizmoContextObject>())
		{
			ContextObject->OnGizmoCreatedDelegate().AddUObject(this, &UDuplicateDragSelectionInteraction::OnGizmoCreatedDelegate);
		}
	}

	// In case new TRS Gizmos are disabled, we want to know that, so we can stop listening to Drag delegates
	UEditorInteractiveGizmoManager::OnUsesNewTRSGizmosChangedDelegate().AddUObject(
		this, &UDuplicateDragSelectionInteraction::OnUsesNewTRSGizmosChanged
	);
}

UDuplicateDragSelectionInteraction::~UDuplicateDragSelectionInteraction()
{
	UEditorInteractiveGizmoManager::OnUsesNewTRSGizmosChangedDelegate().RemoveAll(this);
	DuplicateTransaction.Reset();
	Reset();
}

void UDuplicateDragSelectionInteraction::OnGizmoMovementBegin(UTransformProxy* InTransformProxy)
{
	if (!bGizmoIsDragged)
	{
		bGizmoIsDragged = true;

		if (bModifierKeyIsPressed && !TransformGizmo->IsIndirectManipulation())
		{
			DuplicateTransaction = MakeShared<FScopedTransaction>(LOCTEXT("DuplicateAndTransformTransactionName", "Duplicate and Transform"));

			// Duplicate selection and select the newly created objects
			constexpr bool bSelectNewElements = true;
			DuplicateSelection(bSelectNewElements);
		}
	}
}

void UDuplicateDragSelectionInteraction::OnGizmoMovementEnd(UTransformProxy* InTransformProxy)
{
	bGizmoIsDragged = false;
	DuplicateTransaction.Reset();
}

void UDuplicateDragSelectionInteraction::DuplicateSelection(bool bInSelectNewElements) const
{
	// "Active" Component visualizers process inputs, so they might want to handle Alt + Drag differently (e.g. spline points editing)
	if (GUnrealEd->ComponentVisManager.IsActive())
	{
		return;
	}

	if (GCurrentLevelEditingViewportClient)
	{
		if (TSharedPtr<ILevelEditor> LevelEditor = GCurrentLevelEditingViewportClient->ParentLevelEditor.Pin())
		{
			if (UTypedElementCommonActions* CommonActions = LevelEditor->GetCommonActions())
			{
				FToolBuilderState State;
				if (IAssetEditorContextInterface* AssetEditorContext =
						ToolManager->GetContextObjectStore()->FindContext<IAssetEditorContextInterface>())
				{
					if (UTypedElementSelectionSet* MutableSelectionSet = AssetEditorContext->GetMutableSelectionSet())
					{
						const TArray<FTypedElementHandle> DuplicatedElements = CommonActions->DuplicateSelectedElements(
							MutableSelectionSet, LevelEditor->GetWorld(), FVector::ZeroVector
						);
						if (DuplicatedElements.Num() > 0)
						{
							// (assuming chosen modifier key is Alt)
							// Alt Duplicate has 2 modes:
							// 1 - with Alt pressed, dragging will create and select a copy, then drag it
							// 2 - while dragging, hitting Alt will crate a copy, NOT selecting it

							// Select newly created elements: Alt + Drag only
							if (bInSelectNewElements)
							{
								// Select the newly created elements
								MutableSelectionSet->SetSelection(DuplicatedElements, FTypedElementSelectionOptions());
								MutableSelectionSet->NotifyPendingChanges();
							}

							// Notify the global mode tools, the selection set should be identical to the new actors at this point
							TArray<AActor*> SelectedActors = MutableSelectionSet->GetSelectedObjects<AActor>();
							constexpr bool bDidOffsetDuplicate = false;
							GLevelEditorModeTools().ActorsDuplicatedNotify(SelectedActors, SelectedActors, bDidOffsetDuplicate);
						}

						// Invalidate all viewports, so the new gizmo is rendered in each one
						GEditor->RedrawLevelEditingViewports();
					}
				}
			}
		}
	}
}

void UDuplicateDragSelectionInteraction::OnModifierKeyChanged(bool bInIsDown)
{
	if (!IsEnabled())
	{
		return;
	}

	// Nothing to do
	if (bModifierKeyIsPressed == bInIsDown)
	{
		return;
	}

	bModifierKeyIsPressed = bInIsDown;

	// If already dragging, let's duplicate without selecting new objects
	// This will "drop" a copy of selection matching current drag transform
	if (bGizmoIsDragged && bModifierKeyIsPressed)
	{
		constexpr bool bSelectNewElements = false;
		DuplicateSelection(bSelectNewElements);
	}
}

#undef LOCTEXT_NAMESPACE
