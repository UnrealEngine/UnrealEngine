// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ControlRigSequencerTests : ModuleRules
{
	public ControlRigSequencerTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AnimationBlueprintLibrary",
			"AnimationCore",
			"AnimationEditor",
			"AnimGraph",
			"AssetRegistry",
			"AssetTools",
			"BlueprintGraph",
			"ControlRig",
			"ControlRigDeveloper",
			"ControlRigEditor",
			"Core",
			"CoreUObject",
			"CurveEditor",
			"CurveEditorTools",
			"Engine",
			"InputCore",
			"LevelSequence",
			"LevelSequenceEditor",
			"ModularTestFramework",
			"MovieScene",
			"MovieSceneTools",
			"Persona",
			"RigVMDeveloper",
			"Sequencer",
			"SequencerScripting",
			"SequencerScriptingEditor",
			"Slate",
			"SlateCore",
			"UnrealEd",
		});
	}
}
