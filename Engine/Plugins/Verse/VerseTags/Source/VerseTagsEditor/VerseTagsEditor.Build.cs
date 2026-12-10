// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseTagsEditor : ModuleRules
{
	public VerseTagsEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		ShortName = "VGEditor";

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"AsyncFunctionResultEditor",     // spec undo capture
				"Core",
				"CoreUObject",
				"EditorFramework",
				"EditorStyle",
				"EditorSubsystem",
				"Engine",
				"InputCore",
				"LevelEditor",
				"PropertyEditor",
				"Slate",
				"SlateCore",
				"Solaris",
				"SolarisEditor",
				"SubobjectDataInterface",  // adds the markup component the way Add Component does
				"ToolsetCore",
				"UnrealEd",
				"Verse",
				"VerseEditor",
				"VerseNative",
				"VerseTags",
			});
	}
}
