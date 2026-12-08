// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EaseCurveTool : ModuleRules
{
	public EaseCurveTool(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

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
