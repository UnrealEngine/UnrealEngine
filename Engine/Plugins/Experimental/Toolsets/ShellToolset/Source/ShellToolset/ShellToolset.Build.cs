// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ShellToolset : ModuleRules
{
	public ShellToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		// UE_PYTHON_DIR: the engine's Python folder for this build (include path only: Python isn't linked)
		PrivateIncludePathModuleNames.Add("Python3");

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
