// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
				"LevelSequence",
				"MovieScene",
				"MovieSceneTools",
				"MovieSceneTracks",
				"PropertyEditor",
				"Sequencer",
				"SequencerCore",
				"SequencerScripting",
				"Slate",
				"SlateCore",
				"SolarisEditor",
				"ToolsetCore",
				"TypedElementFramework",
				"UnrealEd",
				"Verse",
				"VerseNative",
			}
		);
	}
}

