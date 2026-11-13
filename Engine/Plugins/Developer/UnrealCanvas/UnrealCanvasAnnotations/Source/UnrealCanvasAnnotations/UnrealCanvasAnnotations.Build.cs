// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UnrealCanvasAnnotations : ModuleRules
{
	public UnrealCanvasAnnotations(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
		});

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("MaterialEditor");
		}
	}
}
