// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EaseCurveTool : ModuleRules
{
	public EaseCurveTool(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateIncludePathModuleNames.AddRange(new string[]
		{
			"Settings",
		});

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
			"EditorFramework",
			"EditorSubsystem",
			"Engine",
			"InputCore",
			"Json",
			"MovieScene",
			"MovieSceneTools",
			"Projects",
			"PropertyEditor",
			"Sequencer",
			"SequencerCore",
			"Slate",
			"SlateCore",
			"ToolMenus",
			"UnrealEd",
			"WorkspaceMenuStructure"
		});
	}
}
