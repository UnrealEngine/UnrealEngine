// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDragTools.h"
#include "InputCoreTypes.h"
#include "EditorViewportClient.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "SnappingUtils.h"
#include "Tools/UEdMode.h"

namespace UE::DragTools
{
void UnregisterDragTools(FEditorViewportClient* InViewportClient)
{
	if (InViewportClient)
	{
		InViewportClient->UnregisterDragTools();
	}
}

void RegisterDragTools(FEditorViewportClient* InViewportClient)
{
	if (InViewportClient)
	{
		InViewportClient->RegisterDragTools();
	}
}

// CVar initializer
static TAutoConsoleVariable<int32> CVarEnableITFTools(
	TEXT("SelectionMode.EnableITFTools"),
	0,
	TEXT("Is the ITF version of Selection Mode Tools enabled?\nCurrently supports: Frustum Select."),
	FConsoleVariableDelegate::CreateLambda(
		[](const IConsoleVariable* InVariable)
		{
			if (FEditorViewportClient* ViewportClient = GLevelEditorModeTools().GetFocusedViewportClient())
			{
				if (InVariable->GetBool())
				{
					RegisterDragTools(ViewportClient);
				}
				else
				{
					UnregisterDragTools(ViewportClient);
				}
			}
		}
	)
);

bool UseITFTools()
{
	return CVarEnableITFTools->GetBool();
}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// FDragTool
//
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FDragTool::FDragTool(FEditorModeTools* InModeTools)
	: bConvertDelta( true )
	, ModeTools( InModeTools )
	, Start( FVector::ZeroVector )
	, End( FVector::ZeroVector )
	, EndWk( FVector::ZeroVector )
	, bUseSnapping( false )
	, bIsDragging( false )
{
}

void FDragTool::AddDelta( const FVector& InDelta )
{
	EndWk += InDelta;

	End = EndWk;

	// Snap to constraints.
	if( bUseSnapping )
	{
		const float GridSize = GEditor->GetGridSize();
		const FVector GridBase( GridSize, GridSize, GridSize );
		FSnappingUtils::SnapPointToGrid( End, GridBase );
	}
}

void FDragTool::StartDrag(FEditorViewportClient* InViewportClient, const FVector& InStart, const FVector2D& StartScreen)
{
	Start = InStart;
	bIsDragging = true;

	// Snap to constraints.
	if( bUseSnapping )
	{
		const float GridSize = GEditor->GetGridSize();
		const FVector GridBase( GridSize, GridSize, GridSize );
		FSnappingUtils::SnapPointToGrid( Start, GridBase );
	}
	End = EndWk = Start;

	// Store button state when the drag began.
	bAltDown = InViewportClient->IsAltPressed();
	bShiftDown = InViewportClient->IsShiftPressed();
	bControlDown = InViewportClient->IsCtrlPressed();
	bLeftMouseButtonDown = InViewportClient->Viewport->KeyState(EKeys::LeftMouseButton);
	bRightMouseButtonDown = InViewportClient->Viewport->KeyState(EKeys::RightMouseButton);
	bMiddleMouseButtonDown = InViewportClient->Viewport->KeyState(EKeys::MiddleMouseButton);
}

void FDragTool::EndDrag()
{
	Start = End = EndWk = FVector::ZeroVector;
	bIsDragging = false;
}

void FDragTool::OnUpdateModifierState(int InModifierID, bool bInIsOn)
{
	constexpr int ShiftKeyMod = 1;
	constexpr int AltKeyMod = 2;
	constexpr int CtrlKeyMod = 3;

	switch (InModifierID)
	{
	case ShiftKeyMod:
		bShiftDown = bInIsOn;
		break;
	case CtrlKeyMod:
		bControlDown = bInIsOn;
		break;
	case AltKeyMod:
		bAltDown = bInIsOn;
		break;
	default:;
	}
}

bool FDragTool::IsActivationChordPressed(const FInputChord& InChord) const
{
	bool bIsChordPressed = true;

	if (InChord.NeedsControl())
	{
		bIsChordPressed = bIsChordPressed && bControlDown;
	}

	if (InChord.NeedsAlt())
	{
		bIsChordPressed = bIsChordPressed && bAltDown;
	}

	if (InChord.NeedsShift())
	{
		bIsChordPressed = bIsChordPressed && bShiftDown;
	}

	return bIsChordPressed;
}
