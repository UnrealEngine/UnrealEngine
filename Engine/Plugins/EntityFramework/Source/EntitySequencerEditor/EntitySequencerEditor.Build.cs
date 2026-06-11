// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class EntitySequencerEditor : ModuleRules
{
	public EntitySequencerEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AssetRegistry",
				"Core",
				"CoreUObject",
				"EditorStyle",
				"Engine",
				"Entity",
				"EntityEditor",
				"EntityLevel",
				"EntitySequencer",
				"MovieScene",
				"MovieSceneTools",
				"MovieSceneTracks",
				"PropertyEditor",
				"Sequencer",
				"SequencerCore",
				"Slate",
				"SlateCore",
				"SolarisEditor",
				"TypedElementFramework",
				"UnrealEd",
				"Verse",
				"VerseNative",
			}
		);
	}
}

