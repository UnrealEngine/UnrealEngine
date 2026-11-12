// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class FabToolset : ModuleRules
{
	public FabToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"CoreUObject",
				"Engine",
				"Fab",
				"HTTP",
				"Json",
				"ToolsetRegistry",
			}
			);
	}
}
