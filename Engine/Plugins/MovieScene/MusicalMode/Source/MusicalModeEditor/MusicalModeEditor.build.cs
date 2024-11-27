// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MusicalModeEditor : ModuleRules
{
	public MusicalModeEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"EditorStyle",
				"Engine",
				"MovieScene",
				"MusicalMode",
				"Sequencer",
				"SequencerCore",
				"Slate",
				"SlateCore",
				"InputCore",
				"TimeManagement",
				"MusicEnvironment",
				"ToolMenus",
				"ToolWidgets",
				"UnrealEd",
			}
		);
	}
}
