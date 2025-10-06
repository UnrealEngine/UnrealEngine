// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDragTools/EditorDragToolBehaviorTarget.h"
#include "ContextObjectStore.h"
#include "Editor.h"
#include "EditorDragTools/EditorViewportClientProxy.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "InputCoreTypes.h"
#include "Tools/EdModeInteractiveToolsContext.h"

namespace UE::Editor::DragTools
{

// CVar initializer
static int32 UseITFTools = 0;
static FAutoConsoleVariableRef CVarEnableITFTools(
	TEXT("DragTools.EnableITFTools"),
	UseITFTools,
	TEXT("Is the ITF version of Drag Tools enabled?"),
	FConsoleVariableDelegate::CreateLambda(
		[](const IConsoleVariable* InVariable)
		{
			if (UseITFTools)
			{
				OnEditorDragToolsActivated().Broadcast();
			}
			else
			{
				OnEditorDragToolsDeactivated().Broadcast();
			}
		}
	)
);

bool UseEditorDragTools()
{
	return UseITFTools == 1;
}

FOnEditorDragToolsToggleDelegate& OnEditorDragToolsActivated()
{
	static FOnEditorDragToolsToggleDelegate OnDragToolsActivated;
	return OnDragToolsActivated;
}

FOnEditorDragToolsToggleDelegate& OnEditorDragToolsDeactivated()
{
	static FOnEditorDragToolsToggleDelegate OnDragToolsDeactivated;
	return OnDragToolsDeactivated;
}

} // namespace UE::Editor::DragTools

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// FEditorDragTools
//
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FEditorDragToolBehaviorTarget::FEditorDragToolBehaviorTarget(FEditorViewportClient* InEditorViewportClient)
{
	if (InEditorViewportClient)
	{
		ModeTools = InEditorViewportClient->GetModeTools();

		if (ModeTools)
		{
			EditorViewportClientProxy = IEditorViewportClientProxy::CreateViewportClientProxy(ModeTools->GetInteractiveToolsContext());
		}
	}
}

void FEditorDragToolBehaviorTarget::OnStateUpdated(const FInputDeviceState& InInputDeviceState)
{
	InputState = InInputDeviceState;
}

void FEditorDragToolBehaviorTarget::OnDragEnd(const FInputDeviceRay& InDragEndPos)
{
	if (UToolsContextCursorAPI* const ToolsContextCursorAPI = GetCursorAPI())
	{
		ToolsContextCursorAPI->ClearCursorOverride();
	}

	Start = End = FVector::ZeroVector;
	bIsDragging = false;

	// Signal that this tool is no longer active
	OnDeactivateTool().Broadcast();
}

void FEditorDragToolBehaviorTarget::OnForceEndCapture()
{
	OnTerminateDragSequence();
}

void FEditorDragToolBehaviorTarget::OnTerminateDragSequence()
{
	if (UToolsContextCursorAPI* const ToolsContextCursorAPI = GetCursorAPI())
	{
		ToolsContextCursorAPI->ClearCursorOverride();
	}

	Start = End = FVector::ZeroVector;
	bIsDragging = false;

	InputState.bShiftKeyDown = false;
	InputState.bCtrlKeyDown = false;
	InputState.bAltKeyDown = false;

	// Signal that this tool is no longer active
	OnDeactivateTool().Broadcast();

	EditorViewportClientProxy->GetEditorViewportClient()->Invalidate(true, false);
}

bool FEditorDragToolBehaviorTarget::IsCurrentModeSupported()
{
	if (ModeTools)
	{
		for (const FEditorModeID UnsupportedMode : GetUnsupportedModes())
		{
			if (!ModeTools->EnsureNotInMode(UnsupportedMode))
			{
				return false;
			}
		}
	}

	return true;
}

UToolsContextCursorAPI* FEditorDragToolBehaviorTarget::GetCursorAPI() const
{
	if (ModeTools)
	{
		if (const UModeManagerInteractiveToolsContext* const InteractiveToolsContext = ModeTools->GetInteractiveToolsContext())
		{
			if (const UContextObjectStore* const ContextObjectStore = InteractiveToolsContext->ContextObjectStore)
			{
				return ContextObjectStore->FindContext<UToolsContextCursorAPI>();
			}
		}
	}

	return nullptr;
}
