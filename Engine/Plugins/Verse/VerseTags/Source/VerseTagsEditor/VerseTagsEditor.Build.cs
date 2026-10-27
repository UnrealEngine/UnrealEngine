// Copyright Epic Games, Inc. All Rights Reserved.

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
