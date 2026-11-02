// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AnimationAssistantToolset : ModuleRules
{
	public AnimationAssistantToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"ToolsetRegistry",
				"MovieScene",
				"MovieSceneTracks",
				"LevelSequence",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"PythonScriptPlugin",
				"Slate",
				"SlateCore",
				"UnrealEd",
				"Sequencer",
				"SequencerScripting",
				"SequencerScriptingEditor",
				"MovieSceneTools",
				"BlueprintGraph",
				"Kismet",
			}
			);
	}
}
