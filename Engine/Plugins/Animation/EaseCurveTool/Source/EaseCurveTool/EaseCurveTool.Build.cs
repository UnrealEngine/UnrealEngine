// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EaseCurveTool : ModuleRules
{
	public EaseCurveTool(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AssetDefinition",
			"ApplicationCore",
			"ContentBrowser",
			"CoreUObject",
			"CurveEditor",
			"DeveloperSettings",
			"EditorSubsystem",
			"Engine",
			"InputCore",
			"Json",
			"LevelSequence",
			"MovieScene",
			"MovieSceneTools",
			"MovieSceneTracks",
			"Projects",
			"PropertyEditor",
			"Sequencer",
			"SequencerCore",
			"SequencerScripting",
			"Slate",
			"SlateCore",
			"ToolMenus",
			"ToolsetCore",
			"UnrealEd",
			"WorkspaceMenuStructure"
		});
	}
}
