// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDragTools/MoveCameraWithObjectInteraction.h"

#include "ContextObjectStore.h"
#include "EditorDragTools/DragToolInteraction.h"
#include "EditorGizmos/EditorTransformGizmo.h"
#include "EditorGizmos/EditorTransformGizmoUtil.h"
#include "EditorInteractiveGizmoManager.h"
#include "EditorModeManager.h"
#include "InteractiveGizmo.h"
#include "InteractiveGizmoManager.h"
#include "InteractiveToolManager.h"
#include "LevelEditorViewport.h"
#include "ViewportClientNavigationHelper.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

UMoveCameraWithObjectInteraction::UMoveCameraWithObjectInteraction()
{
	ToolType = UE::Editor::ViewportInteractions::DragMovesCamera;
	InteractionName = TEXT("Drag Moves Camera");
	GroupName = UE::Editor::ViewportInteractions::DragToolsGroupName;
}

void UMoveCameraWithObjectInteraction::BeginDestroy()
{
	Super::BeginDestroy();

	Shutdown();
}

void UMoveCameraWithObjectInteraction::RegisterProxyDelegates()
{
	if (TransformGizmo)
	{
		// Register Proxy Delegates
		if (TObjectPtr<UTransformProxy> TransformProxy = TransformGizmo->ActiveTarget)
		{
			OnBeginPivotEditDelegate =
				TransformProxy->OnBeginTransformEdit.AddUObject(this, &UMoveCameraWithObjectInteraction::OnGizmoMovementBegin);

			OnEndPivotEditDelegate =
				TransformProxy->OnEndTransformEdit.AddUObject(this, &UMoveCameraWithObjectInteraction::OnGizmoMovementEnd);
		}
	}
}

void UMoveCameraWithObjectInteraction::UnregisterProxyDelegates()
{
	if (TransformGizmo)
	{
		// Unregister Proxy delegates
		if (TObjectPtr<UTransformProxy> TransformProxy = TransformGizmo->ActiveTarget)
		{
			TransformProxy->OnBeginTransformEdit.Remove(OnBeginPivotEditDelegate);
			TransformProxy->OnEndTransformEdit.Remove(OnEndPivotEditDelegate);
		}

		TransformGizmo = nullptr;
	}
}

void UMoveCameraWithObjectInteraction::OnGizmoCreatedDelegate(UTransformGizmo* InTransformGizmo)
{
	if (!TransformGizmo)
	{
		TransformGizmo = Cast<UEditorTransformGizmo>(InTransformGizmo);

		RegisterProxyDelegates();
	}
}

void UMoveCameraWithObjectInteraction::OnUsesNewTRSGizmosChanged(bool bInUseNewTRSGizmos)
{
	if (!bInUseNewTRSGizmos)
	{
		UnregisterProxyDelegates();
	}
}

void UMoveCameraWithObjectInteraction::Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource)
{
	Super::Initialize(InViewportInteractionsBehaviorSource);
	
	GetViewportInteractionsBehaviorSource()->OnShiftKeyStateChanged().AddUObject(this, &UMoveCameraWithObjectInteraction::OnShiftKeyChanged);

	if (const FEditorModeTools* const ModeTools = GetModeTools())
	{
		if (const UModeManagerInteractiveToolsContext* const InteractiveToolsContext = ModeTools->GetInteractiveToolsContext())
		{
			ToolManager = InteractiveToolsContext->ToolManager;
		}
	}
	
	if (!ToolManager)
	{
		UE_LOG(LogTemp, Error, TEXT("No ToolManager found for UMoveCameraWithObjectInteraction"));
		return;
	}

	// New TRS Gizmos are already enabled - let's retrieve the Transform Gizmo, from which we register to drag Begin and End delegates
	if (UEditorInteractiveGizmoManager::UsesNewTRSGizmos())
	{
		if (UInteractiveGizmoManager* PairedGizmoManager = ToolManager->GetPairedGizmoManager())
		{
			const TArray<UInteractiveGizmo*> Gizmos = PairedGizmoManager->FindAllGizmosOfType("EditorTransformGizmoBuilder");

			if (!Gizmos.IsEmpty())
			{
				TransformGizmo = Cast<UEditorTransformGizmo>(Gizmos[0]);
			}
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
			ContextObject->OnGizmoCreatedDelegate().AddUObject(this, &UMoveCameraWithObjectInteraction::OnGizmoCreatedDelegate);
		}
	}

	// In case new TRS Gizmos are disabled, we want to know that, so we can stop listening to Drag delegates
	UEditorInteractiveGizmoManager::OnUsesNewTRSGizmosChangedDelegate().AddUObject(
		this, &UMoveCameraWithObjectInteraction::OnUsesNewTRSGizmosChanged
	);
}

void UMoveCameraWithObjectInteraction::Shutdown()
{
	UEditorInteractiveGizmoManager::OnUsesNewTRSGizmosChangedDelegate().RemoveAll(this);

	if (ToolManager)
	{
		if (UContextObjectStore* ContextStore = ToolManager->GetContextObjectStore())
		{
			if (UEditorTransformGizmoContextObject* ContextObject = ContextStore->FindContext<UEditorTransformGizmoContextObject>())
			{
				ContextObject->OnGizmoCreatedDelegate().RemoveAll(this);
			}
		}
	}
	
	if (UViewportInteractionsBehaviorSource* Source = GetViewportInteractionsBehaviorSource())
	{
		Source->OnShiftKeyStateChanged().RemoveAll(this);
	}

	UnregisterProxyDelegates();
}

void UMoveCameraWithObjectInteraction::OnShiftKeyChanged(bool bDown)
{
	bIsModifierActive = bDown;
	UpdateCameraFollows();
}

void UMoveCameraWithObjectInteraction::OnGizmoMovementBegin(UTransformProxy* InTransformProxy)
{
	bGizmoIsDragged = true;
	UpdateCameraFollows();
}

void UMoveCameraWithObjectInteraction::OnGizmoMovementEnd(UTransformProxy* InTransformProxy)
{
	bGizmoIsDragged = false;
	UpdateCameraFollows();
}

void UMoveCameraWithObjectInteraction::UpdateCameraFollows() const
{
	if (FEditorViewportClient* ViewportClient = GetEditorViewportClient())
	{
		if (FViewportClientNavigationHelper* NavigationHelper = ViewportClient->GetViewportNavigationHelper())
		{
			NavigationHelper->bCameraFollowsGizmo = bGizmoIsDragged && bIsModifierActive;
		}
	}
}

