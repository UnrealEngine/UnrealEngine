// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UMGScannerCommonUI : ModuleRules
{
	public UMGScannerCommonUI(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"CommonInput",
			"CommonUI",
			"Core",
			"CoreUObject",
			"Engine",
			"EnhancedInput",
			"GameplayTags",
			"InputCore",
			"SlateCore",
			"UMG",
			"UMGScanner",
			"WidgetHelper",
		});
	}
}
