// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SequencerAnimTools: ModuleRules
{
	public SequencerAnimTools (ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
                "Slate",
                "SlateCore",
				"ControlRig",
				"ControlRigEditor",
				"ToolsetCore"
			}
		);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AppFramework",
				"CoreUObject",
				"Constraints",
				"DeveloperSettings",
				"EditorSubsystem",
				"Engine",
				"InputCore",
				"RenderCore",
				"ToolMenus",
				"UnrealEd",
				"LevelEditor",
				
				"EditorFramework",
                "EditorInteractiveToolsFramework",
                "InteractiveToolsFramework",

                "CurveEditor",
                "MovieScene",
                "MovieSceneTracks",
                "MovieSceneTools",
                "Sequencer",
                "SequencerCore",
                "SequencerWidgets",
				"LevelSequence",
				"LevelSequenceEditor",
				"SequencerScripting",
			}
        );
	}
}
