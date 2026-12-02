// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintModeCommands.h"

#include "MeshPaintMode.h"
#include "MeshTexturePaintingTool.h"
#include "MeshVertexPaintingTool.h"

#define LOCTEXT_NAMESPACE "MeshPaintEditorModeCommands"

void FMeshPaintingToolActionCommands::GetToolDefaultObjectList(TArray<UInteractiveTool*>& ToolCDOs)
{
	ToolCDOs.Add(GetMutableDefault<USingleSelectionTool>());
	ToolCDOs.Add(GetMutableDefault<UMeshVertexColorPaintingTool>());
}

void FMeshPaintingToolActionCommands::RegisterAllToolActions()
{
	FMeshPaintingToolActionCommands::Register();
}

void FMeshPaintingToolActionCommands::UnregisterAllToolActions()
{
	FMeshPaintingToolActionCommands::Unregister();
}

void FMeshPaintingToolActionCommands::UpdateToolCommandBinding(UInteractiveTool* Tool, TSharedPtr<FUICommandList> UICommandList, bool bUnbind)
{
	if (FMeshPaintingToolActionCommands::IsRegistered())
	{
		!bUnbind ? FMeshPaintingToolActionCommands::Get().BindCommandsForCurrentTool(UICommandList, Tool) : FMeshPaintingToolActionCommands::Get().UnbindActiveCommands(UICommandList);
	}
}

