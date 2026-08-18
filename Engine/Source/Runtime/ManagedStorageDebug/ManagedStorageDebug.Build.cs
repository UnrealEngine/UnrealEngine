// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ManagedStorageDebug : ModuleRules
{
	public ManagedStorageDebug(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
		});
	}
}
