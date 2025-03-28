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
	TSharedPtr<FUICommandInfo> CreateMeshFromDNA;
	TSharedPtr<FUICommandInfo> Build;
	TSharedPtr<FUICommandInfo> BuildLegacyCinematic;
	TSharedPtr<FUICommandInfo> BuildLegacyHigh;
	TSharedPtr<FUICommandInfo> BuildLegacyMedium;
	TSharedPtr<FUICommandInfo> BuildLegacyLow;
	TSharedPtr<FUICommandInfo> BuildUEFNHigh;
	TSharedPtr<FUICommandInfo> BuildUEFNMedium;
	TSharedPtr<FUICommandInfo> BuildUEFNLow;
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

	// Head tools
	TSharedPtr<FUICommandInfo> LoadHeadTools;
	TSharedPtr<FUICommandInfo> BeginConformTools;
	TSharedPtr<FUICommandInfo> BeginConformImportDNATool;
	TSharedPtr<FUICommandInfo> BeginConformImportIdentityTool;
	TSharedPtr<FUICommandInfo> BeginConformImportTemplateTool;
	TSharedPtr<FUICommandInfo> BeginHeadModelTools;
	TSharedPtr<FUICommandInfo> BeginHeadModelEyelashesTool;
	TSharedPtr<FUICommandInfo> BeginHeadModelTeethTool;
	TSharedPtr<FUICommandInfo> RandomizeFaceTool;
	TSharedPtr<FUICommandInfo> BeginFaceMoveTool;
	TSharedPtr<FUICommandInfo> BeginFaceSculptTool;
	TSharedPtr<FUICommandInfo> BeginFaceBlendTool;

	// Body tools
	TSharedPtr<FUICommandInfo> LoadBodyTools;
	TSharedPtr<FUICommandInfo> BeginBodyFitTool;
	TSharedPtr<FUICommandInfo> BeginLegacyBodyTool;
	TSharedPtr<FUICommandInfo> BeginBodyBlendTool;

	// Materials tools
	TSharedPtr<FUICommandInfo> LoadMaterialsTools;
	TSharedPtr<FUICommandInfo> BeginSkinTool;
	TSharedPtr<FUICommandInfo> BeginEyesTool;
	TSharedPtr<FUICommandInfo> BeginMakeupTool;

	// Wardrobe tools
	TSharedPtr<FUICommandInfo> LoadWardrobeTools;
	TSharedPtr<FUICommandInfo> BeginWardrobeTool;

	// Costume tools
	TSharedPtr<FUICommandInfo> LoadCostumeTools;
	TSharedPtr<FUICommandInfo> BeginCostumeTool;

	// Pipeline tools
	TSharedPtr<FUICommandInfo> LoadPipelineTools;
	TSharedPtr<FUICommandInfo> BeginPipelineTool;
};
