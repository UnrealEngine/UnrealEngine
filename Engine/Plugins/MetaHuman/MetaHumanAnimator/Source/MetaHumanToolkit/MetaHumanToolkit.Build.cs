// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanToolkit : ModuleRules
{
	public MetaHumanToolkit(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.AddRange(new string[]
		{
			"LevelEditor",
		});

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"UnrealEd",
			"Slate",
			"SlateCore",
			"AdvancedPreviewScene",
			"MovieScene",
			"Sequencer",
			"ImgMedia",
			"MovieSceneTracks",
			"MetaHumanCaptureData",
			"MetaHumanImageViewer",
			"MetaHumanImageViewerEditor",
			"MetaHumanSequencer",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"EditorFramework",
			"EditorViewport",
			"Engine",
			"InputCore",
			"ToolMenus",
			"PropertyEditor",
			"Projects",
			"MediaAssets",
			"ProceduralMeshComponent",
			"RenderCore",
			"MetaHumanCore",
			"CaptureDataCore"
		});
	}
}
