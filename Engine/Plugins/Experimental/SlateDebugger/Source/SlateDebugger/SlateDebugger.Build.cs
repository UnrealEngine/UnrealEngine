// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class SlateDebugger : ModuleRules
{
	public SlateDebugger(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"EditorSubsystem",
			"Engine",
			"InputCore",
			"Slate",
			"SlateCore",
			"ToolsetCore",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
			"WorkspaceMenuStructure",
			"PropertyEditor",
			"ToolsetRegistry",
		});
	}
}
