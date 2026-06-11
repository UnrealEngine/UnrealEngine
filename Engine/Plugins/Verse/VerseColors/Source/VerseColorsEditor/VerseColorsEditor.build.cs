// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseColorsEditor : ModuleRules
{
	public VerseColorsEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AppFramework",
				"Core",
				"CoreUObject",
				"DetailCustomizations",
				"Engine",
				"InputCore",
				"SlateCore",
				"Slate",
                "UnrealEd",
				"Verse",
				"VerseNative",
                "VerseColors",
			}
		);
	}
}
