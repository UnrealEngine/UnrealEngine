// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseEditor : ModuleRules
{
	public VerseEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"UnrealEd",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"InputCore",
				"PropertyEditor",
				"Slate",
				"SlateCore",
				"SolarisEditor",
				"uLangCore",
				"Verse",
				"VerseNative",
			}
		);
	}
}
