// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class SlateDebuggerCommonUI : ModuleRules
{
	public SlateDebuggerCommonUI(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"UnrealEd",
			"CommonUI",
			"CommonInput",
			"SlateDebugger",
		});
	}
}
