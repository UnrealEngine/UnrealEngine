// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class NavigationLoggerToolSet : ModuleRules
{
	public NavigationLoggerToolSet(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			// Release-42.00 predates the ToolsetRegistry Runtime/Engine/Editor module split;
			// ToolsetRegistryEditor's contents still live in ToolsetRegistry here.
			"ToolsetRegistry",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
			"InputCore",
			"Slate",
			"SlateCore",
			"CommonUI",
			"CommonInput",
			"WorkspaceMenuStructure",
			"PropertyEditor",
		});
	}
}
