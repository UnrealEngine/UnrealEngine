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
				"Core",
				"CoreUObject",
				"EditorFramework",
				"EditorStyle",
				"Engine",
				"InputCore",
				"LevelEditor",
				"PropertyEditor",
				"Slate",
				"SlateCore",
				"Solaris",
				"SolarisEditor",
				"UnrealEd",
				"Verse",
				"VerseEditor",
				"VerseNative",
				"VerseTags",
			});
	}
}
