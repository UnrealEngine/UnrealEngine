// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TedsVerseEntityFields : ModuleRules
{
	public TedsVerseEntityFields(ReadOnlyTargetRules Target) : base(Target)
	{
		ShortName = "TEDSVerseEntityFields";

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		if (Target.bBuildEditor)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"TypedElementFramework",
				});
		}
	}
}
