// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionModelingToolCommands.h"

#include "MeshPartitionModelingToolsStyle.h"
#include "MeshPartitionHeightSculptTool.h"

#define LOCTEXT_NAMESPACE "MeshModelingToolsCommands"

FMegaMeshModelingToolCommands::FMegaMeshModelingToolCommands()
	: TCommands<FMegaMeshModelingToolCommands>(
		"MegaMeshModelingToolCommands", // Context name for fast lookup
		NSLOCTEXT("Contexts", "MegaMeshModelingToolCommands", "Mega Mesh Modeling Tools"), // Localized context name for displaying
		NAME_None, // Parent
		FMegaMeshModelingToolsStyle::Get()->GetStyleSetName() // Icon Style Set
		)
{
}

void FMegaMeshModelingToolCommands::RegisterCommands()
{
	UI_COMMAND(MegaMeshToolsTabButton, "MegaMesh", "Mega Mesh Modeling Toolset", EUserInterfaceActionType::RadioButton, FInputChord());
	UI_COMMAND(BeginConvertMeshTool, "Convert", "Convert the target mesh into a new Mega Mesh actor", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(BeginSplitMeshTool, "Split", "Split a mesh into multiple Mega Mesh section actors", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(BeginMergeMeshTool, "Merge", "Merges multiple Mega Mesh sections into a single section actor", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(BeginResectionMeshTool, "Resection", "Merges and then divides selected mesh sections", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(BeginStitchMeshTool, "Stitch", "Stitch a regular mesh into a Mega Mesh section", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(BeginHeightmapImport, "Import Heightmap", "Create a new Mega Mesh from a heightmap", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(BeginHeightSculptTool, "Height Sculpt", "Sculpt height based on a reference surface", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(BeginExpandMeshTool, "Expand", "Insert new Mega Mesh sections at section boundaries", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(BeginCreateMegaMeshRectangleTool, "Create Rectangle", "Create a new rectangular Mega Mesh", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(BeginAddModifierTool, "Add Modifier", "Create a new Mega Mesh modifier", EUserInterfaceActionType::ToggleButton, FInputChord());
}

//~ Modeled on ModelingToolsActions.cpp
UE::Geometry::FMegaMeshToolActionCommands::FMegaMeshToolActionCommands() :
	TInteractiveToolCommands<FMegaMeshToolActionCommands>(
		"MegaMeshHotkeys", // Context name for fast lookup
		LOCTEXT("HotkeysCategory", "MegaMesh Hotkeys"), // Localized context name for displaying
		NAME_None, // Parent
		FMegaMeshModelingToolsStyle::Get()->GetStyleSetName() // Icon Style Set
	)
{
}
void UE::Geometry::FMegaMeshToolActionCommands::RegisterAllToolActions()
{
	UE::Geometry::FMegaMeshHeightSculptToolCommands::Register();
}
void UE::Geometry::FMegaMeshToolActionCommands::UnregisterAllToolActions()
{
	UE::Geometry::FMegaMeshHeightSculptToolCommands::Unregister();
}

//~ Modeled on ModelingToolsActions.cpp
#define DEFINE_TOOL_ACTION_COMMANDS(CommandsClassName, ContextNameString, SettingsDialogString, ToolClassName ) \
UE::Geometry::CommandsClassName::CommandsClassName() : TInteractiveToolCommands<CommandsClassName>( \
ContextNameString, NSLOCTEXT("Contexts", ContextNameString, SettingsDialogString), NAME_None, FMegaMeshModelingToolsStyle::Get()->GetStyleSetName()) {} \
void UE::Geometry::CommandsClassName::GetToolDefaultObjectList(TArray<UInteractiveTool*>& ToolCDOs) \
{\
	ToolCDOs.Add(GetMutableDefault<ToolClassName>()); \
}

DEFINE_TOOL_ACTION_COMMANDS(FMegaMeshHeightSculptToolCommands, "HeightSculpt", "MegaMesh - Height Sculpt", UE::MeshPartition::UHeightSculptTool);

#undef LOCTEXT_NAMESPACE
