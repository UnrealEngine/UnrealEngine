// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ShooterUITestsRuntime : ModuleRules
{
	public ShooterUITestsRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"ApplicationCore",
				"RenderCore",
				"RHI",
				"Slate",
				"SlateCore",
				"UMG",
			}
		);
	}
}
