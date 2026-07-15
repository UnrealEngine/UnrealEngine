// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// Bridges the Engine-free ToolsetRegistry runtime to UEngine's world-context lookup.
// Consumers that want ToolsetRegistry-registered tools to receive an implicit
// WorldContextObject during dispatch pull in this module; consumers that don't need a
// game world (headless tools, commandlets built without gameplay) can depend on plain
// ToolsetRegistry and skip this.
public class ToolsetRegistryEngine : ModuleRules
{
	public ToolsetRegistryEngine(ReadOnlyTargetRules Target) : base(Target)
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
				"CoreUObject",
				"Engine",
				"ToolsetRegistry",
			}
			);
	}
}
