// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"
#include "Tools/InteractiveToolsCommands.h"

class FMetaHumanCharacterEditorCommands : public TCommands<FMetaHumanCharacterEditorCommands>
{
public:

	FMetaHumanCharacterEditorCommands();

	virtual void RegisterCommands() override;

public:

	TSharedPtr<FUICommandInfo> DownloadHighResTextures2k;
	TSharedPtr<FUICommandInfo> DownloadHighResTextures4k;
	TSharedPtr<FUICommandInfo> DownloadHighResTextures8k;
	TSharedPtr<FUICommandInfo> AutoRigFaceJointsOnly;
	TSharedPtr<FUICommandInfo> AutoRigFaceBlendShapes;
	TSharedPtr<FUICommandInfo> RemoveFaceRig;
	TSharedPtr<FUICommandInfo> CreateMeshFromDNA;
	TSharedPtr<FUICommandInfo> CreateCombinedSkelMesh;
	TSharedPtr<FUICommandInfo> RefreshPreview;
};

class FMetaHumanCharacterEditorDebugCommands : public TCommands<FMetaHumanCharacterEditorDebugCommands>
{
public:

	FMetaHumanCharacterEditorDebugCommands();

	virtual void RegisterCommands() override;

public:

	TSharedPtr<FUICommandInfo> DebugExportFaceSkelMesh;
	TSharedPtr<FUICommandInfo> DebugExportBodySkelMesh;
	TSharedPtr<FUICommandInfo> DebugSaveFaceState;
	TSharedPtr<FUICommandInfo> DebugSaveFaceStateToDNA;
	TSharedPtr<FUICommandInfo> DebugDumpFaceStateDataForAR;
	TSharedPtr<FUICommandInfo> DebugSaveBodyState;
	TSharedPtr<FUICommandInfo> DebugSaveFaceDNA;
	TSharedPtr<FUICommandInfo> DebugSaveBodyDNA;
	TSharedPtr<FUICommandInfo> DebugSaveFaceTextures;
	TSharedPtr<FUICommandInfo> DebugSaveEyePreset;
};

class FMetaHumanCharacterEditorToolCommands : public TInteractiveToolCommands<FMetaHumanCharacterEditorToolCommands>
{
public:

	FMetaHumanCharacterEditorToolCommands();

	virtual void RegisterCommands() override;

	virtual void GetToolDefaultObjectList(TArray<UInteractiveTool*>& OutToolCDOs) override;

public:

	TSharedPtr<FUICommandInfo> AcceptOrCompleteActiveTool;
	TSharedPtr<FUICommandInfo> CancelOrCompleteActiveTool;

	// Preset tools
	TSharedPtr<FUICommandInfo> LoadPresetsTools;
	TSharedPtr<FUICommandInfo> BeginPresetsTool;
	TSharedPtr<FUICommandInfo> PresetProperties;
	TSharedPtr<FUICommandInfo> ApplyPreset;

	// Body tools
	TSharedPtr<FUICommandInfo> LoadBodyTools;
	TSharedPtr<FUICommandInfo> BeginBodyConformTools;
	TSharedPtr<FUICommandInfo> BeginBodyConformImportBodyDNATool;
	TSharedPtr<FUICommandInfo> BeginBodyConformImportBodyTemplateTool;
	TSharedPtr<FUICommandInfo> BeginBodyModelTool;
	TSharedPtr<FUICommandInfo> BeginBodyModelParametricTool;
	TSharedPtr<FUICommandInfo> BeginBodyFixedCompatibilityTool;
	TSharedPtr<FUICommandInfo> BeginBodyBlendTool;

	// Head tools
	TSharedPtr<FUICommandInfo> LoadHeadTools;
	TSharedPtr<FUICommandInfo> BeginConformTools;
	TSharedPtr<FUICommandInfo> BeginConformImportDNATool;
	TSharedPtr<FUICommandInfo> BeginConformImportIdentityTool;
	TSharedPtr<FUICommandInfo> BeginConformImportTemplateTool;
	TSharedPtr<FUICommandInfo> BeginHeadModelTools;
	TSharedPtr<FUICommandInfo> BeginHeadModelEyelashesTool;
	TSharedPtr<FUICommandInfo> BeginHeadModelTeethTool;
	TSharedPtr<FUICommandInfo> BeginHeadMaterialsTools;
	TSharedPtr<FUICommandInfo> BeginHeadMaterialsTeethTool;
	TSharedPtr<FUICommandInfo> BeginHeadMaterialsEyelashesTool;
	TSharedPtr<FUICommandInfo> ResetFaceTool;
	TSharedPtr<FUICommandInfo> BeginFaceMoveTool;
	TSharedPtr<FUICommandInfo> BeginFaceSculptTool;
	TSharedPtr<FUICommandInfo> BeginFaceBlendTool;

	// Materials tools
	TSharedPtr<FUICommandInfo> LoadMaterialsTools;
	TSharedPtr<FUICommandInfo> BeginSkinTool;
	TSharedPtr<FUICommandInfo> BeginEyesTool;
	TSharedPtr<FUICommandInfo> BeginMakeupTool;

	// Hair & Clothing tools
	TSharedPtr<FUICommandInfo> LoadHairAndClothingTools;
	TSharedPtr<FUICommandInfo> BeginWardrobeSelectionTool;
	TSharedPtr<FUICommandInfo> BeginCostumeDetailsTool;
	TSharedPtr<FUICommandInfo> PrepareAccessory;
	TSharedPtr<FUICommandInfo> UnprepareAccessory;
	TSharedPtr<FUICommandInfo> WearAcceessory;
	TSharedPtr<FUICommandInfo> RemoveAccessory;
	TSharedPtr<FUICommandInfo> PrepareAllDirty;
	TSharedPtr<FUICommandInfo> AccessoryProperties;

	// Pipeline tools
	TSharedPtr<FUICommandInfo> LoadPipelineTools;
	TSharedPtr<FUICommandInfo> BeginPipelineTool;
};
