// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UMGScanner : ModuleRules
{
	public UMGScanner(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ToolsetCore",
			"UMG",
		});

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"Slate",
			"SlateCore",
			"WidgetHelper",
		});
	}
}
