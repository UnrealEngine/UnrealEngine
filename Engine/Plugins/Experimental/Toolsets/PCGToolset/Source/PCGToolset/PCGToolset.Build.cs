// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PCGToolset : ModuleRules
{
	public PCGToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"DeveloperSettings",
				"Engine",
				"PCG",
				"PCGEditor",
				"ToolsetRegistry"
			}
			);

		PrivateDependencyModuleNames.Add("UnrealEd");
	}
}
