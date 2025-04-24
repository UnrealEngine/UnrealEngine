// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorCommands.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "Tools/MetaHumanCharacterEditorBodyConformTool.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "Tools/MetaHumanCharacterEditorConformTool.h"
#include "Tools/MetaHumanCharacterEditorCostumeTools.h"
#include "Tools/MetaHumanCharacterEditorEyesTool.h"
#include "Tools/MetaHumanCharacterEditorFaceEditingTools.h"
#include "Tools/MetaHumanCharacterEditorHeadModelTool.h"
#include "Tools/MetaHumanCharacterEditorMakeupTool.h"
#include "Tools/MetaHumanCharacterEditorPresetsTool.h"
#include "Tools/MetaHumanCharacterEditorSkinTool.h"
#include "Tools/MetaHumanCharacterEditorWardrobeTools.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

FMetaHumanCharacterEditorCommands::FMetaHumanCharacterEditorCommands()
	: TCommands<FMetaHumanCharacterEditorCommands>(
		TEXT("MetaHumanCharacterEditor"),
		LOCTEXT("MetaHumanCharacterEditorCommandsContext", "MetaHuman Character Editor"),
		NAME_None,
		FMetaHumanCharacterEditorStyle::Get().GetStyleSetName()
	)
{
}

void FMetaHumanCharacterEditorCommands::RegisterCommands()
{
	// These are part of the asset editor UI
	UI_COMMAND(DownloadHighResTextures2k, "Download 2k Resolution Textures", "Request to download 2k resolution textures", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(DownloadHighResTextures4k, "Download 4k Resolution Textures", "Request to download 4k resolution textures", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(DownloadHighResTextures8k, "Download 8k Resolution Textures", "Request to download 8k resolution textures", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(AutoRigFaceJointsOnly, "Auto-Rig (Joints Only)", "Calls Auto-Rigging service and retrieves joints-only DNA.", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(AutoRigFaceBlendShapes, "Auto-Rig (With Blend Shapes)", "Calls Auto-Rigging service and retrieves full DNA (blend shapes included).", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(RemoveFaceRig, "Remove Face Rig", "Remove rig from the character allowing it to be edited", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(CreateMeshFromDNA, "Create mesh from DNA", "Imports a DNA file and creates the face skeletal mesh.", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(CreateCombinedSkelMesh, "Create combined Skel Mesh", "Creates combined face and body skeletal mesh skinned to the body skeleton.\nDoes not support facial animation.\nCan be used as a source body for resizing Chaos Outfits.", EUserInterfaceActionType::Button, FInputChord{});

	UI_COMMAND(RefreshPreview, "Refresh Preview", "Rebuild the preview actor", EUserInterfaceActionType::Button, FInputChord{});
}

FMetaHumanCharacterEditorDebugCommands::FMetaHumanCharacterEditorDebugCommands()
	: TCommands<FMetaHumanCharacterEditorDebugCommands>(
		TEXT("MetaHumanCharacterEditorDebug"),
		LOCTEXT("MetaHumanCharacterEditorDebugCommandsContext", "MetaHuman Character Editor Debug"),
		NAME_None,
		FMetaHumanCharacterEditorStyle::Get().GetStyleSetName()
	)
{
}

void FMetaHumanCharacterEditorDebugCommands::RegisterCommands()
{
	UI_COMMAND(DebugExportFaceSkelMesh, "Export Face Skeletal Mesh", "Exports the preview actor face to the project as a skeletal mesh", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(DebugExportBodySkelMesh, "Export Body Skeletal Mesh", "Exports the preview actor body to the project as a skeletal mesh", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(DebugSaveFaceState, "Save Face State", "Saves the internal state of the edited face to a file", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(DebugSaveFaceStateToDNA, "Save Face State to DNA", "Saves the internal state of the edited face to a DNA file", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(DebugDumpFaceStateDataForAR, "Dump Face Data for AR", "Dumps Auto Rigging debug data for the face state to a folder", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(DebugSaveBodyState, "Save Body State", "Saves the internal state of the edited body to a file", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(DebugSaveFaceDNA, "Save Face DNA", "Saves the DNA of the edited face (if any) to a file", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(DebugSaveBodyDNA, "Save Body DNA", "Saves the DNA of the edited body to a file", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(DebugSaveFaceTextures, "Save Face Textures", "Saves all the synthesized textures of the face (if any) to a target folder", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(DebugSaveEyePreset, "Save Eye Preset", "Saves the current eye settings as a preset", EUserInterfaceActionType::Button, FInputChord{});
}

FMetaHumanCharacterEditorToolCommands::FMetaHumanCharacterEditorToolCommands()
	: TInteractiveToolCommands<FMetaHumanCharacterEditorToolCommands>(
		TEXT("MetaHumanCharacterEditorTools"), // Context name for fast lookup and in the style to assign icons to commands
		LOCTEXT("MetaHumanCharacterEditorToolsCommandsContext", "MetaHumanh Character Editor Tools"),
		NAME_None,
		FMetaHumanCharacterEditorStyle::Get().GetStyleSetName()
	)
{
}

void FMetaHumanCharacterEditorToolCommands::RegisterCommands()
{
	TInteractiveToolCommands<FMetaHumanCharacterEditorToolCommands>::RegisterCommands();

	// These allow us to link up to pressed keys
	UI_COMMAND(AcceptOrCompleteActiveTool, "Accept", "Accept the active tool", EUserInterfaceActionType::Button, FInputChord{ EKeys::Enter });
	UI_COMMAND(CancelOrCompleteActiveTool, "Cancel", "Cancel the active tool or clear current selection", EUserInterfaceActionType::Button, FInputChord{ EKeys::Escape });

	// These get linked to various tool buttons.
	UI_COMMAND(LoadPresetsTools, "Library", "Presets Library Editing Tools", EUserInterfaceActionType::RadioButton, FInputChord{});
	UI_COMMAND(BeginPresetsTool, "Edit Library", "Edit Presets Library", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(PresetProperties, "Presets Properties", "Edit Preset Properties", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(ApplyPreset, "Apply Preset", "Apply the Preset", EUserInterfaceActionType::ToggleButton, FInputChord{});

	UI_COMMAND(LoadBodyTools, "Body", "Body Editing Tools", EUserInterfaceActionType::RadioButton, FInputChord{});
	UI_COMMAND(BeginBodyConformTools, "Conform", "Tool to conform body geometry", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginBodyConformImportBodyDNATool, "Import DNA", "Conform from DNA", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginBodyConformImportBodyTemplateTool, "From Template", "Conform from Template", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginBodyModelTool, "Model", "Tool to edit body model", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginBodyModelParametricTool, "Parametric", "Parametric Body Tool", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginBodyFixedCompatibilityTool, "Fixed (Compatibility)", "Fixed Compatibility Body Tool", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginBodyBlendTool, "Blend", "Tool for body blending", EUserInterfaceActionType::ToggleButton, FInputChord{});

	UI_COMMAND(LoadHeadTools, "Head", "Head Geometry Editing", EUserInterfaceActionType::RadioButton, FInputChord{});
	UI_COMMAND(BeginConformTools, "Conform", "Tool to conform head geometry", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginConformImportDNATool, "Import DNA", "Conform or Import from DNA", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginConformImportIdentityTool, "From Identity", "Conform from Identity", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginConformImportTemplateTool, "From Template", "Conform from Template", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginHeadModelTools, "Model", "Tool to edit head model", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginHeadModelEyelashesTool, "Eyelashes", "Eyelashes Edit", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginHeadModelTeethTool, "Teeth", "Teeth Edit", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(ResetFaceTool, "Reset", "Resets the Face Mesh", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginFaceMoveTool, "Move", "Face Move Tool", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginFaceSculptTool, "Sculpt", "Face Sculpt Tool", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginFaceBlendTool, "Blend", "Tool for face blending", EUserInterfaceActionType::ToggleButton, FInputChord{});

	UI_COMMAND(LoadMaterialsTools, "Materials", "Materials Editing Tools", EUserInterfaceActionType::RadioButton, FInputChord{});
	UI_COMMAND(BeginSkinTool, "Skin", "Skin Edit", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginEyesTool, "Eyes", "Eyes Edit", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginMakeupTool, "Makeup", "Makeup Edit", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginHeadMaterialsTools, "Head Model", "Tool to edit head materials", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginHeadMaterialsTeethTool, "Teeth", "Teeth Materials", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginHeadMaterialsEyelashesTool, "Eyelashes", "Eyelashes Materials", EUserInterfaceActionType::ToggleButton, FInputChord{});

	UI_COMMAND(LoadHairAndClothingTools, "Hair & Clothing", "Hair & Clothing Editing Tools", EUserInterfaceActionType::RadioButton, FInputChord{});
	UI_COMMAND(BeginWardrobeSelectionTool, "Selection", "Wardrobe Selection Tool", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BeginCostumeDetailsTool, "Details", "Costume Details Tools", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(PrepareAccessory, "Prepare", "Prepare the selected accessories", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(UnprepareAccessory, "Unprepare", "Unprepare the selected accessories", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(WearAcceessory, "Wear", "Wear the selected accessories", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(RemoveAccessory, "Remove", "Remove the selected accessries", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(PrepareAllDirty, "Prepare All Dirty", "Prepare all accessries dirty", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(AccessoryProperties, "Accessory Properties", "Open accessory properties", EUserInterfaceActionType::ToggleButton, FInputChord{});

	UI_COMMAND(LoadPipelineTools, "Assembly", "Assembly Editing Tools", EUserInterfaceActionType::RadioButton, FInputChord{});
	UI_COMMAND(BeginPipelineTool, "Edit Assembly", "Assembly Tool", EUserInterfaceActionType::ToggleButton, FInputChord{});
}

void FMetaHumanCharacterEditorToolCommands::GetToolDefaultObjectList(TArray<UInteractiveTool*>& OutToolCDOs)
{
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorPresetsTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorBodyConformTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorBodyModelTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorBodyBlendTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorConformTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorHeadModelTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorResetTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorFaceMoveTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorFaceSculptTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorFaceBlendTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorSkinTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorEyesTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorMakeupTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorWardrobeTool>());
	OutToolCDOs.Add(GetMutableDefault<UMetaHumanCharacterEditorCostumeTool>());
}

#undef LOCTEXT_NAMESPACE
