// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestUnmountFixture : ModuleRules
{
	public ModularTestUnmountFixture(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
		});
	}
}
