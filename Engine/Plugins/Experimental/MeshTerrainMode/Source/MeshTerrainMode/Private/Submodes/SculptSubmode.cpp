// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SculptSubmode.h"
#include "MeshTerrainModeToolkit.h"
#include "MeshPartitionSelectModifiersTool.h"

#include "MeshTerrainModeManagerActions.h"

#define LOCTEXT_NAMESPACE "FSculptSubmode"

using namespace UE::MeshTerrain;

FSculptSubmode::FSculptSubmode(const TSharedPtr<FModeToolkit>& InToolkit)
	: FSubmode(InToolkit)
{
	const FMeshTerrainModeManagerCommands& Commands = FMeshTerrainModeManagerCommands::Get();
	const TArray<TSharedPtr<FUICommandInfo>> SculptCommands =
	{
		Commands.BeginSculptMeshOffsetBrushTool,
		Commands.BeginSculptMeshMoveBrushTool,
		//Commands.BeginSculptMeshPullKelvinBrushTool,
		//Commands.BeginSculptMeshPullSharpKelvinBrushTool,
		Commands.BeginSculptMeshSmoothBrushTool,
		Commands.BeginSculptMeshSmoothBigBrushTool,
		//Commands.BeginSculptMeshSmoothFillBrushTool,
		//Commands.BeginSculptMeshSculptViewBrushTool,
		//Commands.BeginSculptMeshSculptMaxBrushTool,
		//Commands.BeginSculptMeshInflateBrushTool,
		//Commands.BeginSculptMeshScaleKelvinBrushTool,
		Commands.BeginSculptMeshPinchBrushTool,
		//Commands.BeginSculptMeshTwistKelvinBrushTool,
		Commands.BeginSculptMeshFlattenBrushTool,
		//Commands.BeginSculptMeshPlaneBrushTool,
		//Commands.BeginSculptMeshPlaneViewAlignedBrushTool,
		//Commands.BeginSculptMeshFixedPlaneBrushTool
		Commands.BeginSculptMeshEraseLayerTool,
	};
	const TArray<TSharedPtr<FUICommandInfo>> HeightSculptCommands =
	{
		Commands.BeginHeightSculptBrushTool,
		Commands.BeginHeightSmoothBrushTool,
		Commands.BeginHeightBigSmoothBrushTool,
		Commands.BeginHeightFlattenBrushTool,
		Commands.BeginSlopeErodeBrushTool,
	};
	ToolPalettes.Emplace(LOCTEXT("SculptPaletteLabel", "Sculpt"), SculptCommands);
	ToolPalettes.Emplace(LOCTEXT("HeightSculptPaletteLabel", "Height Sculpt"), HeightSculptCommands);
	EnterSubmodeAction = GetStaticEnterSubmodeAction();
}

FName FSculptSubmode::GetName() const
{
	return GetStaticName();
}

void FSculptSubmode::Activate()
{
	if (FMeshTerrainModeToolkit* ModeToolkit = static_cast<FMeshTerrainModeToolkit*>(Toolkit.Pin().Get()))
	{
		ModeToolkit->ShowDetailsOverlayWidget(false);
		ModeToolkit->ShowQuickSettingsOverlayWidget(true);
		ModeToolkit->ShowNumericalUIOverlayWidget(false);
	}
}

void FSculptSubmode::Deactivate()
{
}

void FSculptSubmode::OnToolStarted(UInteractiveTool* Tool)
{
	FSubmode::OnToolStarted(Tool);

	if (FMeshTerrainModeToolkit* ModeToolkit = static_cast<FMeshTerrainModeToolkit*>(Toolkit.Pin().Get()))
	{
		// The Select Modifiers tool runs here in the select-then-edit flow: give it the same accept/cancel bar and details
		// panel as when it is started on its own. Sculpt tools use the quick settings.
		const bool bIsSelectModifiersTool = Cast<UE::MeshPartition::USelectModifiersTool>(Tool) != nullptr;
		ModeToolkit->ShowDetailsOverlayWidget(bIsSelectModifiersTool);
		ModeToolkit->ShowQuickSettingsOverlayWidget(!bIsSelectModifiersTool);
	}
}

FName FSculptSubmode::GetStaticName()
{
	return GetStaticEnterSubmodeAction()->GetCommandName();
}

TSharedPtr<FUICommandInfo> FSculptSubmode::GetStaticEnterSubmodeAction()
{
	const FMeshTerrainModeManagerCommands& Commands = FMeshTerrainModeManagerCommands::Get();
	return Commands.EnterSculptSubmode;
}


#undef LOCTEXT_NAMESPACE