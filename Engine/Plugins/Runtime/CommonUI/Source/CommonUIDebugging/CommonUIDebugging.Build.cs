// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class CommonUIDebugging : ModuleRules
{
	public CommonUIDebugging(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"SlateCore",
			"CommonUI",
			"CommonInput",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
			"InputCore",
			"Slate",
			"UMG",
			"GameplayTags",
			"WorkspaceMenuStructure",
			"PropertyEditor",
		});
	}
}
