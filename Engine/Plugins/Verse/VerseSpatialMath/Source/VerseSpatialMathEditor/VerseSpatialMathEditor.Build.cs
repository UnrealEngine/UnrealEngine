// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseSpatialMathEditor : ModuleRules
{
	public VerseSpatialMathEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AppFramework",
				"ApplicationCore",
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
				"VerseSpatialMath",
				"PropertyEditor",
			}
		);
	}
}
