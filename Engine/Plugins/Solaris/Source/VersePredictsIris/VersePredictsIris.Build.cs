// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VersePredictsIris : ModuleRules
{
	public VersePredictsIris(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"NetCore",
				"VerseNative",
				"VersePredicts",
			}
		);

		SetupIrisSupport(Target);
	}
}
