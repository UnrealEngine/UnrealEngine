// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ShellToolset : ModuleRules
{
	public ShellToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"ToolsetRegistry",
			}
		);

		PrivateDependencyModuleNames.Add("ToolsetCore");
	}
}