void FMeshPaintEditorModeCommands::RegisterCommands()
{
	UI_COMMAND(SelectVertex, "Select", "Select the mesh for vertex painting", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(SelectTextureColor, "Select", "Select the mesh for texture color painting", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(SelectTextureAsset, "Select", "Select the mesh for texture asset painting", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(PaintVertexColor, "Paint", "Paint the mesh vertex colors", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(PaintVertexWeight, "Paint", "Paint the mesh vertex weights", EUserInterfaceActionType::ToggleButton, FInputChord());
	// Made by hand and not with UI_COMMAND, which would look for an icon named after the command. These share the icons of the first generation tools.
	FUICommandInfo::MakeCommandInfo(
		AsShared(),
		PaintVertexColorV2,
		TEXT("PaintVertexColorV2"),
		LOCTEXT("PaintVertexColorV2", "Paint"),
		LOCTEXT("PaintVertexColorV2_ToolTip", "Paint the mesh vertex colors with strokes, where the brush strength is the opacity of a whole stroke"),
		FSlateIcon(GetStyleSetName(), "MeshPaint.PaintVertexColor"),
		EUserInterfaceActionType::ToggleButton,
		FInputChord());
	FUICommandInfo::MakeCommandInfo(
		AsShared(),
		PaintVertexWeightV2,
		TEXT("PaintVertexWeightV2"),
		LOCTEXT("PaintVertexWeightV2", "Paint"),
		LOCTEXT("PaintVertexWeightV2_ToolTip", "Paint the mesh vertex weights with strokes, where the brush strength is the opacity of a whole stroke"),
		FSlateIcon(GetStyleSetName(), "MeshPaint.PaintVertexWeight"),
		EUserInterfaceActionType::ToggleButton,
		FInputChord());
	UI_COMMAND(PaintTextureColor, "Paint", "Paint the mesh texture colors", EUserInterfaceActionType::ToggleButton, FInputChord());
	// Made by hand and not with UI_COMMAND, which would look for an icon named after the command. This one shares the Texture Color icon.
	FUICommandInfo::MakeCommandInfo(
		AsShared(),
		PaintTextureColorV2,
		TEXT("PaintTextureColorV2"),
		LOCTEXT("PaintTextureColorV2", "Paint"),
		LOCTEXT("PaintTextureColorV2_ToolTip", "Paint the mesh texture colors with strokes that show while they are painted"),
		FSlateIcon(GetStyleSetName(), "MeshPaint.PaintTextureColor"),
		EUserInterfaceActionType::ToggleButton,
		FInputChord());
	UI_COMMAND(PaintTextureAsset, "Paint", "Paint texture assets used by the mesh material", EUserInterfaceActionType::ToggleButton, FInputChord());
	// Made by hand like PaintTextureColorV2, it shares the Textures icon.
	FUICommandInfo::MakeCommandInfo(
		AsShared(),
		PaintTextureAssetV2,
		TEXT("PaintTextureAssetV2"),
		LOCTEXT("PaintTextureAssetV2", "Paint"),
		LOCTEXT("PaintTextureAssetV2_ToolTip", "Paint texture assets used by the mesh material with strokes that show while they are painted"),
		FSlateIcon(GetStyleSetName(), "MeshPaint.PaintTextureAsset"),
		EUserInterfaceActionType::ToggleButton,
		FInputChord());
	// Made by hand like PaintTextureColorV2, it shares the Textures icon.
	FUICommandInfo::MakeCommandInfo(
		AsShared(),
		PaintWorldChannelV2,
		TEXT("PaintWorldChannelV2"),
		LOCTEXT("PaintWorldChannelV2", "Paint"),
		LOCTEXT("PaintWorldChannelV2_ToolTip", "Paint the world channels of a channel set on every surface under the brush, no selection needed"),
		FSlateIcon(GetStyleSetName(), "MeshPaint.PaintTextureAsset"),
		EUserInterfaceActionType::ToggleButton,
		FInputChord());
	UI_COMMAND(UseV2Tools, "V2", "Shows the V2 paint tools in place of the original ones", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(SwapColor, "Swap", "Switches the foreground and background colors used for painting", EUserInterfaceActionType::Button, FInputChord(EKeys::X));
	UI_COMMAND(FillVertex, "Fill", "Fills the selected meshes with the paint color", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(FillTexture, "Fill", "Fills the selected textures with the paint color", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(PropagateMesh, "ToMesh", "Applies per instance vertex colors to the source meshes", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(PropagateLODs, "ToLODs", "Applies the vertex colors from LOD0 to all LOD levels", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(SaveVertex, "Save", "Saves the source meshes for the selected mesh components", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(SaveTexture, "Save", "Saves the modified textures for the selected mesh components", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(ExportTexture, "Export", "Exports the mesh paint texture on the selected component to a standalone asset", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(Add, "Add", "Adds mesh paint textures to the selected mesh components to enable painting", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(RemoveVertex, "Remove", "Removes any vertex colors from the selected mesh components", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(RemoveTexture, "Remove", "Removes any mesh paint textures from the selected mesh components", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(Copy, "Copy", "Copies colors from the selected mesh components", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(Paste, "Paste", "Pastes colors on the selected mesh components", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(Import, "Import", "Imports vertex colors from a TGA texture file to the selected meshes", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(GetVertexColors, "Vertex", "Imports texture colors from vertex colors on the selected mesh components", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(GetTextureColors, "Texture", "Imports vertex colors from texture colors on the selected mesh components", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(FixVertex, "Fix", "Applies any required color data fixes to the selected mesh components", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(FixTexture, "Fix", "Applies any pending resolution change of texture color painting", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(PreviousLOD, "Previous LOD", "Cycles to the previous possible mesh LOD to paint on", EUserInterfaceActionType::Button, FInputChord(EKeys::B));
	UI_COMMAND(NextLOD, "Next LOD", "Cycles to the next possible mesh LOD to paint on", EUserInterfaceActionType::Button, FInputChord(EKeys::N));
	UI_COMMAND(PreviousTexture, "Previous Texture", "Cycle To previous texture", EUserInterfaceActionType::Button, FInputChord(EKeys::Comma));
	UI_COMMAND(NextTexture, "Next Texture", "Cycle To next texture", EUserInterfaceActionType::Button, FInputChord(EKeys::Period));
	UI_COMMAND(IncreaseBrushRadius, "Increase Brush Radius", "Increase brush radius by a percentage of its current size.", EUserInterfaceActionType::Button, FInputChord(EKeys::RightBracket));
	UI_COMMAND(DecreaseBrushRadius, "Decrease Brush Size", "Decrease brush radius by a percentage of its current size.", EUserInterfaceActionType::Button, FInputChord(EKeys::LeftBracket));
	UI_COMMAND(IncreaseBrushStrength, "Increase Brush Strength", "Increase brush strength by a fixed increment.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::RightBracket));
	UI_COMMAND(DecreaseBrushStrength, "Decrease Brush Strength", "Decrease brush strength by a fixed increment.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::LeftBracket));
	UI_COMMAND(IncreaseBrushFalloff, "Increase Brush Falloff", "Increase brush falloff by a fixed increment.", EUserInterfaceActionType::Button, FInputChord(FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::RightBracket)));
	UI_COMMAND(DecreaseBrushFalloff, "Decrease Brush Falloff", "Decrease brush falloff by a fixed increment.", EUserInterfaceActionType::Button, FInputChord(FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::LeftBracket)));

	TArray<TSharedPtr<FUICommandInfo>> VertexColorCommands = {
		PaintVertexColor, SwapColor, FillVertex, PropagateLODs, PropagateMesh, SaveVertex, RemoveVertex, Copy, Paste, Import, GetTextureColors, FixVertex
	};
	Commands.Add(UMeshPaintMode::MeshPaintMode_VertexColor, VertexColorCommands);

	TArray<TSharedPtr<FUICommandInfo>> VertexColorV2Commands = {
		PaintVertexColorV2, SwapColor, FillVertex, PropagateLODs, PropagateMesh, SaveVertex, RemoveVertex, Copy, Paste, Import, GetTextureColors, FixVertex
	};
	Commands.Add(UMeshPaintMode::MeshPaintMode_VertexColorV2, VertexColorV2Commands);

	TArray<TSharedPtr<FUICommandInfo>> VertexWeightCommands = {
		PaintVertexWeight, FillVertex, PropagateLODs, PropagateMesh, SaveVertex, RemoveVertex, Copy, Paste, Import, FixVertex
	};
	Commands.Add(UMeshPaintMode::MeshPaintMode_VertexWeights, VertexWeightCommands);

	TArray<TSharedPtr<FUICommandInfo>> VertexWeightV2Commands = {
		PaintVertexWeightV2, FillVertex, PropagateLODs, PropagateMesh, SaveVertex, RemoveVertex, Copy, Paste, Import, FixVertex
	};
	Commands.Add(UMeshPaintMode::MeshPaintMode_VertexWeightsV2, VertexWeightV2Commands);

	TArray<TSharedPtr<FUICommandInfo>> TextureColorCommands = {
		PaintTextureColor, SwapColor, FillTexture, SaveTexture, ExportTexture, Add, RemoveTexture, Copy, Paste, GetVertexColors, FixTexture
	};
	Commands.Add(UMeshPaintMode::MeshPaintMode_TextureColor, TextureColorCommands);

	TArray<TSharedPtr<FUICommandInfo>> TextureColorV2Commands = {
		PaintTextureColorV2, SwapColor, FillTexture, SaveTexture, ExportTexture, Add, RemoveTexture, Copy, Paste, GetVertexColors, FixTexture
	};
	Commands.Add(UMeshPaintMode::MeshPaintMode_TextureColorV2, TextureColorV2Commands);

	TArray<TSharedPtr<FUICommandInfo>> TextureAssetCommands = {
		PaintTextureAsset, SwapColor, FillTexture, SaveTexture
	};
	Commands.Add(UMeshPaintMode::MeshPaintMode_TextureAsset, TextureAssetCommands);

	TArray<TSharedPtr<FUICommandInfo>> TextureAssetV2Commands = {
		PaintTextureAssetV2, SwapColor, FillTexture, SaveTexture
	};
	Commands.Add(UMeshPaintMode::MeshPaintMode_TextureAssetV2, TextureAssetV2Commands);

	TArray<TSharedPtr<FUICommandInfo>> WorldChannelV2Commands = {
		PaintWorldChannelV2, FillTexture, SaveTexture
	};
	Commands.Add(UMeshPaintMode::MeshPaintMode_WorldChannelV2, WorldChannelV2Commands);

	// The switch between the two generations of tools is the first button of every tab.
	for (TPair<FName, TArray<TSharedPtr<FUICommandInfo>>>& PaletteCommands : Commands)
	{
		PaletteCommands.Value.Insert(UseV2Tools, 0);
	}
}

#undef LOCTEXT_NAMESPACE
