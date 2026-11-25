// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SubsonicEngineTest : ModuleRules
{
	public SubsonicEngineTest(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AudioModulation",
				"Core",
				"CoreUObject",
				"CQTest",
				"Engine",
				"MetasoundEngine",
				"SignalProcessing",
				"SubsonicCore",
				"SubsonicEngine"
			}
		);

		bAllowUETypesInNamespaces = true;
	}
}
